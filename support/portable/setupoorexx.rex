#!/usr/bin/env rexx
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
/* purpose:    create two scripts that make the ooRexx in this directory (and the
               packages, if any) usable without installing it

               - this program is the same for ooRexx ("setupoorexx.rex" in the portable
                 zip archives) and for net-oo-rexx ("setup.rex"); only its own name decides
                 how the scripts are named:

                    name of this program   scripts on Windows    scripts on Unix
                    --------------------   ------------------    ---------------
                    setupoorexx.rex        rxenv.cmd             rxenv.sh
                                           setenv2rxenv.cmd      setenv2rxenv.sh
                    setup.rex              run.cmd               run
                                           setenv.cmd            setenv

               - "rxenv" or "run": runs a program (its first argument) with the
                 environment set up for this ooRexx; upon return the environment of the
                 caller is unchanged

               - "setenv2rxenv" or "setenv": changes the environment of the current shell

               - usually started with "setupoorexx.{cmd|sh}" or "setup.{cmd|sh}", which run
                 this program with the ooRexx in this directory

               - which ooRexx gets used? (HOME is the directory of this program)
                 1. HOME/bin/rexx          portable zip archive of ooRexx
                 2. HOME/oorexx/bin/rexx   net-oo-rexx
                 3. otherwise the installed ooRexx that runs this program: this way one can
                    use the packages with an installed ooRexx

               - the scripts contain absolute paths, therefore they can remain in place or
                 may be copied to a directory that is on the PATH; if HOME gets moved, simply
                 run this program again

               - the scripts set the following environment variables:
                 - OOREXX_HOME ....... directory that contains the directories "bin", "lib" and
                                       "include"; installed ooRexx on Windows: the directory
                                       that contains rexx.exe
                 - REXX_HOME ......... directory that contains the program rexx
                 - PORTABLE_OOREXX ... 1, if a portable ooRexx gets used
                 - PORTABLE_HOME ..... HOME
                 - PACKAGES_HOME ..... HOME/packages, if it exists
                 - PATH .............. ooRexx and the packages come first
                 - INCLUDE, LIB (Windows), CPATH (Unix)
                 - LD_LIBRARY_PATH (Unix), DYLD_LIBRARY_PATH (Apple); PREPEND_LIBRARY_PATH has
                   the same value, because Apple deletes DYLD_LIBRARY_PATH whenever one of
                   Apple's programs gets run. In this case prepend it in the command:
                   DYLD_LIBRARY_PATH=$PREPEND_LIBRARY_PATH someProgram
                 - only if packages need Java: CLASSPATH, JAVA_HOME (if not set already),
                   BSF4Rexx_JavaStartupOptions, BSF4Rexx_quiet (if not set already)

   date:    - 2022-01-30, rgf: change rhenv to rxenv
            - 2024-05-05, rgf: add packages to PATH to allow oorexxshell et.al. to be found
            - 2024-05-09, rgf: - honor packages/bsf4oorexx and packages/dbus4oorexx if present
                               - on Windows use "more" instead of "type", on Unix "less" instead
                                 of "cat" to display the created readme file
            - 2024-05-27, rgf: - set JAVA_HOME, if not set but java executable on PATH, give
                                 an informative error message if Java has wrong bitnes
                               - do not force readme.txt to be shown, just point at it for
                                 further information
            - 2024-05-28, rgf: - on Unix fix typo and use '=' to assign value to environment variable
                               - added some informative output to .error in getJavaProperties()
                               - changed the logic to allow to use this script also for installed
                                 ooRexx versions: unzip the packages zip archive and simply run
                                 "setupoorexx.rex"
            - 2024-05-29, rgf: - if an error in the redirected command, create a more informative
                                 error message
                               - remove debug output
            - 2024-05-30, rgf: - added 'export' to rxenv.sh for WLS to work (seems a subshell gets used there)
                               - added environment variable "OOREXX_HOME"
                                 - portable and Unix: the directory in which bin, lib exist
                                 - Windows: the directory the binaries are located in, unless
                                                           portable version
                               - added environment variable "PORTABLE_OOREXX" in case OOREXX_HOME
                                 has a subdirectory named "bin" and on Unix in addition the path
                                 does not start with "/usr"
                               - if using on genuine portable ooRexx, then no packages directory
                                 will be present, hence do not set PACKAGES_HOME (as it would be empty)
                               - tidy up code a little bit
            - 2024-06-01, rgf: - fixing two occasions of .error~errMsg(errMsag) (to .error~say(errMsg)
                               - reduce multiple empty lines
            - 2024-06-11, rgf: - add support for new log4rexx package
            - 2024-06-24, rgf: - adjust to new package structure
                               - add support for netrexx and rexxdebugger packages
                               - some tidying up
            - 2024-07-06, rgf: - rename 'setupoorexx.rex' to 'setup.rex',
                                 'rxenv.{cmd|sh}' to 'run.{cmd|}' and
                                 'setenv2rxenv.{cmd|sh}' to 'setenv.{cmd|}'
            - 2025-02-21, rgf: - add 'wip' package: optional work-in-progress support

            - 2025-04-01/02, rgf: - add PORTABLE_HOME (zipHomeDir)
                               - have "oorexx", "netrexx" and "packages" in PORTABLE_HOME
                               - portable oorexx executable must be in "oorexx/bin"
                               - add individual packages to PATH (LIBPATH):
                                 if individual package has "bin", use it
                                 otherwise the individual package itself
            - 2025-05-03, rgf: - add lib (with asterisk) to CLASSPATH by default
            - 2026-01-07, rgf: - enable native access without warnings for Java >=24
            - 2026-01-14, rgf: - on Unix add _HERE_OOREXX_HOME_ to classpath to allow Java to
                                 locate rexxtry.rex from net-oo-rexx
                               - set BSF4Rexx_quiet=1 as default verbose mode does not help users
            - 2026-01-15, rgf: - only set BSF4Rexx_quiet=1, if not set already
            - 2026-12-30, rgf (with Claude): one program for ooRexx and net-oo-rexx
                               - finds out itself whether ooRexx is in "bin" or in "oorexx/bin"
                               - name of this program determines the names of the scripts
                               - pass on all arguments unchanged: more than eight, with blanks,
                                 empty ones, with "=" (Windows)
                               - Windows: pass on the return code (cmd /c, PowerShell)
                               - Unix: directories may have blanks in their names; no "==" in
                                 tests (unknown to dash, NetBSD's sh; stops zsh); no empty
                                 entries in library path, CPATH and CLASSPATH (they stand for
                                 the current directory)
                               - Windows: directories may have umlauts, "&" or "%" in their names;
                                 the "lib" directories of all packages are on the PATH, because
                                 Windows looks for DLLs there
                               - Unix, installed ooRexx: OOREXX_HOME is the directory above "bin"
                               - portable ooRexx: REXX_HOME always belongs to it, even if it is set
                                 already for another ooRexx
                               - packages are sorted by name, so the PATH is the same everywhere
                               - no messages about Java, if there is no package that needs it; a
                                 JAVA_HOME that is set when a script gets run counts
*/

