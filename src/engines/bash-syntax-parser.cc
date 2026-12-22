#include "bash-syntax-parser.hh"

#include <generated-data-base.hh>
#include <utils.hh>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace kcov;

extern GeneratedData bash_line_parser_data;

std::string kcov::bash::installSyntaxParser(const std::string &directory)
{
	// Built without it
	if (bash_line_parser_data.size() == 0)
		return "";

	std::string path = directory + "bash-line-parser";

	// Not overwritten in place, as another kcov might be executing it
	std::string temporary = fmt("%s.%d", path.c_str(), (int) getpid());

	if (write_file(bash_line_parser_data.data(), bash_line_parser_data.size(), "%s", temporary.c_str()) < 0
			|| chmod(temporary.c_str(), 0755) < 0 || rename(temporary.c_str(), path.c_str()) < 0)
	{
		unlink(temporary.c_str());
		return "";
	}

	return path;
}

bool kcov::bash::findCodeLines(const std::string &helper, const std::string &filename,
		unsigned int bashVersion, std::vector<unsigned int> &lines, SyntaxError &error)
{
	int fds[2];

	error.line = 0;
	error.message = "";

	if (pipe(fds) < 0)
		return false;

	const std::string version = std::to_string(bashVersion);
	pid_t child = fork();

	if (child < 0)
	{
		close(fds[0]);
		close(fds[1]);

		return false;
	}
	if (child == 0)
	{
		dup2(fds[1], STDOUT_FILENO);
		close(fds[0]);
		close(fds[1]);
		execl(helper.c_str(), helper.c_str(), version.c_str(), filename.c_str(), (char *) NULL);
		_exit(127);
	}
	close(fds[1]);

	FILE *fp = fdopen(fds[0], "r");
	std::vector<unsigned int> found;

	if (fp)
	{
		char *line = NULL;
		size_t capacity = 0;
		ssize_t length;

		while ((length = getline(&line, &capacity, fp)) > 0)
		{
			std::string cur = trim_string(std::string(line, length));
			char *end;

			if (cur.compare(0, 6, "error ") == 0)
			{
				error.line = strtoul(cur.c_str() + 6, &end, 10);
				error.message = trim_string(end);
			}
			else if (string_is_integer(cur))
			{
				found.push_back(string_to_integer(cur));
			}
		}
		free(line);
		fclose(fp);
	}
	else
	{
		close(fds[0]);
	}

	int status;
	pid_t rv;

	do
	{
		rv = waitpid(child, &status, 0);
	} while (rv < 0 && errno == EINTR);

	if (!fp || rv != child || !WIFEXITED(status) || WEXITSTATUS(status) != 0)
		return false;

	lines = found;

	return true;
}
