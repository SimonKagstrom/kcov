/*
 * Work around code bash accepts, but the parser doesn't.
 *
 * Bash only looks at the contents of $(( )), (( )), ${ } and subscripts when
 * it executes them, while the parser always checks them. Some are errors if
 * executed (e.g., code for zsh), but others are not, like the arbitrary
 * strings used as keys of associative arrays.
 *
 * As only the lines of commands matter, replace the code around an error with
 * something harmless, without adding or removing newlines.
 */
package main

import (
	"bytes"
	"errors"
	"strings"
	"unicode/utf8"

	"mvdan.cc/sh/v3/syntax"
)

const (
	// Limits the time spent on scripts which can't be repaired
	maxRepairs = 200
	// How far to look for the start of the construct with the error
	maxRepairDistance = 4096
	// Replaces the (( of nested subshells. Not just a space, as bash treats
	// these differently from a "( (" in the script.
	splitParens = "( \t \t("
)

// Is there a (( at an offset of the (repaired) source? Returns the length.
func doubleParens(source []byte, at int) (int, bool) {
	for _, parens := range []string{"((", splitParens} {
		if at < len(source) && bytes.HasPrefix(source[at:], []byte(parens)) {
			return len(parens), true
		}
	}
	return 0, false
}

// Scripts in other encodings than UTF-8
func replaceInvalidUTF8(source []byte) []byte {
	if utf8.Valid(source) {
		return source
	}
	out := bytes.Clone(source)
	for i := 0; i < len(out); {
		r, size := utf8.DecodeRune(out[i:])
		if r == utf8.RuneError && size == 1 {
			out[i] = '_'
		}
		i += size
	}

	return out
}

func errorOffset(err error) (int, bool) {
	var parse syntax.ParseError
	var lang syntax.LangError

	switch {
	case errors.As(err, &parse):
		return int(parse.Pos.Offset()), true
	case errors.As(err, &lang):
		return int(lang.Pos.Offset()), true
	}
	return 0, false
}

// Possible repairs of the source for an error, the most specific ones first.
// The script is known to be fine before start.
func repairs(source []byte, start int, err error) [][]byte {
	at, ok := errorOffset(err)
	if !ok || at > len(source) {
		return nil
	}

	var out [][]byte
	add := func(from, to int, replacement string) {
		out = append(out, bytes.Join([][]byte{source[:from], []byte(replacement), source[to:]}, nil))
	}

	for i := min(at+2, len(source)-1); i >= max(start, at-maxRepairDistance); i-- {
		text := source[i:]
		switch {
		case bytes.HasPrefix(text, []byte("${")):
			if end := closing(source, i+1, '{', '}'); end > at {
				add(i, end, "${x"+newlinesWord(source[i:end])+"}")
			}
		case bytes.HasPrefix(text, []byte("((")):
			end := closing(source, i+1, '(', ')')
			if end < 0 {
				continue
			}
			if end >= len(source) || source[end] != ')' {
				// Bash decides like this if it's nested subshells instead
				add(i, i+2, splitParens)
				continue
			}
			if end+1 < at {
				continue
			}
			contents := "1"
			before := bytes.TrimRight(source[:i], " \t")
			if bytes.HasSuffix(before, []byte("for")) {
				contents = ";;"
			}
			add(i, end+1, "(("+contents+newlines(source[i:end])+"))")
		case text[0] == '[' && i > 0 && !bytes.ContainsRune([]byte("[ \t\n;&|"), rune(text[1%len(text)])) || isKey(source, i):
			if end := closing(source, i, '[', ']'); end > at && !bytes.Contains(source[i:end], []byte("\n")) {
				add(i, end, "[x]")
			}
		}
	}

	// Commands with a special syntax, which can be replaced with others as far
	// as lines are concerned. They can be before start, as the parser takes a
	// comment after let as the start of the next command.
	lineStart := bytes.LastIndexByte(source[:at], '\n') + 1
	for i := at; i >= lineStart; i-- {
		for command, replacement := range map[string]string{
			"let":  "let_",    // An ordinary command
			"eval": "declare", // eval a=(b) is not only valid for declarations
		} {
			end := i + len(command)
			if bytes.HasPrefix(source[i:], []byte(command)) && !isWordChar(source, i-1) && !isWordChar(source, end) {
				add(i, end, replacement)
			}
		}
	}

	// Maybe the line is just a simple command
	lineEnd := len(source)
	if i := bytes.IndexByte(source[lineStart:], '\n'); i >= 0 {
		lineEnd = lineStart + i
	}
	if lineStart >= start {
		add(lineStart, lineEnd, "x")
	}

	return out
}

// Is this the [key] of an element, e.g., array=([key]=value)?
func isKey(source []byte, i int) bool {
	if source[i] != '[' {
		return false
	}
	end := closing(source, i, '[', ']')

	return end > 0 && end < len(source) && (source[end] == '=' || source[end] == '+')
}

func isWordChar(source []byte, i int) bool {
	if i < 0 || i >= len(source) {
		return false
	}
	c := source[i]

	return c == '_' || c == '-' || c == '=' || c >= '0' && c <= '9' || c >= 'a' && c <= 'z' || c >= 'A' && c <= 'Z'
}

// The offset after the bracket closing the one at start, or -1
func closing(source []byte, start int, open, close byte) int {
	depth := 0
	for i := start; i < len(source); i++ {
		switch c := source[i]; c {
		case '\\':
			i++
		case '\'', '"':
			// Only quotes if there's another one on the same line, as
			// they are ordinary characters in some contexts
			for j := i + 1; j < len(source) && source[j] != '\n'; j++ {
				if source[j] == '\\' && c == '"' {
					j++
				} else if source[j] == c {
					i = j
					break
				}
			}
		case open:
			depth++
		case close:
			depth--
			if depth == 0 {
				return i + 1
			}
		}
	}

	return -1
}

func newlines(source []byte) string {
	return strings.Repeat("\n", bytes.Count(source, []byte("\n")))
}

// Something to append to the name in ${name} to keep the newlines
func newlinesWord(source []byte) string {
	if n := newlines(source); n != "" {
		return `#"` + n + `"`
	}
	return ""
}
