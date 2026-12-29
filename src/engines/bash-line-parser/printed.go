/*
 * From bash 5.2, the text of a $(...) or <(...) is parsed when it is read, and then
 * regenerated from the parsed command by print_cmd.c. The line numbers in it
 * are those of the regenerated text. This emulates the newlines print_cmd.c
 * emits.
 */
package main

import (
	"bytes"
	"slices"

	"mvdan.cc/sh/v3/syntax"
)

type printer struct {
	*finder
	line        int
	connection  int // Printing the parts of a list or pipeline
	functionDef int // Printing a function body
	arithmFor   int // The line of the last for (( ... ))
	deferred    []*syntax.Redirect
	wasHeredoc  bool // was_heredoc of print_cmd.c
	afterBodies bool // The last thing printed are here-documents
}

// The regenerated text of a substitution
type printedText struct {
	newlines int
	ends     []int // Last line of the complete command each statement is part of
}

func isArithmFor(cmd syntax.Command) bool {
	if loop, ok := cmd.(*syntax.ForClause); ok {
		_, ok := loop.Loop.(*syntax.CStyleLoop)
		return ok
	}
	return false
}

func (f *finder) isPrinted(substitution syntax.Node) bool {
	if s, ok := substitution.(*syntax.CmdSubst); ok && s.Backquotes {
		return false
	}
	// Bash assumes that $(( is arithmetic, and uses the text as it is
	if _, ok := doubleParens(f.source, offset(substitution.Pos())+1); ok {
		return false
	}
	return f.version >= 502
}

// Emulate printing a $(...) or <(...), also records where the commands are in
// the text
func (f *finder) print(substitution syntax.Node, stmts []*syntax.Stmt) printedText {
	if text, ok := f.printed[substitution]; ok {
		return text
	}
	p := &printer{finder: f}
	ends := p.list(stmts)
	p.flushHeredocs()
	f.printed[substitution] = printedText{newlines: p.line, ends: ends}

	return f.printed[substitution]
}

// Newlines in the text of a word (or a part of a command consisting of words)
func (f *finder) wordNewlines(node syntax.Node) int {
	newlines := 0
	syntax.Walk(node, func(n syntax.Node) bool {
		switch n := n.(type) {
		case *syntax.CmdSubst:
			newlines += f.substitutionNewlines(n, n.Stmts)
			return false
		case *syntax.ProcSubst:
			newlines += f.substitutionNewlines(n, n.Stmts)
			return false
		case *syntax.DblQuoted:
			// Without those in substitutions
			for _, part := range n.Parts {
				if _, ok := part.(*syntax.Lit); ok {
					newlines += f.rawNewlines(part)
				}
			}
		case *syntax.SglQuoted:
			newlines += bytes.Count(f.source[offset(n.Pos()):offset(n.End())], []byte("\n"))
		case *syntax.ParamExp, *syntax.ArithmExp, *syntax.ArithmCmd, *syntax.CStyleLoop:
			newlines += f.textNewlines(n)
			return false
		}
		return true
	})

	return newlines
}

// Newlines in something which is used as it is, except for the substitutions
func (f *finder) textNewlines(node syntax.Node) int {
	newlines := f.rawNewlines(node)
	replace := func(n syntax.Node, stmts []*syntax.Stmt) bool {
		newlines += f.substitutionNewlines(n, stmts) - f.rawNewlines(n)
		return false
	}
	syntax.Walk(node, func(n syntax.Node) bool {
		switch n := n.(type) {
		case *syntax.CmdSubst:
			return replace(n, n.Stmts)
		case *syntax.ProcSubst:
			return replace(n, n.Stmts)
		}
		return true
	})

	return newlines
}

func (f *finder) substitutionNewlines(n syntax.Node, stmts []*syntax.Stmt) int {
	if f.isPrinted(n) {
		return f.print(n, stmts).newlines
	}
	return f.rawNewlines(n)
}

func (f *finder) rawNewlines(n syntax.Node) int {
	start, end := offset(n.Pos()), offset(n.End())

	return max(bytes.Count(f.source[start:end], []byte("\n"))-f.continuationsBetween(start, end), 0)
}

