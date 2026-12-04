# The Rexx Parser and Highlighter

The Rexx Parser is a full parser for ooRexx (with options for CMS and the
Executor dialect), written in ooRexx. The Highlighter, built on it,
highlights Rexx programs as HTML, ANSI terminal output or DocBook, using CSS
style sheets; FencedCode highlights the Rexx fenced code blocks of a Markdown
or HTML file. See RFE #878.

This is the original: the Rexx Parser is developed here, in ooRexx's
repository, and its tests are in test/trunk/ooRexx/extensions/parser. Its
history, its publications and the RexxPub publishing framework that uses it:
<https://rexx.epbcn.com/rexx-parser/>.

## Usage

```rexx
::Requires "parser.cls"
```

is all a program needs. `parser.cls` is the only file that has to be found in
the search path; it finds everything else in its `parser/` directory, next to
it. The version is `.Rexx.Parser~version` (a release and a refresh date,
`"1.0 20261126"`).

The parser needs an ooRexx 5.3.0 that knows the error messages it raises
(88.934, 88.935, 98.958 and 98.959, added in December 2026), and so has
THROW too. It asks the interpreter, not its revision; an older one makes
loading `parser.cls` error 98.982.

## Installation's `bin` Directory

These are the files that should be deployed in installations:

- `parser.cls`          ... `bin` directory or equivalent
- `parser/`             ... a `parser` directory next to `parser.cls`, with
                            its four subdirectories:
  - `parser/HLDrivers/` ... the highlighter's drivers (ANSI, HTML, DocBook)
  - `parser/css/`       ... the style sheets (`rexx-<style>.css`)
  - `parser/resources/` ... the Unicode Character Database files used by the
                            TUTOR-flavoured Unicode support
  - `parser/modules/`   ... the parser's modules (see *Modules*, below)

## Utilities

In `utilities/`, installed in the `bin` directory, next to `rexxtry.rex`:

- `highlight.rex`  ... highlights a Rexx program (ANSI, HTML or DocBook)
- `fencedcode.rex` ... highlights the Rexx fenced code blocks of a Markdown or
                       HTML file
- `rexxcheck.rex`  ... checks a Rexx program for syntax errors, running the
                       parser with all its early checks

In `samples/`, installed with the samples:

- `elements.rex`  ... lists the elements of a program, as the parser returns
                      them
- `elident.rex`   ... checks that the elements put back together are the
                      program
- `rxcomp.rex`    ... compares two programs element by element
- `trident.rex`   ... checks that the identity compiler (see *Modules*,
                      below) compiles a program to an identical copy of it
- `identtest.rex` ... runs elident and trident on every `.rex` and `.cls`
                      file of a directory tree
- `erexx.rex`     ... translates a program that uses the experimental class
                      extensions to standard ooRexx, with a compiler built
                      on the identity compiler, and runs it

Their first line, `#!@OOREXX_SHEBANG_PROGRAM@`, is adjusted by the build, as
the one of `rexxtry.rex`.

## Modules

In `parser/modules/`:

- `Load.Parser.Module.rex` ... the loader of the parser's modules: a module
                               adds methods to the parser's classes, and
                               calls the loader to define them
- `print.cls`              ... the print module: it makes the nodes of the
                               tree printable, as normalized source
                               (`node~string`, `instruction~makeArray`,
                               `package~makeArray`)
- `identity.cls`           ... the identity compiler: it compiles a program,
                               through the parser's tree, to an identical copy
                               of itself, and so it is a skeleton for other
                               compilers. It requires the files of
                               `identity/`
- `identity/`              ... the compiler: `compile.cls`, with the
                               routines that compilers built on it use
                               (`Clone` and `PrepareClause`), and the files
                               that add a `compile` method to the classes of
                               the tree (clauses, directives, expressions,
                               instructions, iterations and parsing
                               templates)
- `experimental/`          ... the class extensions of the `EXPERIMENTAL`
                               option: `classextensions.cls`, a compiler
                               built on the identity compiler that
                               translates them to standard ooRexx (it is
                               what `erexx` uses), and
                               `EnableExperimentalFeatures.rex`, which a
                               translated program calls to add the methods
                               to their classes

A program uses the print module with

```rexx
::Requires "parser.cls"
::Requires "parser/modules/print.cls"
```

and, for a `parser = .Rexx.Parser~new(name, source)`, prints the program,
one line per element of the array, with `parser~package~makeArray`.

A program uses the identity compiler with

```rexx
::Requires "parser.cls"
::Requires "parser/modules/identity.cls"
```

and, for a `parser = .Rexx.Parser~new(name, source)`, compiles the program
with `parser~package~compile(parser~firstElement, stream, .StringTable~new)`,
where `stream` is an output stream (or anything that understands `say` and
`charOut`). A compiler built on it gives its own `compile` method to the
classes that it translates, with `Load.Parser.Module.rex`; `Clone` and
`PrepareClause`, in `identity/compile.cls`, help to write them. See the
chapter *The Tree* of the book *The Rexx Parser*.

## ooRexx Test Suite

The tests (ooTest `.testGroup` files: the parser, the highlighter and
FencedCode) go to the `test/trunk/ooRexx/extensions/parser` directory.

## Licenses

The files of this directory are under the Common Public License 1.0, as the
rest of ooRexx, copyright of Josep Maria Blasco and of the Rexx Language
Association, with these exceptions:

- `parser/resources/DerivedName-18.0.0.txt` and
  `parser/resources/NameAliases-18.0.0.txt` are part of the Unicode Character
  Database 18.0.0, Copyright Unicode, Inc., under the Unicode License V3
  (`parser/resources/Unicode-LICENSE.txt`, and
  <https://www.unicode.org/license.txt>).
- The colours of the `parser/css/rexx-vim-*.css` style sheets are taken from
  the Vim colour schemes of the same names, distributed under the Vim license.
