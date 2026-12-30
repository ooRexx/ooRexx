/*----------------------------------------------------------------------------*/
/*                                                                            */
/* Copyright (c) 2026 Rexx Language Association. All rights reserved.         */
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

/******************************************************************************/
/* checksum.cls: the .Checksum class (RFE #687)                               */
/*                                                                            */
/*   say .Checksum["CRC32"]~for("123456789")            -- CBF43926           */
/*   crc = .Checksum["CRC32"]~new                                             */
/*   crc~append("12345")~append("6789")                                       */
/*   say crc                                             -- CBF43926          */
/*   say .Checksum["CRC32"]~for(.Stream~new("download.zip")) -- a whole file  */
/*                                                                            */
/* .Checksum is abstract.  .Checksum[name] returns the class of an            */
/* algorithm, a private subclass of .Checksum; .Checksum~algorithms lists     */
/* the names:                                                                 */
/*                                                                            */
/*   CRC32:  CRC-32/ISO-HDLC (Ethernet, ZIP, gzip, PNG, zlib), as 8           */
/*   hexadecimal digits;                                                      */
/*   MD5:    MD5 (RFC 1321), as 32 hexadecimal digits;                        */
/*   SHA256: SHA-256 (FIPS 180-4), as 64 hexadecimal digits.                  */
/*                                                                            */
/* The digits are in upper case; the values published with a download are     */
/* usually in lower case (compare with CASELESSEQUALS).  CRC32 and MD5 detect */
/* accidental changes in data, but data with a given CRC-32, or two different */
/* pieces of data with the same MD5, can be made on purpose; for SHA-256 no   */
/* way to do it is known.                                                     */
/*                                                                            */
/* The data that can be given to APPEND and FOR, any number of arguments:     */
/*   - a String: its characters;                                              */
/*   - a MutableBuffer: its current contents;                                 */
/*   - a Stream: from its current read position to its end (opened for        */
/*     reading if it is not open, and closed at the end);                     */
/*   - a File: the whole file;                                                */
/*   - an InputStream that is not a Stream, or a Monitor: what CHARIN gives   */
/*     until CHARS is 0;                                                      */
/*   - a Stem: its items stem.1 to stem.n, n = stem.0, each one as if it were */
/*     an argument (all must be set: an incomplete stem is an error);         */
/*   - an OrderedCollection, or an object with a MAKEARRAY method that is not */
/*     a Collection (a RexxQueue, which it empties): its items, in order,     */
/*     each one as if it were an argument (empty positions of an Array are    */
/*     skipped).                                                              */
/* The same sources as ADDRESS WITH INPUT USING, but by characters, not by    */
/* lines, and the default value of a stem is never used.                      */
/*                                                                            */
/* Adding an algorithm: a private subclass of .Checksum, its name in          */
/* checksumAlgorithms, and a WHEN in checksumInitial, checksumUpdate and      */
/* checksumFinish.                                                            */
/******************************************************************************/

::class "Checksum" public abstract

/* .Checksum[name]: the class of the algorithm, name in any case */
::method "[]" class
  use strict arg name
  algorithms = checksumAlgorithms()
  class = algorithms[name~request("STRING")~upper]
  if class == .nil then
    raise syntax 93.914 array(1, algorithms~allIndexes~sort~makeString("L", ", "), name)
  return class

/* .Checksum~name: the same as .Checksum[name], for a name that is a valid  */
/* message name (Rony). Anything else is a message .Checksum does not      */
/* understand: another receiver (a subclass), arguments, or no such name.  */
::method unknown class
  use arg name, args
  if self == .Checksum, args~items == 0 then do
    class = checksumAlgorithms()[name]
    if class \== .nil then return class
  end
  raise syntax 97.1 array(self, name)

/* the names of the algorithms, sorted */
::method algorithms class
  use strict arg
  return checksumAlgorithms()~allIndexes~sort

/* FOR(data, ...): the checksum of the data */
::method for class
  algorithm = checksumAlgorithmOf(self)
  state = checksumAppend(algorithm, checksumInitial(algorithm), arg(1, "A"), arg())
  return checksumFinish(algorithm, state)

/* NEW: a checksum of no data */
::method init
  expose algorithm state
  use strict arg
  algorithm = checksumAlgorithmOf(self~class)
  state = checksumInitial(algorithm)

/* APPEND(data, ...): append the data; returns the receiver */
::method append
  expose algorithm state
  -- state is assigned only when all the data has been appended: after an
  -- error the receiver keeps the value it had
  state = checksumAppend(algorithm, state, arg(1, "A"), arg())
  return self

/* STRING: the checksum of the data appended so far */
::method string
  expose algorithm state
  use strict arg
  return checksumFinish(algorithm, state)

/* RESET: forget the data appended so far */
::method reset
  expose algorithm state
  use strict arg
  state = checksumInitial(algorithm)


/******************************************************************************/
/* The algorithms                                                             */
/******************************************************************************/

/* CRC-32/ISO-HDLC */
::class "CRC32" subclass Checksum

/* MD5, RFC 1321 */
::class "MD5" subclass Checksum

/* SHA-256, FIPS 180-4 */
::class "SHA256" subclass Checksum

/* the algorithms: name -> class */
::routine checksumAlgorithms private
  return .Directory~of(("CRC32", .CRC32), ("MD5", .MD5), ("SHA256", .SHA256))

/* the name of the algorithm of a class: that of the class or of the nearest
   superclass that is an algorithm; .Checksum itself, and a subclass of it
   that is not a subclass of an algorithm, have none */
::routine checksumAlgorithmOf private
  use arg class
  algorithms = checksumAlgorithms()
  do name over algorithms
    if class == algorithms[name] | class~isSubclassOf(algorithms[name]) then
      return name
  end
  raise syntax 98.989 array(class~id)