func (f *finder) partNewlines(n syntax.Node) int {
	if r, ok := n.(*syntax.Redirect); ok {
		return f.wordNewlines(r.Word)
	}
	return f.wordNewlines(n)
}

// Like ownLine(), but relative to the start of the command in the
// regenerated text
func (f *finder) printedOffsetInCommand(stmt *syntax.Stmt) int {
	switch cmd := stmt.Cmd.(type) {
	case *syntax.TestClause, *syntax.ArithmCmd:
		return f.wordNewlines(cmd)
	case *syntax.ForClause:
		return 0
	case *syntax.CaseClause:
		if f.version >= 503 {
			return 0
		}
		return f.wordNewlines(cmd.Word)
	}

	parts := simpleParts(stmt)
	if len(parts) == 0 {
		return 0
	}
	// Redirections are printed after the words
	isRedirect := func(n syntax.Node) int {
		if _, ok := n.(*syntax.Redirect); ok {
			return 1
		}
		return 0
	}
	slices.SortStableFunc(parts, func(a, b syntax.Node) int { return isRedirect(a) - isRedirect(b) })
	newlines := f.partNewlines(parts[0])
	if startsWithWord(stmt, parts[0]) && len(parts) > 1 && f.version < 503 {
		if _, ok := parts[1].(*syntax.Redirect); !ok {
			newlines += f.partNewlines(parts[1])
		}
	}

	return newlines
}

// print_heredoc_bodies: "\n", then each body + delimiter + "\n"
func (p *printer) flushHeredocs() {
	if len(p.deferred) == 0 {
		return
	}
	p.line++
	for _, r := range p.deferred {
		if r.Hdoc != nil {
			p.line += p.rawNewlines(r.Hdoc)
		}
		p.line++
	}
	p.deferred = nil
	p.wasHeredoc = true
	p.afterBodies = true
}

// A list is a left-heavy tree of connections in bash: ((a; b); c). Returns the
// last line of the complete command (i.e., what bash reads before executing
// it) each statement is part of.
func (p *printer) list(stmts []*syntax.Stmt) []int {
	ends := make([]int, len(stmts))
	starts := make([]int, len(stmts))
	last := len(stmts) - 1

	p.connection += max(last, 0)
	for i, stmt := range stmts {
		starts[i] = p.line
		p.stmt(stmt)
		if i > 0 {
			p.endConnection()
		}
		ends[i] = p.line
		if i < last {
			hadHeredocs := len(p.deferred) > 0 || p.afterBodies
			line := p.connector(stmt)
			if hadHeredocs {
				ends[i] = line - 1
			}
		} else {
			p.flushHeredocs()
			ends[i] = p.line
			if p.afterBodies {
				ends[i]--
			}
		}
	}
	for i := last - 1; i >= 0; i-- {
		if starts[i+1] == ends[i] {
			ends[i] = ends[i+1]
		}
	}

	return ends
}

// Print what's between two statements of a list, see cm_connection in
// make_command_string_internal(). Returns the line after the here-documents.
func (p *printer) connector(stmt *syntax.Stmt) int {
	if stmt.Background {
		p.flushHeredocs()
		return p.line
	}

	newline := !stmt.Semicolon.IsValid()
	printed := false

	if len(p.deferred) > 0 {
		p.flushHeredocs()
	} else if p.wasHeredoc {
		p.wasHeredoc = false
	} else {
		printed = newline
	}
	line := p.line

	if printed {
		p.line++
	}
	// Always a newline inside function definitions, even if there is one
	if p.functionDef > 0 || (newline && !printed) {
		p.line++
	}

	return line
}

// Before bash 5.3, the here-documents of nested connections aren't left to the
// outer one
func (p *printer) endConnection() {
	if p.connection == 1 || p.version < 503 {
		p.flushHeredocs()
	}
	p.connection--
}

