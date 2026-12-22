#define _WITH_GETLINE	// Needed on FreeBSD < 12.0
#include <file-parser.hh>
#include <engine.hh>
#include <configuration.hh>
#include <output-handler.hh>
#include <lineid.hh>
#include <utils.hh>
#include <generated-data-base.hh>
#include <source-file-cache.hh>

#include <stdlib.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/resource.h>
#include <signal.h>
#include <dirent.h>
#include <stdio.h>
#include <cctype>

#include <list>
#include <unordered_map>
#include <vector>
#include <algorithm>

#include <swap-endian.hh>

#include "script-engine-base.hh"
#include "bash-syntax-parser.hh"

using namespace kcov;

extern GeneratedData bash_helper_data;
extern GeneratedData bash_helper_debug_trap_data;
extern GeneratedData bash_redirector_library_data;
extern GeneratedData bash_cloexec_library_data;

enum InputType
{
	INPUT_NORMAL,       // No multiline stuff
	INPUT_QUOTE,        // "
	INPUT_SINGLE_QUOTE, // '
	INPUT_MULTILINE,    // backslash backslash
};

class BashEngine : public ScriptEngineBase
{
public:
	BashEngine() :
			ScriptEngineBase(), m_child(0), m_stderr(NULL), m_stdout(NULL), m_bashSupportsXtraceFd(false),
			m_bashVersion(0), m_inputType(INPUT_NORMAL)
	{
	}

	~BashEngine()
	{
		kill(SIGTERM);
	}

