# Web Distribution: give a whole disk to others

Everything you need to put a **disk package** on a web server. A disk package is a whole
bootable disk that others install with SetupSync, and that they can keep up to date. It goes one
way: you publish, they fetch. Your own machines keep using the master as always; a package is
made from it, and the users never see the master.

Only give away what you may give away: think of AmigaOS itself, and of commercial programs.

## Download

    https://github.com/ChuckyGang/SetupSync/releases/download/proto/SetupSync-Web-Distribution.zip

That is always the newest one. Unpack it anywhere on your Linux computer and keep the files
together.

| File | |
|---|---|
| `publish.py` | the window: see what is new, publish it |
| `package.py` | does the work; everything can be done with it in a terminal too |
| `HOWTO.txt` | the short version: every step, the web server included. Also under *Help* in the window |
| `make_lha.py` | makes LhA archives, used by `package.py` |
| `apache-example.conf` | for the web server: no listing, and a login |
| `SetupSync`, `SetupSync.info` | the Amiga program, for the archive to a new user (only in the zip) |

## What you need

* **An Amiga with the disk you want to give away**, real or emulated, and SetupSync.
* **A share** that the Amiga can write to and the Linux computer can read, for the master.
* **A Linux computer** with Python 3.8 or newer, Tk for the window, and rsync 3.2.3 or newer. On Debian,
  Ubuntu and Mint:

      sudo apt install python3-tk rsync openssh-client

* **A web server** that hands out files over plain `http://`. An Amiga cannot do `https`, so the
  address must not be redirected to it. To upload you need SSH and that rsync there too, or a directory of
  it that is mounted on your computer. No program of ours runs on the server.

## The whole way

| Step | Where | How often |
|---|---|---|
| 1. A directory for all packages | server | once |
| 2. The login | server | once, then a line for each new user |
| 3. The disk and its master | Amiga | for every new package |
| 4. The project | Linux | for every new package |
| 5. Publish | Amiga, then Linux | for every release |
| 6. Try it | Amiga | for every new package |
| 7. A new user | Linux | for every user |

**For another package start at step 3.** Nothing has to be changed on the server.

## 1. The directory on the server

One directory for all your packages. Each package gets a directory with a long random name in it;
the first upload makes that. On the server, with your own user instead of `me`:

    sudo apt install rsync
    sudo mkdir -p /var/www/html/disks
    sudo chown me /var/www/html/disks

`publish.py` uploads with your SSH key and cannot ask for a password. If you have not set that
up, do it once on your own computer:

    ssh-keygen -t ed25519
    ssh-copy-id me@www.example.com
    ssh me@www.example.com

The last line must log you in without a password (a key with a passphrase must be unlocked by
your desktop or `ssh-agent`).

## 2. A password for every user

The secret address is enough to keep strangers out. With a login you also **see who uses it**,
and can stop one user without a new address for the others. It is a simple lock: plain HTTP does
not hide the password on the way, and it is only scrambled on the Amiga's disk. Use a password
that is used nowhere else.

For Apache, on the server. `htpasswd` asks for the password of the user:

    sudo apt install apache2-utils
    sudo htpasswd -c /etc/apache2/disks.users ann

Copy `apache-example.conf` to the server as `/etc/apache2/conf-available/disks.conf`, change the
directory in it if yours is another one, and turn it on:

    sudo a2enconf disks
    sudo apache2ctl configtest
    sudo systemctl reload apache2

Go on only if `configtest` says `Syntax OK`. It holds for all packages in that directory, also
later ones. You can try it after the first release (step 6).

Later:

| | |
|---|---|
| Add a user, or a new password | `sudo htpasswd /etc/apache2/disks.users bob` |
| Take a user out | `sudo htpasswd -D /etc/apache2/disks.users bob` |
| Who fetched something, and when | `sudo grep /disks/ /var/log/apache2/access.log` |

**`-c` makes a new, empty file: only use it the first time.** Changes to the users need no
reload. The name is the third word of every line in the log. Your site may have a log of its own
in that directory.

Another web server works too, if it can ask for a login the same way (HTTP Basic). Without a
login, leave out this step, but turn off directory listings (`Options -Indexes`), also in the
directory above, or the secret names can be read there. Do not put the name in `robots.txt`:
everybody can read that.

SetupSync asks for the name and password when the server wants them, and again when the server no
longer accepts them. In the Shell: `USER=ann PASSWORD=...` with DEPLOY, UPDATE or SETUP. They are
kept in `S/SetupSync/Login` of that disk (unless "Save on this disk" is unticked), only sent to
the address they were given for, and never published. *Login...* in *Settings* changes or removes
them.

## 3. The disk and its master

1. Make the disk on the Amiga: AmigaOS and everything the users shall have. Take out what is only
   yours: passwords, keys, network settings, private files. A copy of another disk is fine.
2. Make a **new, empty drawer** on the share, one for every package, such as
   `Share:SetupSync/MyDisk`. Never use the master of your own machines or of another package.
3. Start SetupSync on that disk. In **Settings**: a name, and the new drawer as **Master**. If the
   disk is a copy that was synced before, its old master is still there: change it.
4. In the same window, under *Do NOT sync these*, untick every group whose changes shall reach the
   users later. Leave **Whole startup files** ticked. Press **Save**.