.context~package~local~bDebug=.false      -- .true will cause some debug info to be shown

parse source op_sys +1 . . thisPgm        -- op_sys: "W"indows, "L"inux, "D"arwin (Apple), ...
homeDir =.file~new(thisPgm)~absoluteFile~parentFile~absolutePath
thisName=filespec("name", thisPgm)

cfg=.directory~new                        -- everything that is needed for creating the scripts
cfg~op_sys  =op_sys
cfg~homeDir =homeDir
cfg~dateTime=.dateTime~new~string
call locateOORexx cfg                     -- which ooRexx, where are its directories
call locatePackages cfg                   -- packages: PATH, library path, CLASSPATH
call locateJava cfg                       -- Java, if a package needs it

   -- names of the scripts to create
if thisName~caselessEquals("setupoorexx.rex") then
do
   names=("rxenv", "setenv2rxenv")
   extension=(op_sys="W")~?(".cmd", ".sh")
end
else
do
   names=("run", "setenv")
   extension=(op_sys="W")~?(".cmd", "")
end

say "creating scripts for the ooRexx in" pp(cfg~rexxDir) "..."
failed=.false
do counter i kind over ("run", "setenv")  -- note: also used for the names of the resources!
   fullName=homeDir || .file~separator || names[i] || extension
   say "   creating" pp(names[i] || extension) "..."
   if makeScript(cfg, kind, fullName)=.false then failed=.true
end
if failed then exit 1
say "   .... see" pp('readme.txt') "for more information"
say "done."
exit 0


