#include "bash-syntax-parser.hh"

#include <generated-data-base.hh>
#include <utils.hh>

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace kcov;

extern GeneratedData bash_line_parser_data;

BashSyntaxParser::BashSyntaxParser() :
		m_bashVersion(0), m_debugTrap(false), m_child(-1), m_requests(-1), m_responses(NULL)
{
}

BashSyntaxParser::~BashSyntaxParser()
{
	stop();
}

bool BashSyntaxParser::install(const std::string &directory, unsigned int bashVersion, bool debugTrap)
{
	// Built without it
	if (bash_line_parser_data.size() == 0)
		return false;

	std::string path = directory + "bash-line-parser";

	// Not overwritten in place, as another kcov might be executing it
	std::string temporary = fmt("%s.%d", path.c_str(), (int) getpid());

	if (write_file(bash_line_parser_data.data(), bash_line_parser_data.size(), "%s", temporary.c_str()) < 0
			|| chmod(temporary.c_str(), 0755) < 0 || rename(temporary.c_str(), path.c_str()) < 0)
	{
		unlink(temporary.c_str());
		return false;
	}

	m_path = path;
	m_bashVersion = bashVersion;
	m_debugTrap = debugTrap;

	return true;
}

bool BashSyntaxParser::isAvailable() const
{
	return m_path != "";
}

bool BashSyntaxParser::findCodeLines(const std::vector<std::string> &source, std::vector<unsigned int> &lines,
		SyntaxError &error)
{
	if (!isAvailable())
		return false;

	if ((m_child < 0 && !start()) || !sendRequest(source) || !readResponse(lines, error))
	{
		stop();
		m_path = "";

		return false;
	}

	return true;
}

bool BashSyntaxParser::start()
{
	int requests[2];
	int responses[2];

	if (pipe(requests) < 0)
		return false;
	if (pipe(responses) < 0)
	{
		close(requests[0]);
		close(requests[1]);

		return false;
	}

	const std::string version = std::to_string(m_bashVersion);

	m_child = fork();
	if (m_child == 0)
	{
		// Don't get signals from the terminal: with Ctrl-C, kcov still writes
		// the report. The helper exits when kcov does.
		setpgid(0, 0);

		dup2(requests[0], STDIN_FILENO);
		dup2(responses[1], STDOUT_FILENO);
		close(requests[0]);
		close(requests[1]);
		close(responses[0]);
		close(responses[1]);

		if (m_debugTrap)
			execl(m_path.c_str(), m_path.c_str(), "-debug-trap", version.c_str(), (char *) NULL);
		else
			execl(m_path.c_str(), m_path.c_str(), version.c_str(), (char *) NULL);
		_exit(127);
	}

	close(requests[0]);
	close(responses[1]);

	// Otherwise, other children would keep the helper from noticing that kcov
	// is done
	fcntl(requests[1], F_SETFD, FD_CLOEXEC);
	fcntl(responses[0], F_SETFD, FD_CLOEXEC);

	m_requests = requests[1];
	m_responses = fdopen(responses[0], "r");
	if (!m_responses)
		close(responses[0]);

	return m_child > 0 && m_responses;
}

void BashSyntaxParser::stop()
{
	// The helper exits when its input is closed
	if (m_requests >= 0)
		close(m_requests);
	if (m_responses)
		fclose(m_responses);

	if (m_child > 0)
	{
		int status;

		while (waitpid(m_child, &status, 0) < 0 && errno == EINTR)
			;
	}

	m_requests = -1;
	m_responses = NULL;
	m_child = -1;
}

bool BashSyntaxParser::sendRequest(const std::vector<std::string> &source)
{
	std::string contents;

	for (std::vector<std::string>::const_iterator it = source.begin(); it != source.end(); ++it)
		contents += *it + "\n";

	// The helper reads all of it before it responds
	const std::string request = std::to_string(contents.size()) + "\n" + contents;
	const char *data = request.data();
	size_t left = request.size();
	struct sigaction ignore = {};
	struct sigaction old;

	// The helper might not be there anymore, e.g., if it couldn't be executed
	ignore.sa_handler = SIG_IGN;
	sigaction(SIGPIPE, &ignore, &old);

	while (left > 0)
	{
		ssize_t written = write(m_requests, data, left);

		if (written < 0 && errno == EINTR)
			continue;
		if (written <= 0)
			break;
		data += written;
		left -= written;
	}

	sigaction(SIGPIPE, &old, NULL);

	return left == 0;
}

bool BashSyntaxParser::readResponse(std::vector<unsigned int> &lines, SyntaxError &error)
{
	std::vector<unsigned int> found;
	bool complete = false;
	char *line = NULL;
	size_t capacity = 0;
	ssize_t length;

	error.line = 0;
	error.message = "";

	while (!complete)
	{
		errno = 0;
		length = getline(&line, &capacity, m_responses);
		if (length < 0)
		{
			// E.g., Ctrl-C
			if (errno == EINTR && !feof(m_responses))
			{
				clearerr(m_responses);
				continue;
			}
			break;
		}

		std::string cur = trim_string(std::string(line, length));

		if (cur == "end")
		{
			complete = true;
		}
		else if (cur.compare(0, 6, "error ") == 0)
		{
			char *end;

			error.line = strtoul(cur.c_str() + 6, &end, 10);
			error.message = trim_string(end);
		}
		else if (string_is_integer(cur))
		{
			found.push_back(string_to_integer(cur));
		}
	}
	free(line);

	if (complete)
		lines = found;

	return complete;
}
