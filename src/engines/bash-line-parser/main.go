// Helper for the kcov bash engine: prints the lines of a bash script where
// bash reports executed commands, one per line.
//
// Usage: bash-line-parser <bash version> [<script>]
//
// The bash version is major * 100 + minor, e.g., 502 for bash 5.2. If the
// script can't be parsed completely, the lines up to the command with the
// error are followed by "error <line of that command> <message>".
//
// Without a script, it reads names of scripts from stdin, each terminated by a
// NUL byte, until that is closed. The output for each is followed by "end".
package main

import (
	"bufio"
	"fmt"
	"io"
	"os"
	"strconv"
	"strings"
)

func main() {
	if len(os.Args) != 2 && len(os.Args) != 3 {
		fmt.Fprintln(os.Stderr, "Usage: bash-line-parser <bash version> [<script>]")
		os.Exit(2)
	}

	version, err := strconv.Atoi(os.Args[1])
	if err != nil {
		fmt.Fprintln(os.Stderr, "Invalid bash version:", os.Args[1])
		os.Exit(2)
	}

	out := bufio.NewWriter(os.Stdout)
	if len(os.Args) == 3 {
		printLines(out, version, os.Args[2])
		out.Flush()
		return
	}

	in := bufio.NewReader(os.Stdin)
	for {
		name, err := in.ReadString(0)
		if err != nil {
			return
		}
		printLines(out, version, strings.TrimSuffix(name, "\x00"))
		fmt.Fprintln(out, "end")
		if out.Flush() != nil {
			return
		}
	}
}

func printLines(out io.Writer, version int, script string) {
	source, err := os.ReadFile(script)
	if err != nil {
		// Temporary scripts can be gone already
		printError(out, 1, err.Error())
		return
	}

	lines, parseErr := codeLinesOrPanic(source, version)
	for _, line := range lines {
		fmt.Fprintln(out, line)
	}
	if parseErr != nil {
		printError(out, parseErr.line, parseErr.message)
	}
}

// A bug triggered by one script shouldn't affect the others
func codeLinesOrPanic(source []byte, version int) (lines []int, err *parseError) {
	defer func() {
		if r := recover(); r != nil {
			lines, err = nil, &parseError{line: 1, message: fmt.Sprint("panic: ", r)}
		}
	}()

	return codeLines(source, version)
}

func printError(out io.Writer, line int, message string) {
	fmt.Fprintln(out, "error", line, strings.ReplaceAll(message, "\n", " "))
}