	bool start(IEventListener &listener, const std::string &executable)
	{
		IConfiguration &conf = IConfiguration::getInstance();
		int stderrPipe[2];
		int stdoutPipe[2];

		if (pipe(stderrPipe) < 0)
		{
			error("Failed to open pipe");

			return false;
		}

		if (pipe(stdoutPipe) < 0)
		{
			error("Failed to open pipe");
			close(stderrPipe[0]);
			close(stderrPipe[1]);

			return false;
		}

		const std::string command = conf.keyAsString("bash-command");
		if (!executable_exists_in_path(command))
		{
			error("Cannot find Bash parser '%s'", command.c_str());

			return false;
		}

		m_bashVersion = getBashVersion();
		m_bashSupportsXtraceFd = bashCanHandleXtraceFd();

		std::string helperPath = IOutputHandler::getInstance().getBaseDirectory() + "bash-helper.sh";
		std::string helperDebugTrapPath = IOutputHandler::getInstance().getBaseDirectory() + "bash-helper-debug-trap.sh";
		std::string redirectorPath = IOutputHandler::getInstance().getBaseDirectory() + "libbash_execve_redirector.so";
		std::string cloexecPath = IOutputHandler::getInstance().getBaseDirectory() + "libbash_tracefd_cloexec.so";

		if (write_file(bash_helper_data.data(), bash_helper_data.size(), "%s", helperPath.c_str()) < 0)
		{
			error("Can't write helper");

			return false;
		}
		if (write_file(bash_helper_debug_trap_data.data(), bash_helper_debug_trap_data.size(), "%s",
				helperDebugTrapPath.c_str()) < 0)
		{
			error("Can't write helper");

			return false;
		}
		if (write_file(bash_redirector_library_data.data(), bash_redirector_library_data.size(), "%s",
				redirectorPath.c_str()) < 0)
		{
			error("Can't write redirector library at %s", redirectorPath.c_str());

			return false;
		}

		if (write_file(bash_cloexec_library_data.data(), bash_cloexec_library_data.size(), "%s",
				cloexecPath.c_str()) < 0)
		{
			error("Can't write tracefd-cloexec library at %s", cloexecPath.c_str());

			return false;
		}

		// Bash expands BASH_ENV, and LD_PRELOAD is split at spaces and colons
		helperPath = get_environment_path(helperPath, "$`\\");
		helperDebugTrapPath = get_environment_path(helperDebugTrapPath, "$`\\");
		redirectorPath = get_environment_path(redirectorPath, " :");
		cloexecPath = get_environment_path(cloexecPath, " :");

		// Without the parser helper, the line-based parser is used
		if (!conf.keyAsInt("bash-use-basic-parser") && !conf.keyAsInt("bash-use-legacy-parser"))
			m_syntaxParser = bash::installSyntaxParser(IOutputHandler::getInstance().getBaseDirectory());

		m_listener = &listener;

		/* Launch child */
		m_child = fork();
		if (m_child > 0)
		{

			// Close the parents write end of the pipe
			close(stderrPipe[1]);
			close(stdoutPipe[1]);

			// And open a FILE * to stderr
			m_stderr = fdopen(stderrPipe[0], "r");
			if (!m_stderr)
			{
				error("Can't reopen the stderr pipe");
				return false;
			}
			m_stdout = fdopen(stdoutPipe[0], "r");
			if (!m_stdout)
			{
				error("Can't reopen the stdout pipe");
				fclose(m_stderr);

				return false;
			}
			// If xtrace fd is supported, make m_stdout
			// non blocking to drain it as soon as data
			// are available (without waiting for \n)
			if (m_bashSupportsXtraceFd)
				make_file_non_blocking(m_stdout);

		}
		else if (m_child == 0)
		{
			const char **argv = conf.getArgv();
			unsigned int argc = conf.getArgc();
			int xtraceFd = 782; // Typical bash users use 3,4 etc but not high fd numbers (?)
			{
// This doesn't work on (recent?) FreeBSDs, so disable for now
#ifndef __FreeBSD__
				// However, the range of fd numbers that this process can use is limited by the caller of this process.
				// The following code specification will require discussion with many kcov users.
				struct rlimit rlim;
				if (getrlimit(RLIMIT_NOFILE, &rlim) < 0) {
					perror("Failed to get the maximum number of open file descriptors.");
					return false;
				}
				xtraceFd = rlim.rlim_cur / 4;
#endif
			}
			bool usePS4 = conf.keyAsInt("bash-use-ps4");

			// Revert to stderr if this bash version can't handle BASH_XTRACE
			if (usePS4 && !m_bashSupportsXtraceFd)
				xtraceFd = 2;

			if (dup2(stderrPipe[1], xtraceFd) < 0)
			{
				perror("Failed to exchange stderr for pipe");
				return false;
			}
			if (dup2(stdoutPipe[1], 1) < 0)
			{
				perror("Failed to exchange stderr for pipe");
				return false;
			}

			/* Close the childs old write end of the pipe */
			close(stderrPipe[1]);
			close(stdoutPipe[1]);

			/* Close the childs read end of the pipe */
			close(stderrPipe[0]);
			close(stdoutPipe[0]);

			doSetenv(fmt("KCOV_BASH_XTRACEFD=%d", xtraceFd));
			// Export the bash command for use in the bash-execve-redirector library
			doSetenv(fmt("KCOV_BASH_COMMAND=%s", command.c_str()));

			/* Set up PS4 for tracing */
			if (usePS4)
			{
				doSetenv(fmt("BASH_ENV=%s", helperPath.c_str()));
				if (m_bashSupportsXtraceFd)
				{
					doSetenv(fmt("BASH_XTRACEFD=%d", xtraceFd));
				}
			}
			else
			{
				// Use DEBUG trap
				doSetenv(fmt("BASH_ENV=%s", helperDebugTrapPath.c_str()));
				doSetenv(fmt("KCOV_BASH_USE_DEBUG_TRAP=1"));
			}

			// And preload it!
			if (conf.keyAsInt("bash-handle-sh-invocation") ||
			    conf.keyAsInt("bash-tracefd-cloexec"))
			{
				std::string preloadStr;
				if (conf.keyAsInt("bash-handle-sh-invocation"))
						preloadStr += redirectorPath;
				if (conf.keyAsInt("bash-tracefd-cloexec"))
						preloadStr += (preloadStr.size() ? ":" : "") + cloexecPath;

				doSetenv(std::string("LD_PRELOAD=" + preloadStr));
                        }

			// Make a copy of the vector, now with "bash -x" first
			char **vec;
			int argcStart = 1;
			vec = (char **) xmalloc(sizeof(char *) * (argc + 3));
			vec[0] = xstrdup(command.c_str());

			for (unsigned i = 0; i < argc; i++)
				vec[argcStart + i] = xstrdup(argv[i]);

			/* Execute the script */
			if (execvp(vec[0], vec))
			{
				perror("Failed to execute script");

				free(vec);

				return false;
			}
		}
		else if (m_child < 0)
		{
			perror("fork");

			return false;
		}

		std::vector<std::string> dirsToParse = conf.keyAsList("bash-parse-file-dir");

		for (std::vector<std::string>::iterator it = dirsToParse.begin(); it != dirsToParse.end(); ++it)
		{
			parseDirectoryForFiles(*it);
		}

		// Parse the directory where the script-under-test is for other bash scripts
		if (conf.keyAsInt("bash-parse-binary-dir"))
		{
			parseDirectoryForFiles(conf.keyAsString("binary-path"));
		}
		parseFile(executable);

		return true;
	}

