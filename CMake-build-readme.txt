                    Instructions For Using CMake To Build ooRexx
                                  December 5, 2026

The ooRexx project uses CMake to build ooRexx.
There are a number of advantages to using CMake which include support for
multiple platforms (Windows, Linux, macOS, AIX, etc.), a simple build
mechanism, and many others.

One of the big advantages for developers is that CMake is designed to
perform "out of source" builds of the target project. This means that
builds should be performed from a disk location that is NOT in the
project source tree. Using this methodology keeps the project source tree
clean of all build output files and also allows different types of builds
(development, debug, release) to be active at the same time.

To build ooRexx using CMake you should follow these instructions. You can build
ooRexx on multiple platforms (Windows, Linux, macOS etc) using CMake.

0. First get hold of a SVN client. For Windows a SVN client can be found here:

      https://tortoisesvn.net/

   For *nix use your distribution's repository.
   For macOS use homebrew or MacPorts.

1. Download and install CMake. For Windows, Linux and macOS go to
   https://cmake.org/ and download the install file.
   Alternatively, for *nix distribution you can also install CMake from your
   distribution's repository.
   For macOS you can also install CMake using homebrew or MacPorts.
   Do note that for macOS the minimally required cmake version is 3.12.
   For all other platforms the minimally required cmake version is 2.8.12.
   On Windows, CMake must also know your Visual Studio: Visual Studio 2026
   needs CMake 4.2 or later, 2022 needs 3.21, 2019 needs 3.14 and 2017 needs
   3.7.1. The CMake that comes with Visual Studio (the "C++ CMake tools for
   Windows" component of the "Desktop development with C++" workload) is
   recent enough for it.

2. Check out the ooRexx source from the SourceForge SVN repository:

     svn co svn://svn.code.sf.net/p/oorexx/code-0/main/trunk oorexxSVN

3. Now create a subdirectory on your disk that is NOT in the ooRexx source tree
   that you checked out in the previous step. All build files will be placed in
   this location. Preferred is a build dir at the same level as the source dir.
   Then change to that directory: the commands in step 4 must be run from it,
   or the build files will be created in whatever directory you are in.

4. You are now ready to build ooRexx for your platform.
   On Windows, run the commands from a Visual Studio "Native Tools Command
   Prompt" (x64 or x86): a plain command prompt does not have the compiler in
   its environment. Give the source location as an absolute path with its
   drive letter (C:\...).

   Ninja compiles on all cores, so it is the fastest; it comes with the "C++
   CMake tools for Windows" component:

     cmake -G Ninja -DCMAKE_BUILD_TYPE=Release C:\ooRexx\source location
     ninja

   NMake works the same way, but compiles one file at a time:

     cmake -G "NMake Makefiles" C:\ooRexx\source location
     nmake

   Note that after you have used the cmake command to configure a build
   directory, it is only necessary to issue the ninja (or nmake) command from
   the root of the build directory to perform the build.  You should not need
   to issue the cmake command again. A build directory belongs to the generator
   and the Visual Studio it was configured with: to change either, use a new,
   empty build directory.

   The Visual Studio generators work too. They build every configuration into
   the same bin and lib directories; choose the configuration when you build
   (the default is Debug):

     cmake -A x64 C:\ooRexx\source location
     cmake --build . --config Release

   The version above does not build an installer.  If you wish to also build the
   installer, you need to configure your build by specifying the location of the
   built document files:

     cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -DDOC_SOURCE_DIR=C:\doc location C:\source location

   The DOC_SOURCE_DIR directory must have the installed doc .pdf files in that
   location- A recent build version can be downloaded from here:

      https://sourceforge.net/projects/oorexx/files/oorexx-docs/

   Or, if you are not building a real release installer, you can just create
   dummy .pdf files in the source directory for the installer compiler to pick
   up.

   (or -G "NMake Makefiles" instead of -G Ninja). To build the interpreter,
   you still use the ninja (or nmake) command.  Once you have built, you can
   create the installer by issuing, in the same build directory,

     ninja nsis_template_installer

   or nmake nsis_template_installer if you configured it for NMake. The tool
   must be the one the build directory was configured for.

   We do not use the CPack command on Windows.

   On Linux run the following commands to build an rpm:

     # OS_DIST is optional on the following command. It is used to
     # modify the install package name.
     cmake -DBUILD_RPM=1 -DOS_DIST=fedora20 /ooRexx/source/location
     make
     cpack ./

   On Linux run the following commands to build a deb:

     # OS_DIST is optional on the following command. It is used to
     # modify the install package name.
     cmake -DBUILD_DEB=1 -DOS_DIST=ubuntu1404 /ooRexx/source/location
     make
     cpack ./

   After the completion of these commands there should be a bin subdirectory
   created in your current directory. It should contain all the binaries
   and install files (if the build succeeded).

   On macOS run the following commands to build to the default installation
   directory ~/Applications/ooRexx5 (the Applications directory in your home
   folder)

     cmake -G "Unix Makefiles" /ooRexx/source/location
     make clean
     make
     make install

   Thereafter you need to append the path to the executables to your path

     export PATH=~/Applications/ooRexx5/bin:$PATH

   We do not use Cpack for macOS. If you want to create a Drag&Drop dmg
   installer for macOS you will have to add -DBUILD_DMG=1 to the CMake command.
   This will create a commandfile build_macOS_dmg.sh for you in the build dir.
   Run it to create a dmg installer for macOS.

   Note, once you have issued the cmake command, you should not have to
   issue this again for that build directory.  Use nmake or make to build the code,
   and cpack to create the package files or the shell script for macOS.

5. ooRexx can also be built for WebAssembly with Emscripten, to run under
   Node and in web browsers. Install Emscripten 6.0.12 with emsdk
   (https://emscripten.org/docs/getting_started/downloads.html):

     ./emsdk install 6.0.12
     ./emsdk activate 6.0.12
     source ./emsdk_env.sh

   Then configure with emcmake and the initial cache file, which records
   what Emscripten's C library offers and so avoids slow generic Unix
   probes, and build:

     emcmake cmake -C /ooRexx/source/location/cmake/wasm-emscripten-6.0.12-cache.cmake \
         -DCMAKE_BUILD_TYPE=Release -DORX_ENABLE_IPO=OFF /ooRexx/source/location
     cmake --build . --target rexx_exe class_files

   (class_files: the .cls files of the extensions and the support files of
   the samples, which the test suite expects in the bin subdirectory).

   The bin subdirectory then has rexx.js and rexx.wasm, the interpreter,
   rexx.data, the files it finds in its own file system (the image and the
   .cls files it needs), and rexx.img. Under Node (22 or later):

     node bin/rexx.js -e 'say "Hello from" .RexxInfo~platform'

   The same rexx.js runs in a web browser, on a worker: the page must be
   served cross-origin isolated (COOP: same-origin, COEP: require-corp),
   which the threads need.

   The Node command line, a rexx that sees the host's files, environment
   and processes, with rexxc, rxqueue and rxsubcom next to it (launchers
   that run node rexx.js, and .cmd ones for Windows), is a target of its
   own, in the bin-node subdirectory:

     cmake --build . --target rexx_node
     bin-node/rexx program.rex

   The browser runtime, for web pages, is a target of its own too, in the
   bin-web subdirectory: rexx.js, rexx.wasm and rexx.data made to run in a
   Web Worker, with interactive standard input, and the page's API,
   ooRexx.js (with ooRexx-worker.js, see platform/browser/ooRexx.js):

     cmake --build . --target rexx_web

   The test suite's API groups (API/classic, API/oo) need the native
   libraries of testbinaries/, which there is no dlopen to load: the test
   builds link them into the executable, for testing only (never
   installed), in the bin-node-test and bin-web-test subdirectories:

     cmake --build . --target rexx_node_test rexx_web_test
     cd /ooRexx/test/location && /build/location/bin-node-test/rexx testOORexx.rex -R ooRexx/API
