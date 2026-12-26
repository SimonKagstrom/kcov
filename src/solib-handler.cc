#include <solib-handler.hh>
#include <collector.hh>
#include <output-handler.hh>
#include <configuration.hh>
#include <capabilities.hh>
#include <file-parser.hh>
#include <utils.hh>
#include <phdr_data.h>
#include <generated-data-base.hh>

#include <atomic>
#include <errno.h>
#include <mutex>
#include <vector>
#include <unordered_map>
#include <poll.h>
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>

using namespace kcov;

extern GeneratedData __library_data;

class SolibHandler : public ISolibHandler, ICollector::IEventTickListener
{
public:
	SolibHandler(IFileParser &parser, ICollector &collector) :
			m_ldPreloadString(NULL), m_envString(NULL), m_solibFd(-1), m_solibThreadValid(false), m_threadShouldExit(false), m_stopPipe{-1, -1}, m_solibDataReadSemaphore(0),
			m_parser(&parser), m_hasSetupRelocation(false)
	{
		memset(&m_solibThread, 0, sizeof(m_solibThread));

		// Only useful for ELF binaries
		if (parser.getParserType() == "ELF")
			collector.registerEventTickListener(*this);
	}

	virtual ~SolibHandler()
	{
		if (m_solibThreadValid)
		{
			m_threadShouldExit = true;
			while (write(m_stopPipe[1], "", 1) < 0 && errno == EINTR)
			{
			}
			pthread_join(m_solibThread, NULL);
			close(m_stopPipe[0]);
			close(m_stopPipe[1]);
		}

		if (m_solibPath != "")
			unlink(m_solibPath.c_str());
		if (m_solibFd >= 0)
			close(m_solibFd);
		if (m_solibDirectory != "")
			rmdir(m_solibDirectory.c_str());
		for (auto *phdr : m_phdrs)
			free(phdr);
	}

	// From IEventTickListener
	void onTick()
	{
		checkSolibData();
	}