	bool checkEvents()
	{
		char *curLine = NULL;
		ssize_t len;
		size_t linecap = 0;

		// First printout any collected stdout data
		handleStdout();

		len = getline(&curLine, &linecap, m_stderr);
		if (len < 0)
			return false;

		std::string cur(curLine);
		// Line markers always start with kcov@

		if (m_inputType == INPUT_SINGLE_QUOTE) {
			m_inputType = getInputType(cur);
			return true;
		}

		size_t kcovStr = cur.find("kcov@");
		if (kcovStr == std::string::npos)
		{
			// With BASH_XTRACEFD, the pipe only carries trace output. A line without
			// a marker is part of a multi-line trace entry, or traced with a different
			// PS4. Otherwise the pipe is also the script's stderr, and this may be the
			// script's own output.
			if (!m_bashSupportsXtraceFd)
				fprintf(stderr, "%s", cur.c_str());
			return true;
		}
		m_inputType = getInputType(cur);

		std::vector<std::string> parts = split_string(cur.substr(kcovStr), "@");

		// kcov@FILENAME@LINENO@...
		if (parts.size() < 3)
			return true;

		// Resolve filename (might be relative)
		const std::string &filename = get_real_path(parts[1]);
		const std::string &lineNo = parts[2];

		// Skip the helper libraries
		if (filename.find("bash-helper.sh") != std::string::npos)
			return true;
		if (filename.find("bash-helper-debug-trap.sh") != std::string::npos)
			return true;

		if (!string_is_integer(lineNo))
		{
			error("%s is not an integer", lineNo.c_str());

			return false;
		}

		if (!m_reportedFiles[filename])
		{
			m_reportedFiles[filename] = true;

			for (FileListenerList_t::const_iterator it = m_fileListeners.begin(); it != m_fileListeners.end(); ++it)
				(*it)->onFile(File(filename, IFileParser::FLG_NONE));

			parseFile(filename);
		}

		if (m_listener)
		{
			uint64_t address = 0;
			Event ev;

			LineIdToAddressMap_t::iterator it = m_lineIdToAddress.find(getLineId(filename, string_to_integer(lineNo)));
			if (it != m_lineIdToAddress.end())
				address = it->second;

			ev.type = ev_breakpoint;
			ev.addr = address;
			ev.data = 1;

			m_listener->onEvent(ev);
		}

		return true;
	}

