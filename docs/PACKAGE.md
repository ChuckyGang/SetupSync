# Disk packages

SetupSync installs a package and updates from it over HTTP or from a directory. New in 0.4.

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
    SetupSync DEPLOY TO=DH1: MASTER=http://www.example.com/a-long-secret-name/

`package.py mydisk.cfg starter` makes the archive to give to a new user: SetupSync, a ReadMe that
says what to do, and a small drawer with the address. The archive holds the secret address, but
no login.

Nobody wants to type a long address on an Amiga. `package.py mydisk.cfg link` makes a small
drawer that only knows the address: pack it with SetupSync, and the users pick that drawer as
their *Disk package*. It can also be picked as *Master* in *Settings*, to let a disk that was
installed from a drawer get its updates from the web. If a whole package is installed from a
drawer, SetupSync asks where its updates come from.

**From the web** nothing big is stored on the way: the data goes from the connection straight to
the partition it is for, and only what is needed is asked for. Only `Package` and one file list
are kept, in `S/SetupSync/Web`. If the connection breaks, SetupSync goes on where it stopped; if
the server stays away, nothing is changed. The Amiga needs a TCP/IP stack (bsdsocket.library),
the server only files over plain `http://`. Everything has a checksum, but that is against
damage: HTTP does not hide or protect what is sent.

On the new disk everything is set up already, and *Update* fetches what is new. Publish, Ground
and Master are grey there, *Roll back* only changes this machine, and nothing is ever written to
the package. *Never touch...* and *Create ignore* work as on any other system.

Before a file is replaced it is read, so that a change of the user's own is noticed even if the
clock of the machine stands still. With `clock = ignore` in the settings of the package,
SetupSync does not ask about a clock that is not set either; the users can change that in
*Settings*.

## The two lists

* `exclude`: never part of the package.
* `skip`: groups of settings that updates skip on the users' disks, such as `Network CPU`. A new
  disk always has everything, and whatever is not skipped is kept up to date without asking:
  CPU libraries, preferences, `WBStartup`, `S`. Every user can change the groups in *Settings*;
  the line is only where a new disk starts. A file that a user has changed is still asked about.
  Of the startup files only the changed lines are sent. The machine that publishes has groups of
  its own: what it does not sync never reaches the master, and the script says so.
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

## A login for every user

The long secret address is enough to keep strangers out. With a login you also see who uses the
package, and can stop one user without a new address for the others. It is a simple lock: plain
HTTP does not hide the password on the way, and it is only scrambled on the Amiga's disk. Use one that
is used nowhere else.

For Apache, in the configuration of the site:

    <Directory /var/www/html/a-long-secret-name>
        AuthType Basic
        AuthName "My Disk"
        AuthUserFile /etc/apache2/mydisk.users
        Require valid-user
    </Directory>

`htpasswd -c /etc/apache2/mydisk.users ann` makes the file with the first user, without `-c` it
adds one, with `-D` it takes one out. The access log then has the name in every line.

SetupSync asks for the name and password when the server wants them, and again when the server
no longer accepts them. In the Shell: `USER=ann PASSWORD=...` with DEPLOY, UPDATE or SETUP. They
are kept in `S/SetupSync/Login` of that disk (unless "Save on this disk" is unticked), only sent to the address they were given for, and
never published. *Login...* in *Settings* changes or removes them. `package.py` cannot check an upload over the web then, and says so.
