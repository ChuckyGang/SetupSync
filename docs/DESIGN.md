# SetupSync - design

Name decided 2026-12-26 ("AmiSync" was taken on Aminet, see 14).
Status: built, with window, roll back and locale catalog; used on emulated machines
and tried on a real one. MANUAL.md tells how to use it, FORMAT.md the file formats.
Revert of a single revision (10) is not built.

Differs from section 5 so far: the paths behind the settings groups are in
`src/rules.c`, not in a text file; there are no shared rules on the master;
icons are synced until a machine says `NOSYNC=Icons`; no command after an update.

## 1. Purpose

Keep the installed software the same on several Amigas, while each machine
keeps its own screenmodes, drivers and personal settings.

The first users are four machines: an A3000+, an A1200 with RTG (Warp1260),
an A1200 without RTG, and an emulated Amiga.

**Not goals:** live or continuous sync, backup of whole machines (AmiBackup
does that), syncing RDBs or boot blocks, merging the *contents* of files, any
other partition than `SYS:`.

## 2. How it works, in short

* **Only the `SYS:` partition is synced.** `Work:` and other partitions are
  never read or written. A program installed there is not synced, only what it
  put in `SYS:` (libraries, settings), so software to be shared must be
  installed on `SYS:`.
* Every machine runs the same program, set up once with the machine's **name**,
  a **description** and what must never be touched on it (see 5).
* The **master** is a directory on the NAS. It is not one of the Amigas, and
  no program runs there.
* A machine **publishes** its changes to the master, or **updates** itself
  from it. Machines never talk to each other.
* Every publish makes a numbered **revision**: a complete list of the files,
  storing only the data that changed.
* **You must be up to date before you can publish.** So there is one line of
  history, and conflicts only arise on the machine you sit at.
* Nothing is written, on either side, before you have seen the list of changes.
* Every update can be undone on the machine. Every revision can be rolled
  back on the master.

## 3. Words

| Word | Meaning |
|---|---|
| Machine | One Amiga, known by its name ("Warp1260") and description ("A1200, 68060, RTG") |
| Revision | One numbered state of the master: r1, r2, ... |
| Base | What this machine and the master agreed on at the last sync. Stored on the machine |
| Rule | A path or pattern, and what to do with it (see 5) |

All paths are stored relative to `SYS:`, so the partition may be called
`Workbench:` on one machine and `System:` on another. Settings that contain the
volume name itself will only work where the name is the same.

## 4. Finding changes

Three lists are compared: **base**, **this machine** and **master**.

| This machine since base | Master since base | Result |
|---|---|---|
| same | same | nothing |
| changed, new or deleted | same | goes out with Publish |
| same | changed, new or deleted | comes in with Update |
| changed | changed, equal contents | nothing, base is brought up to date |
| changed | changed differently | **conflict** |
| deleted | changed (or the reverse) | **conflict** |

* A conflict is always answered by the user: keep mine, take the master's, or
  keep both (mine gets a new name). In a Shell run without questions,
  conflicts are skipped and reported.
* "Changed" means other contents (size or CRC), protection bits, comment or link
  target. A new date alone, the Archive bit, and upper or lower case in a name
  are not changes.
* A file whose size and date are the same as at the last sync is not read again.
  A file that was changed but kept both is therefore missed; `FULL` reads
  everything and finds it.
* The base is stored twice: how the master was (`.base`) and how this machine
  was (`.local`). They differ when icons were converted after an update, or a
  line was unticked, and then neither side is mistaken for changed.
* A file that cannot be read is reported and left alone. A drawer that cannot be
  read stops everything. Neither ever counts as deleted.
* The clock never decides who wins. Dates are only compared with what the same
  machine recorded earlier, so a dead clock battery overwrites nothing. A change is
  missed only if a file has the same size and the same date as before, which a clock that
  starts at 1978 each time makes possible: the window shows the clock, and a year before
  2026 is warned about. Revisions
  are ordered by number, not by date.
* All lists are sorted the same way and read side by side, so none has to fit
  in memory.

## 5. Machine setup and rules

### Machine setup

The first start asks for this, and it can be changed later under **Machine...**:

1. **Name and description.** The name must be unique on the master. The master
   also gives each machine a random id, so it can be renamed later. History
   shows which machine published what.