	bool continueExecution()
	{
		if (checkEvents())
			return true;

		// Otherwise wait for child
		int status;
		int rv;

		rv = waitpid(m_child, &status, WNOHANG);
		if (rv != m_child)
		{
			return true;
		}
		else
		{
			// Child exited, let's make sure that we have all the events/stdout.
			checkEvents();
		}

		if (WIFEXITED(status))
		{
			reportEvent(ev_exit_first_process, WEXITSTATUS(status));
		}
		else
		{
			warning("Other status: 0x%x\n", status);
			reportEvent(ev_error, -1);
		}

		return false;
	}

	void kill(int signal)
	{
		if (m_child == 0)
			return;

		::kill(m_child, signal);
	}

	std::string getParserType()
	{
		return "bash";
	}

	unsigned int matchParser(const std::string &filename, uint8_t *data, size_t dataSize)
	{
		std::string s((const char *) data, 80);

		if (filename.size() >= 3 && filename.substr(filename.size() - 3, filename.size()) == ".sh")
			return 200;

		if (s.find("#!/bin/bash") != std::string::npos)
			return 400;
		if (s.find("#!/bin/sh") != std::string::npos)
			return 300;
		if (s.find("bash") != std::string::npos)
			return 100;
		if (s.find("sh") != std::string::npos)
			return 50;

		return match_none;
	}

private:
	void parseDirectoryForFiles(const std::string &base)
	{
		DIR *dir = ::opendir(base.c_str());
		if (!dir)
		{
			error("Can't open directory %s\n", base.c_str());
			return;
		}

		// Loop through the directory structure
		struct dirent *de;
		for (de = ::readdir(dir); de; de = ::readdir(dir))
		{
			std::string cur = base + "/" + de->d_name;

			if (strcmp(de->d_name, ".") == 0)
				continue;

			if (strcmp(de->d_name, "..") == 0)
				continue;

			struct stat st;

			if (lstat(cur.c_str(), &st) < 0)
				continue;

			if (S_ISDIR(st.st_mode))
			{
				parseDirectoryForFiles(cur);
			}
			else
			{
				size_t sz;
				uint8_t *p = (uint8_t *) read_file(&sz, "%s", cur.c_str());

				if (p)
				{
					// Bash file?
					if (matchParser(cur, p, sz) != match_none)
					{
						parseFile(cur);
					}

				}
				free((void *) p);
			}
		}
		::closedir(dir);
	}

	// Printout lines to stdout, except kcov markers
	void handleStdout()
	{
		// If we have xtrace fd support, no kcov marker
		// is present in stdout. So there is no need to
		// parse it, we can just drain it.
		if (m_bashSupportsXtraceFd)
		{
			const int size = 4096;
			static char drainedOutput[size];

			clearerr(m_stdout);
			while (!feof(m_stdout) && !ferror(m_stdout) && file_readable(m_stdout, 0))
			{
				size_t len = fread(drainedOutput, 1, size, m_stdout);
				if (len)
					fwrite(drainedOutput, 1, len, stdout);
			}
			return;
		}

		char *curLine = NULL;
		size_t linecap = 0;

		while (file_readable(m_stdout, 0) && getline(&curLine, &linecap, m_stdout) > 0)
		{
			/* Check for line markers to filter these away.
			 *
			 * For some reason, redirection sometimes give kkcov@..., so filter that
			 * in addition to the obvious stuff
			 */
			size_t kcovMarker = std::string(curLine).find("kcov@");

			if (kcovMarker != 0 && kcovMarker != 1)
			{
				printf("%s", curLine);
			}
		}
		free(curLine);
	}

	// The bash version as major * 100 + minor, or 0 if unknown
	unsigned int getBashVersion()
	{
		FILE *fp;
		unsigned int out = 0;
		IConfiguration &conf = IConfiguration::getInstance();
		std::string cmd = conf.keyAsString("bash-command") + " -c 'echo \"$BASH_VERSION\"'";

		fp = popen(cmd.c_str(), "r");
		if (!fp)
			return 0;

		int major = 0;
		int minor = 0;

		// Read the first line
		if (fscanf(fp, "%d.%d", &major, &minor) == 2 && major > 0 && minor >= 0)
			out = major * 100 + minor;

		pclose(fp);

		return out;
	}

