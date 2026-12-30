"""Check the lines kcov considers code in bash scripts against bash itself.

Each script in tests/bash/syntax executes all of its commands. The lines bash
reports for them (via $LINENO in an xtrace) must be exactly the lines kcov
reports as code: a line bash reports but kcov doesn't know loses coverage, and
a line kcov knows but bash never reports shows up as uncovered.

Set KCOV_TEST_BASH to run the scripts with another bash than the one in PATH.
"""

import os
import subprocess
import tempfile
import xml.dom.minidom

import libkcov


def bash_command():
    return os.environ.get("KCOV_TEST_BASH", "bash")


_have_syntax_parser = None


class BashSyntaxBase(libkcov.TestCase):
    def haveSyntaxParser(self):
        """Was kcov built with the mvdan.cc/sh based parser? The built-in parser fails these tests"""
        global _have_syntax_parser

        if _have_syntax_parser is None:
            rv, output = self.doCmd(
                self.kcov
                + " --debug=2 --bash-dont-parse-binary-dir "
                + self.outbase
                + "/kcov/probe "
                + self.sources
                + "/tests/bash/short-test.sh"
            )
            _have_syntax_parser = b"bash_code_line" in output

        return _have_syntax_parser

    def reportedLines(self, path):
        """The lines bash reports while executing the script"""
        with tempfile.NamedTemporaryFile() as trace:
            subprocess.run(
                [
                    bash_command(),
                    "-c",
                    'exec 7>"$2"; BASH_XTRACEFD=7; '
                    "PS4='kcov-ref@${BASH_SOURCE}@${LINENO}@'; set -x; "
                    '. "$1"',
                    "kcov-reference",
                    path,
                    trace.name,
                ],
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                cwd=os.path.dirname(path),
                timeout=60,
            )
            data = trace.read().decode("utf-8", "replace")

        lines = set()
        for entry in data.split("kcov-ref@")[1:]:
            parts = entry.split("@")
            if len(parts) >= 2 and parts[0] == path and parts[1].isdigit():
                lines.add(int(parts[1]))

        return lines

    def kcovLines(self, path, options=""):
        """Line -> hits for the script, as reported by kcov"""
        name = os.path.basename(path)
        rv, output = self.do(
            self.kcov
            + " --bash-parser="
            + bash_command()
            + " --bash-dont-parse-binary-dir "
            + options
            + " "
            + self.outbase
            + "/kcov "
            + path
        )
        self.assertEqual(0, rv, output)

        dom = xml.dom.minidom.parse(self.outbase + "/kcov/" + name + "/cobertura.xml")
        for cls in dom.getElementsByTagName("class"):
            if os.path.basename(cls.getAttribute("filename")) == name:
                return {
                    int(line.getAttribute("number")): int(line.getAttribute("hits"))
                    for line in cls.getElementsByTagName("line")
                }

        self.fail("%s not in the kcov report" % name)

    def bashVersion(self):
        out = subprocess.run(
            [bash_command(), "-c", 'echo "${BASH_VERSINFO[0]} ${BASH_VERSINFO[1]}"'],
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
        ).stdout.split()

        return (int(out[0]), int(out[1])) if len(out) == 2 else (0, 0)

    def checkScript(self, script):
        if not self.haveSyntaxParser():
            self.skipTest("kcov was built without the mvdan.cc/sh based parser")
        # E.g., the bash 3.2 of macOS: no BASH_XTRACEFD for the reference, and
        # it can't parse some of the scripts
        if self.bashVersion() < (4, 2):
            self.skipTest("needs bash 4.2 or later")

        path = os.path.abspath(self.sources + "/tests/bash/syntax/" + script)

        reported = self.reportedLines(path)
        self.assertTrue(reported, "bash reported no lines for " + path)

        lines = self.kcovLines(path)
        code = set(lines.keys())
        covered = {line for line, hits in lines.items() if hits > 0}

        self.assertEqual(
            [], sorted(reported - code), "lines bash reports, but kcov doesn't consider code"
        )
        self.assertEqual(
            [], sorted(code - reported), "lines kcov considers code, but bash never reports"
        )
        self.assertEqual(sorted(reported), sorted(covered))