	void startup()
	{
		if (m_parser->getParserType() != "ELF")
			return;

		std::string kcov_solib_pipe_path = IOutputHandler::getInstance().getOutDirectory() + "kcov-solib.pipe";
		std::string kcov_solib_path = IOutputHandler::getInstance().getBaseDirectory() + "libkcov_sowrapper.so";

		write_file(__library_data.data(), __library_data.size(), "%s", kcov_solib_path.c_str());

		// LD_PRELOAD is split at spaces and colons
		kcov_solib_path = get_environment_path(kcov_solib_path, " :");

		// Skip this very special library
		m_foundSolibs[kcov_solib_path] = true;

		unlink(kcov_solib_pipe_path.c_str());

		int rv = mkfifo(kcov_solib_pipe_path.c_str(), 0644);
		if (rv < 0)
		{
			char buf[1024];

			const char* tmpdir = getenv("TMPDIR");
			if (!tmpdir)
				tmpdir = "/tmp";

			snprintf(buf, sizeof(buf), "%s/kcov-solibXXXXXX", tmpdir);

			char *dir = mkdtemp(buf);

			if (!dir)
				panic("Can't create temporary directory\n");
			m_solibDirectory = dir;

			kcov_solib_pipe_path = fmt("%s/kcov-solib.pipe", dir);

			rv = mkfifo(kcov_solib_pipe_path.c_str(), 0644);
			if (rv < 0)
				panic("Can't create kcov fifo in temp dir %s\n", dir);
		}

		m_solibPath = kcov_solib_pipe_path;
		m_solibFd = ::open(m_solibPath.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		panic_if(m_solibFd < 0, "Can't open solib FIFO\n");
		panic_if(pipe2(m_stopPipe, O_CLOEXEC) < 0, "Can't create solib wakeup pipe\n");
		panic_if(pthread_create(&m_solibThread, NULL, SolibHandler::threadStatic, this) != 0,
				"Can't start solib thread\n");
		m_solibThreadValid = true;

		std::string kcov_solib_env = "KCOV_SOLIB_PATH=" + get_real_path(kcov_solib_pipe_path);

		free(m_envString);
		m_envString = (char *) xmalloc(kcov_solib_env.size() + 1);
		strcpy(m_envString, kcov_solib_env.c_str());

		std::string preloadEnv = std::string("LD_PRELOAD=" + kcov_solib_path).c_str();
		free(m_ldPreloadString);
		m_ldPreloadString = (char *) xmalloc(preloadEnv.size() + 1);
		strcpy(m_ldPreloadString, preloadEnv.c_str());

		if (IConfiguration::getInstance().keyAsInt("parse-solibs")
				&& ICapabilities::getInstance().hasCapability("handle-solibs"))
		{
			if (file_exists(kcov_solib_path))
				putenv(m_ldPreloadString);
		}
		putenv(m_envString);
	}

	bool waitForSolibData()
	{
		struct pollfd fds[] = {{m_solibFd, POLLIN, 0}, {m_stopPipe[0], POLLIN, 0}};
		int ready;
		do
		{
			ready = poll(fds, 2, -1);
		} while (ready < 0 && errno == EINTR && !m_threadShouldExit);

		return ready > 0 && !m_threadShouldExit && !fds[1].revents &&
				(fds[0].revents & (POLLIN | POLLHUP));
	}

	ssize_t readSolibData(void *buf, size_t size)
	{
		auto *out = static_cast<uint8_t *>(buf);
		size_t offset = 0;
		while (offset < size && !m_threadShouldExit)
		{
			ssize_t n = read(m_solibFd, out + offset, size - offset);
			if (n == 0)
				break;
			if (n > 0)
				offset += n;
			else if (errno != EINTR && (errno != EAGAIN || !waitForSolibData()))
				return -1;
		}
		return m_threadShouldExit ? -1 : static_cast<ssize_t>(offset);
	}

	bool solibThreadParse(std::vector<uint8_t> &buf)
	{
		while (waitForSolibData())
		{
			struct phdr_data header;
			ssize_t n = readSolibData(&header, sizeof(header));
			if (n != static_cast<ssize_t>(sizeof(header)))
				return n >= 0;

			size_t sz = phdr_data_frame_size(&header);
			if (!sz)
			{
				uint8_t discard[4096];
				do
				{
					n = readSolibData(discard, sizeof(discard));
				} while (n > 0);
				return n >= 0;
			}

			buf.resize(sz);
			memcpy(buf.data(), &header, sizeof(header));
			n = readSolibData(buf.data() + sizeof(header), sz - sizeof(header));
			if (n < 0)
				return false;

			size_t received = sizeof(header) + n;
			if (phdr_data_unmarshal(buf.data(), received))
			{
				auto *cpy = static_cast<struct phdr_data *>(xmalloc(received));
				memcpy(cpy, buf.data(), received);
				std::lock_guard<std::mutex> lock(m_phdrListMutex);
				m_phdrs.push_back(cpy);
			}
			if (received != sz)
				return true;
			m_solibDataReadSemaphore.notify();
		}
		return false;
	}

	void solibThreadMain()
	{
		std::vector<uint8_t> buf;
		while (solibThreadParse(buf))
		{
			close(m_solibFd);
			m_solibFd = ::open(m_solibPath.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
			if (m_solibFd < 0)
				break;
			m_solibDataReadSemaphore.notify();
		}
		m_solibDataReadSemaphore.notify();
	}

	// Wrapper for ptrace
	static void *threadStatic(void *pThis)
	{
		SolibHandler *p = (SolibHandler *) pThis;

		p->solibThreadMain();

		return NULL;
	}

	void checkSolibData()
	{
		struct phdr_data *p = NULL;

		if (!m_parser)
			return;

		m_phdrListMutex.lock();
		if (!m_phdrs.empty())
		{
			p = m_phdrs.front();
			m_phdrs.pop_front();
		}
		m_phdrListMutex.unlock();

		if (!p)
			return;

		// Setup where the main file is relocated once (for PIEs)
		if (!m_hasSetupRelocation)
		{
			m_hasSetupRelocation = true;
			m_parser->setMainFileRelocation(p->relocation);
		}

		for (unsigned int i = 0; i < p->n_entries; i++)
		{
			struct phdr_data_entry *cur = &p->entries[i];

			if (strlen(cur->name) == 0)
				continue;

			if (m_foundSolibs.find(cur->name) != m_foundSolibs.end())
				continue;

			m_parser->addFile(cur->name, cur);
			m_parser->parse();

			m_foundSolibs[cur->name] = true;
		}

		free(p);
	}

//private:

	typedef std::list<struct phdr_data *> PhdrList_t;
	typedef std::unordered_map<std::string, bool> FoundSolibsMap_t;

	std::string m_solibPath;
	std::string m_solibDirectory;
	char *m_ldPreloadString;
	char *m_envString;
	int m_solibFd;
	bool m_solibThreadValid;
	std::atomic<bool> m_threadShouldExit;
	int m_stopPipe[2];
	pthread_t m_solibThread;
	Semaphore m_solibDataReadSemaphore;
	PhdrList_t m_phdrs;
	FoundSolibsMap_t m_foundSolibs;
	std::mutex m_phdrListMutex;

	IFileParser *m_parser;
	bool m_hasSetupRelocation;
};

static SolibHandler *g_handler;
ISolibHandler &kcov::createSolibHandler(IFileParser &parser, ICollector &collector)
{
	// OK, not very nicely encapsulated...
	g_handler = new SolibHandler(parser, collector);

	return *g_handler;
}

void kcov::blockUntilSolibDataRead()
{
	// If it has been started
	if (g_handler->m_solibThreadValid)
		g_handler->m_solibDataReadSemaphore.wait();
}