5. Press **Ground...** and go on: the whole disk is copied to the master as revision 1.

Is **Ground...** grey? Then this master has a ground install already: look at the drawer you chose.

## 4. The project

    python3 publish.py

**Project > New...** asks where to keep the settings file, one for every package, and then for:

| | |
|---|---|
| Name | what the users see |
| Master | the drawer from step 3, as this computer sees it |
| Make the package in | a new directory of its own. **Keep it and have a backup of it:** the next release builds on it |
| Web address | `http://www.example.com/disks/a-long-secret-name/` |
| Upload with rsync to | `me@www.example.com:/var/www/html/disks/a-long-secret-name`, or a directory on this computer |
| Login to check it | only if the server asks for a login (step 2): `name:password`. Else leave it empty |

Write your own server and the directory of step 1 in the last two, both without the secret name,
and then press **New secret name**: it puts the same random name at the end of both. The two must
be the same place: the address as the web sees it, the directory as the server has it. It is the first lock: who does not know it cannot find the disk.

The lists below are explained under *The lists*. Keep the settings file to yourself: it holds the
address, and the login if you gave one, readable. Make a login of its own for the check
(`sudo htpasswd /etc/apache2/disks.users check`), not one you use elsewhere. It is not in the
package or the archive for new users. The window makes the settings file readable for you only; if
you made it by hand: `chmod 600 mydisk.cfg`.

**Project > Icon on the desktop** makes an icon that opens this project directly. If your desktop
asks, choose *Allow launching* or *Trust*. If you move the scripts, make the icon again.

## 5. Publish

1. On the Amiga: **Publish...** in SetupSync, as often as you like. That only goes to your master.
   (Not before the first release: the ground install is enough.)
2. Open the icon on the desktop. The window reads the master and shows what is new for the users.
3. Look at it, above all under *LOOK AT THESE*: files that are often private, and texts that seem
   to hold a password. It cannot find everything. What must not be given away goes under *Never
   in the package* in **Project > Settings...**
4. Write what is new; the users see that in *History*. Press **Publish release**.

**A release cannot be taken back:** what was in one stays on the server, also if a later one
leaves it out. If an upload fails, the users still have the old release;
**Package > Upload again** sends the rest.

After an upload it is checked that the users can fetch everything. With a login on the server that
needs *Login to check it* in the settings (`login = name:password` in the file). Without it the
window says that the upload could not be checked over the web; the upload itself is fine.

## 6. Try it

The first time, before anybody else gets it:

    curl -I http://www.example.com/disks/a-long-secret-name/Package
    curl -I -u ann http://www.example.com/disks/a-long-secret-name/Package

The first must say `401`, the second asks for the password and says `200`. If the first says
`200`, there is no login: look at step 2. (`301` or `302` to `https://`: the server sends
everybody there, make an exception for this directory.)

Then install it like a user: make the archive of step 7, unpack it on an Amiga, follow its ReadMe
with an empty partition, and start from the new disk. **Update...** there must find nothing new.

## 7. A new user

**Package > Archive for a new user...** makes a small LhA archive with SetupSync, a ReadMe that
says what to do, and a drawer that knows the address. Send it with a login of their own (step 2).
There is no login in the archive, but the secret address is.

## In a terminal

    python3 package.py example > ~/mydisk.cfg          a settings file to fill in
    python3 package.py ~/mydisk.cfg preview            changes nothing
    python3 package.py ~/mydisk.cfg release -m "New SysInfo"

`release` shows the same as `preview`, asks, makes the release, uploads it, and checks that it can
be fetched from the address.

**Publishing is not releasing.** Publish to your master as often as you like. The users only
get what you release, and nothing of the revisions between.

Other commands: `release 14` (a certain revision of the master), `upload` (after a failed
upload), `lha` (all of it as one archive, for people without a network), `check`, `list`, and
`python3 publish.py --shortcut ~/mydisk.cfg` for the icon.

## On the Amiga

**Deploy disk...** installs a package on an empty partition, always its newest release. The
package is the unpacked archive, or a drawer on a share: the one with the file `Package` in it.
The drawer above it will do too, if there is only one package in it.
SetupSync needs no settings for that on the system it is started from. In the Shell:

    SetupSync DEPLOY TO=DH1: MASTER=Share:Packages/MyDisk
    SetupSync DEPLOY TO=DH1: MASTER=http://www.example.com/a-long-secret-name/

`package.py mydisk.cfg starter FILE` makes the archive to give to a new user: SetupSync, a ReadMe that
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

## The lists

Names as in the settings file.

* `exclude`: never part of the package.
* `skip`: groups of settings that updates skip on the users' disks, such as `Network CPU`. A new
  disk always has everything, and whatever is not skipped is kept up to date without asking:
  CPU libraries, preferences, `WBStartup`, `S`. Every user can change the groups in *Settings*;
  the line is only where a new disk starts. A file that a user has changed is still asked about.
  Of the startup files only the changed lines are sent; one that
  is new comes whole. The machine that publishes has groups of
  its own: what it does not sync never reaches the master, and the script says so.
* `ignore`: installed with the disk, but never changed by an update. Meant for what everybody
  sets up for himself, such as the network. At most 64 lines. The users have a list of their
  own beside it.

Paths or patterns like `Tools/Private` or `#?.key`, one per line, indented. In this file a
comment starts with `#` *and a space*.
