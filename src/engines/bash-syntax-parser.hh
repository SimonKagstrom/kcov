#pragma once

#include <string>
#include <vector>

namespace kcov
{
	namespace bash
	{
		/**
		 * Install the bash parser helper (see bash-line-parser/) in a directory.
		 *
		 * @return the path of the helper, or an empty string if kcov was built
		 *         without it or it couldn't be written
		 */
		std::string installSyntaxParser(const std::string &directory);

		struct SyntaxError
		{
			unsigned int line; // Where the command with the error starts, 0 if none
			std::string message;
		};

		/**
		 * Find the lines of a bash script where bash reports executed commands.
		 *
		 * Bash reports the line of a command through $LINENO, which kcov uses
		 * for both the PS4 and the DEBUG trap methods. The line is not always
		 * the first line of the command (e.g., for multi-line strings it is
		 * the last), and inside command substitutions it also depends on the
		 * bash version. The returned lines are the ones bash will report.
		 *
		 * @param helper the path of the installed helper
		 * @param filename the script
		 * @param bashVersion the bash version as major * 100 + minor, e.g., 502
		 *        for bash 5.2
		 * @param lines output: the line numbers (1-based), sorted and unique
		 * @param error output: set if the script couldn't be parsed completely.
		 *        The lines are then only those before the error.
		 *
		 * @return false if the helper couldn't be run or failed
		 */
		bool findCodeLines(const std::string &helper, const std::string &filename,
				unsigned int bashVersion, std::vector<unsigned int> &lines, SyntaxError &error);
	}
}
