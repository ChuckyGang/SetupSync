# SetupSync

> *"Vibecoded software might be argued with, but this is an experiment in
> what AI-assisted development can produce when given a clear goal and a
> demanding user."*

**Director:** John Hertell — chucky(at)thegang.nu
**Code:** Claude Code (Anthropic)

---

Keeps the installed software the same on several Amigas, through a master
directory on a NAS. Only `SYS:` is synced, and never the settings that belong to
one machine. AmigaOS 3.1, 68000 or better.

**V0.4 is a test version. Have a backup of every machine you use it on.** It is
used on emulated Amigas and has only been tried a little on a real one.

* **[Short manual](docs/MANUAL.md)**: set up a template, make new machines, publish,
  update and roll back.
* **Download:** click **Releases** on the
  [project page](https://github.com/ChuckyGang/SetupSync), then **Assets**.
* **Give a whole disk to others** over the web, with updates: see *Disk packages* in the
  manual. What the publisher needs is not in the LhA archive, but in
  [Web-Distribution](https://github.com/ChuckyGang/SetupSync/tree/main/Web-Distribution).
* **Problems:** please open an issue there. Never attach your master directory: it
  holds your whole system, network passwords included.
* **Translations** are welcome: see `catalogs/README.txt`.

## In short

Start it from its icon, or type `SetupSync` (`SetupSync SYS=DH2:` works on another
partition). **Settings** first: a name, the master, what this machine keeps for
itself. **Publish** and **Update** show every file with a tick box; nothing happens
before you press the button below the list. **New machine** fills an empty
partition. In the Shell:

    SetupSync SETUP MACHINE=Warp1260 DESCRIPTION="A1200, 68060, RTG" MASTER=SMB0:SetupSync/OS31
    SetupSync SETUP NEVER=Tools/Own|C/Mine SYNC=AHI NOSYNC=Icons
    SetupSync STATUS
    SetupSync PUBLISH COMMENT="Installed MUI 5"
    SetupSync UPDATE
    SetupSync ROLLBACK=4      (or ROLLBACK=4 ALL: the master too)
    SetupSync UNDO

Use one master directory per AmigaOS version. A new machine, onto an empty partition:

    SetupSync PUBLISH GROUND                                      (on the template: starts the master over)
    SetupSync DEPLOY TO=DH2: MACHINE=A3000 MASTER=SMB0:SetupSync/OS31

PUBLISH and UPDATE show what they would do and ask first; at the question you can
type a path or pattern to leave it out. PREVIEW only shows it.

`make` builds the Amiga program, `make test` runs the tests on Linux, `make
amigatest` runs the Amiga program under vamos, `make guitest` drives the window. See `docs/`.

Startup files (`S/#?Startup#?`) are synced line by line: only what was added,
changed or removed since the last sync. Lines for one machine only:

    ;NOSYNC
    SYS:MuTools/MuFastZero ON >NIL:
    ;ENDNOSYNC

What only this machine needs (graphics card, AHI, network) is found by the program,
and then ignored by the sync:

    SetupSync DIFF                    shows it
    SetupSync IGNORE                  this machine keeps it for itself

Software for other machines always goes through PUBLISH and UPDATE, so that every
change comes in order, on top of what it needs.