	bool bashCanHandleXtraceFd()
	{
		IConfiguration &conf = IConfiguration::getInstance();

		/* Has input via stderr been forced regardless of bash version?
		 * Basically for testing only
		 */
		if (conf.keyAsInt("bash-force-stderr-input"))
			return false;

		// Bash 4.2 and above supports BASH_XTRACEFD
		return m_bashVersion >= 402;
	}

	enum InputType getInputType(const std::string &str)
	{
		enum InputType out = m_inputType;

		for(std::string::size_type i = 0; i < str.size(); ++i) {
			if (str[i] == '\\' && out == INPUT_NORMAL)
				i++;
			else if (str[i] == '$' && out == INPUT_NORMAL &&
					i + 1 < str.size() && str[i + 1] == '\'') {
				// ANSI-C quoted $'...' strings may contain escaped single
				// quotes (\'). Bash produces these with ansic_quote(), so
				// they never span lines and every embedded quote is
				// escaped. Skip ahead to the closing quote.
				for (i += 2; i < str.size() && str[i] != '\''; ++i) {
					if (str[i] == '\\')
						i++;
				}
			}
			else if (str[i] == '\'')
				out = (out == INPUT_NORMAL ? INPUT_SINGLE_QUOTE : INPUT_NORMAL);
		}

		return out;
	}

	void doSetenv(const std::string &val)
	{
		// "Leak" some bytes, but the environment needs that
		char *envString = (char *) xmalloc(val.size() + 1);

		strcpy(envString, val.c_str());

		putenv(envString);
	}

	// Sweep through lines in a file to determine what is valid code
	void parseFile(const std::string &filename)
	{
		if (!m_listener)
			return;
		ISourceFileCache &cache = ISourceFileCache::getInstance();

		std::vector<std::string> lines = cache.getLines(filename);

		// Compute hash for this file
		uint32_t crc = cache.getCrc(filename);

		IConfiguration &conf = IConfiguration::getInstance();

		if (conf.keyAsInt("bash-use-basic-parser"))
			parseFileBasic(filename, lines, crc);
		else if (m_syntaxParser == "" || !parseFileSyntax(filename, crc))
			parseFileFull(filename, lines, crc);
	}

	// Use the mvdan/sh based parser
	bool parseFileSyntax(const std::string &filename, uint32_t crc)
	{
		// Assume a recent bash if the version couldn't be determined
		unsigned int version = m_bashVersion ? m_bashVersion : 502;
		std::vector<unsigned int> codeLines;
		bash::SyntaxError syntaxError;

		if (!bash::findCodeLines(m_syntaxParser, filename, version, codeLines, syntaxError))
		{
			warning("Can't run the bash parser helper, using the legacy parser");
			m_syntaxParser = "";

			return false;
		}

		for (std::vector<unsigned int>::const_iterator it = codeLines.begin(); it != codeLines.end(); ++it)
		{
			kcov_debug(ENGINE_MSG, "bash_code_line %s:%u\n", filename.c_str(), *it);
			fileLineFound(crc, filename, *it);
		}

		if (syntaxError.line != 0)
		{
			kcov_debug(ENGINE_MSG, "Can't parse %s from line %u, using the legacy parser for the rest: %s\n",
					filename.c_str(), syntaxError.line, syntaxError.message.c_str());
			parseFileFull(filename, ISourceFileCache::getInstance().getLines(filename), crc, syntaxError.line);
		}

		return true;
	}