/** Determines the ooRexx to use and where its directories are. Sets the entries
*   rexxDir (directory with the program rexx), oorexxHome, isPortable, and bin, lib and
*   include as they get used in the scripts.
*/
::routine locateOORexx
  use strict arg cfg
  sep     =.file~separator
  rexxName=(cfg~op_sys="W")~?("rexx.exe", "rexx")
  ooHome  =(cfg~op_sys="W")~?("%OOREXX_HOME%", "$OOREXX_HOME")

  do candidate over (cfg~homeDir, cfg~homeDir || sep"oorexx")  -- ooRexx zip archive, net-oo-rexx
     if SysFileExists(candidate || sep"bin"sep || rexxName) then
     do
        cfg~oorexxHome=candidate
        cfg~rexxDir   =candidate || sep"bin"
        cfg~isPortable=(cfg~op_sys="W") | (candidate~startsWith("/usr/") | candidate="/usr")=.false
        cfg~bin       =ooHome || sep"bin"
        cfg~lib       =ooHome || sep"lib"
        cfg~include   =ooHome || sep"include"
        return
     end
  end

     -- not portable: use the ooRexx that runs this program
  rexxDir       =.rexxInfo~executable~parentFile~absolutePath
  cfg~isPortable=.false
  cfg~rexxDir   =rexxDir
  if cfg~op_sys="W" then             -- Windows: everything in one directory, "api" below it
  do
     cfg~oorexxHome=rexxDir
     cfg~bin       =ooHome
     cfg~lib       =ooHome"\api"
     cfg~include   =ooHome"\api"
     return
  end

  if filespec("name", rexxDir)="bin" then
  do
     cfg~oorexxHome=.file~new(rexxDir)~parentFile~absolutePath   -- e.g. /usr/local
     cfg~bin       =ooHome"/bin"
  end
  else
  do
     cfg~oorexxHome=rexxDir
     cfg~bin       =ooHome
  end
  cfg~include=ooHome"/include"
  libDir=.rexxInfo~libraryPath~string~strip("T", "/")            -- e.g. /usr/local/lib
  if libDir~startsWith(cfg~oorexxHome"/") then
     cfg~lib=ooHome || libDir~substr(cfg~oorexxHome~length+1)
  else
     cfg~lib=literal(cfg~op_sys, libDir)
  return


/** Looks for the directories "packages" and "netrexx" and determines what they add to
*   PATH, to the library path (Unix) or LIB (Windows), and to CLASSPATH. Sets the entries
*   packagesHome ("" if there are no packages), path, libraryPath, classPath (arrays with
*   directories as they get used in the scripts) and hasBSF4ooRexx.
*
*   Each directory in "packages" is a package:
*      - its directory "bin" is added to PATH, without "bin" the package itself
*      - its directory "lib" is added to the library path, on Windows to PATH, because Windows
*        looks for DLLs there; and with an asterisk to CLASSPATH (jar files)
*      - "wip" (work in progress) may be filled later, so "bin" and "lib" are always added
*/
::routine locatePackages
  use strict arg cfg
  sep          =.file~separator
  isWindows    =(cfg~op_sys="W")
  path         =.array~new
  libraryPath  =.array~new
  classPath    =.array~new
  pkgDir       =cfg~homeDir || sep"packages"

  cfg~path         =path
  cfg~libraryPath  =libraryPath
  cfg~classPath    =classPath
  cfg~packagesHome =""
  cfg~hasBSF4ooRexx=.false
  if SysFileExists(pkgDir)=.false then return      -- no packages directory
  cfg~packagesHome=pkgDir

  packagesHome=isWindows~?("%PACKAGES_HOME%","$PACKAGES_HOME")
  portableHome=isWindows~?("%PORTABLE_HOME%","$PORTABLE_HOME")
  userHome    =isWindows~?("%USERPROFILE%"  ,"$HOME")

  path~append(packagesHome)                        -- PATH starts with packagesHome (for JLF)

  if SysFileExists(cfg~homeDir || sep"netrexx") then
  do
     path~append(portableHome || sep"netrexx"sep"bin")
     classPath~append(portableHome || sep"netrexx"sep"lib"sep"NetRexxF.jar")  -- "F"ull contains compiler
  end

  call SysFileTree pkgDir || sep"*", "dirs.", "DO" -- get all packages
  packages=.array~new
  do i=1 to dirs.0
     packages~append(filespec("name", dirs.i))
  end
  do name over packages~sortWith(.CaselessComparator~new)
     fullDir=pkgDir       || sep || name           -- for looking into the package
     dir    =packagesHome || sep || literal(cfg~op_sys, name)       -- for the scripts
     isWip  =(name="wip")

     if isWip | SysFileExists(fullDir || sep"bin") then path~append(dir || sep"bin")
                                                   else path~append(dir)

     if isWip | SysFileExists(fullDir || sep"lib") then
     do
        libraryPath~append(dir || sep"lib")
        if isWindows then path~append(dir || sep"lib")
        classPath~append(dir || sep"lib"sep"*")    -- jar files are in the same directory
     end

     if name="bsf4oorexx" then
     do
        cfg~hasBSF4ooRexx=.true
        classPath~append(".")
        classPath~append(userHome || sep"BSF4ooRexx"sep"lib"sep"*")
     end
  end
  return


