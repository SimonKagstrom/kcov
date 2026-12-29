// Helper for the kcov bash engine: prints the lines of a bash script where
// bash reports executed commands, one per line.
//
// Usage: bash-line-parser [-debug-trap] <bash version> [<script>]
//
// The bash version is major * 100 + minor, e.g., 502 for bash 5.2. If the
// script can't be parsed completely, the lines up to the command with the
// error are followed by "error <line of that command> <message>".
//
// With -debug-trap, it prints the lines a DEBUG trap reports. Unlike an xtrace,
// that includes commands which only consist of redirections.
//
// Without a script, it reads the contents of scripts from stdin, each after a
// line with the size in bytes, until that is closed. The output for each is
// followed by "end".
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
	args := os.Args[1:]
	debugTrap := len(args) > 0 && args[0] == "-debug-trap"
	if debugTrap {
		args = args[1:]
	}
	if len(args) != 1 && len(args) != 2 {
		fmt.Fprintln(os.Stderr, "Usage: bash-line-parser [-debug-trap] <bash version> [<script>]")
		os.Exit(2)
	}

	version, err := strconv.Atoi(args[0])
	if err != nil {
		fmt.Fprintln(os.Stderr, "Invalid bash version:", args[0])
		os.Exit(2)
	}

	out := bufio.NewWriter(os.Stdout)
	b := bash{version, debugTrap}
	if len(args) == 2 {
		source, err := os.ReadFile(args[1])
		if err != nil {
			fmt.Fprintln(os.Stderr, err)
			os.Exit(1)
		}
		printLines(out, b, source)
		out.Flush()
		return
	}

	in := bufio.NewReader(os.Stdin)
	for {
		header, err := in.ReadString('\n')
		if err != nil {
			return
		}
		size, err := strconv.ParseInt(strings.TrimSuffix(header, "\n"), 10, 64)
		if err != nil {
			fmt.Fprintln(os.Stderr, "Invalid size:", err)
			os.Exit(1)
		}
		source, err := io.ReadAll(io.LimitReader(in, size))
		if err != nil || int64(len(source)) != size {
			return
		}
		printLines(out, b, source)
		fmt.Fprintln(out, "end")
		if out.Flush() != nil {
			return
		}
	}
}

func printLines(out io.Writer, bash bash, source []byte) {
	lines, parseErr := codeLinesOrPanic(source, bash)
	for _, line := range lines {
		fmt.Fprintln(out, line)
	}
	if parseErr != nil {
		printError(out, parseErr.line, parseErr.message)
	}
}

// A bug triggered by one script shouldn't affect the others
func codeLinesOrPanic(source []byte, bash bash) (lines []int, err *parseError) {
	defer func() {
		if r := recover(); r != nil {
			lines, err = nil, &parseError{line: 1, message: fmt.Sprint("panic: ", r)}
		}
	}()

	return codeLines(source, bash)
}

func printError(out io.Writer, line int, message string) {
	fmt.Fprintln(out, "error", line, strings.ReplaceAll(message, "\n", " "))
}