	void parseFileBasic(const std::string &filename, const std::vector<std::string> &lines, uint32_t crc)
	{
		unsigned int lineNo = 0;

		for (std::vector<std::string>::const_iterator it = lines.begin(); it != lines.end(); ++it)
		{
			std::string s = trim_string(*it);

			lineNo++;

			kcov_debug(ENGINE_MSG, "bash_line %2d: %s\n", lineNo, s.c_str());

			// Remove comments
			size_t comment = s.find("#");
			if (comment != std::string::npos)
			{

				// But not $# or ${#variable}...
				if ((comment >= 1 && s[comment - 1] == '$')
						|| (comment >= 2 && s.rfind("${", comment) != std::string::npos
								&& s.find("}", comment) != std::string::npos))
				{
					// Do nothing
					// Nor if in a string
				}
				else if (comment >= 1 && (s.find("\"") < comment || s.find("'") < comment))
				{
					// Do nothing
				}
				else
				{
					s = trim_string(s);
					s = s.substr(0, comment);
				}
			}

			// Empty line, ignore
			if (s == "")
				continue;

			// While, if, switch endings
			if (s == "esac" || s == "fi" || s == "do" || s == "done" || s == "else" || s == "then" || s == "}" || s == "{" || s == ")" || s == "(")
				continue;

			// Functions
			if (s.find("function") == 0)
				continue;

			fileLineFound(crc, filename, lineNo);
		}
	}

	size_t findHeredocStart(const std::string &s, char &quoteChar, size_t &commentStart)
	{
		bool escaped = false;
		int bracketDepth = 0;
		int braceDepth = 0;

		commentStart = std::string::npos;

		for (size_t i = 0; i < s.size(); i++)
		{
			const char c = s[i];

			if (escaped)
			{
				escaped = false;
				continue;
			}

			if (c == '\\' && quoteChar != '\'')
			{
				escaped = true;
				continue;
			}

			if (quoteChar != '\0')
			{
				if (c == (quoteChar == '$' ? '\'' : quoteChar))
					quoteChar = '\0';
				continue;
			}

			// $'...' closes on an apostrophe, but unlike '...' has backslash escapes
			if (c == '$' && i + 1 < s.size() && s[i + 1] == '\'')
			{
				quoteChar = '$';
				i++;
				continue;
			}

			if (c == '"' || c == '\'')
			{
				quoteChar = c;
				continue;
			}

			if (c == '$' && i + 1 < s.size() && s[i + 1] == '{')
				braceDepth++;
			else if (c == '}' && braceDepth > 0)
				braceDepth--;

			// A comment starts a word: a#b, $# and ${#x} are not comments
			if (c == '#' && braceDepth == 0
					&& (i == 0 || std::string(" \t;&|()<>").find(s[i - 1]) != std::string::npos))
			{
				commentStart = i;
				break;
			}

			// Array subscripts are arithmetic contexts, so a '<<' inside one
			// is a left shift and not a here document redirection
			if (c == '[')
			{
				bracketDepth++;
				continue;
			}

			if (c == ']' && bracketDepth > 0)
			{
				bracketDepth--;
				continue;
			}

			if (c == '<' && i + 1 < s.size() && s[i + 1] == '<')
			{
				if (bracketDepth > 0)
				{
					i++;
					continue;
				}

				return i;
			}
		}

		return std::string::npos;
	}