/** Uses <code>JavaInfo4BSF4RexxInstallation.class</code> from BSF4ooRexx to find out about
*   Java. Sets the entries javaHome ("" if it is not known, if JAVA_HOME is set already, or
*   if Java has another bitness than ooRexx) and javaVersion ("" if not known).
*/
::routine locateJava
  use strict arg cfg
  cfg~javaHome   =""
  cfg~javaVersion=""
  if cfg~packagesHome="" then return

  call SysFileTree cfg~packagesHome || .file~separator"JavaInfo4BSF4RexxInstallation.class", "file.", "FOS"
  if file.0=0 then return                          -- no BSF4ooRexx, nobody needs to know
  classDir=.file~new(file.1)~parentFile~absolutePath

  javaHome=value("JAVA_HOME",,"ENVIRONMENT")~strip~strip("B", '"')
  if javaHome="" then java="java"                  -- use the one on the PATH
                 else java=javaHome~strip("T", .file~separator) || .file~separator"bin".file~separator"java"

  trace off                                        -- do not show the command, if it fails
  signal on syntax                                 -- java cannot be run at all
  lines =.array~new
  errors=.array~new
  address system quoteArg(cfg~op_sys, java) "-cp" quoteArg(cfg~op_sys, classDir) "JavaInfo4BSF4RexxInstallation" -
     with output using (lines) error using (errors)
  if rc<>0 then signal syntax

  st=.stringTable~new                              -- Java system properties, name=[value]
  do line over lines
     parse var line name '=[' content
     st[name]=content~strip("T", "]")
  end
  if .bDebug=.true then .error~say(.context~name":" "java="pp(java) "java.home="pp(st["java.home"]))

  if st["sun.arch.data.model"]<>.rexxInfo~architecture then
  do
     .error~say("Java bitness" pp(st["sun.arch.data.model"]) "does not match ooRexx architecture" -
                pp(.rexxInfo~architecture)", cannot set JAVA_HOME")
     return
  end
  if javaHome="" then cfg~javaHome=st["java.home"]
  if st["java.vm.specification.version"]<>.nil then cfg~javaVersion=st["java.vm.specification.version"]
  return

syntax:
  .error~say("Java could not be run with" pp(java)", please check JAVA_HOME and PATH")
  return


