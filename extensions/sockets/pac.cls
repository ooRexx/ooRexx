/*----------------------------------------------------------------------------*/
/*                                                                            */
/* Copyright (c) 2026 Tom Dyer. All rights reserved.                          */
/*                                                                            */
/* This program and the accompanying materials are made available under       */
/* the terms of the Common Public License v1.0 which accompanies this         */
/* distribution. A copy is also available at the following address:           */
/* https://www.oorexx.org/license.html                                        */
/*                                                                            */
/* Redistribution and use in source and binary forms, with or                 */
/* without modification, are permitted provided that the following            */
/* conditions are met:                                                        */
/*                                                                            */
/* Redistributions of source code must retain the above copyright             */
/* notice, this list of conditions and the following disclaimer.              */
/* Redistributions in binary form must reproduce the above copyright          */
/* notice, this list of conditions and the following disclaimer in            */
/* the documentation and/or other materials provided with the distribution.   */
/*                                                                            */
/* Neither the name of Rexx Language Association nor the names                */
/* of its contributors may be used to endorse or promote products             */
/* derived from this software without specific prior written permission.      */
/*                                                                            */
/* THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS        */
/* "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT          */
/* LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS          */
/* FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT   */
/* OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,      */
/* SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED   */
/* TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA,        */
/* OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY     */
/* OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING    */
/* NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS         */
/* SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.               */
/*                                                                            */
/*----------------------------------------------------------------------------*/
/*----------------------------------------------------------------------------*/
/* pac.cls - a bounded evaluator for proxy auto-config (PAC) files            */
/*                                                                            */
/* Architecture and direction: Tom Dyer                                       */
/* Code: Claude (Opus 5.6). Review and gap list for 0.2.0: Josep Maria Blasco */
/* 0.3.0: code by Claude (Sonnet 5.6). Gap list: Rony Flatscher.              */
/*                                                                            */
/* Not a JavaScript engine. It accepts the part of JavaScript that proxy      */
/* selection needs and refuses anything else when the file is LOADED, with a  */
/* line number. A refusal is an error: it is never turned into DIRECT.        */
/*                                                                            */
/* Why an accepted file cannot loop for ever:                                 */
/*   1. A counted for is counted: the number of passes is fixed on entry and  */
/*      run by a Rexx DO n. If its body changes the counter, the bound or the */
/*      size of the list, that is an error.                                   */
/*   2. Every other loop (while, do, any other for) makes at most 1,000 passes */
/*      each time it is entered, a constant. Wanting one more is an error.    */
/*   3. Functions are not values, and a cycle in the call graph is refused at */
/*      load, so there is no recursion.                                       */
/*   4. Regular expressions run as a set of states, without backtracking.     */
/* So every accepted script ends; it may end with an error. The limits (steps, */
/* seconds, lookups, string length, file size) only bound how long the finite */
/* work may take. An error from them cannot be caught by the script's own try. */
/*                                                                            */
/* It has no file, network, import or eval operation. Names are looked up     */
/* only through a resolver that the caller supplies, and only the host asked  */
/* about or a name written literally in the file, unless computedNames is set.*/
/* That narrows the DNS channel; it does not close it: which of its literal   */
/* names a script asks for still says a little.                               */
/*                                                                            */
/*   pac = .PacScript~new(source [, resolver [, seconds]])                    */
/*   say pac~findProxy("https://www.example.com/", "www.example.com")         */
/*                                                                            */
/* resolver: an object with dnsResolve(name), an IPv4 address or .nil, and    */
/* myIpAddress. If it also has dnsResolveEx(name) and myIpAddressEx, each an  */
/* Array of IPv4 and IPv6 addresses, scripts can use IPv6.                    */
/*                                                                            */
/* Differences from a browser, on purpose:                                    */
/*   - every findProxy starts from the state after loading: what one call     */
/*     stores in a global is undone at its end                                */
/*   - NaN is an error, not a value, and so is a number beyond 2 ** 53        */
/*   - a fraction that binary and decimal do not hold alike is an error, as   */
/*     0.1 or 1 / 3; 1.5 is fine                                              */
/*   - an answer in which nothing is known is an error, not DIRECT            */
/*                                                                            */
/* Errors: syntax 48.7, "Proxy script error: ...". additional[1] is the text, */
/* which starts PAC-SYNTAX, PAC-UNSUPPORTED, PAC-LOOP, PAC-LIMIT, PAC-DNS or  */
/* PAC-RUN; additional[2] is that word alone.                                 */
/*----------------------------------------------------------------------------*/
-- (ooSockets, 1/1/2027: 40, not 16: what is rounded to 16 digits may look exact)
::options digits 40

::class PacModule mixinclass Object
::method module_version class
  return "0.3.0"
::method module_lastChanged class
  return "2026-12-31"
::method module_version
  return self~class~module_version
::method module_lastChanged
  return self~class~module_lastChanged

/*============================================================================*/
::class PacScript public inherit PacModule
::attribute maxSteps unguarded        -- work allowed for one findProxy
::attribute maxSeconds unguarded      -- time allowed for one findProxy; .nil: any
::attribute maxLookups unguarded      -- different names looked up in one call
::attribute maxString unguarded       -- longest string a script may make
::attribute computedNames unguarded   -- .true: names that the script computes too
::attribute clock unguarded           -- .nil: now; or a .DateTime, for tests
::attribute resolver unguarded
::attribute functions get
::attribute literals get
::attribute stepsUsed get
::attribute alerts get
::attribute skipped get               -- parts of the last answer not understood

::method init
  expose maxSteps maxSeconds maxLookups maxString computedNames clock resolver functions literals stepsUsed alerts skipped globals
  use strict arg source, resolver = .nil, maxSeconds = 10
  maxSteps = 2000000; maxLookups = 10; maxString = 65536; clock = .nil
  computedNames = .false; stepsUsed = 0; alerts = .array~new; skipped = .array~new
  signal on syntax name failed
  signal on halt name failed
  if source~length > 1048576 then call pacFail "PAC-LIMIT", "the file is larger than 1 MB"
  parser = .PacParser~new(source, maxSeconds)
  main = parser~parse
  functions = parser~functions
  literals = parser~literals
  if \functions~hasIndex("FindProxyForURL") then call pacFail "PAC-SYNTAX", "there is no function FindProxyForURL"
  -- the top level: runs once; each call then starts from a copy of its variables
  run = .PacRun~new(self, "", .stringTable~new)
  main~body~ex(run)
  globals = run~globals
  return
failed:                                              -- not hidden: raised again at once
  if isHalt(condition("O")) then raise halt
  raise propagate

-- guarded: one call at a time for one object, since a call may change the
-- script's collections until it ends
::method findProxy
  expose functions globals stepsUsed alerts skipped
  use strict arg url, host
  start = .stringTable~new
  start~putAll(globals)
  run = .PacRun~new(self, host~string, start)
  signal on syntax name undo
  signal on halt name undo
  answer = run~callUser(functions["FindProxyForURL"], .array~of(url~string, host~string))
  run~rollback
  signal off syntax
  signal off halt
  stepsUsed = run~steps
  alerts = run~alerts
  if \answer~isA(.String) then call pacFail "PAC-RUN", "FindProxyForURL did not return a string"
  skipped = .array~new
  return checkedAnswer(answer, skipped)
undo:                                                -- not hidden: raised again at once
  run~rollback
  if isHalt(condition("O")) then raise halt
  raise propagate

/*============================================================================*/
/* One evaluation: its budget, its variables, its lookups                     */
::class PacRun inherit PacModule
::attribute script get
::attribute host get
::attribute vars unguarded
::attribute globals get
::attribute steps get
::attribute alerts get
::attribute thrown unguarded

::method init
  expose script host vars globals steps max maxString alerts looked saved seconds started next thrown
  use strict arg script, host, globals
  vars = globals; steps = 0; max = script~maxSteps; maxString = script~maxString
  alerts = .array~new; looked = .stringTable~new; saved = .identityTable~new
  seconds = script~maxSeconds; started = time("F"); thrown = .nil
  next = 500
  if seconds == .nil then next = max + 1

-- shExpMatch's pattern as a regular expression, kept for the next time
::method pattern unguarded
  expose patterns
  use arg g
  if \var("patterns") then patterns = .stringTable~new
  if patterns~hasIndex(g) then return patterns[g]
  self~tick(g~length)
  r = .PacRegex~new("^" || g~changeStr(".", "\.")~changeStr("*", ".*")~changeStr("?", ".") || "$", "")
  self~tick(r~states)
  patterns[g] = r
  return r

::method tick unguarded
  expose steps max next seconds started
  use arg n = 1
  steps += n
  if steps < next then return
  if steps > max then call pacFail "PAC-LIMIT", "more than" max "steps"
  if seconds == .nil then return
  if (time("F") - started) / 1000000 > seconds then call pacFail "PAC-LIMIT", "more than" seconds "seconds"
  next = min(steps + 500, max + 1)

::method checkLength unguarded
  expose maxString
  use arg s
  if s~length > maxString then call pacFail "PAC-LIMIT", "a string longer than" maxString "characters"
  self~tick(s~length % 64)                           -- so memory is limited too
  return s

::method callUser unguarded
  expose vars
  use arg f, args
  self~tick
  saved1 = vars
  vars = .stringTable~new
  do counter i name over f~params
    if args~hasIndex(i) then vars[name] = args[i]
  end
  r = f~body~ex(self)
  vars = saved1
  if r~isA(.PacReturn) then return r~value
  return .PacUndefined~it

-- before a collection changes: one that this call did not make is kept as it
-- was, and rollback puts it back
::method touch unguarded
  expose saved
  use arg thing
  if thing~owner == self then return
  if saved~hasIndex(thing) then return
  saved[thing] = thing~snapshot
  self~tick(thing~size % 8 + 1)

::method rollback
  expose saved
  do thing over saved~allIndexes
    thing~restore(saved[thing])
  end
  saved~empty

-- a name's addresses, IPv4 and IPv6; an address is its own
::method addresses unguarded
  expose script host looked
  use arg name
  if ipBits(name) \== .nil then return .array~of(name)
  if looked~hasIndex(name) then return looked[name]
  allowed = script~computedNames
  if \allowed then allowed = (name~lower == host~lower)
  if \allowed then allowed = script~literals~hasIndex(name)
  if \allowed then call pacFail "PAC-DNS", "refused to look up a computed name:" shown(name)
  resolver = script~resolver
  if resolver == .nil then call pacFail "PAC-DNS", "the script needs a lookup, and no resolver was given:" shown(name)
  if looked~items >= script~maxLookups then call pacFail "PAC-LIMIT", "more than" script~maxLookups "names looked up"
  if resolver~hasMethod("DNSRESOLVEEX") then list = resolver~dnsResolveEx(name)
  else list = resolver~dnsResolve(name)
  looked[name] = addressList(list)
  return looked[name]

-- the first IPv4 address, or .nil
::method resolve unguarded
  use arg name
  do ip over self~addresses(name)
    if ipNumber(ip) \== .nil then return ip
  end
  return .nil

/*============================================================================*/
/* Values. A string is a Rexx string and null is .nil; the others are these.  */
::class PacNum inherit PacModule
::attribute v get
::method init
  expose v
  use strict arg v
  if \v~datatype("N") then call pacFail "PAC-UNSUPPORTED", "not a number:" shown(v)
  if v > 9007199254740991 | v < -9007199254740991 then call pacFail "PAC-UNSUPPORTED", "a number beyond 9007199254740991, where JavaScript is not exact"
  v = v / 1                                          -- 3.0 is 3, as in JavaScript
  call exactFraction v

::class PacBool inherit PacModule
::attribute v get
::method init
  expose v
  use strict arg v
::method of class
  expose yes no
  use strict arg v
  if \var("yes") then do
    yes = self~new(.true); no = self~new(.false)
  end
  if v then return yes
  return no

::class PacUndefined inherit PacModule
::method it class
  expose one
  if \var("one") then one = self~new
  return one

-- arrays, objects, Maps, Sets and regular expressions belong to the run that
-- made them (owner); PacRun~touch comes before every change
::class PacList inherit PacModule                    -- an array; a hole is undefined
::attribute owner get
::attribute items get
::attribute index unguarded                          -- of what match found; or .nil
::method init
  expose items owner index
  use strict arg items, owner
  index = .nil
::method size
  expose items
  return items~items
::method snapshot
  expose items
  return items~copy
::method restore
  expose items
  use strict arg items
::method putAt                                       -- k counts from 0
  expose items
  use strict arg run, k, value
  if k > items~items then do
    run~tick(k - items~items)
    do k - items~items
      items~append(.PacUndefined~it)
    end
  end
  items[k + 1] = value
::method push
  expose items
  use strict arg value
  items~append(value)

::class PacTable inherit PacModule                   -- an object literal, Map or Set
::attribute owner get
::attribute kind get
::attribute keys get
::method init
  expose kind keys table owner
  use strict arg kind, owner
  keys = .array~new; table = .stringTable~new
::method size
  expose keys
  return keys~items
::method snapshot
  expose keys table
  return .array~of(keys~copy, table~copy)
::method restore
  expose keys table
  use strict arg was
  keys = was[1]; table = was[2]
::method keyText private
  expose kind
  use strict arg key
  if kind == "object" then return textOf(key)
  return typedKey(key)
::method add
  expose kind keys table
  use strict arg key, value
  k = self~keyText(key)
  if \table~hasIndex(k) then do
    if kind == "object" then keys~append(k)
    else keys~append(key)
  end
  table[k] = value
::method has
  expose table
  use strict arg key
  return table~hasIndex(self~keyText(key))
::method fetch
  expose table
  use strict arg key
  k = self~keyText(key)
  if table~hasIndex(k) then return table[k]
  return .PacUndefined~it
-- an object's keys as JavaScript gives them: whole numbers first, in order
::method orderedKeys
  expose keys
  numbers = .array~new; others = .array~new
  do k over keys
    if isIndex(k) then numbers~append(k)
    else others~append(k)
  end
  if numbers~items == 0 then return others
  numbers = numbers~stableSortWith(.NumericComparator~new)
  return numbers~~appendAll(others)

::class PacMatched inherit PacModule                 -- a match whose groups are not certain

::class PacReturn inherit PacModule
::attribute value get
::method init
  expose value
  use strict arg value

/*============================================================================*/
/* The parser: source to nodes. It refuses what the language does not have.   */
::class PacFunction inherit PacModule
::attribute name get
::attribute params unguarded
::attribute locals unguarded
::attribute body unguarded
::attribute calls get
::attribute asValue unguarded
::method init
  expose name params locals body calls
  use strict arg name
  params = .array~new; locals = .stringTable~new; body = .nil; calls = .stringTable~new
  asValue = .false

::class PacParser inherit PacModule
::constant maxDepth 40
::constant maxFunctions 200
::constant mathNames "floor ceil round abs min max random"
::constant maxTokens 100000                          -- 20,000 hosts in a list are 40,000
::attribute functions get
::attribute literals get

