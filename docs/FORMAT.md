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

## Install packs and the ignore pack

`Kits/<name>/Revs` on the master has the files of `Revs`: catalog, data, text.
Every revision holds the data of all its files. `SYS:S/SetupSync/Kits/<name>.cat`
on a machine is a copy of the catalog of the revision it has;
`Ignore pack.cat` there is a catalog of what only this machine ignores, without data. Record flag 4 marks
a drawer that is there only because something in it is.

`SetupSync-Data/Startup/S/<file>` in an install pack is a text with the changes of one
startup file:

    ;CHANGE
    ;BEFORE <line>        its place; or ;AFTER <n> <line>, with n empty or
                          unimportant lines between; or ;END
    -<line>               a line that goes
    +<line>               a line that comes
