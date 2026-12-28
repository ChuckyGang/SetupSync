# Disk packages

**Being built.** The script works, and SetupSync installs a package and updates from it when it
is in a directory. Fetching it from a web server is not in the program yet.

A disk package is a whole bootable disk that you give to others, and that they can keep up to
date. It goes one way: you publish, they fetch. Your own machines keep using the master as
always; a package is made from it, and the users never see the master.

You need a master with a ground install, a Linux computer that can read it (Python 3.8 or
newer), and for the web any server that hands out files. Nothing is installed on the server.

Only give away what you may give away: think of AmigaOS itself, and of commercial programs.

## Make one

    python3 tools/package.py example > ~/mydisk.cfg

Fill in that file: the name, where the master is, where the package is made, its web address
and where `rsync` puts it. Keep it to yourself. There is no password in it: `rsync` uses your
SSH key.

    python3 tools/package.py ~/mydisk.cfg preview
    python3 tools/package.py ~/mydisk.cfg release -m "New SysInfo"

`preview` changes nothing. `release` shows the same, asks, makes the release, uploads it, and
checks that it can be fetched from the address.

**Publishing is not releasing.** Publish to your master as often as you like. The users only
get what you release, and nothing of the revisions between.

Look at the list under *LOOK AT THESE*: files that are often private, and texts that seem to
hold a password. It cannot find everything. What must not be given away goes under `exclude`.
**A release cannot be taken back:** what was in one stays on the server, also if a later one
leaves it out.

Other commands: `release 14` (a certain revision of the master), `upload` (after a failed
upload), `lha` (all of it as one archive, for people without a network), `check`, `list`.

Keep the `build` directory and have a backup of it. The next release builds on it.

## Use one

**Deploy disk...** installs a package on an empty partition, always its newest release. The
package is the unpacked archive, or a drawer on a share: the one with the file `Package` in it.
SetupSync needs no settings for that on the system it is started from. In the Shell:

    SetupSync DEPLOY TO=DH1: MASTER=Share:Packages/MyDisk

On the new disk everything is set up already, and *Update* fetches what is new. Publish, Ground
and Master are grey there, *Roll back* only changes this machine, and nothing is ever written to
the package. *Never touch...* and *Create ignore* work as on any other system.

Before a file is replaced it is read, so that a change of the user's own is noticed even if the
clock of the machine stands still. With `clock = ignore` in the settings of the package,
SetupSync does not ask about a clock that is not set either; the users can change that in
*Settings*.

## The two lists

* `exclude`: never part of the package.
* `ignore`: installed with the disk, but never changed by an update. Meant for what everybody
  sets up for himself, such as the network. At most 64 lines. The users have a list of their
  own beside it.

Paths or patterns like `Tools/Private` or `#?.key`, one per line, indented. In this file a
comment starts with `#` *and a space*.

## The web server

A directory with a long random name is enough, for example from `openssl rand -hex 16`.
Turn off directory listings, also in the directory above it, or the name can be read there.
For Apache, in an `.htaccess` file:

    Options -Indexes

Do not put the name in `robots.txt`: everybody can read that. Whoever has the address can
fetch the disk, and plain HTTP can be read on the way.
