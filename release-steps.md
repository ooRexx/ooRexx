2022-12-15, Release Steps for ooRexx 5.0.0 as a role model
2025-04-29, Updated for 5.2.0 release
2025-05-01/03, Updated for 5.2.0 release
2026-03-14, Updated for 5.2.0 release
2026-04-18, Updated for 5.3.0 release
2026-04-19, Adding information on Jenkins
2026-12-20, Versions corrected for the 5.3.0 release (next trunk: 5.4.0, bug fixes: 5.3.1)
===

Step 1.
-------
- create a branch for `5.3.0` using current trunk (if no show stopper errors occur
  running the ooRexx testsuite) for
      `main/trunk` to `main/branches` and
      `test/trunk` to `test/branches`,
      not yet for the docs (see below)

  here the svn command for code and test (replace "userId" with yours)

      svn copy --parents --username=userId svn+ssh://orexx@svn.code.sf.net/p/oorexx/code-0/main/trunk svn+ssh://orexx@svn.code.sf.net/p/oorexx/code-0/main/branches/5.3.0/trunk  -m "Creating code branch 5.3.0 to prepare release."
      svn copy --parents --username=userId svn+ssh://orexx@svn.code.sf.net/p/oorexx/code-0/test/trunk svn+ssh://orexx@svn.code.sf.net/p/oorexx/code-0/test/branches/5.3.0/trunk -m "Creating test branch 5.3.0 to prepare release."

  alternative (locally from oorexx/code-0 directory):

      svn mkdir main/branches/5.3.0
      svn copy main/trunk main/branches/5.3.0
      svn ci -m "Creating code branch 5.3.0 to prepare release."

      svn mkdir test/branches/5.3.0
      svn copy test/trunk test/branches/5.3.0
      svn ci -m "Creating test branch 5.3.0 to prepare release."


- *before* creating the docs `docs/branches/5.3.0/trunk`, the necessary steps:

  - make sure all authors who have committed in the meantime are listed in their appropriate
    `${book}/en-US/Author_Group.xml`; to detect one can use `tools/listAuthorsAsOfLate.rex`

  - make sure that `${book}/revision_info.txt` has the latest revision information
    of real updates to `${book}/en-US/*.xml` files; one approach to update that file
    is to first delete it, then run `updateEntityValues.rex -y 2026 -e "2026.03.14" -r 99999 ..`
    which will recreate `${book}/revision_info.txt`

  - make sure that all copyright texts are updated (you can use `tools/updateCopyright.rex`)

  - *NOTE:* copyright of `main/branches/5.3.0/trunk/ReleaseNotes` needs to be adjusted as well!

- create the docs branch for `5.3.0` using current `docs/trunk` to `docs/branches/5.3.0/trunk`

  here the svn command for code, documentation and test (replace "userId" with yours)

      svn copy --parents --username=userId svn+ssh://orexx@svn.code.sf.net/p/oorexx/code-0/docs/trunk svn+ssh://orexx@svn.code.sf.net/p/oorexx/code-0/docs/branches/5.3.0/trunk -m "Creating docs branch 5.3.0 to prepare release."

  alternative (locally from oorexx/code-0 directory):

      svn mkdir docs/branches/5.3.0
      svn copy docs/trunk docs/branches/5.3.0
      svn ci -m "Creating docs branch 5.3.0 to prepare release."

- adjust release information:

  - update `main/branches/5.3.0/trunk/NOTICE` (a text file) to reflect the current copyright year

  - update `main/branches/5.3.0/trunk/CHANGES` (a text file) to document all changes from the last release for

       - Bugs
       - Feature-requests
       - Documentation
       - Patches

    1) all items with the status `accepted` need to be checked to see whether they
       have been worked on such that they can be changed to `pending`.
       `accepted` generally means code changes have been made, so these should be
       included in the changes.

       A decision needs to be made on whether the incomplete portions of the item
       (generally doc or test work) need to be completed prior to the release.

    2) all items with the status `pending` and `accepted` get included in `CHANGES`
       (the text file located in trunk), the script

       `main/trunk/support/sourceForge/processedTickets.rex`

       queries the four categories on SourceForge and creates the text for the entries
       to be added to `CHANGES`

       *Note:* once the release branches exist, trunk is the next version, and tickets
       fixed there only are `pending` too, with the `Milestone` of that version (here:
       `5.4.0`). They do not belong to this release: the script leaves them out, and
       so do the queries in 3). Change `nextMilestone` in the script for each release.