/* the state of an algorithm for no data.  A state is a value: checksumUpdate
   returns a new one, and never changes the one it is given */
::routine checksumInitial private
  use arg algorithm
  select
    when algorithm == "CRC32" then return 0
    otherwise return ""                  -- MD5, SHA256
  end

/* the state, followed by a String or a MutableBuffer */
::routine checksumUpdate private
  use arg algorithm, state, data
  select
    when algorithm == "CRC32"  then return checksumCrc32Update(state, data)
    when algorithm == "MD5"    then return checksumMd5Update(state, data)
    when algorithm == "SHA256" then return checksumSha256Update(state, data)
  end

/* the checksum, from the state */
::routine checksumFinish private
  use arg algorithm, state
  select
    when algorithm == "CRC32" then do
      numeric digits 10
      return state~d2x(8)
    end
    when algorithm == "MD5"    then return checksumMd5Finish(state)
    when algorithm == "SHA256" then return checksumSha256Finish(state)
  end

::routine checksumCrc32Update  private external "LIBRARY rxchecksum crc32Update"
::routine checksumMd5Update    private external "LIBRARY rxchecksum md5Update"
::routine checksumMd5Finish    private external "LIBRARY rxchecksum md5Finish"
::routine checksumSha256Update private external "LIBRARY rxchecksum sha256Update"
::routine checksumSha256Finish private external "LIBRARY rxchecksum sha256Finish"


/******************************************************************************/
/* The data                                                                   */
/******************************************************************************/

/* the state, followed by the n arguments in args */
::routine checksumAppend private
  use arg algorithm, state, args, n
  active = .IdentityTable~new   -- the collections being appended now
  do i = 1 to n
    if \args~hasIndex(i) then raise syntax 93.903 array(i)
    state = checksumAppendItem(algorithm, state, args[i], i, active)
  end
  return state

/* the state, followed by one item of data (from argument argn) */
::routine checksumAppendItem private
  use arg algorithm, state, data, argn, active
  -- the order of the checks matters: String, MutableBuffer and Stream have
  -- a MAKEARRAY method too, and a Stream is an InputStream
  select
    when data~isA(.String) | data~isA(.MutableBuffer) then
      return checksumUpdate(algorithm, state, data)
    when data~isA(.File) then
      return checksumAppendFile(algorithm, state, data)
    when data~isA(.Stream) then
      return checksumAppendStream(algorithm, state, data)
    when data~isA(.InputStream) | data~isA(.Monitor) then
      return checksumAppendCharin(algorithm, state, data)
    when data~isA(.Stem) then
      items = checksumStemItems(data)
    when data~isA(.OrderedCollection) then
      items = data
    when data~isA(.Collection) then   -- no order: the checksum would be arbitrary
      raise syntax 93.989 array(argn, checksumClasses(), data~string)
    otherwise do
      items = data~request("ARRAY")   -- e.g. a RexxQueue (which it empties)
      if items == .nil then
        raise syntax 93.989 array(argn, checksumClasses(), data~string)
    end
  end
  -- the items, each one as if it were an argument
  if active~hasIndex(data) then
    raise syntax 93.988 array(argn)
  active[data] = .true
  do item over items
    state = checksumAppendItem(algorithm, state, item, argn, active)
  end
  active~remove(data)
  return state

::routine checksumClasses private
  return "a String, a MutableBuffer, a File, an InputStream, a Monitor, a Stem, an OrderedCollection or an object with a MAKEARRAY method"

/* the items of a stem, from 1 to stem.0.  An item that is not set is an
   error, also when the stem has a default value, as in SysStemSort: the
   checksum of an incomplete stem would look like a good one */
::routine checksumStemItems private
  use arg stem
  if \stem~hasIndex(0) then
    raise syntax 98.998 array(stem~string)
  count = stem[0]
  if \count~datatype("W") then
    raise syntax 26.904 array(stem~string, count)
  if count < 0 then
    raise syntax 26.904 array(stem~string, count)
  items = .array~new(count)
  do i = 1 to count
    if \stem~hasIndex(i) then raise syntax 40.924 array(i)
    items[i] = stem[i]
  end
  return items

/* the state, followed by what an InputStream (not a Stream) or a Monitor
   gives with CHARIN until CHARS is 0 */
::routine checksumAppendCharin private
  use arg algorithm, state, source
  do while source~chars > 0
    chunk = source~charin(, 1048576)
    if chunk == "" then leave
    state = checksumUpdate(algorithm, state, chunk)
  end
  return state

/* the state, followed by the whole file */
::routine checksumAppendFile private
  use arg algorithm, state, file
  name = file~absolutePath
  stream = .Stream~new(name)
  opening = stream~open("read")
  if opening \== "READY:" then
    raise syntax 98.999 array(name, opening)
  return checksumAppendStream(algorithm, state, stream)

/* the state, followed by the stream from its read position to its end; the
   stream is opened for reading if it is not open, and closed at the end,
   also after an error */
::routine checksumAppendStream private
  use arg algorithm, state, stream
  if stream~state == "UNKNOWN" then do
    opening = stream~open("read")
    if opening \== "READY:" then
      raise syntax 98.999 array(stream~qualify, opening)
  end
  -- CHARS, not an empty CHARIN, ends the loop: before r13973 a CHARIN after
  -- the end had been reached left the stream in the ERROR state (bugs #1396)
  do while stream~chars > 0
    chunk = stream~charin(, 1048576)   -- 1 MB: bench/rfe-687
    if chunk == "" then leave
    state = checksumUpdate(algorithm, state, chunk)
  end
  failed = stream~state == "ERROR"
  stream~close
  if failed then
    raise syntax 98.974 array(stream~qualify)
  return state
