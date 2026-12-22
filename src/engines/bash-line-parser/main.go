// Helper for the kcov bash engine: prints the lines of a bash script where
// bash reports executed commands, one per line.
//
// Usage: bash-line-parser <bash version> <script>
//
// The bash version is major * 100 + minor, e.g., 502 for bash 5.2. If the
// script can't be parsed completely, the lines up to the command with the
// error are followed by "error <line of that command> <message>".
package main

import (
	"bufio"
	"fmt"
	"os"
	"strconv"
	"strings"
)

func main() {
	if len(os.Args) != 3 {
		fmt.Fprintln(os.Stderr, "Usage: bash-line-parser <bash version> <script>")
		os.Exit(2)
	}

	version, err := strconv.Atoi(os.Args[1])
	if err != nil {
		fmt.Fprintln(os.Stderr, "Invalid bash version:", os.Args[1])
		os.Exit(2)
	}

	source, err := os.ReadFile(os.Args[2])
	if err != nil {
		// Temporary scripts can be gone already
		fmt.Printf("error 1 %v\n", err)
		return
	}

	lines, parseErr := codeLines(source, version)

	out := bufio.NewWriter(os.Stdout)
	defer out.Flush()
	for _, line := range lines {
		fmt.Fprintln(out, line)
	}
	if parseErr != nil {
		fmt.Fprintln(out, "error", parseErr.line, strings.ReplaceAll(parseErr.message, "\n", " "))
	}
}