::method init
  expose src functions literals types values starts ends p fn main depth loops switches scopes callNodes identNodes assigned seconds started work prec counted exits usesObject
  use strict arg src, seconds
  started = time("F"); work = 0; counted = 0
  prec = .stringTable~new                            -- how tightly each operator binds
  do counter i ops over .array~of("|", "^", "&", "== != === !==", "< > <= >= in", "<< >> >>>", "+ -", "* / %")
    do o over ops~makeArray(" ")
      prec[o] = i
    end
  end
  functions = .stringTable~new; literals = .stringTable~new
  types = .array~new; values = .array~new; starts = .array~new; ends = .array~new
  p = 1; depth = 0; loops = 0; switches = 0; exits = 0; usesObject = .false
  main = .PacFunction~new("(top level)"); fn = main
  scopes = .array~of(.stringTable~new)
  callNodes = .array~new; identNodes = .array~new; assigned = .stringTable~new
  self~scan

-- now and then: has loading taken too long?
::method pace
  expose work seconds started
  use arg n = 1
  work += n
  if work < 1000 then return
  work = 0
  self~onTime

-- (ooSockets, 26/12/2026: apart, for regex, which may take long)
::method onTime private
  expose seconds started
  if seconds == .nil then return
  if (time("F") - started) / 1000000 > seconds then call pacFail "PAC-LIMIT", "more than" seconds "seconds to load"

::method fail
  expose src starts p
  use arg kind, text, at = (starts[p])
  line = src~left(at - 1)~countStr("0a"x) + 1
  call pacFail kind, "line" line":" text

::method parse
  expose types p main
  body = .array~new
  do while types[p] \== "end"                        -- every pass takes a token
    body~append(self~statement)
  end
  main~body = .PacBlock~new(body)
  self~link
  return main

-- tokens: name, num, str, re, op, end
::method scan private
  expose src types values starts ends
  letters = .String~alpha || "_$"
  wordChars = letters || .String~digit
  blanks = "20 09 0d 0a 0b 0c"x
  ops3 = "=== !== >>> <<= >>= ... **="
  ops2 = "== != <= >= && || ++ -- += -= *= /= %= => << >> ** ?? ?."
  n = src~length
  i = 1
  if src~left(3) == "efbbbf"x then i = 4
  do forever                                         -- every pass moves i on, or leaves
    if i > n then leave
    i = src~verify(blanks, "N", i)
    if i == 0 then leave
    c = src~substr(i, 1)
    two = src~substr(i, 2)
    if two == "//" then do
      i = src~pos("0a"x, i)
      if i == 0 then leave
      iterate
    end
    if two == "/*" then do
      e = src~pos("*/", i + 2)
      if e == 0 then self~fail("PAC-SYNTAX", "a comment without its end", i)
      i = e + 2
      iterate
    end
    if letters~pos(c) > 0 then do
      e = src~verify(wordChars, "N", i)
      if e == 0 then e = n + 1
      self~token("name", src~substr(i, e - i), i, e)
      i = e
      iterate
    end
    if c~datatype("W") then do
      e = src~verify(wordChars".", "N", i)
      if e == 0 then e = n + 1
      t = src~substr(i, e - i)
      value = t
      if t~left(2)~lower == "0x" then do             -- hexadecimal
        value = hexNumber(t)
        ok = (value \== .nil)
      end
      else do
        ok = t~datatype("N")
        if ok then ok = (t~verify("0123456789.") == 0)
        if ok then if t~length > 1 then if t~left(1) == "0" then do
          if t~verify("0") == 0 then value = 0       -- 00 is 0, but 010 is 8: refused
          else ok = (t~substr(2, 1) == ".")
        end
      end
      if \ok then self~fail("PAC-UNSUPPORTED", "this kind of number:" shown(t), i)
      self~token("num", value, i, e)
      i = e
      iterate
    end
    if c == "'" | c == '"' then do
      parse value self~quoted(i, c) with e t
      self~token("str", t, i, e)
      i = e
      iterate
    end
    if c == "/" then if self~regexHere then do
      e = self~regexEnd(i)
      f = src~verify(wordChars, "N", e + 1)
      if f == 0 then f = n + 1
      self~token("re", src~substr(e + 1, f - e - 1) src~substr(i + 1, e - i - 1), i, f)
      i = f
      iterate
    end
    if ops3~wordPos(src~substr(i, 3)) > 0 then o = src~substr(i, 3)
    else if ops2~wordPos(two) > 0 then o = two
    else o = c
    if o~length == 1 then if "{}()[];,<>+-*/%!?:.=&|^~"~pos(o) == 0 then self~fail("PAC-UNSUPPORTED", "the character" shown(o), i)
    self~token("op", o, i, i + o~length)
    i += o~length
  end
  self~token("end", "", n + 1, n + 1)

::method token private
  expose types values starts ends
  use arg type, value, start, end
  if types~items >= self~maxTokens then self~fail("PAC-LIMIT", "more than" self~maxTokens "words and signs", start)
  types~append(type); values~append(value); starts~append(start); ends~append(end)
  self~pace

-- may a "/" here start a regular expression?
::method regexHere private
  expose types values
  k = types~items
  if k == 0 then return .true
  if types[k] == "op" then return ") ] }"~wordPos(values[k]) == 0
  if types[k] == "name" then return "return case in of typeof"~wordPos(values[k]) > 0
  return .false

::method regexEnd private
  expose src
  use arg i
  inClass = .false; skip = .false
  do e = i + 1 to src~length
    c = src~substr(e, 1)
    if c == "0a"x then leave
    if skip then do
      skip = .false; iterate
    end
    if c == "\" then skip = .true
    else if c == "[" then inClass = .true
    else if c == "]" then inClass = .false
    else if c == "/" then if \inClass then return e
  end
  self~fail("PAC-SYNTAX", "a regular expression without its end", i)