2. **Where the master is**, e.g. `NAS:SetupSync`.
3. **Never touch:** a tree of `SYS:` where drawers and files are ticked. What
   is ticked is never published, overwritten or deleted, whatever other rules say.
4. **Do not sync these settings:** a list of check boxes, so nobody has to know
   which files are behind them:

| Check box | Covers (names to be checked on the real machines) | At start |
|---|---|---|
| Screenmodes and monitors | screenmode and overscan prefs, `Devs/Monitors` | on |
| Graphics card (RTG) | Picasso96 settings, its drivers | on |
| AHI (sound) | AHI prefs, `Devs/AHI`, `Devs/AudioModes` | on |
| Network | TCP/IP stack settings, `Devs/NetInterfaces`, SMB settings; may hold passwords | on |
| CPU libraries | `Libs/680#?.library` | on |
| Mounted drives | `Devs/DOSDrivers` | on |
| Startup files | `S/Startup-Sequence`, `S/User-Startup` | on |
| Printer | printer prefs | on |
| Workbench look | fonts, palette, pattern, pointer prefs | on |
| Language and keyboard | locale and input prefs | on |
| Changed icons | see Icons below | off with RTG, on without |

The paths behind each box are kept in a text file, so a group can be corrected
or added without a new version of the program. A box that is on is `local` for
that machine only: two RTG machines could share the AHI settings if both turn
the box off.

### The rules behind it

Every path gets one of four modes:

| Mode | Publish | Update |
|---|---|---|
| `sync` | yes | yes |
| `local` | never | never |
| `once` | new and deleted files, never changes | new and deleted files, never changes. A file changed here is not deleted |
| `ask` | asks, every time it changed | asks |

Which one counts, strongest first:

1. **Never touch** on this machine (`local`)
2. The settings boxes that are on
3. This machine's other exceptions
4. Shared rules, kept on the master
5. Built in: `ask` for the rest of `Prefs/Env-Archive`, `S` and `WBStartup`;
   always `local` for `T`, `Trashcan`, `Disk.info`, `.backdrop`,
   `IconSwapGlow.undo#?`, `ENVARC:SetupSyncRevision` and SetupSync's own files; `sync` for everything else

Within a level the longest path wins, and a path wins over a pattern.

Files a machine keeps `local` are **carried over unchanged** in the new
revision when it publishes. An excluded file must never look deleted to the
others. This is the most important rule in the format.

Ticking something later stops the syncing but leaves the file where it is, both
here and on the master. Unticking it compares it again as in a first sync (11).

### Icons

| Machine | Rule for `#?.info` |
|---|---|
| RTG | `sync` |
| Without RTG | `once`: a new program brings its icons, existing icons are never touched, changed icons are never published |

After an update a machine can run a command on what arrived. The machine
without RTG would use IconSwapGlow's `REMOVEGLOW`. Today that works on a disk or
drawer, not on a list of files, so IconSwapGlow needs a small addition (a file
list as input). When the command is done, SetupSync records the icons as they
are now, so they do not count as changed.

### User-Startup

Installers add lines to `S:User-Startup`, so that file stays `local`. A second
file, `S:User-Startup-Shared`, is synced and called from it. When
`User-Startup` has changed since the last sync, Publish shows a reminder to
move the lines the other machines need.

### Programs for one CPU or for RTG

An 060-only or RTG-only program gets a `local` rule on the machines that cannot
use it. Labels such as "needs RTG" on a drawer can come later.

## 5b. Startup files, line by line

`S/#?Startup#?` (User-Startup, Startup-Sequence, Shell-Startup, Network-Startup ...)
are never synced as files, unless their group is turned on. Installers write in
them, so what was added, changed or removed since the last sync travels as lines
(`lines.c`).

* A real line diff; `;BEGIN`/`;END` is only used to keep a block together and to
  offer two new blocks one by one. An `If` stays with its `EndIf`.
* The master holds one text per file, `SetupSync-Data/Startup/S/...`. No machine
  installs it as it is, and older versions of the program carry it over unseen.
* This machine keeps the master's text and its own at the last sync
  (`State/NNNNNN.text`). Update puts the changes of the first into the file here,
  Publish the changes of the second into the master's text.
* What came since the last sync starts **ticked**. The first time two machines are
  compared all differences are old ones: unticked, or `?` where both have other
  lines. Those left can be marked "meant to be so" and are not shown again.