func (p *printer) stmt(stmt *syntax.Stmt) {
	p.afterBodies = false
	if p.isTraced(stmt) || isSimple(stmt.Cmd) {
		p.printedLine[stmt] = p.line
	}
	if isArithmFor(stmt.Cmd) {
		// See arithmForLine
		p.arithmFor = p.line
		p.command(stmt.Cmd)
		p.printedLine[stmt] = p.arithmFor
	} else {
		p.command(stmt.Cmd)
	}

	p.redirects(stmt.Redirs)
}

func (p *printer) redirects(redirects []*syntax.Redirect) {
	if len(redirects) == 0 {
		return
	}
	p.wasHeredoc = false
	p.afterBodies = false
	for _, r := range redirects {
		p.line += p.wordNewlines(r.Word)
		if isHeredoc(r) {
			p.deferred = append(p.deferred, r)
		}
	}
	if p.connection == 0 {
		p.flushHeredocs()
	}
}

func (p *printer) command(cmd syntax.Command) {
	switch cmd := cmd.(type) {
	case nil:
	case *syntax.BinaryCmd:
		p.connection++
		p.stmt(cmd.X)
		p.flushHeredocs()
		p.stmt(cmd.Y)
		p.endConnection()
	case *syntax.Block:
		if p.functionDef > 0 {
			p.line++
		}
		p.list(cmd.Stmts)
		if p.functionDef > 0 {
			p.line++
		}
		if p.version >= 503 {
			p.wasHeredoc = false
		}
		p.afterBodies = false
	case *syntax.Subshell:
		p.list(cmd.Stmts)
		p.printedCompound[cmd] = p.line
		if p.version >= 503 {
			p.wasHeredoc = false
		}
		p.afterBodies = false
	case *syntax.ForClause:
		p.line += p.wordNewlines(cmd.Loop)
		p.line += 2 // ";\ndo\n"
		p.list(cmd.Do)
		p.line++ // "\ndone"
		p.afterBodies = false
	case *syntax.WhileClause:
		p.list(cmd.Cond)
		p.endCondition()
		p.list(cmd.Do)
		p.line++ // "\ndone"
		p.afterBodies = false
	case *syntax.IfClause:
		for clause := cmd; clause != nil; clause = clause.Else {
			if clause != cmd {
				p.line += 2 // "\nelse\n"
			}
			if clause.ThenPos.IsValid() {
				// An elif is printed as "else" + a nested if
				p.list(clause.Cond)
				p.endCondition()
			}
			p.list(clause.Then)
		}
		for clause := cmd; clause != nil; clause = clause.Else {
			if clause.ThenPos.IsValid() {
				p.line++ // "\nfi"
			}
		}
		p.afterBodies = false
	case *syntax.CaseClause:
		p.line += p.wordNewlines(cmd.Word)
		for i, item := range cmd.Items {
			// Bash 5.3 prints the first pattern after "in"
			if i > 0 || p.version < 503 {
				p.line++
			}
			for _, pattern := range item.Patterns {
				p.line += p.wordNewlines(pattern)
			}
			p.line++ // "pattern)\n"
			p.list(item.Stmts)
			p.line++ // "\n;;"
		}
		p.line++ // "\nesac"
		p.afterBodies = false
	case *syntax.FuncDecl:
		p.line++ // "function name () \n"
		p.printedCompound[cmd] = p.line
		p.line++ // "{ \n"
		p.functionDef++
		block, isBlock := cmd.Body.Cmd.(*syntax.Block)
		if isBlock {
			p.list(block.Stmts)
		} else {
			p.stmt(cmd.Body)
			p.flushHeredocs()
		}
		p.functionDef--
		p.line++ // "\n}"
		if isBlock && len(cmd.Body.Redirs) > 0 {
			p.redirects(cmd.Body.Redirs)
		} else {
			p.wasHeredoc = false
			p.afterBodies = false
		}
	case *syntax.TimeClause:
		if cmd.Stmt != nil {
			p.stmt(cmd.Stmt)
		}
	case *syntax.CoprocClause:
		p.stmt(cmd.Stmt)
	default:
		p.line += p.wordNewlines(cmd)
	}
}

// " then\n" or " do\n"
func (p *printer) endCondition() {
	p.line++
	if p.version >= 503 {
		p.wasHeredoc = false
	}
}
