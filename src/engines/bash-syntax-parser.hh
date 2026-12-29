#pragma once

#include <stdio.h>
#include <sys/types.h>

#include <string>
#include <vector>

namespace kcov
{
	/**
	 * Finds the executable lines of bash scripts.
	 *
	 * This uses a helper program (see bash-line-parser/), which is embedded in
	 * kcov. It's started when it's first needed, and then used for all scripts.
	 */
	class BashSyntaxParser
	{
	public:
		struct SyntaxError
		{
			unsigned int line; // Where the command with the error starts, 0 if none
			std::string message;
		};

		BashSyntaxParser();

		~BashSyntaxParser();

		/**
		 * Write the helper to a directory.
		 *
		 * @param directory where to put it
		 * @param bashVersion the bash version as major * 100 + minor, e.g., 502
		 *        for bash 5.2
		 * @param debugTrap true if the lines are reported by a DEBUG trap, and
		 *        not by the PS4 of an xtrace
		 *
		 * @return false if kcov was built without it or it couldn't be written
		 */
		bool install(const std::string &directory, unsigned int bashVersion, bool debugTrap);

		/**
		 * Whether scripts can be parsed, i.e., the helper is installed and
		 * didn't fail
		 */
		bool isAvailable() const;

		/**
		 * Find the lines of a bash script where bash reports executed commands.
		 *
		 * Bash reports the line of a command through $LINENO, which kcov uses
		 * for both the PS4 and the DEBUG trap methods. The line is not always
		 * the first line of the command (e.g., for multi-line strings it is
		 * the last), and inside command substitutions it also depends on the
		 * bash version. The returned lines are the ones bash will report.
		 *
		 * @param source the lines of the script. The helper doesn't open it
		 *        itself, as it can be e.g. /dev/stdin or deleted already.
		 * @param lines output: the line numbers (1-based), sorted and unique
		 * @param error output: set if the script couldn't be parsed completely.
		 *        The lines are then only those before the error.
		 *
		 * @return false if the helper failed. It's not available anymore then.
		 */
		bool findCodeLines(const std::vector<std::string> &source, std::vector<unsigned int> &lines, SyntaxError &error);

	private:
		BashSyntaxParser(const BashSyntaxParser &) = delete;
		BashSyntaxParser &operator=(const BashSyntaxParser &) = delete;

		bool start();

		void stop();

		bool sendRequest(const std::vector<std::string> &source);

		bool readResponse(std::vector<unsigned int> &lines, SyntaxError &error);

		std::string m_path; // The installed helper, empty if not available
		unsigned int m_bashVersion;
		bool m_debugTrap;
		pid_t m_child;
		int m_requests;
		FILE *m_responses;
	};
}