- At this stage it is time to switch the Jenkins build system to start building the
  release candidate. This is done with a script "Modifybuildjobs.rex" that modifies
  the xml templates defining all Jenkins jobs on the Jenkins Controller. A detailed
  step-by-step explanation

    "Necessary steps to perform when making a new release for ooRexx"

  is found in the SVN tree at

    "oorexx/code-0/HEAD/tree/build-utilities/trunk/common/release/"

  These steps are performed during the first phase

- create the following directories in files area on Sourceforge:
    oorexx/files/5.3.0_Release_Candidate        ... to receive the tested builds from branches/5.3.0/trunk
    oorexx/oorexx-docs/5.3.0_Release_Candidate  ... to receive the new documentation from docs/branches/5.3.0/trunk

  When the steps in the first phase (building the release candidate) have been performed
  the release  candidate and the documentation should be available on sourceforge.
  Then continue here.

    3) change all tickets with the status `pending` and `accepted` with no pending work items
       to `closed` using `bulk-edit` (categories: Bugs, Feature-requests, Documentation, Patches):

       - for each ticket category choose `Searches` in the left column towards the bottom

       - search/query for `pending` tickets, enter the following value in the search field:

         * category: Bugs, Feature-requests

               (status:pending or (status:accepted AND _pending_work_items:none)) AND !_milestone:5.4.0

         * category: Documentation, Patches

               (status:pending or status:accepted) AND !_milestone:5.4.0

         `!_milestone:5.4.0` leaves out the tickets that are fixed in trunk only, for the
         next version

       - if there are more than 25 hits, choose the maximum of 250

       - in the upper right hand corner choose `bulk-edit`

         - change status to `closed`

         - click the check box in the title underneath to select all tickets

         - click `Save`

     - repeat, if more than 250 hits

    4) a `Milestone` `5.4.0` and `5.3.1` (for potential bug fix releases) needs to be
       created, here the steps needed for `Bugs`:

       - pick `Administration`

       - click on the lock icon in the upper hand corner

       - click on the `Tickets` menu and then on the changed config "icon"
         left of the text `Bugs`

       - choose `Field Management`

       - add `5.4.0` and `5.3.1` to `Milestones` which represents ooRexx
         version numbers offered when new bugs get created; to take effect
         one needs to press the `Save` button underneath the visual frame

         *Note:* this option page would allow to delete Milestones (e.g. if no
             no tickets registered) and to declare Milestones to be "completed"
             by checking the respective box; deleted and completed Milestones
             will cause them to not be shown in the "Groups" frame on the left
             hand side.

Step 2.
-------
- update the ooRexx version related information in main/trunk to `5.4.0`

  cf. <https://sourceforge.net/p/oorexx/code-0/12539/#diff-1> changes to:

      main/trunk/CMakeLists.txt   -- update the release version information to the next release.
                section:
                        # The version of ooRexx to make
                        set (ORX_API_LEVEL 4)
                        set (ORX_MAJOR 5)
                        set (ORX_MINOR 4)
                        set (ORX_MOD_LVL 0)
                        set (ORX_BLD_LVL 0)

      main/trunk/platform/windows/rexx32.exe.manifest
      main/trunk/platform/windows/rexx64.exe.manifest

      main/trunk/api/oorexxapi.h  -- Add a new version identifier define for the new release.

      platform/unix/rexx.1
      platform/unix/rexxc.1
      platform/unix/rxqueue.1
      platform/unix/rxsubcom.1

- At this stage it is time to switch the Jenkins build system to start building the
  next beta version. This is done using the same script "Modifybuildjobs.rex" with different
  settings. Reference is now made to the 2nd phase of the document

    "Necessary steps to perform when making a new release for ooRexx"

  These steps are performed during that phase

- create the following directories in files area on Sourceforge:

      oorexx/files/5.4.0beta        ... to receive the new builds from trunk
      oorexx/oorexx-docs/5.4.0beta  ... to receive the new documentation from trunk

- DO NOT modify the Jenkins build jobs manually during the build process!
- Read the document referred to above for details

- When that is complete and all artifacts have been uploaded continue here