	void parseFileFull(const std::string &filename, const std::vector<std::string> &lines, uint32_t crc,
			unsigned int firstLine = 1)
	{
		unsigned int lineNo = 0;
		enum
		{
			none, backslash, heredoc
		} state = none;
		bool caseActive = false;
		bool arithmeticActive = false;
		char quoteChar = '\0';
		std::string heredocMarker;

		for (std::vector<std::string>::const_iterator it = lines.begin(); it != lines.end(); ++it)
		{
			std::string s = trim_string(*it);

			lineNo++;

			kcov_debug(ENGINE_MSG, "bash_line %2d: %s\n", lineNo, s.c_str());

			// Remove comments
			size_t comment = s.find("#");
			if (comment != std::string::npos)
			{

				// But not $# or ${#variable}...
				if ((comment >= 1 && s[comment - 1] == '$')
						|| (comment >= 2 && s.rfind("${", comment) != std::string::npos
								&& s.find("}", comment) != std::string::npos))
				{
					// Do nothing
					// Nor if in a string
				}
				else if (comment >= 1 && (s.find("\"") < comment || s.find("'") < comment))
				{
					// Do nothing
				}
				else
				{
					s = trim_string(s);
					s = s.substr(0, comment);
				}
			}

			// Empty line, ignore
			if (s == "")
				continue;

			if (s.size() >= 2 && s[0] == ';' && s[1] == ';')
				continue;

			// Empty braces
			if ((s[0] == '{' || s[0] == '}') && s.size() == 1)
				continue;

			// Empty parentheses
			if ((s[0] == '(' || s[0] == ')') && s.size() == 1)
				continue;

			// While, if, switch endings
			if (s == "esac" || s == "fi" || s == "do" || s == "done" || s == "else" || s == "then")
				continue;

			// Functions
			if (s.find("function") == 0)
				continue;

			// fn() { .... Yes, regexes would have been better
			size_t fnPos = s.find("()");
			if (fnPos != std::string::npos)
			{
				// Trim valid last spaces between function name and parenthesis
				while (fnPos > 1 && ' ' == s[fnPos - 1])
				{
					--fnPos;
				}

				std::string substr = s.substr(0, fnPos);

				// Should be a single word (the function name)
				if (substr.find(" ") == std::string::npos)
					continue;
			}

			// Handle backslashes - only the first line is code
			if (state == backslash)
			{
				if (s[s.size() - 1] != '\\')
					state = none;
				continue;
			}

			// HERE documents
			if (state == heredoc)
			{
				std::string trimmed = trim_string(s, " \t\r\n`");

				if (trimmed == heredocMarker)
					state = none;
				continue;
			}

			size_t commentStart;
			size_t heredocStart = findHeredocStart(s, quoteChar, commentStart);

			if (commentStart != std::string::npos)
				s = trim_string(s.substr(0, commentStart));

			// Multi-line quote - only the last line is code
			if (quoteChar != '\0')
				continue;

			if (s.find("$((") != std::string::npos || s.find("$[") != std::string::npos)
				arithmeticActive = true;

			if (s[s.size() - 1] == '\\')
			{
				state = backslash;
			}
			else
			{
				if (!arithmeticActive && s.find("let ") != 0 && s.find("$((") == std::string::npos
						&& s.find("))") == std::string::npos && heredocStart != std::string::npos)
				{
					// Skip <<
					heredocMarker = s.substr(heredocStart + 2, s.size());

					if (heredocMarker[0] == '-')
					{
						// '-' marks tab-suppression in heredoc
						heredocMarker = heredocMarker.substr(1);
					}

					// Remove spaces before and after "EOF"
					heredocMarker = trim_string(heredocMarker);

					// Make sure the heredoc marker is a word
					for (unsigned int i = 0; i < heredocMarker.size(); i++)
					{
						if (heredocMarker[i] == ' ' || heredocMarker[i] == '\t')
						{
							heredocMarker = heredocMarker.substr(0, i);
							break;
						}
					}

					if (heredocMarker.length() > 2 && (heredocMarker[0] == '"' || heredocMarker[0] == '\'')
							&& heredocMarker[0] == heredocMarker[heredocMarker.length() - 1])
					{
						// remove enclosing in quotes
						heredocMarker = heredocMarker.substr(1, heredocMarker.length() - 2);
					}

					if (heredocMarker.size() > 0 && heredocMarker[0] != '<')
						state = heredoc;

					std::string beforeHeredoc = trim_string(s.substr(0, heredocStart));
					/*
					 * Special case for things like
					 * while read -r line ; do
					 *     echo $line
					 * done <<EOF
					 * xxx
					 * yyy
					 * EOF
					 *
					 * where the done statement is nocode (as above)
					 */
					if (beforeHeredoc == "done")
						continue;
				}
			}

			// Special case to ignore 'done' followed by input / output redirection operators
			// ('<', '>', '>>', optionally preceded by file descriptors) when the input is a
			// static string (not a substitution).
			// Heredocs and herestrings are handled later.
			if (s.compare(0, 4, "done") == 0)
			{
				// Work out if there is input / output redirection, and if so, how long the
				// redirection operator is
				std::string remainder = trim_string(s.substr(4));
				std::size_t redirectLen = 0;

				// If the trimmed string starts with '&>', it's a redirect - trim the &.
				if (remainder.length() > 1 && remainder[0] == '&' && remainder[1] == '>')
					remainder = remainder.substr(1);
				// If it begins with digits, remove them - if followed by a > or a <, they
				// represent file descriptors.
				else while (!remainder.empty() && std::isdigit(static_cast<unsigned char>(remainder[0])))
					remainder = remainder.substr(1);

				// Handle all redirection operators
				if (!remainder.empty() && remainder[0] == '<' && (remainder.length() == 1 || remainder[1] != '<')) // <
					redirectLen = 1;
				else if (remainder.length() > 1 && remainder[0] == '>' && remainder[1] == '>') // >>
					redirectLen = 2;
				else if (!remainder.empty() && remainder[0] == '>')
					redirectLen = 1; // >

				if (redirectLen)
				{
					// Check if the redirection descriptor includes command / process
					// substitution (those should not be ignored)
					std::string redirection = trim_string(remainder.substr(redirectLen));
					bool hasSubstitution = redirection.find("$(") != std::string::npos ||
					                       redirection.find("<(") != std::string::npos ||
					                       redirection.find(">(") != std::string::npos ||
					                       redirection.find("`") != std::string::npos;

					// If it doesn't, the given redirection is a string file-path or a
					// variable - ignore
					if (!hasSubstitution)
						continue;
				}
			}

			if (s.find("case") == 0)
				caseActive = true;
			else if (s.find("esac") == 0)
				caseActive = false;

			if (s.find("))") != std::string::npos || s.find("]") != std::string::npos)
				arithmeticActive = false;

			// Only the last line of arithmetic is code
			if (arithmeticActive)
				continue;

			// Case switches are nocode
			if (caseActive && s[s.size() - 1] == ')')
			{
				// But let functions be (albeit not with balanced parentheses)
				size_t startParenthesis = s.find("(");
				if (startParenthesis == std::string::npos || startParenthesis == 0)
					continue;
			}

			if (lineNo >= firstLine)
				fileLineFound(crc, filename, lineNo);
		}
	}

