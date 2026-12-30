# SetupSync - short manual

SetupSync keeps the installed software the same on several Amigas. One machine is the
**template**. What it has is stored in a drawer on a server, the **master**, and the other
machines get it from there. Each machine keeps its own screenmodes, drivers and network.

Only the system partition (`SYS:`) is synced. Programs on `Work:` or other partitions are not.

**This is a test version. Have a backup of every machine you use it on.**

## What you need

* AmigaOS 3.1 or later, any CPU.
* A drawer that all machines can reach, for example on a NAS. Mount it first (SMB or
  similar), so that a path such as `NAS:SetupSync/OS31` works.
* One master drawer **for each AmigaOS version**.
* **The clock must be right** on every machine. Files and revisions get its date, and
  SetupSync sees by the date that a file was changed. The window shows the clock at the top
  right, and warns when it says a year before 2026. Without a working clock battery an Amiga
  starts in 1978: set the time with `SYS:Prefs/Time` before you start SetupSync.

Copy `SetupSync` and `SetupSync.info` to the system partition and start it from its icon.
Its own files are in `SYS:S/SetupSync`.

## 1. Set up the template

The template is an installation with everything all machines shall have, and nothing that
only one machine needs. An emulated Amiga is a good choice.

1. Install AmigaOS and the software everybody shall have. Leave out graphics card, sound
   card and network drivers: they come later, on the machines that need them.
2. Start SetupSync. The first time it opens **Settings** by itself; the other buttons are
   grey until this is filled in and saved.
   * **Name**: a name for this machine, for example `Template`.
   * **Master**: the drawer on the server.
   * The ticked groups (screenmodes, network, CPU libraries ...) are kept per machine.
     The defaults are fine.
   * Press **Save**.
3. Press **Ground...** This is the *ground install*: ALL files of the partition are copied
   to the master as revision 1. New machines start with it. Until this is done, the buttons
   that need something on the master are grey.

**Passwords** in the network settings of the template are copied to the master too.
Everybody who can read that drawer can read them.

When the ground install is made, **Ground...** is grey: it is made once. To begin again, type
`SetupSync PUBLISH GROUND` in a Shell on the template. That starts the master over at
revision 1; the old revisions are kept beside it, in a drawer `Old-` with the date.

## 2. Make a new machine

Do this on the template, or on any machine that can reach the master. A system that is only
used to install others needs no settings: press **Install only** in the Settings window that
opens at the start. New machine opens, and nothing is saved on the system you work from.

1. Make a partition for the new machine, format it, and leave it empty.
2. Press **New machine**. Choose the partition and give the machine a name of its own.
   **File dates** says which date the files get there: their original one, or today's.
3. If the master has later revisions you are asked:
   * **Catch up all**: the ground install and everything that came later.
   * **Ground only**: the later things come with Update on that machine.
4. When it is done you are asked if the SetupSync settings of the system you work from should
   be wiped. **Keep them** on the template and on any machine that is kept in sync. **Wipe
   them** if that system is only used to install others: it forgets its name, master, ignored
   files and undo, and Settings opens empty for the next job. Software is not touched.
5. Make the partition bootable and start from it.

An Amiga that is installed already can join as well: start SetupSync there, enter a
name and the same master, then **Update...** It must have the same AmigaOS version. Look
through the list with care the first time.

## 3. Install what only this machine needs

1. Start the new machine and press **Check**: it should say 0 to publish, 0 to fetch.
2. Install its graphics card software, sound, network and so on. Restart.
3. Press **Create ignore**. SetupSync finds everything that was installed since. In the list:
   * a **tick** means it is taken, a drawer with all that is in it;
   * a **+** on a drawer means only what is ticked in it;
   * a **double click on the +** takes ALL files in that drawer, also later ones.
4. Press **Go on...** and **Ignore them**: this machine keeps these files for itself. Nothing
   is copied.
5. Press **Check** again: 0 to publish.

You can press **Create ignore** again whenever you have installed more of this kind.

