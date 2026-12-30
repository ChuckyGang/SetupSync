# SetupSync file formats, version 1

Integers are big-endian. A *string* is a `u16` length and that many ISO-8859-1
bytes. Dates are AmigaDOS DateStamps (three `u32`: days, minutes, ticks).
Checksums are CRC-32 (as in zlib). `test/ssformat.py` is an independent reader
written from this document.

## Files

    <Master>/Revs/r000014.cat          all files of revision 14
    <Master>/Revs/r000014-F.001        file data new in revision 14 (.002, ...)
    <Master>/Revs/r000014.cat.tmp      being written, not a revision
    <Master>/Revs/r000014.txt          Machine, Date, Comment, State (text)
    <Master>/Master                    Workbench=<main version> (text)
    <Master>/Machines/<name>.txt       Id, Description, Revision, Seen (text)
    <Master>/Lock                      who publishes now (text)
    SYS:S/SetupSync/Machine         this machine's settings (text)
    SYS:S/SetupSync/Scan.cat        this machine now; made again every time
    SYS:S/SetupSync/State/000007.base    the master at this machine's last sync
    SYS:S/SetupSync/State/000007.local   this machine at its last sync
    SYS:Prefs/Env-Archive/SetupSyncRevision   the revision as text, for scripts; only a copy
    SYS:S/SetupSync/Undo/000003/    one update: Stage/, Old/, base and local
                                       .new and .old, and Plan, Done or Undoing

In State the highest number with a `.base` counts; its `.local` must exist.

The current revision is the highest numbered `.cat`. If it is damaged that is
an error: a reader must not fall back to an older one.

## Catalog

| Type | Contents |
|---|---|
| 4 bytes | `SSKC` |
| u16 | format version, 1 |
| u8 | `M` = revision on the master, `L` = files as they are on a machine |
| u8 | zero |
| u32 | revision, 0 in `Scan.cat` |
| date | when it was made. Information only |
| string | name of the machine that made it |

Then one record per file, drawer and link:

| Type | Contents |
|---|---|
| u8 | type: 1 file, 2 drawer, 3 soft link, 4 hard link to a file, 5 hard link to a drawer |
| u8 | flags: bit 0 = exists but cannot be read (only in `Scan.cat`); bit 1 = starter file, only for DEPLOY (on the master), or never synced (in `Scan.cat`) |
| string | path relative to `SYS:`, `/` between names |
| u32 | size |
| u32 | protection bits, without the A bit |
| date | date |
| u32 | CRC-32 of the contents |
| string | comment |
| string | link target; for hard links relative to `SYS:` |
| u32 | revision whose data files hold the contents, 0 = none (not a file, empty, or an `L` catalog) |
| u16 | number of the data file |
| u32 | offset of the entry in it |

Then `SSKZ`, `u32` number of records, `u32` CRC-32 of everything before it.

Records are sorted by path in upper case, with `/` lower than any other
character. Two paths that differ only in case are the same path and may not
both occur. A reader refuses a catalog that is not in order.

## Data files

Archive volumes of AmiBackup, unchanged (its `docs/FORMAT.md`, section 3).
Every revision counts as a full backup with the stamp `r000014`, and the source
number is always 0.

## Plan

`SSKP`, `u16` version 1, then per step: `u8` 1, `u8` old exists, `u8` new exists,
`u8` only attributes change, string: path under which the old file is kept (or
empty), then the old and the new record as in a catalog, those that exist. The
end: `u8` 0, `u32` number of steps, `u32` CRC-32 of everything before it. Step
*n* (from 0) uses `Stage/<n/64>/<n>` and `Old/<n/64>/<n>`.

## Startup files

(Until 26.12.2026 the drawer was `SYS:SetupSync-Data`; it is moved when the program starts.)

On the master: ordinary file records `SetupSync-Data/Startup/<path>`, only the text.
On a machine: `State/NNNNNN.text` beside `.base` and `.local`, and `text.new`,
`text.old` in an update's Undo directory. `SSTX`, u16 version 1, then for every
file u8 1, path, u8 first (1 = incoming, 2 = outgoing differences not answered
yet), the master's text, this machine's text (each u8 exists, u32 length, bytes);
u8 0 and the CRC-32 of all before it. Bit 1 of a plan step's meta byte: the step
writes a startup file.

## Record flags

1 unreadable (scan only), 2 starter file, 4 taken out of the master.

## Ground install

`Revs/Ground`: `Id=<8 hex digits>`, missing on a master made without one. In a
machine's `State/*.base` and `*.local` the machine name in the header is then
the byte 1 followed by that id.

## The ignore pack

`SYS:S/SetupSync/Kits/Ignore pack.cat` on a machine is a catalog of what only this machine
ignores, without data. Record flag 4 marks a drawer that is there only because something in
it is. Every other `.cat` in that drawer counts in the same way: V0.2 kept the lists of its
install packs there. What V0.2 saved of them on the master, `Kits/<name>`, is not read.

## Disk packages

Made by `Web-Distribution/package.py` from a master. A package has the files of a master (`Master`,
`Revs/Ground`, `Revs/rNNNNNN.cat`, `.txt` and `-F.NNN`), but its own numbers: *releases*, from
1 without gaps, and its own id in `Revs/Ground`, which stays the same even if the master is
started over. There is no `Lock`, `Machines` or `Rules`. The machine name in catalogs and `.txt`
files is the name of the package. A file, once released, never changes and is never removed.

The only file that changes is `Package`, text in ISO-8859-1 with one LF per line:

    SetupSync package 1
    Name=My Disk
    Id=1a2b3c4d
    Address=http://www.example.com/a-long-secret-name/
    Clock=Ignore
    Skip=Network CPU
    Ignore=Devs/NetInterfaces
    Release=1 2026-12-28 15:30:00 54321098 First release
    Release=2 2027-01-10 20:00:00 120345 New SysInfo
    End

`Id` is the one in `Revs/Ground`. `Address` may be missing (only given away as an archive).
`Skip` names the settings groups that a disk installed from the package does not sync, all others
are synced; without the line it starts as any new machine.
A file without `Release` lines but with an `Address` is a link: the package is at that address.
`Clock=Ignore` (may be missing): no questions about a clock that is not set; `Clock=Ignore` or
`Clock=Ask` in a machine's `Machine` file goes before it.
`Ignore` may occur up to 64 times, at most 159 characters: a path that is installed on a new disk, but that an
update never touches. `Release`: number, date, time, bytes of all files of that release,
comment. A reader skips lines it does not know, and refuses the file if `End` is missing.

**The newest release is the last one `Package` names.** It is written and uploaded after
everything else, so a higher numbered catalog that it does not name is not finished.

Files taken out of the master or excluded from the package are not in the catalog if they
never were in a release. Otherwise they are kept with flag 4, as the last release had them.