/** Creates one script from its resource, returns .false if it could not be written. */
::routine makeScript
  use strict arg cfg, kind, fullName
  op_sys   =cfg~op_sys
  isWindows=(op_sys="W")
  isSetenv =(kind="setenv")
  system   =isWindows~?("windows", "unix")
  pathSep  =.file~pathSeparator

     -- entries for PATH etc.: each one is followed by a separator
  path=listOf(cfg~path, pathSep)
  lib =listOf(cfg~libraryPath, pathSep)

     -- lines that are only needed with a portable ooRexx or with packages
  portable=""
  if cfg~isPortable then portable=assign(op_sys, "PORTABLE_OOREXX", "1")
  packages=""
  if cfg~packagesHome<>"" then packages=assign(op_sys, "PACKAGES_HOME", literal(op_sys, cfg~packagesHome))

  s=.stream~new(fullName)
  if s~open("write replace")<>"READY:" then
  do
     .error~say("could not write" pp(fullName))
     return .false
  end

  eol =.rexxInfo~endOfLine
  code=.resources~entry(system"_leadin")~toString("L", eol) || eol || -
       .resources~entry(system"_"kind)~toString("L", eol)

  code=code~changeStr("_HERE_DATETIME_"       , cfg~dateTime)                         -
           ~changeStr("_HERE_SCRIPTNAME_"     , filespec("name", fullName))           -
           ~changeStr("_HERE_BIN_"            , cfg~bin)                              -
           ~changeStr("_HERE_LIB_"            , cfg~lib)                              -
           ~changeStr("_HERE_INCLUDE_"        , cfg~include)                          -
           ~changeStr("_HERE_PACKAGES_PATH_"  , path)                                 -
           ~changeStr("_HERE_PACKAGES_LIB_"   , lib)                                  -
           ~changeStr("_HERE_PORTABLE_OOREXX_", portable)                             -
           ~changeStr("_HERE_PACKAGES_HOME_"  , packages)                             -
           ~changeStr("_HERE_JAVA_"           , javaLines(cfg, isSetenv))             -
           ~changeStr("_HERE_LIBRARY_PATH_"   , (op_sys="D")~?("DYLD_LIBRARY_PATH", "LD_LIBRARY_PATH")) -
           ~changeStr("_HERE_REXX_HOME_"      , literal(op_sys, rexxHome(cfg)))       -
           ~changeStr("_HERE_OOREXX_HOME_"    , literal(op_sys, cfg~oorexxHome))      -
           ~changeStr("_HERE_PORTABLE_HOME_"  , literal(op_sys, cfg~homeDir))

  do while code~pos(eol~copies(3))>0               -- reduce multiple empty lines
     code=code~changeStr(eol~copies(3), eol~copies(2))
  end
  if isWindows then code=toConsole(code)
  s~charOut(code || eol)
  s~close
  if isWindows=.false then                         -- Unix: make it executable
     address system "chmod 775" quoteArg(op_sys, fullName)
  return .true


/** The value for REXX_HOME: a portable ooRexx always sets its own, otherwise a REXX_HOME that
*   exists already (e.g. from the installation on Windows) is kept.
*/
::routine rexxHome
  use strict arg cfg
  if cfg~isPortable=.false then
  do
     existing=value("REXX_HOME",,"ENVIRONMENT")
     if existing<>"" then return existing
  end
  return cfg~rexxDir


/** Returns the lines for CLASSPATH, JAVA_HOME and BSF4ooRexx, "" if no package needs Java. */
::routine javaLines
  use strict arg cfg, isSetenv
  if cfg~classPath~items=0 then return ""
  op_sys   =cfg~op_sys
  isWindows=(op_sys="W")
  lines    =.array~new
  names    =.array~new                             -- variables that "setenv" shows

  if cfg~javaHome<>"" then
  do
     lines~append("_HERE_REM_ a JAVA_HOME that is set already counts")
     lines~append(assignDefault(op_sys, "JAVA_HOME", literal(op_sys, cfg~javaHome)))
     names~append("JAVA_HOME")
  end

  entries=cfg~classPath~makeString("L", .file~pathSeparator)
  if isWindows then lines~append(assign(op_sys, "CLASSPATH", entries";%CLASSPATH%"))
               else lines~append(assign(op_sys, "CLASSPATH", entries"${CLASSPATH:+:$CLASSPATH}"))
  names~append("CLASSPATH")

     -- UTF-8 has become the default encoding of Java, let earlier versions behave the same
  options="-Dsun.jnu.encoding=UTF-8 -Dfile.encoding=UTF-8"
  if cfg~javaVersion<>"", cfg~javaVersion>=24 then -- no warnings about native access
     options=options "--enable-native-access=ALL-UNNAMED"
  existing=value("BSF4Rexx_JavaStartupOptions",,"ENVIRONMENT")
  do option over options~makeArray(" ")
     if existing~wordPos(option)=0 then existing=option existing    -- honor existing options
  end
  lines~append(assign(op_sys, "BSF4Rexx_JavaStartupOptions", literal(op_sys, existing~strip)))
  names~append("BSF4Rexx_JavaStartupOptions")

  if cfg~hasBSF4ooRexx then
  do
     lines~append("_HERE_REM_ default to quiet, if not set already")
     lines~append(assignDefault(op_sys, "BSF4Rexx_quiet", "1"))
     names~append("BSF4Rexx_quiet")
  end

  if isSetenv then do name over names
     lines~append(show(op_sys, name))
  end
  return lines~makeString("L", .rexxInfo~endOfLine)~changeStr("_HERE_REM_", isWindows~?("@rem", "#"))