	pid_t m_child;
	FILE *m_stderr;
	FILE *m_stdout;
	bool m_bashSupportsXtraceFd;
	unsigned int m_bashVersion;
	enum InputType m_inputType;
	std::string m_syntaxParser; // Path of the parser helper, empty if not used
};

// This ugly stuff should be fixed
static BashEngine *g_bashEngine;
class BashCtor
{
public:
	BashCtor()
	{
		g_bashEngine = new BashEngine();
	}
};
static BashCtor g_bashCtor;

class BashEngineCreator: public IEngineFactory::IEngineCreator
{
public:
	virtual ~BashEngineCreator()
	{
	}

	virtual IEngine *create()
	{
		return g_bashEngine;
	}

	unsigned int matchFile(const std::string &filename, uint8_t *data, size_t dataSize)
	{
		std::string s((const char *) data, 80);

		if (filename.size() >= 3 && filename.substr(filename.size() - 3, filename.size()) == ".sh")
			return 200;

		if (s.find("#!/bin/bash") != std::string::npos)
			return 400;
		if (s.find("#!/bin/sh") != std::string::npos)
			return 300;
		if (s.find("bash") != std::string::npos)
			return 100;
		if (s.find("sh") != std::string::npos)
			return 50;

		return match_none;
	}
};

static BashEngineCreator g_bashEngineCreator;
