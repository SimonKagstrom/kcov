#ifdef NDEBUG
#undef NDEBUG
#endif

#include <configuration.hh>
#include <file-parser.hh>
#include <generated-data-base.hh>
#include <output-handler.hh>
#include <phdr_data.h>
#include <solib-handler.hh>

#include <algorithm>
#include <cassert>
#include <ctime>
#include <fcntl.h>
#include <link.h>
#include <memory>
#include <signal.h>
#include <sys/ioctl.h>
#include <unistd.h>

using namespace kcov;

extern "C"
{
	const char *kcov_version = "test";
}
GeneratedData __library_data(nullptr, 0);

static const unsigned long relocation = 0x10000;
static volatile sig_atomic_t gotSigterm;

class TestParser : public IFileParser
{
public:
	bool addFile(const std::string &filename, struct phdr_data_entry *entry) override
	{
		assert(filename == "solib-" + std::to_string(entries));
		assert(entry->n_segments == 1);
		assert(entry->segments[0].vaddr == relocation + entries);
		assert(entry->segments[0].size == 4096);
		++entries;
		return true;
	}

	bool setMainFileRelocation(unsigned long address) override
	{
		assert(address == relocation);
		return true;
	}

	void registerLineListener(ILineListener &) override {}
	void registerFileListener(IFileListener &) override {}
	bool parse() override { return true; }
	uint64_t getChecksum() override { return 0; }
	std::string getParserType() override { return "ELF"; }
	PossibleHits maxPossibleHits() override { return HITS_SINGLE; }
	unsigned int matchParser(const std::string &, uint8_t *, size_t) override { return 0; }
	void setupParser(IFilter *) override {}

	unsigned int entries = 0;
};

class TestCollector : public ICollector
{
public:
	void registerListener(IListener &) override {}
	void registerEventTickListener(IEventTickListener &listener) override { tick = &listener; }
	int run(const std::string &) override { return 0; }

	IEventTickListener *tick = nullptr;
};

class TestOutput : public IOutputHandler
{
public:
	void registerWriter(IWriter &) override {}
	void start() override {}
	void stop() override {}
	void produce() override {}
	const std::string &getBaseDirectory() override { return directory; }
	const std::string &getOutDirectory() override { return directory; }

	std::string directory;
};

static TestOutput output;
IOutputHandler &IOutputHandler::getInstance()
{
	return output;
}

static void writeChunks(int fd, const void *data, size_t size)
{
	const auto *bytes = static_cast<const uint8_t *>(data);
	for (size_t offset = 0; offset < size;)
	{
		ssize_t n = write(fd, bytes + offset, std::min(size - offset, size_t(997)));
		assert(n > 0);
		offset += n;
	}
}

int main()
{
	alarm(10);
	signal(SIGTERM, [](int) { gotSigterm = 1; });

	char directory[] = "/tmp/kcov-solib-test-XXXXXX";
	assert(mkdtemp(directory));
	output.directory = std::string(directory) + "/";
	IConfiguration::getInstance().setKey("parse-solibs", 0);

	TestParser parser;
	TestCollector collector;
	std::unique_ptr<ISolibHandler> handler(&createSolibHandler(parser, collector));
	handler->startup();
	std::string path = getenv("KCOV_SOLIB_PATH");

	const unsigned int entries = 48;
	auto *report = phdr_data_new(sizeof(struct phdr_data) + entries * sizeof(struct phdr_data_entry));
	assert(report);
	report->relocation = relocation;
	for (unsigned int i = 0; i < entries; i++)
	{
		ElfW(Phdr) segment = {};
		segment.p_type = PT_LOAD;
		segment.p_vaddr = i;
		segment.p_memsz = 4096;
		std::string name = "solib-" + std::to_string(i);
		dl_phdr_info info = {};
		info.dlpi_name = name.c_str();
		info.dlpi_addr = relocation;
		info.dlpi_phdr = &segment;
		info.dlpi_phnum = 1;
		phdr_data_add(report, &info);
	}

	size_t size;
	const auto *bytes = static_cast<const uint8_t *>(phdr_data_marshal(report, &size));
	assert(size > 64 * 1024);
	assert(!phdr_data_unmarshal(report, sizeof(*report) - 1));
	assert(!phdr_data_unmarshal(report, size - 1));
	struct phdr_data oversized = *report;
	oversized.n_entries = UINT32_MAX;
	assert(!phdr_data_frame_size(&oversized));

	int fd = open(path.c_str(), O_WRONLY);
	assert(fd >= 0);
	writeChunks(fd, bytes, sizeof(*report) + 1);
	assert(close(fd) == 0);
	blockUntilSolibDataRead();
	collector.tick->onTick();
	assert(parser.entries == 0);

	fd = open(path.c_str(), O_WRONLY);
	assert(fd >= 0);
	assert(fcntl(fd, F_SETPIPE_SZ, 4096) > 0);
	writeChunks(fd, bytes, sizeof(*report) / 2);
	writeChunks(fd, bytes + sizeof(*report) / 2, size - sizeof(*report) / 2);

	report->n_entries = 1;
	auto &last = report->entries[0];
	snprintf(last.name, sizeof(last.name), "solib-%u", entries);
	last.segments[0].vaddr = relocation + entries;
	phdr_data_marshal(report, &size);
	writeChunks(fd, report, size);

	for (int frame = 0; frame < 2; frame++)
	{
		blockUntilSolibDataRead();
		collector.tick->onTick();
	}
	assert(parser.entries == entries + 1);

	assert(close(fd) == 0);
	blockUntilSolibDataRead();
	const auto idleStart = std::clock();
	usleep(50000);
	const auto idleEnd = std::clock();
	assert(idleStart != -1 && idleEnd != -1);
	assert(idleEnd - idleStart < CLOCKS_PER_SEC / 50);

	fd = open(path.c_str(), O_WRONLY);
	assert(fd >= 0);
	writeChunks(fd, bytes, sizeof(*report));
	int pending;
	do
	{
		assert(ioctl(fd, FIONREAD, &pending) == 0);
		if (pending)
			usleep(1000);
	} while (pending);

	handler.reset();
	assert(!gotSigterm);
	assert(access(path.c_str(), F_OK) == -1);
	assert(close(fd) == 0);
	phdr_data_free(report);

	handler.reset(&createSolibHandler(parser, collector));
	handler->startup();
	handler.reset();
	assert(!gotSigterm);
	assert(unlink((output.directory + "libkcov_sowrapper.so").c_str()) == 0);
	assert(rmdir(directory) == 0);
}
