/*
 * From bash 5.2, the text of a $(...) is parsed when it is read, and then
 * regenerated from the parsed command by print_cmd.c. The line numbers in it
 * are those of the regenerated text. This emulates the newlines print_cmd.c
 * emits.
 */
package main

import (
	"bytes"

	"mvdan.cc/sh/v3/syntax"
)

type printer struct {
	*finder
	line        int
	connection  int // Printing the parts of a list or pipeline
	functionDef int // Printing a function body
	arithmFor   int // The line of the last for (( ... ))
	deferred    []*syntax.Redirect
}

func isArithmFor(cmd syntax.Command) bool {
	if loop, ok := cmd.(*syntax.ForClause); ok {
		_, ok := loop.Loop.(*syntax.CStyleLoop)
		return ok
	}
	return false
}

func (f *finder) isPrinted(s *syntax.CmdSubst) bool {
	return f.version >= 502 && !s.Backquotes
}

// Number of newlines in the regenerated text of a $(...). Also records where
// the commands are in it.
func (f *finder) newlinesPrinted(s *syntax.CmdSubst) int {
	if newlines, ok := f.printedNewlines[s]; ok {
		return newlines
	}
	p := &printer{finder: f}
	p.list(s.Stmts)
	p.flushHeredocs()
	f.printedNewlines[s] = p.line

	return p.line
}

// Newlines in the text of a word (or a part of a command consisting of words)
func (f *finder) wordNewlines(node syntax.Node) int {
	newlines := 0
	syntax.Walk(node, func(n syntax.Node) bool {
		switch n := n.(type) {
		case *syntax.CmdSubst:
			if f.isPrinted(n) {
				newlines += f.newlinesPrinted(n)
			} else {
				newlines += f.rawNewlines(n)
			}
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
		case *syntax.ArithmExp, *syntax.ProcSubst:
			newlines += f.rawNewlines(n)
			return false
		}
		return true
	})

	return newlines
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
			p.line += bytes.Count(p.source[offset(r.Hdoc.Pos()):offset(r.Hdoc.End())], []byte("\n"))
		}
		p.line++
	}
	p.deferred = nil
}

func (p *printer) list(stmts []*syntax.Stmt) {
	if len(stmts) == 0 {
		return
	}
	if len(stmts) == 1 {
		p.stmt(stmts[0])
		return
	}

	p.connection++
	for i, stmt := range stmts {
		if i > 0 {
			newline := !stmts[i-1].Semicolon.IsValid()
			hadHeredocs := len(p.deferred) > 0

			p.flushHeredocs()
			if p.functionDef > 0 {
				// The connector itself is a newline in substitutions, then
				// a newline is added inside function definitions
				if newline && !hadHeredocs {
					p.line++
				}
				p.line++
			} else if newline {
				p.line++
			}
		}
		p.stmt(stmt)
		if i > 0 {
			p.flushHeredocs()
		}
	}
	p.connection--
}

func (p *printer) stmt(stmt *syntax.Stmt) {
	if isTraced(stmt) {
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

	for _, r := range stmt.Redirs {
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
		p.connection--
		p.flushHeredocs()
	case *syntax.Block:
		if p.functionDef > 0 {
			p.line++
		}
		p.list(cmd.Stmts)
		if p.functionDef > 0 {
			p.line++
		}
	case *syntax.Subshell:
		p.list(cmd.Stmts)
	case *syntax.ForClause:
		if _, ok := cmd.Loop.(*syntax.WordIter); ok {
			p.line += p.wordNewlines(cmd.Loop)
		}
		p.line += 2 // ";\ndo\n"
		p.list(cmd.Do)
		p.flushHeredocs()
		p.line++ // "\ndone"
	case *syntax.WhileClause:
		p.list(cmd.Cond)
		p.line++ // " do\n"
		p.list(cmd.Do)
		p.flushHeredocs()
		p.line++ // "\ndone"
	case *syntax.IfClause:
		for clause := cmd; clause != nil; clause = clause.Else {
			if clause != cmd {
				p.line += 2 // "\nelse\n"
			}
			if clause.ThenPos.IsValid() {
				// An elif is printed as "else" + a nested if
				p.list(clause.Cond)
				p.line++ // " then\n"
			}
			p.list(clause.Then)
			p.flushHeredocs()
		}
		for clause := cmd; clause != nil; clause = clause.Else {
			if clause.ThenPos.IsValid() {
				p.line++ // "\nfi"
			}
		}
	case *syntax.CaseClause:
		p.line += p.wordNewlines(cmd.Word)
		for i, item := range cmd.Items {
			// Bash 5.3 prints the first pattern after "in"
			if i > 0 || p.version < 503 {
				p.line++
			}
			p.line++ // "pattern)\n"
			p.list(item.Stmts)
			p.flushHeredocs()
			p.line++ // "\n;;"
		}
		p.line++ // "\nesac"
	case *syntax.FuncDecl:
		p.line += 2 // "function name () \n{ \n"
		p.functionDef++
		if block, ok := cmd.Body.Cmd.(*syntax.Block); ok {
			p.list(block.Stmts)
		} else {
			p.command(cmd.Body.Cmd)
		}
		p.flushHeredocs()
		p.functionDef--
		p.line++ // "\n}"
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