/** Returns the entries of an array, each one followed by the separator. */
::routine listOf
  use strict arg entries, separator
  if entries~items=0 then return ""
  return entries~makeString("L", separator) || separator

/** Returns the line that sets an environment variable. Everything is quoted: this allows for
*   blanks, "&", etc. The value may refer to other environment variables.
*/
::routine assign
  use strict arg op_sys, name, content
  if op_sys="W" then return 'set "'name'='content'"'
  return 'export' name'="'content'"'

/** Returns the line that sets an environment variable, unless it is set already. */
::routine assignDefault
  use strict arg op_sys, name, content
  if op_sys="W" then return 'if not defined' name 'set "'name'='content'"'
  return 'export' name'="${'name':-'content'}"'

/** Returns the line that shows an environment variable. */
::routine show
  use strict arg op_sys, name
  if op_sys="W" then return 'set' name             -- shows name=value
  return 'echo "'name'=$'name'"'

/** Text that must arrive unchanged within double quotes: escape characters with a meaning. */
::routine literal
  use strict arg op_sys, text
  text=text~string
  if op_sys="W" then return text~changeStr("%", "%%")
  return text~changeStr("\", "\\")~changeStr('"', '\"')~changeStr("$", "\$")~changeStr("`", "\`")

/** Quotes an argument for a command. */
::routine quoteArg
  use strict arg op_sys, text
  if op_sys="W" then return '"' || text || '"'
  return '"' || literal(op_sys, text) || '"'

/** Windows: cmd.exe reads a script with the code page of the console, which is not the one that
*   ooRexx uses for file names. Without translation umlauts etc. in directories do not work.
*/
::routine toConsole
  use strict arg text
  if text~verify(xrange("00"x, "7F"x))=0 then return text          -- only ASCII
  if SysToUnicode(text, "ACP", , "wide.")<>0 then return text
  if SysFromUnicode(wide.!text, "OEMCP", , , "oem.")<>0 then return text
  return oem.!text

::routine pp         -- "pretty print": enclose in square brackets
  return '[' || arg(1) || ']'


/* ============================================================================ */

::RESOURCE windows_run
@rem created: _HERE_DATETIME_
@rem purpose: run a program such that ooRexx from "%OOREXX_HOME%" gets used
@rem example: _HERE_SCRIPTNAME_ rexx somePgm.rex someargs
setlocal
set "REXX_HOME=_HERE_REXX_HOME_"
set "OOREXX_HOME=_HERE_OOREXX_HOME_"
_HERE_PORTABLE_OOREXX_
set "PORTABLE_HOME=_HERE_PORTABLE_HOME_"
_HERE_PACKAGES_HOME_

_HERE_JAVA_

set "PATH=_HERE_BIN_;_HERE_PACKAGES_PATH_%PATH%"
set "LIB=_HERE_LIB_;_HERE_PACKAGES_LIB_%LIB%"
set "INCLUDE=_HERE_INCLUDE_;%INCLUDE%"

@rem all arguments, unchanged: the program to run, followed by its arguments
%*
@rem return its return code
exit /b %errorlevel%
::END

::RESOURCE windows_setenv
@rem created: _HERE_DATETIME_
@rem purpose: set the environment such that ooRexx from "%OOREXX_HOME%" gets used

echo %~nx0: setting environment variables REXX_HOME, OOREXX_HOME, PATH, INCLUDE, LIB
set "REXX_HOME=_HERE_REXX_HOME_"
set REXX_HOME
set "OOREXX_HOME=_HERE_OOREXX_HOME_"
set OOREXX_HOME
_HERE_PORTABLE_OOREXX_
set "PORTABLE_HOME=_HERE_PORTABLE_HOME_"
_HERE_PACKAGES_HOME_

_HERE_JAVA_

set "PATH=_HERE_BIN_;_HERE_PACKAGES_PATH_%PATH%"
echo PATH .. now points first to "%OOREXX_HOME%"

set "INCLUDE=_HERE_INCLUDE_;%INCLUDE%"
echo INCLUDE now points first to "%OOREXX_HOME%"

set "LIB=_HERE_LIB_;_HERE_PACKAGES_LIB_%LIB%"
echo LIB ... now points first to "%OOREXX_HOME%"

echo done.
::END

::RESOURCE unix_run
# created: _HERE_DATETIME_
# purpose: run a program such that ooRexx from "$OOREXX_HOME" gets used
# example: _HERE_SCRIPTNAME_ rexx somePgm.rex someargs
export REXX_HOME="_HERE_REXX_HOME_"
export OOREXX_HOME="_HERE_OOREXX_HOME_"
_HERE_PORTABLE_OOREXX_
export PORTABLE_HOME="_HERE_PORTABLE_HOME_"
_HERE_PACKAGES_HOME_

_HERE_JAVA_

export PATH="_HERE_BIN_:_HERE_PACKAGES_PATH_$PATH"
export CPATH="_HERE_INCLUDE_${CPATH:+:$CPATH}"
export PREPEND_LIBRARY_PATH="_HERE_LIB_:_HERE_PACKAGES_LIB__HERE_PACKAGES_PATH__HERE_BIN_${_HERE_LIBRARY_PATH_:+:$_HERE_LIBRARY_PATH_}"
export _HERE_LIBRARY_PATH_="$PREPEND_LIBRARY_PATH"

# all arguments, unchanged: the program to run, followed by its arguments
"$@"
::END

::RESOURCE unix_setenv
# created: _HERE_DATETIME_
# purpose: set the environment such that ooRexx from "$OOREXX_HOME" gets used
# example: source ./_HERE_SCRIPTNAME_

echo "_HERE_SCRIPTNAME_: setting environment variables REXX_HOME, OOREXX_HOME, PATH, CPATH, _HERE_LIBRARY_PATH_"
export REXX_HOME="_HERE_REXX_HOME_"
echo "REXX_HOME=$REXX_HOME"
export OOREXX_HOME="_HERE_OOREXX_HOME_"
echo "OOREXX_HOME=$OOREXX_HOME"
_HERE_PORTABLE_OOREXX_
export PORTABLE_HOME="_HERE_PORTABLE_HOME_"
_HERE_PACKAGES_HOME_

_HERE_JAVA_

export PATH="_HERE_BIN_:_HERE_PACKAGES_PATH_$PATH"
echo "PATH now points first to \"_HERE_BIN_\""

export CPATH="_HERE_INCLUDE_${CPATH:+:$CPATH}"
echo "CPATH now points first to \"_HERE_INCLUDE_\""

# PREPEND_LIBRARY_PATH: Apple may delete DYLD_LIBRARY_PATH in a new shell (due to SIP), then
# it can be assigned again
export PREPEND_LIBRARY_PATH="_HERE_LIB_:_HERE_PACKAGES_LIB__HERE_PACKAGES_PATH__HERE_BIN_${_HERE_LIBRARY_PATH_:+:$_HERE_LIBRARY_PATH_}"
export _HERE_LIBRARY_PATH_="$PREPEND_LIBRARY_PATH"
echo "_HERE_LIBRARY_PATH_ now points first to \"_HERE_LIB_\""

echo "done."
::END


::RESOURCE windows_leadin     -- CPL license
@echo off
@rem ----------------------------------------------------------------------------
@rem
@rem Copyright (c) 2021-2026 Rexx Language Association. All rights reserved.
@rem
@rem This program and the accompanying materials are made available under
@rem the terms of the Common Public License v1.0 which accompanies this
@rem distribution. A copy is also available at the following address:
@rem https://www.oorexx.org/license.html
@rem
@rem Redistribution and use in source and binary forms, with or
@rem without modification, are permitted provided that the following
@rem conditions are met:
@rem
@rem Redistributions of source code must retain the above copyright
@rem notice, this list of conditions and the following disclaimer.
@rem Redistributions in binary form must reproduce the above copyright
@rem notice, this list of conditions and the following disclaimer in
@rem the documentation and/or other materials provided with the distribution.
@rem
@rem Neither the name of Rexx Language Association nor the names
@rem of its contributors may be used to endorse or promote products
@rem derived from this software without specific prior written permission.
@rem
@rem THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
@rem "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
@rem LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS
@rem FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
@rem OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
@rem SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED
@rem TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA,
@rem OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
@rem OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
@rem NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
@rem SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
@rem
@rem ----------------------------------------------------------------------------

::END

::RESOURCE unix_leadin        -- hashbang and CPL license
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

::END