class bash_syntax_simple_commands(BashSyntaxBase):
    def runTest(self):
        self.checkScript("simple-commands.sh")


class bash_syntax_compound_commands(BashSyntaxBase):
    def runTest(self):
        self.checkScript("compound-commands.sh")


class bash_syntax_substitutions(BashSyntaxBase):
    def runTest(self):
        self.checkScript("substitutions.sh")


class bash_syntax_regenerated_substitutions(BashSyntaxBase):
    def runTest(self):
        if self.bashVersion() < (5, 1):
            self.skipTest("some lines are known to be wrong before bash 5.1")
        self.checkScript("regenerated-substitutions.sh")


class bash_syntax_heredoc_conditions(BashSyntaxBase):
    def runTest(self):
        if self.bashVersion() == (5, 2):
            self.skipTest("bash 5.2 can't execute here-documents in these conditions")
        self.checkScript("heredoc-conditions.sh")


class bash_syntax_redirections_and_parentheses(BashSyntaxBase):
    def runTest(self):
        self.checkScript("redirections-and-parentheses.sh")


class bash_syntax_multi_line_words(BashSyntaxBase):
    def runTest(self):
        if self.bashVersion() < (5, 1):
            self.skipTest("some lines are known to be wrong before bash 5.1")
        self.checkScript("multi-line-words.sh")


class bash_syntax_subshell_first(BashSyntaxBase):
    """A script without anything before the first ("""

    def runTest(self):
        self.checkScript("subshell-first.sh")


class bash_syntax_debug_trap(BashSyntaxBase):
    """Commands with only redirections are reported by a DEBUG trap"""

    def runTest(self):
        if not self.haveSyntaxParser():
            self.skipTest("kcov was built without the mvdan.cc/sh based parser")
        if self.bashVersion() < (4, 2):
            self.skipTest("needs bash 4.2 or later")

        path = os.path.abspath(
            self.sources + "/tests/bash/syntax/redirections-and-parentheses.sh"
        )
        with open(path) as script:
            redirection = script.read().split("\n").index('> "$log"') + 1

        lines = self.kcovLines(path, "--bash-method=DEBUG")
        self.assertIn(redirection, lines)
        self.assertEqual([], sorted(line for line, hits in lines.items() if hits == 0))


class bash_syntax_corner_cases(BashSyntaxBase):
    def runTest(self):
        self.checkScript("corner-cases.sh")


class bash_syntax_more_corner_cases(BashSyntaxBase):
    def runTest(self):
        self.checkScript("more-corner-cases.sh")


class bash_syntax_deleted_script(BashSyntaxBase):
    """A script which can't be read doesn't affect how others are parsed"""

    def runTest(self):
        if not self.haveSyntaxParser():
            self.skipTest("kcov was built without the mvdan.cc/sh based parser")

        rv, output = self.do(
            self.kcov
            + " --debug=2 --bash-dont-parse-binary-dir "
            + self.outbase
            + "/kcov "
            + self.sources
            + "/tests/bash/deleted-script.sh"
        )
        self.assertEqual(0, rv, output)
        self.assertNotIn(b"Can't run", output)
        # From the syntax parser, not the legacy one
        self.assertRegex(output, rb"bash_code_line [^\n]*/simple-commands.sh:")


class bash_syntax_source_stdin(BashSyntaxBase):
    """The stdin of kcov, or the pipe to the parser, isn't read until it's closed"""

    def runTest(self):
        # Not closed before kcov is done
        read_end, write_end = os.pipe()
        try:
            term = subprocess.run(
                [
                    self.kcov,
                    "--bash-dont-parse-binary-dir",
                    self.outbase + "/kcov",
                    self.sources + "/tests/bash/source-stdin.sh",
                ],
                stdin=read_end,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                timeout=60,
            )
        finally:
            os.close(read_end)
            os.close(write_end)
        self.assertEqual(0, term.returncode, term.stderr)
        self.assertIn(b"from-stdin", term.stdout)
        self.assertIn(b"done", term.stdout)
