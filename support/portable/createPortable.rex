#!bin/rexx
-- note: the above hashbang is intentional: will run the archive's bin/rexx
/*----------------------------------------------------------------------------*/
/*                                                                            */
/* Copyright (c) 2021-2026 Rexx Language Association. All rights reserved.    */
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
/*    name:       createPortable.rex
      purpose:    - create zip-archives off an installation
                  - use the same directory layout for all platforms, use Linux structure, i.e.
                        bin      binaries, Windows includes dll
                        lib      Unix: shared objects/dynamic libraries, Windows: link libraries only (rexx.lib, rexxapi.lib)
                        include  include files (*.h)
                        samples  samples
                        doc      pdf-files, if present

      strategy:   - do DESTDIR installation into received temporary directory
                  - create a sibling directory with the name of the archive
                     - copy all files from the installation to the new flat layout
                     - do not expect any specific directory layout, use sysFileTree to
                       locate them
                  - create setupoorexx.{cmd|sh}
                  - copy setupoorexx.rex, testoorexx.rex and readme.txt

       changed:   - 20220130, rgf: ren setup.{*} to setupoorexx.{*}, and rhenv{*} to rxenv{*}
                  - 20220209, rgf: changed "test.rex" to "testoorexx.rex"
                  - 20231113, rgf: changed eCopy for Unix to "cp -RpPf" as suggested by P.O.
                  - 20240609, rgf: changed eCopy for Windows to "copy /y" (overwrite),
                  - 20260208, P.O. Jonsson renaming error in line 237 (now 238)
                  - 20261230, rgf (with Claude): setupoorexx.{cmd|sh} are the same as setup.{cmd|sh} of
                    net-oo-rexx now, can be started from any directory, and may have blanks in
                    their path
                  - 20261230, rgf (with Claude): removed routine "make_readme" and the resource "readme.txt",
                    because the file "readme.txt" was copied over the created one right away

*/

local=.context~package~local     -- get package's local directory
local~leadin="+--->"       -- lead in to ease spotting in sea of output
local~lw    =17            -- width of debug labels
local~bDebug=.true  -- .false


parse arg "-portable_dirname " zipDir " -zip_name " zipName
if .bDebug=.true then say .leadin "zipDir"~left(.lw,".")":" pp(zipDir) "zipName:" pp(zipName)

parse source op_sys +1 1 . . thisPath -- op_sys: W...Windows, L...Linux, D...Darwin (Apple), ...
thisLocation=filespec("location",thisPath)
if .bDebug=.true then
do
   -- say .leadin "op_sys"~left(.lw,".")":" pp(op_sys) "directory():" pp(directory()) "thisLocation:" pp(thisLocation)
   say .leadin "op_sys"~left(.lw,".")":" pp(op_sys)
   say .leadin "scriptLocation"~left(.lw,".")":" pp(thisLocation) "script:" pp(filespec('name',thisPath))
   say .leadin "working directory"~left(.lw,".")":" pp(directory())
end

-- create DateTime instance
dt=.dateTime~new
strDT="ISO" .dateTime~new~utcIsoDate   -- will be used in the generated setup.{cmd|sh} script
strDT=strDT "== UTC "dt~toUtcTime

   -- do a DESTDIR installation into temporary directory
cmdMake="make"
if op_sys="W" then cmdMake="nmake"
cmd=cmdMake "DESTDIR="zipDir "install"
if .bDebug=.true then say .leadin "cmd"~left(.lw,".")":" pp(cmd)
address system cmd      -- do a local install
if .bDebug=.true then say .leadin "RC"~left(.lw,".")":" pp(rc) "(by" cmd")" "generated:" dt

-- define some operating system dependent values
if op_sys='W' then
   eCopy="copy /y"
else  -- Unix
-- v option not available on all platforms, removed 2023-02-15 POJ
-- changed "cp -af" with "cp -RpPf" as suggested by POJ
   eCopy="cp -RpPf"

targetRootDir=zipDir || .rexxinfo~directorySeparator || zipName  -- the archive's exploded root directory
if .bDebug=.true then say .leadin "targetRootDir"~left(.lw,".")":" pp(targetRootDir) "zipDir:" pp(zipDir) "zipName:" pp(zipName)

if op_sys="W" then
   call setupWindowsZipStructure zipDir, zipName, strDT        -- will create targetRootDir
else
   call setupUnixZipStructure zipDir, zipName, op_sys, strDT   -- will create targetRootDir