Step 3.
-------
- do the release:

  - rename the folders from `5.3.0_Release_Candidate` to `5.3.0`

  - Update the SourceForge default download links to point to the new releases

  - announce the new release on the ooRexx related e-mail lists,
    RexxLA e-mail list, BSF4ooRexx related e-mail lists, Open Object Rexx Facebook page,
    comp.lang.rexx

    - ask the reader to forward the announcement to related e-mail lists
      they participate (like the various IBM e-mail lists, other related
      open-source e-mail lists and projects)

  - add a release entry in the SourceForge project's "News" section using
    the link: <https://sourceforge.net/p/oorexx/news/>

  - use "svn move" to move `main/branches/5.3.0` to `main/releases/5.3.0`,
  - do the same for the documentation `docs/branches/5.3.0` to `docs/releases/5.3.0`
  - and tests `test/branches/5.3.0` to `test/releases/5.3.0`

        svn move --username=userId svn+ssh://orexx@svn.code.sf.net/p/oorexx/code-0/main/branches/5.3.0 svn+ssh://orexx@svn.code.sf.net/p/oorexx/code-0/main/releases/5.3.0 -m "Creating main/releases/5.3.0 to conclude release process."
        svn move --username=userId svn+ssh://orexx@svn.code.sf.net/p/oorexx/code-0/docs/branches/5.3.0 svn+ssh://orexx@svn.code.sf.net/p/oorexx/code-0/docs/releases/5.3.0 -m "Creating docs/releases/5.3.0 to conclude release process."
        svn move --username=userId svn+ssh://orexx@svn.code.sf.net/p/oorexx/code-0/test/branches/5.3.0 svn+ssh://orexx@svn.code.sf.net/p/oorexx/code-0/test/releases/5.3.0 -m "Creating test/releases/5.3.0 to conclude release process."

    alternatively (locally from oorexx/code-0 directory):

        svn mkdir docs/releases/5.3.0
        svn move  docs/branches/5.3.0/trunk docs/releases/5.3.0/trunk
        svn rm    docs/branches/5.3.0

        svn mkdir main/releases/5.3.0
        svn move  main/branches/5.3.0/trunk main/releases/5.3.0/trunk
        svn rm    main/branches/5.3.0

        svn mkdir test/releases/5.3.0
        svn move  test/branches/5.3.0/trunk test/releases/5.3.0/trunk
        svn rm    test/branches/5.3.0

        svn ci -m "Creating main/releases/5.3.0 to conclude release process."

  - change into docs/trunk/tools and run

        updateEntityValues.rex -y 2026 -v "5.3.0 -> 5.4.0" -e "2026.05.17" -r 99999 ..

  - update the ooRexx documentation in trunk to not show *CHG* and *NEW* for 53 anymore by
    setting the replacement text to the empty string `""`, from

        <!ENTITY added53 " *NEW* ">
        <!ENTITY changed53 " *CHG* ">
    to
        <!ENTITY added53 "">
        <!ENTITY changed53 "">

    and to add for new additions and changes in the documentation

        <!ENTITY added54 " *NEW* ">
        <!ENTITY changed54 " *CHG* ">

    in the files: `rexxapi/en-US/rexxapi.ent`, `rexxpg/en-US/rexxpg.ent`, `rexxref/en-US/rexxref.ent`,
    `winextensions/en-US/winextensions.ent`, `rexxextensions/en-US/rexxextensions.ent`

  - change into main/trunk, edit CHANGES to remove all changes documented for
    5.3.0, keep the headings

  - change into `main/trunk`, edit `ReleaseNotes` to remove all changes documented for
    5.3.0, adjust copyright year and version (change from `5.3.0` to `5.4.0` and
    `5.2.0` to `5.3.0`)


Step 4.
-------
- overall timetable estimate:

  - t0: if the tests on Jenkins show no show-stopper errors from the latest
        trunk, then create the branch

  - t1: create the installation packages from the branch and upload them to a
        staged directory `5.3.0/trunk`

  - t2: apply the necessary changes in the branch (version information update,
        release information update): within (t0+7) days the longest

  - t3: communicate the availability: t2+1

  - t4: once the release has been finalized, create a x.x.(n+1) branch from the release branch
        to be used for potential bug fix releases. This includes updating the release number information
        in the build.
        move the `main|docs|test"/branches/5.3.0/trunk` to `main|docs|test"/releases/5.3.0`


Step 5.
-------
- in the case that updates are needed to the release version one needs to create
  appropriate branches: `branches/5.3.1` for `main`, `docs`, `test` to work in


        svn copy --parents --username=userId svn+ssh://orexx@svn.code.sf.net/p/oorexx/code-0/main/releases/5.3.0/trunk svn+ssh://orexx@svn.code.sf.net/p/oorexx/code-0/main/branches/5.3.1/trunk -m "Creating code branch 5.3.1."
        svn copy --parents --username=userId svn+ssh://orexx@svn.code.sf.net/p/oorexx/code-0/docs/releases/5.3.0/trunk svn+ssh://orexx@svn.code.sf.net/p/oorexx/code-0/docs/branches/5.3.1/trunk -m "Creating docs branch 5.3.1."
        svn copy --parents --username=userId svn+ssh://orexx@svn.code.sf.net/p/oorexx/code-0/test/releases/5.3.0/trunk svn+ssh://orexx@svn.code.sf.net/p/oorexx/code-0/test/branches/5.3.1/trunk -m "Creating test branch 5.3.1."