Another machine that needs the same drivers gets them from their own installer. Everything
that is copied between machines goes through **Publish** and **Update**, in order, so that
nothing arrives without what it depends on.

## 4. Every day: Publish and Update

* You installed something that **all** machines shall have: press **Publish...** on that
  machine. Look through the list, untick what the others shall not have, write a comment.
* On the other machines: press **Update...**, look through the list, press Update.
* **Check** only looks and tells how much there is each way.

Update first if another machine has published: only then can you publish. If files of the
system were changed, restart the Amiga.

A **?** in the list means the file was changed on this machine and on the master. Click it
to choose which one to keep. Without an answer it is left alone.

Startup files (`User-Startup`, `Startup-Sequence`) are not copied whole: only lines that were
added, changed or removed are sent. Lines for one machine only go between these two:

    ;NOSYNC
    Run >NIL: MyOwnTool
    ;ENDNOSYNC

## 5. Something went wrong: Roll back

1. Press **Roll back...** and choose the revision you want back.
2. Look through the list of what will change and press **Go on...**
3. Choose:
   * **Only this machine**: the master stays as it is; Update brings the newer things again.
   * **All machines**: the master goes back too, and the others follow at their next Update.

This also removes software that was installed on this very machine, if it was published.
What this machine ignores and things you never published are left alone. Nothing is lost
on the master: you can go forward to a newer revision again.

Restart before you roll back programs that have been running, or a drawer in use may stay
behind, empty.

## The other buttons

| Button | Use |
|---|---|
| Settings... > Never touch... | Files and drawers this machine never syncs. Untick something from the ignore pack to sync it again |
| Settings... > File dates | The files Update writes here keep their original date, or get today's. Files that are here already keep theirs |
| Master... | Take files out of the master without deleting them on any machine |
| System... | Work on another partition than the one you started from |
| History | All revisions of the master |
| Stop | Stops what is running. If an update was interrupted, SetupSync offers to finish it or take it back |

`SetupSync HELP` in a Shell lists the commands: everything can be done there as well.
`SetupSync UNDO` takes back the last thing SetupSync did on this machine.

## The revision in a script

Each synced system has its revision in the variable `SetupSyncRevision`: a plain number, set by
Publish, Update, New machine, Deploy disk and Roll back. On a disk package it is the number of the
release. It is a file in `Prefs/Env-Archive` (`ENVARC:`), so it is there after every start, and it
is never synced itself. A system that was never synced does not have it.

    If EXISTS ENV:SetupSyncRevision
      Echo "This is revision $SetupSyncRevision"
      If $SetupSyncRevision GE 12 VAL
        Echo "12 or newer"
      EndIf
    EndIf

## Disk packages

A disk package is a whole bootable disk that somebody gives to others, over the web or as an
archive. The users only fetch: nothing goes back.

**To use one:** start SetupSync and press **Deploy disk...** (or **Deploy disk package...** in the
first Settings window). Pick an empty partition, and as *Disk package* the drawer you were given
(the one you unpacked).
If the server wants a name and password, SetupSync asks. Make the partition bootable and start
from it. After that **Update** fetches what is new.

**To make one** you need a Linux computer and a web server. The scripts, a window to publish with
and the instructions, also for passwords on the server, are not in this archive. Download them on
the Linux computer:

    https://github.com/ChuckyGang/SetupSync/releases/download/proto/SetupSync-Web-Distribution.zip

or look at the drawer `Web-Distribution` on https://github.com/ChuckyGang/SetupSync. Start with
the `README.md` in it.

## Coming from V0.2

Install packs are gone. On a machine that has one its files stay, and are still not synced.
To sync them like all else, untick them in **Settings... > Never touch...** and publish them.
The drawer `Kits` on the master is not used any more; delete it when no machine runs V0.2.

## Other languages

The program uses a catalog if there is one for your language. To make one, see
`Catalogs/README.txt`.

## When you report a problem

Tell which AmigaOS version, CPU and server you use, what you pressed, and the text in the
window. Do not send your master drawer: it holds your whole system, passwords included.