do file over ("setupoorexx.rex", "testoorexx.rex", "readme.txt")    -- copy support files
   srcFile=thisLocation || file
   address system eCopy quote(srcFile) quote(targetRootdir)
   if .bDebug=.true then say .leadin "... copied"~left(.lw,".")":" pp(file) "to" pp(targetRootDir) "| RC="rc
   if op_sys<>"W" then
      address system "chmod 775" targetRootDir"/"file
end

/* "pretty-print" ;), enclose argument in square brackets */
::routine pp
  return "["arg(1)"]"

/* Windows version: create the portable zip archive's structure, copy the files from the
   installed sibling directory to the proper zip archive's directories.                   */
::routine setupWindowsZipStructure  -- does not expect any specific install layout
   use strict arg zipDir, zipName, strDT

   targetRootDir = zipDir'\'zipName
   call SysMkDir targetRootDir      -- create root directory for zip archive

      -- create setup.cmd script from resource
   .stream~new(targetRootDir"\setupoorexx.cmd")~~open("replace write")                                -
           ~~lineout(.resources~windows_setup_scripts~toString~changeStr("_HERE_DATE_TIME",strDT)) -
           ~~close

      -- create and copy to the "bin" directory, locating the installed directory with SysFileTree()
   call sysFileTree zipDir"\rexx.exe", "files.", "FOS"
   if files.0 = 0 then raise syntax 40.900 array ('cannot find "rexx.exe" in any subdirectory of "'zipDir'"')
   sourceRootDir=filespec("location",files.1) -- note contains trailing "\"
   source        = sourceRootDir'*'
   targetDir     = targetRootDir'\bin'
   call SysMkDir targetDir          -- create bin directory for zip archive
   cmd = "copy" quote(source) targetDir
   if .bDebug=.true then say .leadin "cmd"~left(.lw,".")":" pp(cmd)
   address system cmd

      -- create and copy to the "lib" directory, locating the installed directory with SysFileTree()
   call sysFileTree zipDir"\rexx.lib", "files.", "FOS"
   if files.0 = 0 then raise syntax 40.900 array ('cannot find "rexx.lib" in any subdirectory of "'zipDir'"')
   sourceRootDir=filespec("location",files.1) -- note contains trailing "\"
   source        = sourceRootDir'*.lib'
   targetDir     = targetRootDir'\lib'
   call SysMkDir targetDir          -- create bin directory for zip archive
   cmd = "copy" quote(source) targetDir
   if .bDebug=.true then say .leadin "cmd"~left(.lw,".")":" pp(cmd)
   address system cmd

      -- create and copy to the "include" directory, locating the installed directory with SysFileTree()
   call sysFileTree zipDir"\oorexxapi.h", "files.", "FOS"
   if files.0 = 0 then raise syntax 40.900 array ('cannot find "oorexxapi.h" in any subdirectory of "'zipDir'"')
   sourceRootDir=filespec("location",files.1) -- note contains trailing "\"
   source        = sourceRootDir'*.h'
   targetDir     = targetRootDir'\include'
   call SysMkDir targetDir          -- create bin directory for zip archive
   cmd = "copy" quote(source) targetDir
   if .bDebug=.true then say .leadin "cmd"~left(.lw,".")":" pp(cmd)
   address system cmd

      -- create and copy to the "doc" directory, locating the installed directory with SysFileTree()
   call sysFileTree zipDir"\rexxref.pdf", "files.", "FOS"
   if files.0 = 0 then raise syntax 40.900 array ('cannot find "rexxref.pdf" in any subdirectory of "'zipDir'"')
   sourceRootDir=filespec("location",files.1) -- note contains trailing "\"
   source        = sourceRootDir'*'
   targetDir     = targetRootDir'\doc'
   call SysMkDir targetDir          -- create bin directory for zip archive
   cmd = "copy" quote(source) targetDir
   if .bDebug=.true then say .leadin "cmd"~left(.lw,".")":" pp(cmd)
   address system cmd

      -- create and copy to the "samples" directory, locating the installed directory with SysFileTree()
   call sysFileTree zipDir"\arrayCallback.rex", "files.", "FOS"
   if files.0 = 0 then raise syntax 40.900 array ('cannot find "rexxref.pdf" in any subdirectory of "'zipDir'"')
   sourceRootDir=filespec("location",files.1) -- note contains trailing "\"
   source        = sourceRootDir'*'
   targetDir     = targetRootDir'\samples'
   call SysMkDir targetDir          -- create bin directory for zip archive
   cmd = "xcopy /s" quote(source) targetDir
   if .bDebug=.true then say .leadin "cmd"~left(.lw,".")":" pp(cmd)
   address system cmd


/* Unix version: create the portable zip archive's structure, copy the files from the
   installed sibling directory to the proper zip archive's directories.                   */