* Lines that are there already are skipped. The same place changed on both sides
  is a `?`. If the place cannot be found nothing is changed, and the lines are
  shown to be put in by hand.
* A startup file removed here is not removed elsewhere.
* Lines between `;NOSYNC` and `;ENDNOSYNC` (each on a line of its own) stay on this
  machine: never sent, never changed, and not removed elsewhere if the master has
  them. Without an end everything that follows is blocked, with a warning.
  **Never... > Block these lines** in the list puts the markers there, as a small
  update of its own that Undo takes back.

## 5c. Taking files out of the master

**Master...** shows what the master holds, `TAKEOUT=`/`PUTBACK=` do the same in a
Shell. What is unticked stays in the list with a mark: no machine gets it, sends
it again or deletes it, and a new machine does not have it. For a drawer that
counts for all in it, also what is added later. The data stays, so it can be put
back. It is a revision like any other. Versions before this do not know the mark:
update SetupSync on every machine first.

## 5d. The ground install

**Ground...** (`PUBLISH GROUND`), on the template, starts the master over: revision 1
holds ALL its files, also what is never synced (startup files, drivers, ENVARC, its
Never list); those are marked for new machines only. Nothing stays out but
`S/SetupSync`, which says which machine this is: `T`, `Trashcan`, `Disk.info` and
`.backdrop` are in it too, and replace those of the empty partition. Every later revision builds on it.

* The old `Revs` waits as `Revs.old` meanwhile, comes back if anything fails
  (`UNLOCK` after a crash), and is then kept as `Old-<date>`.
* `Revs/Ground` holds an id, and each machine's State says which id it belongs to. State
  of another master counts as none: the machine is compared as if for the first time.
* **New machine** (`DEPLOY`) always installs revision 1 and then, if wanted, runs an
  ordinary update with everything in it (*Catch up all*; `DEPLOY GROUND` leaves it out).
  So the startup files get the later changes line by line. What was taken out with
  **Master...** since is not installed.
* **File dates** (`DATES=ORIGINAL|TODAY`) is a setting of each machine: what New machine,
  Update and Roll back write there keeps the date it has on the master, or gets the date of
  that run. Dates are never compared between machines, so neither makes a difference.
* What is here exactly as in the ground install is never offered as new.
* Protection bits for group and other are not compared: some filesystems drop them.

## 5e. Create ignore: what a machine ignores

The plan: the template is published, somebody installs it and then whatever is
needed to get that machine running, and starts the program again. It finds what is
different, and that is what this machine shall ignore. Nobody has to know which
files that are.

**Create ignore** (`DIFF` in the Shell only shows it) finds everything here that is
new or different from the master, the ground install's starter files included, also
in groups that are not synced (`ss_kit_found()`), and single new startup lines. Files
deleted here are not found. All of it is ticked; what is unticked is left as it is
(Publish offers it). The ticked ones go into the **ignore pack** (`IGNORE`): this
machine keeps them for itself. It is only a list, `S/SetupSync/Kits/Ignore pack.cat`;
nothing is copied. Run again it finds only what is new since, and adds it. What is in
it stays ignored when it is deleted.
What is in a list is never sent, replaced or deleted by Publish and Update. A new
drawer that is in completely is in with all that ever comes into it; one that is in
partly is marked (record flag 4) and stands only for what is listed. A list that
cannot be read stops everything: its files would be sent. Startup lines get
`;NOSYNC` around them. All is done with the journal of an update, so Undo takes it
back. The list is the first step, and nothing follows if that fails: files without
their list would be sent to everybody.

The program's data is in `S/SetupSync` of the system it belongs to, not beside the
program: that may be started from another partition, or be there twice, and a copy
that does not know the ignore pack would send what is in it.

V0.2 could also save the ticked files on the master as an **install pack** for other
machines. That is gone: a pack knew nothing of what it depends on, or of the revision it
was made at. Software reaches a machine only as revisions, in order. A list such a pack
left on a machine still counts, and unticking in **Never touch...** works for it too.

In the list a drawer the master has too shows **+**: only what is ticked in it is
ignored. A double click on the + makes it a tick: ALL files in that drawer, also those
that are the same on the master and those that come later (`WHOLE=`). `S` cannot be taken
as a whole, because the startup files go line by line. A drawer that is new itself has a tick.

