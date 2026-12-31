			Readme_ooRexx5.txt

Copyright (c) 2005-2026, Rexx Language Association. All rights reserved.
Portions Copyright (c) 2004, IBM Corporation. All rights reserved.

===================================================================

Open Object Rexx is an object-oriented scripting language. The language
is designed for both beginners and experienced Rexx programmers.
It is easy to learn and use, and provides an excellent vehicle to enter
the world of object-oriented programming without much effort.

It extends the procedural way of Rexx programming with object-oriented
features that allow you to gradually change your programming style as
you learn more about objects.

For more information on ooRexx, visit https://www.oorexx.org/
For more information on Rexx, visit   https://www.rexxla.org/

===================================================================

How To install ooRexx 5 on macOS as a permanent installation for all users

1. Copy the latest oorexx image (.dmg file) from Sourceforge to the desktop
   or to a folder. The image name will show version and revision such as
   oorexx-5.2.0-13156.macos.arm64.x86_64.dmg. This installer will work on both
   Intel (x86_64) and Apple Silicon M1/M2/M3/M4 etc (arm64) hardware.

2. Mount the image by double clicking on it.

3. Drag oorexx5 to the Applications icon inside the image.

For 10.14 Mojave and before:
4a. Add "export PATH=/Applications/oorexx5/bin:$PATH" to .bash_profile.

For 10.15 Catalina and higher:
4b. Add "export PATH=/Applications/oorexx5/bin:$PATH" to .zshrc
(This is dependent on what shell you are using for default).

4c. For any other user of the same machine do the same on that users account.
    All user accounts on the same machine can refer to the same ooRexx installation
    in /Applications.

5. On at least Mojave and beyond Apple has decided to set a "Quarantine"
extended attribute on files downloaded from the Internet. Check if
this is the case from the terminal (/Applications/Utilities/Terminal.app):

xattr -r /Applications/oorexx5

If you see any "com.apple.quarantine" you need to remove them manually
from the commandline:

xattr -dr com.apple.quarantine /Applications/oorexx5

6. Confirm that the installation is working by entering one of:

rexx -v (display version of Rexx)

rexx (show syntax)

rexx /Applications/ooRexx5/share/ooRexx/samples/rexxcps (benchmark)

7. To uninstall just drag the "App"/folder oorexx5 in /Applications to the
garbage bin and remove the export line from .bash_profile or .zshrc.

NOTE: .bash_profile and .zshrc are invisible files that resides in each users
home folder, to see it press shift command . (dot or period character),
all 3 at the same time.

If you do not have .bash_profile enter touch .bash_profile in a terminal
window to create it. Same for .zshrc if you are using Catalina or later.

PLEASE ALSO NOTE:
ooRexx 5 can be installed anywhere, without any elevated rights, i.e. it is
"sudo free" as long as it is installed where the user has R/W rights. You
can for instance make a folder "Applications" (if not already existing) in
the home folder (~) and drag oorexx5 there. The export line in .bash_profile
or .zshrc should be amended correspondingly.