::routine setupUnixZipStructure
   use strict arg zipDir, zipName, op_sys, strDT

   -- ad Unix masks: unfortunately SysMkDir uses DECIMAL values for the mask
   --                rather than the standard octal values; "dirMask" uses the familiar
   --                octal notation that will get used with a "chmod" command
   dirMask="775"  -- full rights for owner, group, read+execute for world

   targetRootDir = zipDir'/'zipName

   call SysMkDir targetRootDir            -- create root directory for zip archive
   address system "chmod" dirMask targetRootDir

      -- create setupoorexx.sh script from resource
   scriptFullPath=targetRootDir"/setupoorexx.sh"
   .stream~new(scriptFullPath)~~open("replace write")                                       -
          ~~lineout(.resources~unix_setup_scripts~toString~changeStr("_HERE_DATE_TIME",strDT)) -
          ~~close
   address system "chmod" dirMask scriptFullPath

-- v option not available on all platforms, removed 2023-02-15 POJ
-- changed "cp -af" with "cp -RpPf" as suggested by POJ
   eCopy="cp -RpPf"

      -- create and copy to the "bin" directory, locating the installed directory with SysFileTree()
   call sysFileTree zipDir"/rexx", "files.", "FOS"
   if files.0 = 0 then raise syntax 40.900 array ('cannot find "rexx" in any subdirectory of "'zipDir'"')
   sourceRootDir=filespec("location",files.1) -- note contains trailing "/"
   source        = quote(sourceRootDir)'*'
   targetDir     = targetRootDir'/bin'
   call SysMkDir targetDir          -- create bin directory for zip archive
   address system "chmod" dirMask targetDir
   cmd = eCopy source targetDir
   if .bDebug=.true then say .leadin "cmd"~left(.lw,".")":" pp(cmd)
   address system cmd

      -- create and copy to the "lib" directory, locating the installed directory with SysFileTree()
   if op_sys='D' then   -- Apple's Darwin
      call sysFileTree zipDir"/librexxapi.dylib", "files.", "FOS"
   else
      call sysFileTree zipDir"/librexxapi.so", "files.", "FOS"
   if files.0 = 0 then raise syntax 40.900 array ('cannot find "librexxapi" shared object/dynamic library in any subdirectory of "'zipDir'"')
   sourceRootDir=filespec("location",files.1) -- note contains trailing "/"
   source        = quote(sourceRootDir)'*'
   targetDir     = targetRootDir'/lib'
   call SysMkDir targetDir          -- create bin directory for zip archive
   address system "chmod" dirMask targetDir
   cmd = eCopy source targetDir
   if .bDebug=.true then say .leadin "cmd"~left(.lw,".")":" pp(cmd)
   address system cmd

      -- create and copy to the "include" directory, locating the installed directory with SysFileTree()
   call sysFileTree zipDir"/oorexxapi.h", "files.", "FOS"
   if files.0 = 0 then raise syntax 40.900 array ('cannot find "oorexxapi.h" in any subdirectory of "'zipDir'"')
   sourceRootDir=filespec("location",files.1) -- note contains trailing "/"
   source        = quote(sourceRootDir)'*.h'
   targetDir     = targetRootDir'/include'
   call SysMkDir targetDir          -- create bin directory for zip archive
   address system "chmod" dirMask targetDir
   cmd = eCopy source targetDir
   if .bDebug=.true then say .leadin "cmd"~left(.lw,".")":" pp(cmd)
   address system cmd

      -- create and copy to the "doc" directory, locating the installed directory with SysFileTree()
   call sysFileTree zipDir"/rexxref.pdf", "files.", "FOS"
   if files.0 = 0 then raise syntax 40.900 array ('cannot find "rexxref.pdf" in any subdirectory of "'zipDir'"')
   sourceRootDir=filespec("location",files.1) -- note contains trailing "/"
   source        = quote(sourceRootDir)'*'
   targetDir     = targetRootDir'/doc'
   call SysMkDir targetDir          -- create bin directory for zip archive
   address system "chmod" dirMask targetDir
   cmd = eCopy source targetDir
   if .bDebug=.true then say .leadin "cmd"~left(.lw,".")":" pp(cmd)
   address system cmd

      -- create and copy to the "samples" directory, locating the installed directory with SysFileTree()
   call sysFileTree zipDir"/arrayCallback.rex", "files.", "FOS"
   if files.0 = 0 then raise syntax 40.900 array ('cannot find "rexxref.pdf" in any subdirectory of "'zipDir'"')
   sourceRootDir=filespec("location",files.1) -- note contains trailing "/"
   source        = quote(sourceRootDir)'*'
   targetDir     = targetRootDir'/samples'
   call SysMkDir targetDir          -- create bin directory for zip archive
   address system "chmod" dirMask targetDir
   cmd = eCopy "-R" source targetDir  -- recursively
   if .bDebug=.true then say .leadin "cmd"~left(.lw,".")":" pp(cmd)
   address system cmd