What is ignored is ticked in **Never touch...**; unticked, it is synced
like all else again (`UNIGNORE=`). Its `;NOSYNC` lines are taken out by hand.

## 5f. Roll back

**Roll back...** (`ROLLBACK=<revision>`) makes this machine as it was in an old revision
of the master. It is an update to that revision instead of the newest, so it is the same
on the machine that installed and published something and on one that fetched it: what
came later goes, what was deleted later comes back, startup lines too.

* Left alone: what is ignored, the Never touch list, settings that are not synced, and what was
  never published. A file that came later goes also when it was changed since.
* *Only this machine*: Update brings the newer things again.
* *All machines* (`ALL`): the master gets a new revision with the old one's list. Its data
  is all still there, so nothing is lost and one can roll forward again. The others
  follow with their next Update.

`UNDO`, only in the Shell, takes back the last thing SetupSync did to this machine, from
the copies kept there: an update, the ignore pack, startup lines. It says first what that is, and
leaves alone what is on the Never touch list. A new machine's own installation cannot be
taken back: that would delete it all.

## 6. The master

```
<NAS>/SetupSync/
    Master              text: format version, name
    Rules               text: the shared rules
    Lock                exists while a machine publishes
    Machines/A1200.txt  id, description, current revision, last seen
    Revs/r000014.cat    complete file list of revision 14
    Revs/r000014-F.001  its data, in AmiBackup's archive format
    Revs/r000014.txt    comment, machine, date, name, state (ok or bad)
```

* File data lives in archive volumes, because plain files on SMB can lose
  protection bits and comments. XPK packing is optional.
* Each entry in a catalog says which revision, volume and offset holds its data.
* **The current revision is the highest numbered one with a complete
  catalog.** There is no "current" file that could be wrong after a crash. If that catalog
  is damaged, everything stops: falling back to an older one would undo work.
* Data is written first and the catalog last, under a temporary name. The
  new data is read back and checked before the catalog is renamed into place.
  A crash leaves the old revision current.
* **Lock:** holds the machine's name and a random number, and is read back
  after writing. If the final catalog name already exists, publishing stops: a
  second guard, as exclusive opens over SMB are not verified. A lock left by a
  crash is shown with its owner, and the user decides whether to remove it.
* **Pruning** removes old catalogs, and a data volume only when no remaining
  catalog points into it. The current revision and named ones always stay.

## 7. Publish

1. Read the master. If this machine is behind: stop and offer Update.
2. Scan, compare, and show the **review** (below). Nothing has been sent yet.
3. Ask for a short comment ("Installed MUI 5").
4. Take the lock, check the current revision again, write the revision, check
   it, and rename the catalog.
5. Store the new base. Release the lock.

### The review

The same window is used before Publish and before Update. It shows a tree of
`SYS:` with only what would be sent (or fetched): new, changed and deleted
files, with size and date, and totals at the bottom.

* Every line has a tick box, and a drawer's box covers everything in it. All
  lines start ticked, except those in mode `ask`.
* **Unticked = not this time.** The file is left out of this revision and
  shows up again next time. Its base is not changed, so nothing is forgotten.