-- "end text" of the string that starts at i
::method quoted private
  expose src
  use arg i, q
  e = src~pos(q, i + 1)
  if e > 0 then do
    t = src~substr(i + 1, e - i - 1)
    if t~pos("\") == 0 then do
      if t~pos("0a"x) == 0 then return (e + 1) t
      e = 0
    end
  end
  if e == 0 then self~fail("PAC-SYNTAX", "a string without its end", i)
  out = .mutableBuffer~new
  k = i + 1
  do while k <= src~length                           -- every pass moves k on
    c = src~substr(k, 1)
    if c == q then return (k + 1) out~string
    if c == "0a"x then leave
    if c \== "\" then do
      out~append(c); k += 1; iterate
    end
    c = src~substr(k + 1, 1)
    k += 2
    select case c
      when "n" then out~append("0a"x)
      when "t" then out~append("09"x)
      when "r" then out~append("0d"x)
      when "x" then do
        h = src~substr(k, 2)
        if \h~datatype("X") then self~fail("PAC-SYNTAX", "a wrong \x in a string", i)
        out~append(h~x2c); k += 2
      end
      otherwise
        if c~datatype("A") | c == "0a"x then self~fail("PAC-UNSUPPORTED", "\" || c "in a string", i)
        out~append(c)
    end
  end
  self~fail("PAC-SYNTAX", "a string without its end", i)

/*-- small helpers -----------------------------------------------------------*/
::method isOp private
  expose types values p
  use arg o
  if types[p] \== "op" then return .false
  return values[p] == o

::method isName private
  expose types values p
  use arg w
  if types[p] \== "name" then return .false
  return values[p] == w

::method accept private
  expose p
  use arg o
  if \self~isOp(o) then return .false
  p += 1
  return .true

::method need private
  use arg o
  if self~accept(o) then return
  self~fail("PAC-SYNTAX", "expected" o "and found" self~here)

::method here private
  expose types values p
  if types[p] == "end" then return "the end of the file"
  return shown(values[p])

::method newName private
  expose types values p
  if types[p] \== "name" then self~fail("PAC-SYNTAX", "expected a name and found" self~here)
  w = values[p]
  if reserved(w) then self~fail("PAC-UNSUPPORTED", w "here")
  p += 1
  return w

::method deeper private
  expose depth
  depth += 1
  if depth > self~maxDepth then self~fail("PAC-LIMIT", "nested deeper than" self~maxDepth)

-- a statement ends at ; or before } or at a new line
::method endStatement private
  expose src types starts ends p
  if self~accept(";") then return
  if types[p] == "end" then return
  if self~isOp("}") then return
  gap = src~substr(ends[p - 1], starts[p] - ends[p - 1])
  if self~isOp("=>") then self~fail("PAC-UNSUPPORTED", "arrow functions")
  if gap~pos("0a"x) > 0 then return
  self~fail("PAC-SYNTAX", "expected ; and found" self~here)

/*-- statements --------------------------------------------------------------*/
::method statement private
  expose depth
  self~deeper
  s = self~oneStatement
  depth -= 1
  return s

::method oneStatement private
  expose types values starts ends src p fn main loops switches scopes exits
  if self~accept(";") then return .PacBlock~new(.array~new)
  if self~isOp("{") then return self~block
  if types[p] == "name" then do
    w = values[p]
    select case w
      when "var", "let", "const" then do
        p += 1
        s = .PacDo~new(self~declaration(w))
        self~endStatement
        return s
      end
      when "if" then return self~ifStatement
      when "for" then return self~forStatement
      when "switch" then return self~switchStatement
      when "try" then return self~tryStatement
      when "function" then do
        name = values[p + 1]
        self~functionValue(name, .false)
        return .PacBlock~new(.array~new)
      end
      when "return", "throw" then do
        if w == "return" then if fn == main then self~fail("PAC-SYNTAX", "return outside a function")
        p += 1
        exits += 1
        if self~isOp(";") then value = .nil
        else if self~isOp("}") then value = .nil
        else do
          if src~substr(ends[p - 1], starts[p] - ends[p - 1])~pos("0a"x) > 0 then self~fail("PAC-UNSUPPORTED", w "with its value on the next line")
          value = self~expression
        end
        self~endStatement
        if w == "return" then return .PacReturnStatement~new(value)
        if value == .nil then self~fail("PAC-SYNTAX", "throw without a value")
        return .PacThrow~new(value)
      end
      when "while" then return self~whileStatement
      when "do" then return self~doStatement
      when "break", "continue" then do
        if w == "break" then exits += 1
        if w == "continue" then ok = (loops > 0)
        else ok = (loops + switches > 0)
        if \ok then self~fail("PAC-SYNTAX", w "outside a loop")
        p += 1
        self~endStatement
        return .PacJump~new(w)
      end
      otherwise
        if reserved(w) then if "true false null undefined new typeof"~wordPos(w) == 0 then self~fail("PAC-UNSUPPORTED", w)
        -- name = function (...) {...}, at the top level: a function's definition
        if types[p + 1] == "op" then if values[p + 1] == "=" then if self~functionAt(p + 2) then do
          p += 2
          self~functionValue(w, .true)
          self~endStatement
          return .PacBlock~new(.array~new)
        end
    end
  end
  s = .PacDo~new(self~commaList)
  self~endStatement
  return s

-- expressions with commas between them, as statements and for headers have
::method commaList private
  list = .array~new
  do until \self~accept(",")                         -- every pass takes a token
    list~append(self~expression)
  end
  return list

::method block private
  expose types p scopes
  self~need("{")
  scopes~append(.stringTable~new)
  body = .array~new
  do while types[p] \== "end"                        -- every pass takes a token
    if self~isOp("}") then leave
    body~append(self~statement)
  end
  self~need("}")
  scopes~delete(scopes~last)
  return .PacBlock~new(body)

-- let and const in an inner block that hide an outer name: refused, so that
-- one table of variables for each function means the same as JavaScript's
::method declare private
  expose fn scopes assigned
  use arg name, how
  if how \== "var" then do
    do s over scopes
      if s~hasIndex(name) then self~fail("PAC-UNSUPPORTED", "a second" name "that hides the first")
    end
  end
  scopes~lastItem[name] = how
  fn~locals[name] = how
  assigned[name] = .true

::method declaration private
  use arg how
  list = .array~new
  do until \self~accept(",")                         -- every pass takes a name
    name = self~newName
    if self~accept("=") then do
      if self~functionHere then do
        self~functionValue(name, .true)
        iterate
      end
      e = self~expression
      self~declare(name, how)
      list~append(.PacSet~new(self~identHere(name), "", e))
    end
    else do
      if how == "const" then self~fail("PAC-SYNTAX", "const" name "without a value")
      self~declare(name, how)
      -- let x; in a loop's body: undefined again on every pass
      if how == "let" then list~append(.PacSet~new(self~identHere(name), "", .PacConstant~new(.PacUndefined~it)))
    end
  end
  return list

::method identHere private
  expose fn identNodes p starts
  use arg name
  node = .PacIdent~new(name, fn)
  node~at = starts[min(p, starts~items)]
  identNodes~append(node)
  return node

::method tryStatement private
  expose p scopes
  p += 1
  body = self~block
  if \self~isName("catch") then self~fail("PAC-UNSUPPORTED", "try without catch")
  p += 1
  scopes~append(.stringTable~new)
  name = .nil
  if self~accept("(") then do
    word = self~newName
    self~need(")")
    self~declare(word, "let")
    name = self~identHere(word)
  end
  handler = self~block
  scopes~delete(scopes~last)
  if self~isName("finally") then self~fail("PAC-UNSUPPORTED", "finally")
  return .PacTry~new(body, name, handler)

-- if ... else if ... else, flat: a chain of thousands is not nested
::method ifStatement private
  expose p
  tests = .array~new; bodies = .array~new; other = .nil
  do forever                                         -- every pass takes an if
    p += 1
    self~need("(")
    tests~append(self~expression)
    self~need(")")
    bodies~append(self~statement)
    if \self~isName("else") then leave
    p += 1
    if self~isName("if") then iterate
    other = self~statement
    leave
  end
  return .PacIf~new(tests, bodies, other)

::method switchStatement private
  expose types p switches scopes
  p += 1
  self~need("("); subject = self~expression; self~need(")")
  self~need("{")
  scopes~append(.stringTable~new)
  tests = .array~new; bodies = .array~new; default = 0
  switches += 1
  do while \self~accept("}")                         -- every pass takes a case
    if self~isName("default") then do
      if default > 0 then self~fail("PAC-SYNTAX", "a second default")
      p += 1; default = tests~items + 1; tests~append(.nil)
    end
    else if self~isName("case") then do
      p += 1; tests~append(self~expression)
    end
    else self~fail("PAC-SYNTAX", "expected case and found" self~here)
    self~need(":")
    body = .array~new
    do while types[p] \== "end"                      -- every pass takes a token
      if self~isOp("}") then leave
      if self~isName("case") then leave
      if self~isName("default") then leave
      body~append(self~statement)
    end
    bodies~append(.PacBlock~new(body))
  end
  switches -= 1
  scopes~delete(scopes~last)
  return .PacSwitch~new(subject, tests, bodies, default)

-- does a function's text start at token k? function ..., (a, b) => ..., a => ...
::method functionHere private
  expose p
  return self~functionAt(p)
::method functionAt private
  expose types values
  use arg k
  if types[k] == "name" then do
    if values[k] == "function" then return .true
    return types[k + 1] == "op" & values[k + 1] == "=>"
  end
  if types[k] \== "op" | values[k] \== "(" then return .false
  do i = k + 1 to types~items - 1
    if types[i] == "name" then iterate
    if values[i] == "," then iterate
    return values[i] == ")" & values[i + 1] == "=>"
  end
  return .false

-- a function's definition, as a statement or as name = function. Only at the
-- top level, where it is one name for one function: it is never a value.
::method functionValue private
  expose values types p fn main functions scopes loops switches assigned counted
  use arg name, asValue
  if fn \== main | scopes~items > 1 then do
    if self~isName("function") then self~fail("PAC-UNSUPPORTED", "a function inside a function or a block")
    self~fail("PAC-UNSUPPORTED", "arrow functions inside a function or a block")
  end
  counted += 1
  if counted > self~maxFunctions then self~fail("PAC-LIMIT", "more than" self~maxFunctions "functions")
  f = .PacFunction~new(name)
  f~asValue = asValue
  arrow = \self~isName("function")
  if \arrow then do
    p += 1
    if asValue then do
      if types[p] == "name" then p += 1              -- its own name: of no use here
    end
    else self~newName
  end
  scopes1 = scopes; loops1 = loops; switches1 = switches
  scopes = .array~of(.stringTable~new); loops = 0; switches = 0
  fn = f
  if types[p] == "name" then self~parameter
  else do
    self~need("(")
    if \self~accept(")") then do
      do until \self~accept(",")                     -- every pass takes a name
        self~parameter
      end
      self~need(")")
    end
  end
  if arrow then self~need("=>")
  if self~isOp("{") then f~body = self~block
  else f~body = .PacBlock~new(.array~of(.PacReturnStatement~new(self~expression)))
  fn = main
  scopes = scopes1; loops = loops1; switches = switches1
  -- of two with one name the last counts, but an assignment comes after every
  -- plain definition
  if functions~hasIndex(name) then if functions[name]~asValue then if \asValue then return
  functions[name] = f

::method parameter private
  expose fn assigned
  name = self~newName
  fn~params~append(name); fn~locals[name] = "var"; assigned[name] = .true

-- for (x of list), for (x in list), and the counted loop:
--   for (starts; i < bound && more; i += step, others)
-- where the step is a number. Nothing else: the number of passes is known on
-- entry, and "&& more" can only end the loop sooner.
::method forStatement private
  expose types values p loops scopes assigned fn identNodes depth exits
  line = self~lineHere
  p += 1
  self~need("(")
  opened = p; level = depth
  scopes~append(.stringTable~new)
  how = ""
  if types[p] == "name" then if "var let const"~wordPos(values[p]) > 0 then do
    how = values[p]; p += 1
  end
  if types[p] == "name" then if types[p + 1] == "name" then if "of in"~wordPos(values[p + 1]) > 0 then do
    name = self~newName
    if how \== "" then self~declare(name, how)
    target = self~assignable(self~identHere(name), how == "const")
    kind = values[p]; p += 1
    list = self~expression
    self~need(")")
    loops += 1; body = self~statement; loops -= 1
    scopes~delete(scopes~last)
    return .PacForEach~new(target, kind, list, body)
  end
  header = self~countedHeader(how)
  if header \== .nil then do
    loops += 1; body = self~statement; loops -= 1
    scopes~delete(scopes~last)
    return .PacForCount~new(header[1], header[2], header[3], header[4], header[5], header[6], header[7], body)
  end
  -- not counted: read the header again, as any loop's
  p = opened; depth = level
  scopes~delete(scopes~last)
  scopes~append(.stringTable~new)
  if types[p] == "name" then if "var let const"~wordPos(values[p]) > 0 then p += 1
  if how \== "" then inits = self~declaration(how)
  else if self~isOp(";") then inits = .array~new
  else inits = self~commaList
  self~need(";")
  test = .nil; forever = self~isOp(";")
  if \forever then do
    forever = self~words(p, "true ;")
    test = self~expression
  end
  self~need(";")
  if self~isOp(")") then updates = .array~new
  else updates = self~commaList
  self~need(")")
  before = exits
  loops += 1; body = self~statement; loops -= 1
  if forever then if exits == before then self~fail("PAC-LOOP", "a loop without an end")
  scopes~delete(scopes~last)
  return .PacLoop~new("for", inits, test, updates, body, .true, line)

::method lineHere private
  expose src starts p
  return src~left(starts[p] - 1)~countStr("0a"x) + 1

::method whileStatement private
  expose p loops exits
  line = self~lineHere
  p += 1
  self~need("(")
  forever = self~words(p, "true )")
  test = self~expression
  self~need(")")
  before = exits
  loops += 1; body = self~statement; loops -= 1
  if forever then if exits == before then self~fail("PAC-LOOP", "a loop without an end")
  return .PacLoop~new("while", .array~new, test, .array~new, body, .true, line)

::method doStatement private
  expose types values p loops exits
  line = self~lineHere
  p += 1
  before = exits
  loops += 1; body = self~statement; loops -= 1
  if \self~isName("while") then self~fail("PAC-SYNTAX", "do without while")
  p += 1
  self~need("(")
  forever = self~words(p, "true )")
  test = self~expression
  self~need(")")
  dropped = self~accept(";")
  if forever then if exits == before then self~fail("PAC-LOOP", "a loop without an end")
  return .PacLoop~new("do", .array~new, test, .array~new, body, .false, line)

-- the parts of a counted for after "for (", or .nil if it is not one
::method countedHeader private
  expose types values p
  use arg how
  if how \== "" then inits = self~declaration(how)
  else if self~isOp(";") then inits = .array~new
  else inits = self~commaList
  if \self~accept(";") then return .nil
  if types[p] \== "name" then return .nil
  name = self~newName
  counter = self~assignable(self~identHere(name), .false)
  compare = values[p]
  if types[p] \== "op" then return .nil
  if "< <= > >= != !=="~wordPos(compare) == 0 then return .nil
  p += 1
  bound = self~binary(6)
  more = .array~new
  do while self~accept("&&")                         -- every pass takes a token
    more~append(self~binary(1))
  end
  if \self~accept(";") then return .nil
  by = 0; updates = .array~new
  if \self~isOp(")") then do until \self~accept(",") -- every pass takes a token
    from = p
    updates~append(self~expression)
    step = self~stepOf(name, from, p - 1)
    if step == 0 then iterate
    if by \== 0 then return .nil
    by = step
  end
  if \self~accept(")") then return .nil
  if by == 0 then return .nil
  if compare~left(1) == "<" & by < 0 then return .nil
  if compare~left(1) == ">" & by > 0 then return .nil
  return .array~of(counter, inits, compare, bound, more, by, updates)

-- the step if tokens a to b are i++, ++i, i += 2 or i = i + 2 (or with -); or 0
::method stepOf private
  expose types values
  use arg name, a, b
  t = ""
  do k = a to b
    t = t values[k]
    if types[k] == "str" then return 0
  end
  t = t~strip
  if t == name "++" | t == "++" name then return 1
  if t == name "--" | t == "--" name then return -1
  parse var t first op rest
  if first \== name then return 0
  if op == "=" then do
    parse var rest second op rest
    if second \== name then return 0
    if op \== "+" & op \== "-" then return 0
  end
  else if op \== "+=" & op \== "-=" then return 0
  if \rest~datatype("W") then return 0
  if op~left(1) == "-" then return -rest
  return rest / 1

-- what stands left of = or by ++: a variable, a[b] or a.b
::method assignable private
  expose assigned fn
  use arg e, fresh = .false
  if e~isA(.PacMember) then return e
  if \e~isA(.PacIdent) then self~fail("PAC-SYNTAX", "this cannot be assigned to")
  name = e~name
  if \fresh then if fn~locals~hasIndex(name) then if fn~locals[name] == "const" then self~fail("PAC-SYNTAX", name "is a const")
  assigned[name] = .true
  return e

/*-- expressions, loosest first; chains are flat, not nested -----------------*/
::method expression private
  expose depth types values p literals
  self~pace
  -- a string or a number alone, as in a long list of hosts: nothing to parse
  if types[p] == "str" then if types[p + 1] == "op" then if ", ] )"~wordPos(values[p + 1]) > 0 then do
    v = values[p]
    p += 1
    literals[v] = .true
    return .PacConstant~new(v)
  end
  if self~functionHere then do
    if self~isName("function") then self~fail("PAC-UNSUPPORTED", "a function as a value")
    self~fail("PAC-UNSUPPORTED", "arrow functions")
  end
  self~deeper
  e = self~ternary
  if types[p] == "op" then do
    o = values[p]
    if "= += -= *= /= %="~wordPos(o) > 0 then do
      p += 1
      e = self~assignable(e)
      e = .PacSet~new(e, o~left(o~length - 1), self~expression)
    end
  end
  depth -= 1
  return e

::method ternary private
  expose depth
  test = self~orChain
  if \self~accept("?") then return test
  self~deeper
  yes = self~expression
  self~need(":")
  no = self~expression
  depth -= 1
  return .PacTernary~new(test, yes, no)

::method orChain private
  list = .array~of(self~andChain)
  do while self~accept("||")                         -- every pass takes a token
    list~append(self~andChain)
  end
  if list~items == 1 then return list[1]
  return .PacLogic~new(.true, list)

::method andChain private
  list = .array~of(self~binary(1))
  do while self~accept("&&")                         -- every pass takes a token
    list~append(self~binary(1))
  end
  if list~items == 1 then return list[1]
  return .PacLogic~new(.false, list)

-- operators that bind at least as tightly as low. a + b + c is one flat chain.
::method binary private
  expose types values p prec
  use arg low
  node = self~unary
  chained = 0
  do forever                                         -- every pass takes a token
    if types[p] \== "op" then if \self~isName("in") then leave
    o = values[p]
    if \prec~hasIndex(o) then leave
    level = prec[o]
    if level < low then leave
    p += 1
    right = self~binary(level + 1)
    if chained \== level then do
      node = .PacChain~new(node)
      chained = level
    end
    node~add(o, right)
  end
  return node

::method unary private
  expose types values p depth fn functions
  if self~isName("typeof") then do
    p += 1
    self~deeper
    at = p
    used = 1
    if types[p] == "op" then if values[p] == "(" then do  -- typeof(name) is typeof name
      if types[p + 1] == "name" then if types[p + 2] == "op" then if values[p + 2] == ")" then do
        at = p + 1
        used = 3
      end
    end
    simple = (types[at] == "name")
    if simple then if types[p + used] == "op" then simple = ("( . ["~wordPos(values[p + used]) == 0)
    if simple then simple = \reserved(values[at])
    if simple then do                                -- a name that nothing sets is allowed here
      e = .PacTypeof~new(.nil, values[at], fn, functions)
      p += used
    end
    else e = .PacTypeof~new(self~unary)
    depth -= 1
    return e
  end
  if types[p] == "op" then do
    o = values[p]
    if "! - + ~"~wordPos(o) > 0 then do
      p += 1
      self~deeper
      e = self~unary
      depth -= 1
      return .PacUnary~new(o, e)
    end
    if o == "++" | o == "--" then do
      p += 1
      self~deeper
      e = .PacBump~new(self~assignable(self~unary), o~left(1), .true)
      depth -= 1
      return e
    end
  end
  return self~postfix

::method postfix private
  expose src types values starts ends p fn callNodes depth
  opened = depth
  e = self~primary
  do forever                                         -- every pass takes a token
    if self~accept(".") then do
      self~deeper
      if types[p] \== "name" then self~fail("PAC-SYNTAX", "expected a name after .")
      name = values[p]
      if self~peekCall then do
        if \knownMethod(name) then self~fail("PAC-UNSUPPORTED", "the method" name)
        p += 1
        e = .PacMethod~new(e, name, self~arguments)
      end
      else do
        if badProperty(name) then self~fail("PAC-UNSUPPORTED", "the property" name)
        p += 1
        e = .PacMember~new(e, .PacConstant~new(name))
      end
      iterate
    end
    if self~accept("[") then do
      self~deeper
      k = self~expression
      self~need("]")
      e = .PacMember~new(e, k)
      iterate
    end
    if self~isOp("(") then self~fail("PAC-UNSUPPORTED", "calling a value: only a named function can be called")
    if self~isOp("++") | self~isOp("--") then if src~substr(ends[p - 1], starts[p] - ends[p - 1])~pos("0a"x) == 0 then do
      e = .PacBump~new(self~assignable(e), values[p]~left(1), .false)
      p += 1
    end
    leave
  end
  depth = opened
  return e

::method peekCall private
  expose types values p
  if types[p + 1] \== "op" then return .false
  return values[p + 1] == "("

::method arguments private
  self~need("(")
  return self~listTo(")")

::method listTo private
  use arg close
  list = .array~new
  do while \self~accept(close)                       -- every pass takes a token
    list~append(self~expression)
    if self~accept(",") then iterate
    self~need(close)
    leave
  end
  return list

::method primary private
  expose types values starts p fn callNodes identNodes literals depth usesObject
  t = types[p]; v = values[p]; at = starts[p]
  if t == "str" then do
    p += 1
    literals[v] = .true
    return .PacConstant~new(v)
  end
  if t == "num" then do
    p += 1
    return .PacConstant~new(.PacNum~new(v))
  end
  if t == "re" then do
    parse var v flags (" ") text
    r = self~regex(text, flags)
    p += 1
    return .PacRegexNode~new(r)
  end
  if t == "op" then do
    if self~accept("(") then do
      e = self~expression
      self~need(")")
      return e
    end
    if self~accept("[") then do
      self~deeper
      e = .PacMakeList~new(self~listTo("]"))
      depth -= 1
      return e
    end
    if self~accept("{") then do
      self~deeper
      e = self~objectLiteral
      depth -= 1
      return e
    end
  end
  if t \== "name" then self~fail("PAC-SYNTAX", "expected a value and found" self~here)
  select case v
    when "true" then value = .PacBool~of(.true)
    when "false" then value = .PacBool~of(.false)
    when "null" then value = .nil
    when "undefined" then value = .PacUndefined~it
    when "new" then return self~newObject
    when "Math" then do                              -- only the calls Math.floor(x) and so on
      if types[p + 1] == "op" then if values[p + 1] == "." then if types[p + 2] == "name" then if self~mathNames~wordPos(values[p + 2]) > 0 then do
        full = "Math." || values[p + 2]
        p += 2
        if self~peekCall then do
          p += 1
          node = .PacCall~new(full, self~arguments)
          callNodes~append(.array~of(node, at, fn))
          fn~calls[full] = at
          return node
        end
      end
      self~fail("PAC-UNSUPPORTED", "Math, other than a call of" self~mathNames)
    end
    when "Object" then do                            -- only hasOwnProperty, to use with .call
      n = 0
      if self~words(p, "Object . prototype . hasOwnProperty") then n = 5
      else if self~words(p, "Object . hasOwnProperty") then n = 3
      if n == 0 then self~fail("PAC-UNSUPPORTED", "Object, other than Object.prototype.hasOwnProperty.call")
      p += n
      if self~isOp("(") then self~fail("PAC-UNSUPPORTED", "hasOwnProperty without .call")
      usesObject = .true
      return .PacConstant~new(.PacHasOwn~it)
    end
    when "function" then self~fail("PAC-UNSUPPORTED", "a function as a value")
    otherwise
      if v == "eval" | v == "Function" | v == "import" | v == "require" then self~fail("PAC-UNSUPPORTED", v)
      if reserved(v) then self~fail("PAC-UNSUPPORTED", v)
      if self~peekCall then do
        p += 1
        node = .PacCall~new(v, self~arguments)
        callNodes~append(.array~of(node, at, fn))
        fn~calls[v] = at
        return node
      end
      p += 1
      node = .PacIdent~new(v, fn)
      node~at = at
      identNodes~append(node)
      return node
  end
  p += 1
  return .PacConstant~new(value)

::method words private                               -- are the tokens at k these?
  expose types values
  use arg k, text
  do counter i w over text~makeArray(" ")
    j = k + i - 1
    if types[j] == "str" then return .false
    if values[j] \== w then return .false
  end
  return .true

::method objectLiteral private
  expose types values p literals
  keys = .array~new; items = .array~new
  do while \self~accept("}")                         -- every pass takes a token
    if types[p] == "op" | types[p] == "re" | types[p] == "end" then self~fail("PAC-SYNTAX", "expected a key and found" self~here)
    k = values[p]
    if types[p] == "num" then k = .PacNum~new(k)~v
    if types[p] == "str" then literals[k] = .true
    if k == "__proto__" then self~fail("PAC-UNSUPPORTED", "the property" k)
    keys~append(k)
    p += 1
    self~need(":")
    items~append(self~expression)
    if self~accept(",") then iterate
    self~need("}")
    leave
  end
  return .PacMakeObject~new(keys, items)

::method newObject private
  expose types values p
  p += 1
  kind = self~here
  if types[p] == "name" then kind = values[p]
  if kind == "RegExp" then do
    p += 1
    self~need("(")
    if types[p] \== "str" then self~fail("PAC-UNSUPPORTED", "a regular expression that is computed")
    text = values[p]; flags = ""; p += 1
    if self~accept(",") then do
      if types[p] \== "str" then self~fail("PAC-UNSUPPORTED", "a regular expression that is computed")
      flags = values[p]; p += 1
    end
    r = self~regex(text, flags)
    self~need(")")
    return .PacRegexNode~new(r)
  end
  if "Map Set Array Object"~wordPos(kind) == 0 then self~fail("PAC-UNSUPPORTED", "new" kind)
  p += 1
  if self~isOp("(") then args = self~arguments
  else args = .array~new
  if kind == "Array" then return .PacMakeList~new(args, args~items == 1)
  if kind == "Object" then do
    if args~items > 0 then self~fail("PAC-UNSUPPORTED", "new Object with an argument")
    return .PacMakeObject~new(.array~new, .array~new)
  end
  if args~items > 1 then self~fail("PAC-SYNTAX", "new" kind "takes one list")
  if args~items == 0 then return .PacMakeTable~new(kind, .PacMakeList~new(args))
  return .PacMakeTable~new(kind, args[1])

::method regex private
  expose starts p
  use arg text, flags
  self~onTime
  signal on syntax name wrong
  return .PacRegex~new(text, flags, self)
wrong:
  -- (ooSockets, 29/12/2026: a HALT meanwhile, not to be taken for a wrong one)
  if condition("O")~code == 4.1 then raise propagate
  -- not hidden: raised again below with its line number
  text = pacText(condition("O"))
  if text == .nil then raise propagate
  parse var text kind ":" text
  self~fail(kind, text~strip)

/*-- after the whole file: names, functions and recursion --------------------*/
::method ownName private                             -- a script may not set this one
  expose functions assigned
  use arg name
  if assigned~hasIndex(name) | functions~hasIndex(name) then call pacFail "PAC-UNSUPPORTED", name "set by the script, and used as the language's"

::method link private
  expose functions callNodes identNodes assigned main usesObject
  if usesObject == .true then self~ownName("Object")
  do c over callNodes
    if c[1]~name~abbrev("Math.") then self~ownName("Math")
    name = c[1]~name
    if functions~hasIndex(name) then do
      c[1]~target = functions[name]; iterate
    end
    if assigned~hasIndex(name) then self~fail("PAC-UNSUPPORTED", "calling the variable" name, c[2])
    if name == "eval" then self~fail("PAC-UNSUPPORTED", name, c[2])
    if \.PacLibrary~knows(name) then self~fail("PAC-UNSUPPORTED", "the function" name, c[2])
  end
  do name over functions~allIndexes
    if assigned~hasIndex(name) then call pacFail "PAC-UNSUPPORTED", name "is both a function and a variable"
  end
  do i over identNodes
    if assigned~hasIndex(i~name) then iterate
    if functions~hasIndex(i~name) then self~fail("PAC-UNSUPPORTED", "the function" i~name "as a value", i~at)
    self~fail("PAC-UNSUPPORTED", "the name" i~name", which nothing sets", i~at)
  end
  -- take away the functions that call only functions already taken; whatever
  -- is left calls itself, directly or through others
  left = .stringTable~new
  do name over functions~allIndexes
    left[name] = functions[name]
  end
  do functions~items                                 -- at most one pass for each
    gone = .array~new
    do name over left~allIndexes
      busy = .false
      do called over left[name]~calls~allIndexes
        if left~hasIndex(called) then busy = .true
      end
      if \busy then gone~append(name)
    end
    if gone~items == 0 then leave
    do name over gone
      left~remove(name)
    end
  end
  if left~items > 0 then do
    names = left~allIndexes~sort
    call pacFail "PAC-LOOP", "recursion is not in the language:" names~toString("L", ", ")
  end

/*============================================================================*/
/* Statements: ex(run) gives .nil, "break", "continue" or a PacReturn         */
::class PacNode inherit PacModule

::class PacBlock subclass PacNode
::method init
  expose list
  use strict arg list
::method ex unguarded
  expose list
  use arg run
  do s over list
    run~tick
    r = s~ex(run)
    if r \== .nil then return r
  end
  return .nil

::class PacDo subclass PacNode                       -- expressions for what they do
::method init
  expose list
  use strict arg list
::method ex unguarded
  expose list
  use arg run
  do e over list
    e~ev(run)
  end
  return .nil

::class PacThrow subclass PacNode
::method init
  expose e
  use strict arg e
::method ex unguarded
  expose e
  use arg run
  run~thrown = .PacReturn~new(e~ev(run))
  call pacFail "PAC-RUN", "the script threw" shownValue(run~thrown~value)

-- try and catch: only for what JavaScript throws too (PAC-RUN). A limit, a
-- loop, a refused lookup or something unsupported passes through.
::class PacTry subclass PacNode
::method init
  expose body name handler
  use strict arg body, name, handler
::method ex unguarded
  expose body name handler
  use arg run
  vars = run~vars
  run~tick
  signal on syntax name caught
  return body~ex(run)
caught:                                              -- not hidden: raised again unless the script may see it
  text = pacText(condition("O"))
  if text == .nil then raise propagate
  if \text~abbrev("PAC-RUN:") then raise propagate
  signal off syntax
  run~vars = vars
  if run~thrown \== .nil then value = run~thrown~value
  else do
    value = .PacTable~new("object", run)
    value~add("message", text~substr(10))
  end
  run~thrown = .nil
  if name \== .nil then name~store(run, .nil, value)
  return handler~ex(run)

::class PacIf subclass PacNode
::method init
  expose tests bodies other
  use strict arg tests, bodies, other
::method ex unguarded
  expose tests bodies other
  use arg run
  do counter i t over tests
    run~tick
    if truth(t~ev(run)) then return bodies[i]~ex(run)
  end
  if other == .nil then return .nil
  return other~ex(run)

::class PacSwitch subclass PacNode
::method init
  expose subject tests bodies default
  use strict arg subject, tests, bodies, default
::method ex unguarded
  expose subject tests bodies default
  use arg run
  v = subject~ev(run)
  from = 0
  do counter i t over bodies
    if i == default then iterate
    run~tick
    if sameStrict(v, tests[i]~ev(run)) then do
      from = i; leave
    end
  end
  if from == 0 then from = default
  if from == 0 then return .nil
  do i = from to bodies~items
    r = bodies[i]~ex(run)
    if r == .nil then iterate
    if r == "break" then return .nil
    return r
  end
  return .nil

::class PacJump subclass PacNode
::method init
  expose how
  use strict arg how
::method ex unguarded
  expose how
  return how

::class PacReturnStatement subclass PacNode
::method init
  expose e
  use strict arg e
::method ex unguarded
  expose e
  use arg run
  if e == .nil then return .PacReturn~new(.PacUndefined~it)
  return .PacReturn~new(e~ev(run))

-- while, do and a for that is not counted: at most cap passes each time it is
-- entered. A constant: no script, option or caller changes it.
::class PacLoop subclass PacNode
::constant cap 1000
::method init
  expose kind inits test updates body testFirst line
  use strict arg kind, inits, test, updates, body, testFirst, line
::method ex unguarded
  expose kind inits test updates body testFirst line
  use arg run
  do e over inits
    e~ev(run)
  end
  do self~cap
    run~tick
    if testFirst then if test \== .nil then if \truth(test~ev(run)) then return .nil
    r = body~ex(run)
    if r \== .nil then do
      if r == "break" then return .nil
      if r \== "continue" then return r
    end
    do e over updates
      e~ev(run)
    end
    if \testFirst then if \truth(test~ev(run)) then return .nil
  end
  -- never on past the cap: that could give another answer than a browser's
  if testFirst then if test \== .nil then if \truth(test~ev(run)) then return .nil
  call pacFail "PAC-LOOP", "line" line": the" kind "loop wants more than" self~cap "passes"

-- the passes are counted before the first, and Rexx's own DO n runs them
::class PacForCount subclass PacNode
::method init
  expose counter inits compare bound more by updates body
  use strict arg counter, inits, compare, bound, more, by, updates, body
::method ex unguarded
  expose counter inits compare bound more by updates body
  use arg run
  do e over inits
    e~ev(run)
  end
  i = whole(counter~ev(run), "a loop's start")
  limit = whole(bound~ev(run), "a loop's bound")
  away = limit - i
  if by < 0 then away = -away
  step = abs(by)
  select case compare
    when "<", ">" then passes = (away + step - 1) % step
    when "<=", ">=" then do
      passes = 0
      if away >= 0 then passes = away % step + 1
    end
    otherwise                                        -- i != bound: must meet it exactly
      if away < 0 | away // step \= 0 then call pacFail "PAC-LOOP", "the loop never meets its bound"
      passes = away % step
  end
  passes = max(passes, 0)
  if passes > run~script~maxSteps then call pacFail "PAC-LIMIT", "a loop of" passes "passes"
  do passes
    run~tick
    do e over more
      if \truth(e~ev(run)) then return .nil
    end
    r = body~ex(run)
    if r \== .nil then do
      if r == "break" then return .nil
      if r \== "continue" then return r
    end
    self~hold(run, i, "body")
    do e over updates
      e~ev(run)
    end
    i += by
    self~hold(run, i, "header")
    if whole(bound~ev(run), "a loop's bound") \= limit then call pacFail "PAC-LOOP", "the loop's bound changes while it runs"
  end
  return .nil
-- the script's counter must be where the count is
::method hold private unguarded
  expose counter
  use arg run, i, where
  v = counter~ev(run)
  if v~isA(.PacNum) then if v~v = i then return
  call pacFail "PAC-LOOP", "the loop's" where "changes its counter" counter~name

::class PacForEach subclass PacNode
::method init
  expose target kind list body
  use strict arg target, kind, list, body
::method ex unguarded
  expose target kind list body
  use arg run
  v = list~ev(run)
  keys = .nil                                        -- of a list: its live items are read
  if v~isA(.PacTable) then do
    if kind == "in" then do                          -- over a Map or a Set: no pass
      if v~kind == "object" then keys = v~orderedKeys
      else keys = .array~new
    end
    if kind == "of" then if v~kind \== "object" then keys = v~keys~copy
  end
  if keys == .nil then if \v~isA(.PacList) then call pacFail "PAC-UNSUPPORTED", "for ..." kind "over this kind of value"
  if keys == .nil then n = v~size
  else n = keys~items
  size = v~size
  run~tick(n % 8)
  -- "in" goes over the places that are filled now, not those filled meanwhile
  if keys == .nil then if kind == "in" then was = v~items~copy
  do k = 1 to n                                      -- n is a number, fixed here
    run~tick
    if keys == .nil then do
      if kind == "of" then item = v~items[k]
      else do
        -- a hole, which JavaScript passes over, or an undefined element, which
        -- it does not: they look the same here
        if was[k]~isA(.PacUndefined) then call pacFail "PAC-UNSUPPORTED", "for ... in over an array with a hole or an undefined element"
        item = (k - 1)~string
      end
    end
    else do
      item = keys[k]
      if kind == "of" then if v~kind == "Map" then item = .PacList~new(.array~of(item, v~fetch(item)), run)
    end
    target~store(run, .nil, item)
    r = body~ex(run)
    if r \== .nil then do
      if r == "break" then return .nil
      if r \== "continue" then return r
    end
    if v~size \== size then call pacFail "PAC-LOOP", "the list changes its size while a loop goes over it"
  end
  return .nil

/*============================================================================*/
/* Expressions: ev(run) gives a value                                         */
::class PacConstant subclass PacNode
::method init
  expose v
  use strict arg v
::method ev unguarded
  expose v
  return v

::class PacIdent subclass PacNode
::attribute name get
::attribute at unguarded
::method init
  expose name fn at
  use strict arg name, fn
  at = 1
::method ev unguarded
  expose name fn
  use arg run
  if fn~locals~hasIndex(name) then do
    table = run~vars
    if table~hasIndex(name) then return table[name]
    return .PacUndefined~it
  end
  table = run~globals
  if table~hasIndex(name) then return table[name]
  call pacFail "PAC-RUN", name "is not defined"
-- as the target of an assignment
::method ref unguarded
  return .nil
::method load unguarded
  use arg run, ref
  return self~ev(run)
::method store unguarded
  expose name fn
  use arg run, ref, value
  if fn~locals~hasIndex(name) then run~vars[name] = value
  else run~globals[name] = value

::class PacSet subclass PacNode                      -- a = b, a += b, a[b] = c
::method init
  expose target op e
  use strict arg target, op, e
::method ev unguarded
  expose target op e
  use arg run
  run~tick
  ref = target~ref(run)
  if op == "" then v = e~ev(run)
  else do
    old = target~load(run, ref)
    v = .PacChain~calc(run, op, old, e~ev(run))
  end
  target~store(run, ref, v)
  return v

::class PacBump subclass PacNode                     -- a++, --a
::method init
  expose target op first
  use strict arg target, op, first
::method ev unguarded
  expose target op first
  use arg run
  run~tick
  ref = target~ref(run)
  old = .PacNum~new(numberOf(target~load(run, ref)))
  v = .PacChain~calc(run, op, old, .PacNum~new(1))
  target~store(run, ref, v)
  if first then return v
  return old

::class PacTypeof subclass PacNode
::method init
  expose e name fn functions
  use strict arg e, name = "", fn = .nil, functions = .nil
::method ev unguarded
  expose e name fn functions
  use arg run
  run~tick
  if e \== .nil then v = e~ev(run)
  else do
    if fn~locals~hasIndex(name) then table = run~vars
    else table = run~globals
    if table~hasIndex(name) then v = table[name]
    else do
      if \fn~locals~hasIndex(name) then do
        if functions~hasIndex(name) then return "function"
        if .PacLibrary~knows(name) then return "function"
      end
      return "undefined"
    end
  end
  if v~isA(.String) then return "string"
  if v~isA(.PacNum) then return "number"
  if v~isA(.PacBool) then return "boolean"
  if v~isA(.PacUndefined) then return "undefined"
  if v~isA(.PacHasOwn) then return "function"
  return "object"

::class PacRegexNode subclass PacNode                -- a literal is a new object each time
::method init
  expose regex
  use strict arg regex
::method ev unguarded
  expose regex
  use arg run
  if regex~global then return regex~fresh(run)
  return regex

::class PacTernary subclass PacNode
::method init
  expose test yes no
  use strict arg test, yes, no
::method ev unguarded
  expose test yes no
  use arg run
  run~tick
  if truth(test~ev(run)) then return yes~ev(run)
  return no~ev(run)

::class PacLogic subclass PacNode                    -- || (stop at true), && (at false)
::method init
  expose stop list
  use strict arg stop, list
::method ev unguarded
  expose stop list
  use arg run
  do e over list
    run~tick
    v = e~ev(run)
    if truth(v) == stop then return v
  end
  return v

::class PacUnary subclass PacNode
::method init
  expose op e
  use strict arg op, e
::method ev unguarded
  expose op e
  use arg run
  run~tick
  v = e~ev(run)
  if op == "!" then return .PacBool~of(\truth(v))
  n = numberOf(v)
  if op == "-" then n = -n
  if op == "~" then n = signed(4294967295 - bits32(n))
  return .PacNum~new(n)

::class PacChain subclass PacNode                    -- a op b op c, left to right
::method init
  expose first ops list
  use strict arg first
  ops = .array~new; list = .array~new
::method add
  expose ops list
  use strict arg op, e
  ops~append(op); list~append(e)
::method ev unguarded
  expose first ops list
  use arg run
  v = first~ev(run)
  do counter i e over list
    run~tick
    v = self~class~calc(run, ops[i], v, e~ev(run))
  end
  return v
::method calc class unguarded
  use arg run, op, a, b
  select case op
    when "===" then return .PacBool~of(sameStrict(a, b))
    when "!==" then return .PacBool~of(\sameStrict(a, b))
    when "==" then return .PacBool~of(sameLoose(a, b))
    when "!=" then return .PacBool~of(\sameLoose(a, b))
    when "+" then do
      if a~isA(.PacNum) then if b~isA(.PacNum) then return .PacNum~new(a~v + b~v)
      if \(a~isA(.String) | b~isA(.String)) then call pacFail "PAC-UNSUPPORTED", "+ of these kinds of value"
      return run~checkLength(textOf(a) || textOf(b))
    end
    when "in" then do
      if b~isA(.PacTable) then if b~kind == "object" then return .PacBool~of(b~has(a))
      if b~isA(.PacList) then do
        k = listIndex(a)
        if k < 0 | k >= b~size then return .PacBool~of(.false)
        return .PacBool~of(\b~items[k + 1]~isA(.PacUndefined))
      end
      call pacFail "PAC-UNSUPPORTED", "in for this kind of value"
    end
    when "<", ">", "<=", ">=" then do
      if a~isA(.String) then if b~isA(.String) then do
        select case op                               -- as text: strict in Rexx
          when "<" then return .PacBool~of(a << b)
          when ">" then return .PacBool~of(a >> b)
          when "<=" then return .PacBool~of(a <<= b)
          otherwise return .PacBool~of(a >>= b)
        end
      end
      a = numberOf(a); b = numberOf(b)
      select case op
        when "<" then return .PacBool~of(a < b)
        when ">" then return .PacBool~of(a > b)
        when "<=" then return .PacBool~of(a <= b)
        otherwise return .PacBool~of(a >= b)
      end
    end
    when "&", "|", "^", "<<", ">>", ">>>" then do
      a = bits32(numberOf(a)); b = bits32(numberOf(b))
      shift = 2 ** (b // 32)
      select case op
        when "&" then n = signed(a~d2c(4)~bitAnd(b~d2c(4))~c2d)
        when "|" then n = signed(a~d2c(4)~bitOr(b~d2c(4))~c2d)
        when "^" then n = signed(a~d2c(4)~bitXor(b~d2c(4))~c2d)
        when "<<" then n = signed(a // (4294967296 / shift) * shift)
        when ">>" then n = (signed(a) / shift)~floor
        otherwise n = a % shift
      end
      return .PacNum~new(n)
    end
    otherwise
      a = numberOf(a); b = numberOf(b)
      if op == "-" then return .PacNum~new(a - b)
      if op == "*" then return .PacNum~new(a * b)
      if b = 0 then call pacFail "PAC-UNSUPPORTED", "division by zero"
      if op == "/" then return .PacNum~new(a / b)
      return .PacNum~new(a // b)
  end

::class PacMakeList subclass PacNode
::method init
  expose list sized
  use strict arg list, sized = .false                -- sized: new Array(x)
::method ev unguarded
  expose list sized
  use arg run
  run~tick(list~items + 1)
  out = .array~new(list~items)
  do e over list
    out~append(e~ev(run))
  end
  if sized then if out[1]~isA(.PacNum) then do
    n = whole(out[1], "an array's size")
    if n < 0 then call pacFail "PAC-RUN", "Invalid array length"
    run~tick(n)
    out = .array~new(n)
    do n
      out~append(.PacUndefined~it)
    end
  end
  return .PacList~new(out, run)

::class PacMakeObject subclass PacNode
::method init
  expose keys list
  use strict arg keys, list
::method ev unguarded
  expose keys list
  use arg run
  run~tick(list~items + 1)
  t = .PacTable~new("object", run)
  do counter i e over list
    t~add(keys[i], e~ev(run))
  end
  return t

::class PacMakeTable subclass PacNode                -- new Map([...]), new Set([...])
::method init
  expose kind e
  use strict arg kind, e
::method ev unguarded
  expose kind e
  use arg run
  v = e~ev(run)
  if \v~isA(.PacList) then call pacFail "PAC-UNSUPPORTED", "new" kind "of anything but a list"
  run~tick(v~items~items + 1)
  t = .PacTable~new(kind, run)
  do item over v~items
    if kind == "Set" then t~add(item, item)
    else do
      if \item~isA(.PacList) then call pacFail "PAC-RUN", "new Map needs a list of pairs"
      if item~items~items \== 2 then call pacFail "PAC-RUN", "new Map needs a list of pairs"
      t~add(item~items[1], item~items[2])
    end
  end
  return t

::class PacMember subclass PacNode                   -- a.b and a[b]
::method init
  expose e k
  use strict arg e, k
::method ev unguarded
  expose e k
  use arg run
  run~tick
  v = e~ev(run)
  return self~fetch(v, k~ev(run), run)
-- as the target of an assignment: the object and the key, evaluated once
::method ref unguarded
  expose e k
  use arg run
  v = e~ev(run)
  return .array~of(v, k~ev(run))
::method load unguarded
  use arg run, ref
  return self~fetch(ref[1], ref[2], run)
::method store unguarded
  use arg run, ref, value
  v = ref[1]; key = ref[2]
  if v~isA(.PacList) then do
    n = listIndex(key)
    if n < 0 then call pacFail "PAC-UNSUPPORTED", "setting" shownValue(key) "of an array"
    if n > run~script~maxSteps then call pacFail "PAC-LIMIT", "an array of" n "items"
    run~touch(v)
    v~putAt(run, n, value)
    return
  end
  if v~isA(.PacTable) then if v~kind == "object" then do
    if badProperty(textOf(key)) then call pacFail "PAC-UNSUPPORTED", "the property" textOf(key)
    run~tick(textOf(key)~length % 64)
    run~touch(v)
    v~add(key, value)
    return
  end
  if v == .nil | v~isA(.PacUndefined) then call pacFail "PAC-RUN", "cannot set" shownValue(key) "of" textOf(v)
  call pacFail "PAC-UNSUPPORTED", "setting" shownValue(key) "of this kind of value"
::method fetch private unguarded
  use arg v, key, run
  if v~isA(.PacTable) then do
    if v~kind == "object" then do
      run~tick(textOf(key)~length % 64)
      if badProperty(textOf(key)) then call pacFail "PAC-UNSUPPORTED", "the property" textOf(key)
      return v~fetch(key)
    end
    if key == "size" then return .PacNum~new(v~size)
  end
  else if v~isA(.PacList) then do
    if key == "length" then return .PacNum~new(v~size)
    n = listIndex(key)
    if n >= 0 then do
      if n < v~size then return v~items[n + 1]
      return .PacUndefined~it
    end
    if key == "index" then if v~index \== .nil then return .PacNum~new(v~index)
  end
  else if v~isA(.String) then do
    if key == "length" then return .PacNum~new(v~length)
    n = listIndex(key)
    if n >= 0 then do
      if n < v~length then return v~substr(n + 1, 1)
      return .PacUndefined~it
    end
  end
  else if v == .nil | v~isA(.PacUndefined) then call pacFail "PAC-RUN", textOf(v) "has no property" shownValue(key)
  if v~isA(.PacMatched) then call pacFail "PAC-UNSUPPORTED", "the groups of a regular expression that repeats something that can be empty"
  call pacFail "PAC-UNSUPPORTED", "the property" shownValue(key) "of this kind of value"

::class PacCall subclass PacNode
::attribute name get
::attribute target unguarded
::method init
  expose name args target
  use strict arg name, args
  target = .nil
::method ev unguarded
  expose name args target
  use arg run
  run~tick
  values = .array~new
  do a over args
    values~append(a~ev(run))
  end
  if target \== .nil then return run~callUser(target, values)
  return .PacLibrary~call(name, values, run)

::class PacMethod subclass PacNode
::method init
  expose e name args
  use strict arg e, name, args
::method ev unguarded
  expose e name args
  use arg run
  v = e~ev(run)
  a = .array~new
  do x over args
    a~append(x~ev(run))
  end
  run~tick
  if v~isA(.PacHasOwn) then do
    if name == "call" & a~items == 2 then return hasOwn(a[1], a[2])
    call pacFail "PAC-UNSUPPORTED", "hasOwnProperty other than .call(object, name)"
  end
  if v~isA(.String) then do
    run~tick(v~length % 64)
    return self~ofString(run, v, a)
  end
  if v~isA(.PacRegex) then do
    if name == "test" then return .PacBool~of(v~testNext(textOf(given(a, 1)), run))
    if name == "exec" then return v~execNext(textOf(given(a, 1)), run)
  end
  if v~isA(.PacList) then do
    if name == "push" then do
      run~touch(v)
      do x over a
        run~tick
        v~push(x)
      end
      return .PacNum~new(v~size)
    end
    run~tick(v~size % 8)
    if a~items < 2 then if name == "indexOf" | name == "includes" then do
      if name == "indexOf" then if given(a, 1)~isA(.PacUndefined) then call pacFail "PAC-UNSUPPORTED", "indexOf(undefined): a hole and an undefined element look the same here"
      at = -1
      do counter i x over v~items
        if sameStrict(x, given(a, 1)) then do
          at = i - 1; leave
        end
      end
      if name == "indexOf" then return .PacNum~new(at)
      return .PacBool~of(at >= 0)
    end
    if name == "join" then do
      sep = ","
      if a~items > 0 then sep = textOf(a[1])
      out = .mutableBuffer~new
      do counter i x over v~items
        if i > 1 then out~append(sep)
        if x \== .nil then if \x~isA(.PacUndefined) then out~append(run~checkLength(textOf(x)))
        if out~length > run~script~maxString then leave
      end
      return run~checkLength(out~string)
    end
  end
  if v~isA(.PacTable) then do
    if v~kind == "object" then do
      if name == "hasOwnProperty" then return .PacBool~of(v~has(given(a, 1)))
    end
    else do
      if a~items > 0 then if a[1]~isA(.String) then run~tick(a[1]~length % 64)
      if name == "set" & v~kind == "Map" | name == "add" & v~kind == "Set" then do
        run~touch(v)
        if name == "add" then v~add(given(a, 1), given(a, 1))
        else v~add(given(a, 1), given(a, 2))
        return v
      end
      if name == "has" then return .PacBool~of(v~has(given(a, 1)))
      if name == "get" then if v~kind == "Map" then return v~fetch(given(a, 1))
    end
  end
  if v~isA(.PacNum) then if name == "toString" then if a~items == 0 then return textOf(v)
  if v == .nil | v~isA(.PacUndefined) then call pacFail "PAC-RUN", textOf(v) "has no method" name
  call pacFail "PAC-UNSUPPORTED", "the method" name "of this kind of value"

::method ofString private unguarded
  expose name
  use arg run, s, a
  n = s~length
  select case name
    when "toLowerCase" then return s~lower
    when "toUpperCase" then return s~upper
    when "toString" then return s
    when "trim" then return s~strip("B", "20 09 0a 0b 0c 0d"x)
    when "charAt" then do
      i = position(given(a, 1), 0)
      if i < 0 | i >= n then return ""
      return s~substr(i + 1, 1)
    end
    when "indexOf" then return .PacNum~new(self~find(run, s, textOf(given(a, 1)), min(max(position(given(a, 2), 0), 0), n)))
    when "includes" then return .PacBool~of(self~find(run, s, textOf(given(a, 1)), min(max(position(given(a, 2), 0), 0), n)) >= 0)
    when "lastIndexOf" then do
      f = textOf(given(a, 1))
      from = min(max(position(given(a, 2), n), 0), n)
      if f == "" then return .PacNum~new(from)
      run~tick(n * f~length % 256)
      return .PacNum~new(s~left(min(n, from + f~length))~lastPos(f) - 1)
    end
    when "startsWith" then do
      f = textOf(given(a, 1))
      from = min(max(position(given(a, 2), 0), 0), n)
      return .PacBool~of(s~substr(from + 1)~abbrev(f))
    end
    when "endsWith" then do
      f = textOf(given(a, 1))
      t = s~left(min(max(position(given(a, 2), n), 0), n))
      if f~length > t~length then return .PacBool~of(.false)
      return .PacBool~of(t~right(f~length) == f)
    end
    when "substring" then do
      i = min(max(position(given(a, 1), 0), 0), n)
      j = min(max(position(given(a, 2), n), 0), n)
      return s~substr(min(i, j) + 1, abs(i - j))
    end
    when "slice" then do
      i = position(given(a, 1), 0); j = position(given(a, 2), n)
      if i < 0 then i = max(n + i, 0)
      if j < 0 then j = max(n + j, 0)
      i = min(i, n); j = min(j, n)
      return s~substr(i + 1, max(j - i, 0))
    end
    when "substr" then do
      i = position(given(a, 1), 0)
      if i < 0 then i = max(n + i, 0)
      i = min(i, n)
      return s~substr(i + 1, min(max(position(given(a, 2), n), 0), n - i))
    end
    when "concat" then do
      do x over a
        s = run~checkLength(s || textOf(x))
      end
      return s
    end
    when "split" then do
      if a~items \== 1 then call pacFail "PAC-UNSUPPORTED", "split without exactly one separator"
      if \a[1]~isA(.String) then call pacFail "PAC-UNSUPPORTED", "split at anything but a string"
      if a[1] == "" then call pacFail "PAC-UNSUPPORTED", "split at nothing"
      run~tick(n * a[1]~length % 256)
      run~tick(s~countStr(a[1]))
      sep = a[1]
      parts = .array~new
      do s~countStr(a[1]) + 1
        parse var s x (sep) s
        parts~append(x)
      end
      return .PacList~new(parts, run)
    end
    when "charCodeAt" then do
      i = position(given(a, 1), 0)
      if i < 0 | i >= n then call pacFail "PAC-UNSUPPORTED", "charCodeAt outside the string: NaN"
      c = s~substr(i + 1, 1)~c2d
      if c > 127 then call pacFail "PAC-UNSUPPORTED", "charCodeAt of a character that is not ASCII"
      return .PacNum~new(c)
    end
    when "match", "search" then do
      r = given(a, 1)
      if \r~isA(.PacRegex) then call pacFail "PAC-UNSUPPORTED", name "without a regular expression"
      if name == "search" then return .PacNum~new(r~search(s, run))
      return r~match(s, run)
    end
    when "replace" then do
      t = textOf(given(a, 2))
      if given(a, 1)~isA(.PacRegex) then return a[1]~replace(s, t, run)
      if \given(a, 1)~isA(.String) then call pacFail "PAC-UNSUPPORTED", "replace of this kind of value"
      i = self~find(run, s, a[1], 0)
      if i < 0 then return s
      return run~checkLength(s~left(i) || filled(t, s, .array~of(i, i + a[1]~length)) || s~substr(i + a[1]~length + 1))
    end
    otherwise call pacFail "PAC-UNSUPPORTED", "the method" name "of a string"
  end

::method find private unguarded
  use arg run, s, f, from
  run~tick(s~length * f~length % 256)
  if f == "" then return from
  if from >= s~length then return -1
  return s~pos(f, from + 1) - 1

/*============================================================================*/
/* The functions that every PAC file may call                                 */
::class PacLibrary inherit PacModule
::method knows class
  use strict arg name
  return "isPlainHostName dnsDomainIs localHostOrDomainIs isResolvable isInNet dnsResolve convert_addr myIpAddress dnsDomainLevels shExpMatch weekdayRange dateRange timeRange alert parseInt String isInNetEx dnsResolveEx isResolvableEx myIpAddressEx sortIpAddressList getClientVersion Math.floor Math.ceil Math.round Math.abs Math.min Math.max Math.random"~wordPos(name) > 0

::method call class unguarded
  use strict arg name, a, run
  select case name
    when "isPlainHostName" then return .PacBool~of(textOf(given(a, 1))~verify(".:", "M") == 0)
    when "dnsDomainIs" then do
      h = textOf(given(a, 1)); d = textOf(given(a, 2))
      if d~length > h~length then return .PacBool~of(.false)
      return .PacBool~of(h~right(d~length) == d)
    end
    when "localHostOrDomainIs" then do
      h = textOf(given(a, 1)); d = textOf(given(a, 2))
      if h == d then return .PacBool~of(.true)
      return .PacBool~of(d~abbrev(h"."))
    end
    when "dnsDomainLevels" then return .PacNum~new(textOf(given(a, 1))~countStr("."))
    when "shExpMatch" then do
      s = textOf(given(a, 1)); g = textOf(given(a, 2))
      run~tick((s~length + 1) * (g~length + 1) % 8)
      -- the browsers make a regular expression of it, so ( | ) [ ] and + count
      if g~verify("\^$+()[]{}|", "M") > 0 then return .PacBool~of(run~pattern(g)~test(s, run))
      return .PacBool~of(globMatch(s, g))
    end
    when "dnsResolve" then return run~resolve(textOf(given(a, 1)))
    when "isResolvable" then return .PacBool~of(run~resolve(textOf(given(a, 1))) \== .nil)
    when "isInNet" then do
      net = ipNumber(textOf(given(a, 2))); mask = ipNumber(textOf(given(a, 3)))
      if net == .nil | mask == .nil then return .PacBool~of(.false)
      if given(a, 1) == .nil then return .PacBool~of(.false)     -- isInNet(dnsResolve(...))
      ip = run~resolve(textOf(given(a, 1)))
      if ip == .nil then return .PacBool~of(.false)
      return .PacBool~of(ipNumber(ip)~d2c(4)~bitAnd(mask~d2c(4)) == net~d2c(4)~bitAnd(mask~d2c(4)))
    end
    when "isInNetEx" then do                         -- Microsoft's, for IPv4 and IPv6
      parse value textOf(given(a, 2)) with prefix "/" size
      net = ipBits(prefix)
      if net == .nil | \size~datatype("W") then return .PacBool~of(.false)
      if size < 0 | size > net~length * 8 then return .PacBool~of(.false)
      if given(a, 1) == .nil | given(a, 1) == "" then return .PacBool~of(.false)
      do ip over run~addresses(textOf(a[1]))
        ip = ipBits(ip)
        if ip~length \== net~length then iterate
        if ip~c2x~x2b~left(size) == net~c2x~x2b~left(size) then return .PacBool~of(.true)
      end
      return .PacBool~of(.false)
    end
    when "dnsResolveEx" then return run~addresses(textOf(given(a, 1)))~toString("L", ";")
    when "isResolvableEx" then return .PacBool~of(run~addresses(textOf(given(a, 1)))~items > 0)
    when "sortIpAddressList" then do                 -- IPv6 first, each kind in order
      list = .array~new
      do ip over textOf(given(a, 1))~makeArray(";")
        ip = ip~strip
        bits = ipBits(ip)
        if bits == .nil then return .PacBool~of(.false)
        run~tick
        list~append((bits~length == 4) || bits~c2x~left(32) ip)
      end
      if list~items == 0 then return .PacBool~of(.false)
      out = ""
      do ip over list~sort
        out = out";"ip~word(2)
      end
      return out~substr(2)
    end
    when "getClientVersion" then return "1.0"
    when "convert_addr" then do
      n = ipNumber(textOf(given(a, 1)))
      if n == .nil then n = 0
      return .PacNum~new(n)
    end
    when "myIpAddress" then do
      r = run~script~resolver
      if r == .nil then call pacFail "PAC-DNS", "the script needs this machine's address, and no resolver was given"
      return r~myIpAddress
    end
    when "myIpAddressEx" then do
      r = run~script~resolver
      if r == .nil then call pacFail "PAC-DNS", "the script needs this machine's addresses, and no resolver was given"
      if r~hasMethod("MYIPADDRESSEX") then return addressList(r~myIpAddressEx)~toString("L", ";")
      return addressList(r~myIpAddress)~toString("L", ";")
    end
    when "alert" then do
      run~alerts~append(textOf(given(a, 1)))
      return .PacUndefined~it
    end
    when "String" then return textOf(given(a, 1))
    when "Math.floor" then return .PacNum~new(floorOf(numberOf(given(a, 1))))
    when "Math.ceil" then return .PacNum~new(-floorOf(-numberOf(given(a, 1))))
    when "Math.round" then return .PacNum~new(floorOf(numberOf(given(a, 1)) + 0.5))
    when "Math.abs" then return .PacNum~new(numberOf(given(a, 1))~abs)
    when "Math.min", "Math.max" then do
      if a~items == 0 then call pacFail "PAC-UNSUPPORTED", name "of nothing: Infinity"
      m = numberOf(a[1])
      do x over a
        run~tick
        y = numberOf(x)
        if name == "Math.min" then m = min(m, y)
        else m = max(m, y)
      end
      return .PacNum~new(m)
    end
    -- 1024 values, each exact in decimal and in binary
    when "Math.random" then return .PacNum~new(random(0, 1023) / 1024)
    when "parseInt" then do
      base = 0                                       -- 0: decimal, or hexadecimal after 0x
      if a~items == 2 then base = numberOf(a[2])
      if base \= 0 & base \= 10 & base \= 16 then call pacFail "PAC-UNSUPPORTED", "parseInt in another base than 10 or 16"
      t = textOf(given(a, 1))~strip("Leading", "090a0b0c0d20"x)
      sign = ""
      if t \== "" then if "+-"~pos(t~left(1)) > 0 then parse var t sign 2 t
      allowed = "0123456789"
      if base \= 10 then if t~left(2)~lower == "0x" then do
        base = 16
        t = t~substr(3)
      end
      if base = 16 then allowed = "0123456789abcdefABCDEF"
      e = t~verify(allowed)
      if e == 1 | t == "" then call pacFail "PAC-UNSUPPORTED", "parseInt of what is not a number:" shown(t)
      if e > 0 then t = t~left(e - 1)
      if base = 16 then do
        if t~length > 13 then call pacFail "PAC-UNSUPPORTED", "parseInt of a number this long"
        t = t~x2d
      end
      if sign == "-" then t = "-"t
      return .PacNum~new(t)
    end
    otherwise return .PacBool~of(self~when(name, a, run))
  end

-- weekdayRange, dateRange and timeRange, as Mozilla's code has them
::method when class private unguarded
  use arg name, a, run
  args = .array~new
  do x over a
    args~append(textOf(x))
  end
  now = run~script~clock
  if now == .nil then now = .DateTime~new
  if args~items > 1 then if args~lastItem == "GMT" then do
    now = now~toUtcTime
    args~delete(args~last)
  end
  n = args~items
  if n == 0 then call pacFail "PAC-UNSUPPORTED", name "without arguments"
  if name == "weekdayRange" then do
    days = "SUN MON TUE WED THU FRI SAT"
    today = now~weekDay // 7 + 1                     -- Rexx: 1 is Monday
    from = days~wordPos(args[1]); to = from
    if n > 1 then to = days~wordPos(args[2])
    if from == 0 | to == 0 | n > 2 then call pacFail "PAC-UNSUPPORTED", "weekdayRange with a wrong day"
    return within(today, from, to)
  end
  if name == "timeRange" then do
    do x over args
      if \x~datatype("W") then call pacFail "PAC-UNSUPPORTED", "timeRange with a wrong time:" shown(x)
    end
    if n == 1 then return now~hours == args[1]
    if n == 2 then return args[1] <= now~hours & now~hours <= args[2]
    if n \== 4 & n \== 6 then call pacFail "PAC-UNSUPPORTED", "timeRange with" n "times"
    t = now~hours * 3600 + now~minutes * 60 + now~seconds
    if n == 4 then return within(t, args[1] * 3600 + args[2] * 60, args[3] * 3600 + args[4] * 60 + 59)
    return within(t, args[1] * 3600 + args[2] * 60 + args[3], args[4] * 3600 + args[5] * 60 + args[6])
  end
  -- dateRange: days, months and years, one of each at most on either side
  if n > 6 then call pacFail "PAC-UNSUPPORTED", "dateRange with" n "values"
  if n == 1 then return dateKey(args, 1, 1, now)[1] == dateKey(args, 1, 1, now)[2]
  if n // 2 == 1 then call pacFail "PAC-UNSUPPORTED", "dateRange with" n "values"
  from = dateKey(args, 1, n % 2, now); to = dateKey(args, n % 2 + 1, n, now)
  if from[3] \== to[3] then call pacFail "PAC-UNSUPPORTED", "dateRange with two sides that differ in kind"
  return within(from[2], from[1], to[1])

/*============================================================================*/
/* Regular expressions as a set of states: the work is at most the text's     */
/* length times the expression's. No look-around, no back-references.         */
::class PacRegex inherit PacModule
::constant maxProgram 2000
::attribute owner get
::attribute global get
::attribute lastIndex get
::method states
  expose program
  return program~items

::method init
  expose text p fold program depth emitted global owner lastIndex groups unsure parser
  use strict arg text, flags, parser = .nil
  owner = .nil; lastIndex = 0; groups = 0; unsure = .false
  global = flags~pos("g") > 0
  flags = flags~changeStr("g", "", 1)
  if flags~verify("i") > 0 then call pacFail "PAC-UNSUPPORTED", "the flags" flags "of a regular expression"
  fold = flags \== ""
  p = 1; depth = 0
  tree = self~alternatives
  if p <= text~length then call pacFail "PAC-SYNTAX", "a wrong ) in a regular expression"
  program = .array~new; emitted = 0
  self~emit(tree)
  self~put("match", 0, 0)
  parser = .nil

-- a new object for a literal with g: its own lastIndex, the same program
::method fresh unguarded
  use strict arg run
  new = self~copy
  new~begin(run)
  return new
::method begin
  expose owner lastIndex
  use strict arg owner
  lastIndex = 0
::method size
  return 1
::method snapshot
  expose lastIndex
  return lastIndex
::method restore
  expose lastIndex
  use strict arg lastIndex

::method alternatives private
  expose text p depth
  depth += 1
  if depth > 20 then call pacFail "PAC-LIMIT", "a regular expression nested too deep"
  list = .array~of("or", self~sequence)
  do while text~substr(p, 1) == "|" & p <= text~length      -- every pass moves p on
    p += 1
    list~append(self~sequence)
  end
  depth -= 1
  return list

::method sequence private
  expose text p groups
  list = .array~of("seq")
  do while p <= text~length                          -- every pass moves p on
    c = text~substr(p, 1)
    if c == "|" | c == ")" then leave
    g = groups
    a = self~atom
    list~append(self~repeated(a, g + 1))
  end
  return list

::method repeated private
  expose text p groups unsure
  use arg atom, firstGroup
  c = text~substr(p, 1)
  if c \== "*" & c \== "+" & c \== "?" & c \== "{" then return atom
  if "bol eol edge noedge"~wordPos(atom[1]) > 0 then call pacFail "PAC-UNSUPPORTED", "a repeated anchor in a regular expression"
  if c == "{" then do
    e = text~pos("}", p)
    if e == 0 then call pacFail "PAC-UNSUPPORTED", "{ in a regular expression"
    parse value text~substr(p + 1, e - p - 1) with low "," high
    if text~substr(p + 1, e - p - 1)~pos(",") == 0 then high = low
    if \low~datatype("W") then call pacFail "PAC-UNSUPPORTED", "{ in a regular expression"
    if high == "" then high = -1
    if \high~datatype("W") then call pacFail "PAC-UNSUPPORTED", "{ in a regular expression"
    if high >= 0 & high < low then call pacFail "PAC-SYNTAX", "{} the wrong way round in a regular expression"
    if max(low, high) > 255 then call pacFail "PAC-LIMIT", "more than 255 repeats in a regular expression"
    p = e + 1
  end
  else do
    p += 1
    low = (c == "+"); high = -1
    if c == "?" then high = 1
  end
  lazy = (text~substr(p, 1) == "?")
  if lazy then p += 1
  if p <= text~length then if "*+?{"~pos(text~substr(p, 1)) > 0 then call pacFail "PAC-SYNTAX", "two repeats in a regular expression"
  -- JavaScript has rules of its own for an empty pass: what such an expression
  -- finds is certain, how much of it and which groups is not
  if canBeEmpty(atom) then unsure = .true
  return .array~of("rep", atom, low, high, lazy, firstGroup, groups)

::method atom private
  expose text p groups parser atoms
  if parser \== .nil then parser~pace(100)
  if \var("atoms") then atoms = 0
  atoms += 1
  if atoms > self~maxProgram then call pacFail "PAC-LIMIT", "a regular expression that is too large"
  c = text~substr(p, 1)
  p += 1
  select case c
    when "." then return .array~of("set", complement("0a0d"x))
    when "^" then return .array~of("bol")
    when "$" then return .array~of("eol")
    when "(" then do
      group = 0
      if text~substr(p, 1) \== "?" then do
        groups += 1; group = groups
      end
      else do
        if text~substr(p, 2) \== "?:" then call pacFail "PAC-UNSUPPORTED", "(? in a regular expression"
        p += 2
      end
      t = self~alternatives
      if p > text~length then call pacFail "PAC-SYNTAX", "a ( without its ) in a regular expression"
      p += 1
      if group > 0 then return .array~of("group", t, group)
      return t
    end
    when "[" then return .array~of("set", self~set)
    when "*", "+", "?", "{" then call pacFail "PAC-SYNTAX", "nothing to repeat in a regular expression"
    when "\" then do
      c = text~substr(p, 1)
      if c == "b" then do; p += 1; return .array~of("edge"); end
      if c == "B" then do; p += 1; return .array~of("noedge"); end
      return .array~of("set", self~escaped)
    end
    otherwise return .array~of("set", c)
  end

::method escaped private
  expose text p
  if p > text~length then call pacFail "PAC-SYNTAX", "\ at the end of a regular expression"
  c = text~substr(p, 1)
  p += 1
  word = .String~alnum"_"
  blank = "20 09 0a 0b 0c 0d"x
  select case c
    when "d" then return .String~digit
    when "D" then return complement(.String~digit)
    when "w" then return word
    when "W" then return complement(word)
    when "s" then return blank
    when "S" then return complement(blank)
    when "t" then return "09"x
    when "n" then return "0a"x
    when "r" then return "0d"x
    otherwise
      if c~datatype("A") then call pacFail "PAC-UNSUPPORTED", "\" || c "in a regular expression"
      return c
  end

::method set private
  expose text p
  not = .false
  if text~substr(p, 1) == "^" then do
    not = .true; p += 1
  end
  out = ""
  do forever                                         -- every pass moves p on
    if p > text~length then call pacFail "PAC-SYNTAX", "a [ without its ] in a regular expression"
    c = text~substr(p, 1)
    p += 1
    if c == "]" then leave
    if c == "\" then c = self~escaped
    if c~length == 1 then if text~substr(p, 1) == "-" then if text~substr(p + 1, 1) \== "]" then do
      d = text~substr(p + 1, 1)
      p += 2
      if d == "\" then d = self~escaped
      if d~length \== 1 | d << c then call pacFail "PAC-SYNTAX", "a wrong range in a regular expression"
      c = xrange(c, d)
    end
    out ||= c
  end
  if self~folds then out ||= out~lower || out~upper
  if not then return complement(out)
  return out

::method folds private
  expose fold
  return fold

::method put private
  expose program
  use arg op, x, y
  program~append(.array~of(op, x, y))
  if program~items > self~maxProgram then call pacFail "PAC-LIMIT", "a regular expression that is too large"
  return program~items

::method emit private
  expose program fold emitted parser
  use arg t
  if parser \== .nil then parser~pace(10)
  -- ((){255}){255} makes no states, so the limit on states would not end it
  emitted += 1
  if emitted > 10 * self~maxProgram then call pacFail "PAC-LIMIT", "a regular expression that is too large"
  select case t[1]
    when "seq" then do
      do i = 2 to t~items
        self~emit(t[i])
      end
    end
    when "or" then do
      jumps = .array~new
      do i = 2 to t~items - 1
        s = self~put("split", program~items + 2, 0)
        self~emit(t[i])
        jumps~append(self~put("jump", 0, 0))
        program[s][3] = program~items + 1
      end
      self~emit(t~lastItem)
      do j over jumps
        program[j][2] = program~items + 1
      end
    end
    when "group" then do
      self~put("save", t[3] * 2 + 1, 0)
      self~emit(t[2])
      self~put("save", t[3] * 2 + 2, 0)
    end
    when "rep" then do
      do t[3]
        self~pass(t)
      end
      if t[4] < 0 then do
        s = self~put("split", 0, 0)
        self~pass(t)
        self~put("jump", s, 0)
        self~fork(s, t[5])
      end
      else do
        splits = .array~new
        do t[4] - t[3]
          splits~append(self~put("split", 0, 0))
          self~pass(t)
        end
        do s over splits
          self~fork(s, t[5])
        end
      end
    end
    when "set" then do
      s = t[2]
      if fold then s = s || s~lower || s~upper
      self~put("set", s, 0)
    end
    otherwise self~put(t[1], 0, 0)
  end

-- one pass of a repeat: the groups inside it start empty again
::method pass private
  use arg t
  if t[7] >= t[6] then self~put("clear", t[6] * 2 + 1, t[7] * 2 + 2)
  self~emit(t[2])

-- a split goes on into the repeat first, or if lazy past it first
::method fork private
  expose program
  use arg s, lazy
  inside = s + 1; past = program~items + 1
  if lazy then program[s] = .array~of("split", past, inside)
  else program[s] = .array~of("split", inside, past)

::method test unguarded
  use arg s, run
  return self~search(s, run) >= 0

-- test and exec: with g they go on from where the last one ended
::method testNext unguarded
  expose global
  use arg s, run
  if \global then return self~test(s, run)
  return self~execNext(s, run) \== .nil

::method execNext unguarded
  expose global lastIndex
  use arg s, run
  if \global then return self~found(s, 0, run)
  run~touch(self)
  m = .nil
  if lastIndex <= s~length then do
    self~sure
    m = self~exec(s, lastIndex, run)
  end
  if m == .nil then do
    lastIndex = 0
    return .nil
  end
  lastIndex = m[2]
  return self~groupsOf(s, m, run)

::method match unguarded
  expose global
  use arg s, run
  if \global then return self~found(s, 0, run)
  self~sure
  out = .array~new
  do m over self~all(s, run)
    out~append(run~checkLength(s~substr(m[1] + 1, m[2] - m[1])))
  end
  if out~items == 0 then return .nil
  return .PacList~new(out, run)

::method replace unguarded
  expose global groups
  use arg s, t, run
  self~sure
  if global then list = self~all(s, run)
  else do
    m = self~exec(s, 0, run)
    list = .array~new
    if m \== .nil then list~append(m)
  end
  out = .mutableBuffer~new; done = 0
  do m over list
    out~append(s~substr(done + 1, m[1] - done), run~checkLength(filled(t, s, m, groups)))
    if out~length > run~script~maxString then leave
    done = m[2]
  end
  out~append(s~substr(done + 1))
  return run~checkLength(out~string)

-- every match, one after the other; at most one for each place in the text
::method all private unguarded
  use arg s, run
  list = .array~new
  from = 0
  do s~length + 1
    if from > s~length then leave
    m = self~exec(s, from, run)
    if m == .nil then leave
    list~append(m)
    from = m[2]
    if m[1] == m[2] then from += 1
  end
  return list

::method sure private unguarded
  expose unsure
  if unsure then call pacFail "PAC-UNSUPPORTED", "this use of a regular expression that repeats something that can be empty"

::method found private unguarded
  expose unsure
  use arg s, from, run
  if unsure then do
    if self~test(s, run) then return .PacMatched~new
    return .nil
  end
  m = self~exec(s, from, run)
  if m == .nil then return .nil
  return self~groupsOf(s, m, run)

::method groupsOf private unguarded
  expose groups
  use arg s, m, run
  out = .array~new
  do g = 0 to groups
    if m~hasIndex(g * 2 + 1) then if m~hasIndex(g * 2 + 2) then do
      out~append(run~checkLength(s~substr(m[g * 2 + 1] + 1, m[g * 2 + 2] - m[g * 2 + 1])))
      iterate
    end
    out~append(.PacUndefined~it)
  end
  list = .PacList~new(out, run)
  list~index = m[1]
  return list

-- the match that JavaScript would choose, from place from on: an Array of the
-- places where it and its groups start and end, from 0; or .nil. The threads
-- are kept in the order in which backtracking would have tried them.
::method exec private unguarded
  expose program groups
  use arg s, from, run
  size = program~items
  n = s~length
  word = .String~alnum"_"
  best = .nil
  threads = .array~new
  do at = from + 1 to n + 1
    run~tick(size)
    before = .false; after = .false
    if at > 1 then before = word~pos(s~substr(at - 1, 1)) > 0
    if at <= n then after = word~pos(s~substr(at, 1)) > 0
    if best == .nil then threads~append(.array~of(1, .array~of(at - 1)))
    seen = .array~new(size)
    ready = .array~new
    do st over threads
      todo = .array~of(st)
      matched = .false
      do while todo~items > 0                        -- each state is taken once
        now = todo~lastItem
        todo~delete(todo~last)
        k = now[1]; m = now[2]
        if seen~hasIndex(k) then iterate
        seen[k] = .true
        i = program[k]
        next = .false
        select case i[1]
          when "jump" then todo~append(.array~of(i[2], m))
          when "split" then do
            todo~append(.array~of(i[3], m)); todo~append(.array~of(i[2], m))
          end
          when "save" then do
            m = m~copy
            m[i[2]] = at - 1
            todo~append(.array~of(k + 1, m))
          end
          when "clear" then do
            m = m~copy
            do g = i[2] to i[3]
              m~remove(g)
            end
            todo~append(.array~of(k + 1, m))
          end
          when "bol" then next = (at == 1)
          when "eol" then next = (at == n + 1)
          when "edge" then next = (before \== after)
          when "noedge" then next = (before == after)
          when "match" then do
            best = m~copy
            best[2] = at - 1
            matched = .true
            leave
          end
          otherwise ready~append(now)
        end
        if next then todo~append(.array~of(k + 1, m))
      end
      if matched then leave                          -- the rest would have come later
    end
    if at > n then leave
    if best \== .nil then if ready~items == 0 then leave
    c = s~substr(at, 1)
    threads = .array~new
    do st over ready
      if program[st[1]][2]~pos(c) > 0 then threads~append(.array~of(st[1] + 1, st[2]))
    end
  end
  return best

-- where the leftmost match starts, from 0, or -1. A state remembers the
-- earliest start that reaches it; one walk over the text is enough.
::method search unguarded
  expose program
  use arg s, run
  size = program~items
  n = s~length
  run~tick((n + 1) * size)
  word = .String~alnum"_"
  best = -1
  states = .array~new                                -- pairs: state, start
  do at = 1 to n + 1
    before = .false; after = .false
    if at > 1 then before = word~pos(s~substr(at - 1, 1)) > 0
    if at <= n then after = word~pos(s~substr(at, 1)) > 0
    if best < 0 then states~append(.array~of(1, at - 1))
    seen = .array~new(size)
    ready = .array~new
    do st over states                                -- in the order of their starts
      if best >= 0 then if st[2] >= best then iterate
      todo = .array~of(st[1])
      do while todo~items > 0                        -- each state is taken once
        k = todo~lastItem
        todo~delete(todo~last)
        if seen~hasIndex(k) then iterate
        seen[k] = .true
        i = program[k]
        select case i[1]
          when "jump" then todo~append(i[2])
          when "split" then do
            todo~append(i[3]); todo~append(i[2])
          end
          when "save", "clear" then todo~append(k + 1)
          when "bol" then if at == 1 then todo~append(k + 1)
          when "eol" then if at == n + 1 then todo~append(k + 1)
          when "edge" then if before \== after then todo~append(k + 1)
          when "noedge" then if before == after then todo~append(k + 1)
          when "match" then if best < 0 | st[2] < best then best = st[2]
          otherwise ready~append(.array~of(k, st[2]))
        end
      end
    end
    if at > n then leave
    c = s~substr(at, 1)
    states = .array~new
    do st over ready
      if best >= 0 then if st[2] >= best then iterate
      if program[st[1]][2]~pos(c) > 0 then states~append(.array~of(st[1] + 1, st[2]))
    end
    if best >= 0 then if states~items == 0 then leave
  end
  return best

/*============================================================================*/
-- a HALT that came in a method without a trap of its own is error 4 here
::routine isHalt
  use strict arg c
  return c~condition == "HALT" | c~code == 4.1

::routine pacFail
  use strict arg kind, text
  raise syntax 48.7 array(kind":" text, kind)

-- the text of an error that pacFail raised, "PAC-...: ..."; .nil: another's
::routine pacText
  use strict arg c
  if c~code \== 48.7 then return .nil
  return c~additional[1]

-- text from a script, safe to show
::routine shown
  use strict arg s
  s = s~string
  s = s~translate("?"~copies(33), xrange("00"x, "1f"x) || "7f"x)
  if s~length > 60 then s = s~left(57)"..."
  return '"' || s || '"'

::routine reserved
  use strict arg w
  return "await async break case catch class const continue debugger default delete do else enum export extends false finally for function if import in instanceof let new null return static super switch this throw true try typeof undefined var void while with yield arguments"~wordPos(w) > 0

::routine hasOwn                                     -- hasOwnProperty.call(v, key)
  use strict arg v, key
  if v~isA(.PacTable) then if v~kind == "object" then return .PacBool~of(v~has(key))
  if v~isA(.PacList) then do
    k = textOf(key)
    if k == "length" then return .PacBool~of(.true)
    if k~datatype("W") then if k >= 0 then if k < v~size then do
      if k \== (k / 1)~string then return .PacBool~of(.false)
      if v~items[k + 1]~isA(.PacUndefined) then call pacFail "PAC-UNSUPPORTED", "hasOwnProperty of an undefined element of an array"
      return .PacBool~of(.true)
    end
    return .PacBool~of(.false)
  end
  if v == .nil | v~isA(.PacUndefined) then call pacFail "PAC-RUN", textOf(v) "has no properties"
  call pacFail "PAC-UNSUPPORTED", "hasOwnProperty of this kind of value"

::class PacHasOwn inherit PacModule                  -- one value, which can only be .call'ed
::method it class
  expose one
  if \var("one") then one = self~new
  return one

::routine knownMethod
  use strict arg name
  if name == "call" then return .true                -- of hasOwnProperty only
  return "charAt concat endsWith get has hasOwnProperty includes indexOf join lastIndexOf match push add set exec charCodeAt replace search slice split startsWith substr substring test toLowerCase toString toUpperCase trim"~wordPos(name) > 0

::routine badProperty
  use strict arg name
  return "__proto__ constructor prototype"~wordPos(name) > 0

-- can what this part of a regular expression finds be empty?
::routine canBeEmpty
  use strict arg t
  select case t[1]
    when "set" then return .false
    when "group" then return canBeEmpty(t[2])
    when "seq" then do
      do i = 2 to t~items
        if \canBeEmpty(t[i]) then return .false
      end
      return .true
    end
    when "or" then do
      do i = 2 to t~items
        if canBeEmpty(t[i]) then return .true
      end
      return .false
    end
    when "rep" then do
      if t[3] = 0 then return .true
      return canBeEmpty(t[2])
    end
    otherwise return .true
  end

-- a replacement's text, with $$, $& and $1 put in
::routine filled
  use strict arg t, s, m, groups = 0
  if t~pos("$") == 0 then return t
  out = ""
  do while t~pos("$") > 0                            -- every pass takes a $
    parse var t front "$" t
    out ||= front
    c = t~left(1)
    if c == "$" then do
      out ||= "$"; t = t~substr(2); iterate
    end
    if c == "&" then do
      out ||= s~substr(m[1] + 1, m[2] - m[1]); t = t~substr(2); iterate
    end
    if c == "`" | c == "'" then call pacFail "PAC-UNSUPPORTED", "$" || c "in a replacement"
    digits = 0                                       -- $12 is group 12, or else group 1 and a 2
    do k = 2 to 1 by -1
      g = t~left(k)
      if g~verify("0123456789") > 0 then iterate
      if g >= 1 & g <= groups then do
        digits = k; leave
      end
    end
    if digits > 0 then do
      g = t~left(digits) * 2
      if m~hasIndex(g + 1) then if m~hasIndex(g + 2) then out ||= s~substr(m[g + 1] + 1, m[g + 2] - m[g + 1])
      t = t~substr(digits + 1); iterate
    end
    out ||= "$"
  end
  return out || t

::routine shownValue                                 -- for a message
  use strict arg v
  if v~isA(.String) then return shown(v)
  if v == .nil then return "null"
  if v~isA(.PacNum) then return v~v
  if v~isA(.PacBool) | v~isA(.PacUndefined) then return textOf(v)
  return "an object"

-- a property that counts from 0, or -1
::routine listIndex
  use strict arg key
  if key~isA(.PacNum) then k = key~v
  else k = key
  if isIndex(k) then return k
  return -1

::routine isIndex
  use strict arg k
  if \k~isA(.String) then return .false
  if k == "" | k~length > 10 then return .false
  if k~verify("0123456789") > 0 then return .false
  return k == "0" | k~left(1) \== "0"

::routine bits32                                     -- as JavaScript's bit operators see it
  use strict arg n
  n = n~trunc // 4294967296
  if n < 0 then n += 4294967296
  return n

::routine signed
  use strict arg n
  if n >= 2147483648 then return n - 4294967296
  return n

-- a resolver's answer, .nil, one address or a collection, as an Array of
-- the addresses in it
::routine addressList
  use strict arg list
  out = .array~new
  if list == .nil then return out
  if list~isA(.String) then list = list~makeArray(";")
  do ip over list
    ip = ip~string~strip
    if ipBits(ip) \== .nil then out~append(ip)
  end
  return out

-- an address as 4 or 16 characters, or .nil
::routine ipBits
  use strict arg s
  n = ipNumber(s)
  if n \== .nil then return n~d2c(4)
  if s~pos(":") == 0 | s~length > 45 then return .nil
  if s~countStr("::") > 1 | s~pos(":::") > 0 then return .nil
  short = s~pos("::") > 0
  parse var s front "::" back
  sides = .array~new
  do side over .array~of(front, back)
    bits = ""
    if side \== "" then do
      parts = side~makeArray(":")
      if side~right(1) == ":" then return .nil
      do counter i part over parts
        if part~pos(".") > 0 then do                 -- ::ffff:1.2.3.4: only at the end
          n = ipNumber(part)
          if n == .nil | i < parts~items then return .nil
          bits ||= n~d2c(4)
          iterate
        end
        if part == "" | part~length > 4 then return .nil
        if part~verify("0123456789abcdefABCDEF") > 0 then return .nil
        bits ||= part~right(4, "0")~x2c
      end
    end
    sides~append(bits)
  end
  if short then do
    if front~pos(".") > 0 then return .nil
    if sides[1]~length + sides[2]~length > 14 then return .nil
    return sides[1] || "00"x~copies(16 - sides[1]~length - sides[2]~length) || sides[2]
  end
  if sides[1]~length \== 16 then return .nil
  return sides[1]

::routine given                                      -- argument i, or undefined
  use strict arg a, i
  if a~hasIndex(i) then return a[i]
  return .PacUndefined~it

::routine truth
  use strict arg v
  if v~isA(.String) then return v \== ""
  if v~isA(.PacBool) then return v~v
  if v~isA(.PacNum) then return v~v \= 0
  if v == .nil then return .false
  return \v~isA(.PacUndefined)

::routine textOf
  use strict arg v
  if v~isA(.String) then return v
  if v~isA(.PacNum) then return v~v
  if v~isA(.PacBool) then do
    if v~v then return "true"
    return "false"
  end
  if v == .nil then return "null"
  if v~isA(.PacUndefined) then return "undefined"
  call pacFail "PAC-UNSUPPORTED", "this kind of value as text"

::routine numberOf
  use strict arg v
  if v~isA(.PacNum) then return v~v
  if v~isA(.PacBool) then return v~v
  if v == .nil then return 0
  if v~isA(.String) then do
    x = jsNumber(v)
    if x \== .nil then return x
  end
  call pacFail "PAC-UNSUPPORTED", "NaN: a number is needed here"

-- Text as a number, the way JavaScript reads it: the number, or .nil for NaN.
-- Rexx's own rules differ ("- 1" is a number to Rexx, "0x1f" is not).
::routine hexNumber                                  -- "0x1f" as a number, or .nil
  use strict arg t
  if t~left(2)~lower \== "0x" then return .nil
  digits = t~substr(3)
  if digits == "" | digits~length > 13 then return .nil
  if digits~verify("0123456789abcdefABCDEF") > 0 then return .nil
  return digits~x2d

::routine jsNumber
  use strict arg s
  t = s~strip("Both", "090a0b0c0d20"x)
  if t == "" then return 0
  if t~left(1) >>= "80"x | t~right(1) >>= "80"x then call pacFail "PAC-UNSUPPORTED", "a number with other than ASCII round it"
  base = t~left(2)~lower
  if base == "0x" | base == "0b" | base == "0o" then do
    digits = t~substr(3)
    if base == "0x" then allowed = "0123456789abcdefABCDEF"
    else if base == "0b" then allowed = "01"
    else allowed = "01234567"
    if digits == "" then return .nil
    if digits~verify(allowed) > 0 then return .nil
    if base \== "0x" | digits~length > 13 then call pacFail "PAC-UNSUPPORTED", "this kind of number:" shown(t)
    return digits~x2d
  end
  if t~verify("0123456789.+-eE") > 0 then return .nil
  if \t~datatype("N") then return .nil
  -- (ooSockets, 1/1/2027: these two: nothing is rounded in silence)
  if t~length > 40 then call pacFail "PAC-UNSUPPORTED", "a number this long:" shown(t)
  t = t / 1
  if t~abs > 9007199254740991 then call pacFail "PAC-UNSUPPORTED", "a number beyond 9007199254740991, where JavaScript is not exact"
  call exactFraction t
  return t

-- JavaScript counts in binary, this file in decimal. They agree on whole numbers
-- and on multiples of 1/1024 of up to 15 digits; 0.1 or 1/3 would get another
-- answer. (ooSockets, 1/1/2027: 15 digits, not 2**33: JavaScript writes no more than 17)
::routine exactFraction
  use strict arg v
  if v - v~trunc = 0 then return
  if v~abs~changeStr(".", "")~strip("L", 0)~length <= 15 then do
    y = v * 1024
    if y - y~trunc = 0 then return
  end
  call pacFail "PAC-UNSUPPORTED", "a fraction that JavaScript does not hold exactly:" v

::routine floorOf
  use strict arg x
  t = x~trunc
  if x < t then return t - 1
  return t

::routine whole
  use strict arg v, what
  if v~isA(.PacNum) then if v~v~datatype("W") then return v~v
  call pacFail "PAC-UNSUPPORTED", what "is not a whole number"

::routine position                                   -- an argument that counts characters
  use strict arg v, default
  if v~isA(.PacUndefined) then return default
  return numberOf(v)~trunc

::routine kindOf
  use strict arg v
  if v~isA(.String) then return "string"
  if v == .nil then return "null"
  return v~class~id

::routine typedKey
  use strict arg v
  k = kindOf(v)
  if "STRING NULL PACNUM PACBOOL PACUNDEFINED"~wordPos(k~upper) == 0 then call pacFail "PAC-UNSUPPORTED", "this kind of value as a key"
  return k":"textOf(v)

::routine sameStrict
  use strict arg a, b
  if kindOf(a) \== kindOf(b) then return .false
  if a~isA(.String) then return a == b
  if a~isA(.PacNum) then return a~v = b~v
  if a~isA(.PacBool) then return a~v == b~v
  if a == .nil | a~isA(.PacUndefined) then return .true
  return a == b                                      -- the same object

::routine sameLoose
  use strict arg a, b
  if kindOf(a) == kindOf(b) then return sameStrict(a, b)
  noA = (a == .nil) | a~isA(.PacUndefined)
  noB = (b == .nil) | b~isA(.PacUndefined)
  if noA | noB then return noA & noB
  do v over .array~of(a, b)
    if v~isA(.String) then do
      if jsNumber(v) == .nil then return .false
    end
    else if \(v~isA(.PacNum) | v~isA(.PacBool)) then call pacFail "PAC-UNSUPPORTED", "== of these kinds of value"
  end
  return numberOf(a) = numberOf(b)

::routine within                                     -- also over midnight or new year
  use strict arg x, from, to
  if from <= to then return from <= x & x <= to
  return x >= from | x <= to

-- [the key of args from..to, now's key in the same parts, which parts]
::routine dateKey
  use strict arg args, start, last, now
  months = "JAN FEB MAR APR MAY JUN JUL AUG SEP OCT NOV DEC"
  y = ""; m = ""; d = ""
  do i = start to last
    x = args[i]
    if months~wordPos(x) > 0 then do
      if m \== "" then call pacFail "PAC-UNSUPPORTED", "dateRange with two months on one side"
      m = months~wordPos(x)
    end
    else if x~datatype("W") then do
      if x > 31 then do
        if y \== "" then call pacFail "PAC-UNSUPPORTED", "dateRange with two years on one side"
        y = x
      end
      else do
        if d \== "" then call pacFail "PAC-UNSUPPORTED", "dateRange with two days on one side"
        d = x
      end
    end
    else call pacFail "PAC-UNSUPPORTED", "dateRange with a wrong value:" shown(x)
  end
  key = 0; today = 0; parts = ""
  if y \== "" then do; key += y * 10000; today += now~year * 10000; parts ||= "y"; end
  if m \== "" then do; key += m * 100; today += now~month * 100; parts ||= "m"; end
  if d \== "" then do; key += d; today += now~day; parts ||= "d"; end
  return .array~of(key, today, parts)

::routine ipNumber                                   -- an IPv4 address's number, or .nil
  use strict arg s
  if s~countStr(".") \== 3 then return .nil
  parse var s a "." b "." c "." d
  n = 0
  do x over .array~of(a, b, c, d)
    if x == "" | x~length > 3 then return .nil
    if x~verify("0123456789") > 0 then return .nil
    if x > 255 then return .nil
    n = n * 256 + x
  end
  return n

-- * and ? as the browsers' shExpMatch; at most length * length steps
::routine globMatch
  use strict arg s, g
  if g~verify("*?", "M") == 0 then return s == g
  i = 1; j = 1; star = 0; mark = 0
  do while i <= s~length                             -- i, or else mark, moves on
    c = g~substr(j, 1)
    if j > g~length then c = ""
    if c == "*" then do
      star = j; mark = i; j += 1
    end
    else if c \== "" & (c == "?" | c == s~substr(i, 1)) then do
      i += 1; j += 1
    end
    else do
      if star == 0 then return .false
      mark += 1; i = mark; j = star + 1
    end
  end
  if j > g~length then return .true
  return g~substr(j)~verify("*") == 0

::routine complement
  use strict arg set
  out = .mutableBuffer~new
  do i = 0 to 255
    c = i~d2c
    if set~pos(c) == 0 then out~append(c)
  end
  return out~string

-- "PROXY a:1; DIRECT". As browsers do: a part that is not known is left out,
-- and an empty answer is DIRECT. But if nothing in it is known, browsers go
-- DIRECT and this is an error: it would go round the proxy in silence.
::routine checkedAnswer
  use strict arg answer, skipped
  if answer~strip == "" then return "DIRECT"
  good = .array~new
  do part over answer~makeArray(";")
    parse var part kind where rest
    if kind == "" then iterate
    ok = "DIRECT PROXY HTTP HTTPS SOCKS SOCKS4 SOCKS5"~wordPos(kind~upper) > 0
    if ok then do
      if kind~upper == "DIRECT" then ok = (where == "")
      else ok = (where \== "" & rest == "")
    end
    if ok then good~append(part~strip)
    else skipped~append(part~strip)
  end
  if skipped~items == 0 then if good~items > 0 then return answer
  if good~items == 0 then call pacFail "PAC-RUN", "nothing in the script's answer is known:" shown(answer)
  return good~toString("L", "; ")