/* Quotes the argument in double quotes (meant for paths that may contain blanks).  */
::routine quote
   return '"' || arg(1)~changestr('"','""') || '"'

/* ============================================================================ */

/* This Windows script will be saved in the zipdir\zipname directory, such that
   it gets zipped up as well and allows the user to temporarily set REXX_HOME,
   PATH, INCLUDE and LIB to the respective subdirectories.
*/
::RESOURCE windows_setup_scripts
@echo off
rem ----------------------------------------------------------------------------
rem
rem Copyright (c) 2021-2026 Rexx Language Association. All rights reserved.
rem
rem This program and the accompanying materials are made available under
rem the terms of the Common Public License v1.0 which accompanies this
rem distribution. A copy is also available at the following address:
rem https://www.oorexx.org/license.html
rem
rem Redistribution and use in source and binary forms, with or
rem without modification, are permitted provided that the following
rem conditions are met:
rem
rem Redistributions of source code must retain the above copyright
rem notice, this list of conditions and the following disclaimer.
rem Redistributions in binary form must reproduce the above copyright
rem notice, this list of conditions and the following disclaimer in
rem the documentation and/or other materials provided with the distribution.
rem
rem Neither the name of Rexx Language Association nor the names
rem of its contributors may be used to endorse or promote products
rem derived from this software without specific prior written permission.
rem
rem THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
rem "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
rem LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS
rem FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
rem OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
rem SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED
rem TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA,
rem OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
rem OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
rem NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
rem SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
rem
rem ----------------------------------------------------------------------------

rem Creates the scripts that make the ooRexx in this directory (and the packages, if any)
rem usable, by running "setupoorexx.rex" (ooRexx) or "setup.rex" (net-oo-rexx).
rem This script is the same for both, and can be started from any directory.

rem generated: _HERE_DATE_TIME

setlocal
set "script=%~dp0setupoorexx.rex"
if not exist "%script%" set "script=%~dp0setup.rex"

rem portable ooRexx, net-oo-rexx, or an installed ooRexx
set "rexx=%~dp0bin\rexx.exe"
if not exist "%rexx%" set "rexx=%~dp0oorexx\bin\rexx.exe"
if not exist "%rexx%" set "rexx=rexx.exe"

echo running "%script%" with "%rexx%" ...
"%rexx%" "%script%"
exit /b %errorlevel%
::END

/* ============================================================================ */

::RESOURCE unix_setup_scripts    -- hashbang and CPL license
#!/bin/sh
# ----------------------------------------------------------------------------
#
# Copyright (c) 2021-2026 Rexx Language Association. All rights reserved.
#
# This program and the accompanying materials are made available under
# the terms of the Common Public License v1.0 which accompanies this
# distribution. A copy is also available at the following address:
# https://www.oorexx.org/license.html
#
# Redistribution and use in source and binary forms, with or
# without modification, are permitted provided that the following
# conditions are met:
#
# Redistributions of source code must retain the above copyright
# notice, this list of conditions and the following disclaimer.
# Redistributions in binary form must reproduce the above copyright
# notice, this list of conditions and the following disclaimer in
# the documentation and/or other materials provided with the distribution.
#
# Neither the name of Rexx Language Association nor the names
# of its contributors may be used to endorse or promote products
# derived from this software without specific prior written permission.
#
# THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
# "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
# LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS
# FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
# OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
# SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED
# TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA,
# OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
# OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
# NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
# SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
#
# ----------------------------------------------------------------------------

# Creates the scripts that make the ooRexx in this directory (and the packages, if any)
# usable, by running "setupoorexx.rex" (ooRexx) or "setup.rex" (net-oo-rexx).
# This script is the same for both, and can be started from any directory.

# generated: _HERE_DATE_TIME

here=`dirname "$0"`
here=`CDPATH= cd "$here" && pwd` || exit 1

script="$here/setupoorexx.rex"
[ -f "$script" ] || script="$here/setup.rex"

if   [ -f "$here/bin/rexx" ]        ; then rexx="$here/bin/rexx"           # portable ooRexx
elif [ -f "$here/oorexx/bin/rexx" ] ; then rexx="$here/oorexx/bin/rexx"    # net-oo-rexx
else rexx=rexx                                                             # installed ooRexx
fi

echo "running \"$script\" with \"$rexx\" ..."
"$rexx" "$script"
::END