* When it starts with something unticked, the window asks: **only this time**, or
  **never again** (all of it goes on this machine's "Never touch" list at once).
* **Never touch** on a line adds it to this machine's list, so it never shows
  up again.
* Unticking a new drawer unticks its contents. Ticking a file in a new drawer
  ticks the drawer too, because the file cannot exist without it.
* Nothing is sent until **Publish** is pressed. **Cancel** changes nothing.

In the Shell, `PREVIEW` prints the same list and `SKIP=<path or pattern>`
leaves lines out.

## 8. Update

1. Compare and show the list: new, changed, deleted, conflicts.
2. Check free space and names too long for the filesystem (30 characters on
   old FFS).
3. Unpack everything into a staging drawer **on `SYS:`**, and check
   the CRCs. Up to here nothing on the system has changed.
4. Write the whole plan, then for each file: move the old one to the undo
   drawer, move the new one into place. How far it came shows from which files
   have been moved, so notes and disk cannot disagree after a crash.
5. Run the machine's after-command, then store the new base.
6. Say when a reboot is needed: libraries, devices, classes, `C:`, `S:`.

If the machine stops in step 4, nothing else runs until `RESUME` (finish) or
`UNDO`.

A file in use that cannot be moved is reported and stays pending. It is not
marked as done.

### Protection against mass deletion

* `SYS:` must hold this machine's own `S/SetupSync`, with its id. If the
  Amiga was booted from another disk the run stops, so a different `SYS:` never
  looks like "everything was deleted".
* More than 50 deletions, or 10 % of the files, needs a separate confirmation.
* Drawers are only removed when they are empty.

## 9. Undo on the machine

`Undo last update` plays the journal backwards and puts the old base back. The
machine is then simply behind the master.

It has to work when the machine no longer boots normally:

* one plain Shell command, `SetupSync UNDO`, that needs no network, no MUI and
  no `ENVARC:`
* its data is in `SYS:S/SetupSync`, so old files are only moved, not copied
* from another boot disk: `SetupSync UNDO DATA=DH0:S/SetupSync`

Files changed after the update are not overwritten without asking. The last
three updates are kept, a number that can be changed.

## 10. Rollback on the master

| Action | Result |
|---|---|
| Roll back to r12 | A new revision with the contents of r12; r13 and r14 are marked bad |
| Undo only r13 | A new revision without r13's changes, r14 stays. If r14 touched the same files they are listed, and the user decides |
| Name r12 | The revision is never pruned |

Nothing is rewritten, and a rollback stores no file data, only a new catalog.
Machines get the result with their next normal Update, so their own
unpublished changes are treated as in section 4.

Later: a **testing** state, where only chosen machines get a revision until it
is marked ok. The `state` field is there from the start.

## 11. The first sync

The machines differ already and have no base.

1. The Warp1260 machine publishes r1. Its own drivers, CPU libraries and
   060-only programs are marked `local` first.
2. Every other machine is compared with r1. Equal files become the base.
3. Files only in the master are offered. Files that differ are listed, and can
   be answered per drawer.
4. Files that exist only on this machine are **never deleted**. They are listed
   as "only here", to be published or marked `local`.

Make an AmiBackup backup of each machine before its first Update.

### A new machine: DEPLOY

`SetupSync DEPLOY TO=DH2: MACHINE=<name> MASTER=<directory>` installs everything
on an empty partition (`Disk.info` and `Trashcan` may be there), normally from
the small boot partition with MultiBootSwitch.

The files that are never synced are needed to start such a system. They are on
the master as **starter files**: `PUBLISH STARTER`, run on a template, stores
that machine's own copies of them, marked in the catalog. Only DEPLOY uses them.
STATUS, PUBLISH and UPDATE on other machines carry them over and never show them.
What the template has under "Never touch" is not stored.

Starter files include the network settings, so passwords in them are on the
master too, and a deployed machine starts with the template's IP address if that
is a fixed one.

### AmigaOS version

One master per version. The first Publish notes the Workbench version (from
`Libs/version.library`) on the master; a machine with another main version is
refused. Service releases of one main version may be mixed.

## 12. The program

One program with a window and Shell commands, like the other tools: GadTools,
AmigaOS 3.1, 68000 or better, locale catalog, GitHub address in About.
The same source builds on Linux, for tests and for working on the master.

```
SetupSync STATUS
SetupSync PUBLISH COMMENT="Installed MUI 5" [PREVIEW] [SKIP=...]
SetupSync UPDATE [PREVIEW] [SKIP=...]
SetupSync UNDO [FORCE]
SetupSync RESUME
SetupSync HISTORY
SetupSync ROLLBACK=12 [ALL]
```

Main window: this machine's revision, the master's revision, number of changes
each way, and Publish, Update, Roll back, History and Settings. An optional check at
boot only says that there is something to fetch.

### Code from AmiBackup

| Part | Use |
|---|---|
| `archive`, `util`, `bio`, `pattern`, `report`, `clib`, `plat_amiga`, `plat_host`, the Linux GUI layer | Kept **identical** in both projects. A test fails when they differ. Extra system calls go in a file of their own |
| `catalog` | Starting point only. AmiBackup's format has full/incremental sets, date stamps as keys and at most 500 backups in a set. Here it is numbered revisions without sets |
| `seltree` | The tree window, adapted: ticks for "Never touch", and showing the mode of each line |
| `backup`, `restore`, `job`, `select` | Not used. Compare, publish, update, journal and rules are new |

### The window as built

`SetupSync` without a command, or its icon, opens it; `SetupSync SYS=DH2:` for
another partition, as does the button **System...**

* `gui.c`: main window, settings, new machine. `tree.c`: the tree with tick
  boxes, used for the review, "Never touch" and choosing a drawer.
* The review gives the engine one answer per path (`Pick.choose`), so the
  window and the Shell use the same Publish and Update.
* Changed on both sides: the line has `?` in place of a tick, and a click asks
  what to do. Ticking a drawer never answers these.
  **Both...** answers the whole list at once, or only the current drawer.
* **Ground...** makes the ground install (5d); `PUBLISH STARTER` is left in the Shell only.
* An interrupted update is settled before anything else can be started.

## 13. Order of work

1. **Format and compare**, on Linux: catalogs, archives, scan, three-way
   compare, `STATUS`. Tests for every row of the table in section 4.
2. **Publish, Update, Undo** in the Shell. Tests stop the program at every
   journal step and check that finish and undo both work.
3. **Rules and first sync.** Compare the real machines (read only) and correct
   the built-in list.
4. **Rollback and Revert.**
5. **The window.**
6. **Trials:** copies of an emulated installation first, then the emulated
   machine against the NAS, then the real Amigas one at a time.

Until step 6 has passed, `ENVARC:` and `S:` are not synced on real machines.

## 14. What exists already

**AmiSync** (Aminet, comm/net, MIT licence) is a Syncthing client for AmigaOS.
It keeps folders in sync continuously between Amigas and other computers, with
ignore patterns, conflict copies and a versions drawer. It needs a 68020,
AmiSSL and about 4 MB.

It is good for a shared data or project drawer. For whole installations it
differs from this design: changes and deletions spread by themselves, without a
preview, and its readme describes no revisions of a whole setup to roll back to.
The readme does not say what happens to protection bits and comments. This is
from the readme only, it has not been tested here.

Do not let both programs handle the same drawers.

## 15. Open questions

| # | Question | Assumed until answered |
|---|---|---|
| 2 | Can all machines reach the NAS over SMB? | Yes |
| 3 | CPU in each machine? | Different: CPU libraries are always `local` |

To verify by test: power loss (the tests stop the program, not the disk); renaming files in use on FFS, PFS3 and SFS; whether the lock
holds over SMB; how fast a first publish of a full installation is.

## Disk packages

A way to give a whole disk to others (`Web-Distribution/README.md`; files in FORMAT.md).

* **A package looks like a master**, so the engine reads it with the code it has. It is
  repacked, not copied: a master still holds the data of files that were removed later.
* **Release numbers of its own.** The users see no gaps, and starting the master over with a
  new ground install is just another release to them.
* **Startup files are put together.** A master has them as they were at the ground install,
  and apart from that their lines now. DEPLOY plays the difference between the revisions; a
  package has both in one release, so the script brings the file up to date and keeps its
  `;NOSYNC` blocks.
* **One file changes, `Package`, and it goes last**, so nobody sees half a release and
  everything else may be cached.
* The server only hands out files; the script only reads the master.
* **The program only fetches from a package.** `ms_package()` knows one by its `Package` file;
  `ms_lock()` refuses it, so nothing that changes a master can start, and no machine is noted
  there. The current revision is the last one `Package` names.
* **A new disk gets the newest release at once**, not the first one and then the changes: every
  release has the whole disk, and files on the package's ignore list would stay at release 1.
* **The clock may be wrong or missing.** Releases are numbers. What an update is about to replace
  is read whatever its date says; normal machines trust size and date, as before.
* **HTTP** (`web.c`, `net_amiga.c`, `host/net_host.c`): the small files are kept in
  `S/SetupSync/Web`, laid out like a package, so that `master.c` reads them there. The volumes are
  streamed: an update first walks the list for what it will need, joins neighbours into ranges,
  and then asks for each range once. HTTP/1.0 with keep-alive, so that no answer is chunked. A
  server without ranges works too, only slower.
* The web is not asked at every start, only by Check, Update, Roll back and History.
* **Login** (HTTP Basic): in `S/SetupSync/Login` with the address it is for. Every system has its
  own, also when it is installed from another one, so that the server's log tells who it was.