----
Helpful SourceForge resources:

- SourceForge Documentation Home:   <https://sourceforge.net/p/forge/documentation/Docs%20Home/>

- Release API:          <https://sourceforge.net/p/forge/documentation/Using%20the%20Release%20API/>

- Bulk-edit of Tickets: <https://sourceforge.net/p/forge/documentation/Tickets/#bulk-edit>

- Markdown Syntax:      <https://sourceforge.net/nf/markdown_syntax>

- Very nice and helpful introduction to SourceForge setup, including "howto" backing up:
  <https://www.software.ac.uk/resources/guides/how-create-and-manage-sourceforge-projects>


------------

Summary of Steps performed on Jenkins build system during a Release
(for details see "Necessary steps to perform when making a new release for ooRexx.txt" in ooRexxSVN-Code-0/build-utilities/trunk/common/release/)

The following changes are made by the script Modifybuildjobs.rex located in /build-utilities/trunk/common/release/
The script when run modify the xml files defining each job in /var/lib/jenkins/jobs/* It is also possible (safer) to copy the entire /var/lib/jenkins/jobs branch to a local workingplace and run the script on that path and thereafte copying back the entire branch again, overwriting the existing branch. During the copying Jenkins should be shut down.

For all Build jobs

Change Build Repository URL from trunk
https://svn.code.sf.net/p/oorexx/code-0/main/trunk
to Release Candidate
https://svn.code.sf.net/p/oorexx/code-0/main/branches/5.3.0/trunk

For all Test jobs

Change Test Repository URL from trunk
https://svn.code.sf.net/p/oorexx/code-0/test/trunk
to Release Candidate
https://svn.code.sf.net/p/oorexx/code-0/test/branches/5.3.0/trunk

For ooRexx-docs-build

change the Documentation Repository URL from trunk
https://svn.code.sf.net/p/oorexx/code-0/docs/trunk
to the release candidate
https://svn.code.sf.net/p/oorexx/code-0/docs/branches/5.3.0/trunk

Change sourceforge-upload}
sourceforgeFiles = "/home/frs/project/oorexx/oorexx/5.3.0beta"
sourceforgeFiles = "/home/frs/project/oorexx/oorexx/5.3.0"
(can be renamed to 5.3.0_Release_Candidate manually)

Before any new release go through the tools used for documentation build to make sure they are still up to date;
make any changes BEFORE a specific version is frozen to avoid double copying to release and trunk

Same for all platforms that we are currently building, work through all build and test "Projects" on Jenkins and note any build that fail (and the reason therefor) and any tests that are excluded (with a hint to a bug report if available)
There is a section at the top of the Jenkins main screen where these notes should be kept easily visible to all.

In order to get the correct documentation added to Windows and macOS installers it is imperative to build the documentation BEFORE the final build of code is triggered. With the blocking job this is taken care of automatically as of 5.3.0 Beta (early 2026). The build of the entire documentation need around one hour to complete.

TODO List for ooRexx 5 after a release is done

Remove oorexx-docs/5.3.0beta documentation on Sourceforge

After release Jenkins shold go back to trunk, this is done with the same script Modifybuildjobs.rex

For Build Projects change
from https://svn.code.sf.net/p/oorexx/code-0/main/branches/5.3.0/trunk
to   https://svn.code.sf.net/p/oorexx/code-0/main/trunk

For Test Projects change
from https://svn.code.sf.net/p/oorexx/code-0/test/branches/5.3.0/trunk
to https://svn.code.sf.net/p/oorexx/code-0/test/trunk

Change Jenkins upload go to oorexx/5.4.0beta/ -> input to uploading script in upload job

Change Jenkins doc upload go to oorexx-docs/5.4.0beta/ -> in Docbuild Project

Problem 1:
oorexx-docs-bildutils folder on sourceforge is not automatically updated.

Temporary solution: use SFTP to upload the latest tools
Long term solution: check if this can be made a "Project" in Jenkins

Problem 2:
oorexx-buildutils is also not automatically updated. Further only Windows tools are present.

Temporary solution: use SFTP to upload the latest tools
Long term solution: a "Project" in Jenkins + Further tools for macOS and Linux/Unix
