================================================================================
                      SetupSync - Localization (Catalogs)
================================================================================

SetupSync uses the AmigaOS locale.library catalog system for translation.

  * All translatable strings live in  SetupSync.cd  (the catalog description -
    the single source of truth).
  * The C build generates  ../src/setupsync_strings.h  from it (string ids +
    the built-in ENGLISH defaults compiled into the program).
  * Translators produce a  <language>.ct  file and compile it into a binary
    <language>/SetupSync.catalog.

locale.library only exists on AmigaOS 2.1 (Kickstart V38) and later.  On
Kickstart 2.04 (V37) SetupSync runs unchanged and simply shows the built-in
English strings - no catalog is loaded, nothing fails.  The Linux builds
always show the English strings.

What is translated: the window, every message, and most of the Shell output.
What stays English on purpose: the command help, the short words at the start
of the lines STATUS shows (new, changed ...), and what the user types: Y, N,
YES and DELETE.


--------------------------------------------------------------------------------
 TOOLCHAIN
--------------------------------------------------------------------------------
The standard FlexCat / CatComp tools understand SetupSync.cd directly.  For a
self-contained build (no FlexCat installed) a small reproducible generator is
provided: ../support/gencat.py  (used automatically by the Makefile to produce
setupsync_strings.h).  It also creates templates and compiles catalogs:

  Generate the C header (done automatically by `make`):
    python3 ../support/gencat.py header SetupSync.cd ../src/setupsync_strings.h

  Create a fresh translation template (or `make catalog-template LANG=deutsch`):
    python3 ../support/gencat.py ct SetupSync.cd deutsch.ct deutsch

  Compile a finished translation into a binary catalog:
    python3 ../support/gencat.py catalog SetupSync.cd deutsch.ct deutsch/SetupSync.catalog

FlexCat equivalents (if you prefer the real tools):
    flexcat SetupSync.cd NEWCTFILE deutsch.ct
    flexcat SetupSync.cd deutsch.ct CATALOG deutsch/SetupSync.catalog


--------------------------------------------------------------------------------
 TRANSLATING
--------------------------------------------------------------------------------
1. Generate a template:        make catalog-template LANG=deutsch
   (writes catalogs/deutsch.ct, pre-filled with the English text)
2. Edit deutsch.ct: translate the line under each MSG_ identifier.
   * Keep every printf placeholder (%s %lu %c ...) - same count and order.
     %% is a literal percent sign.
   * Keep the "|" separators in button strings ("Install|Cancel").
   * Keep button labels short: five of them share one row of the window.
   * Text that ends in "\n" is a complete line; keep the newline.
   * The Amiga character set is ISO-8859-1 (Latin-1); save the file as Latin-1.
3. Check it: make catalog-check LANG=deutsch
4. Compile:  make catalog LANG=deutsch   (or the gencat.py command above)


--------------------------------------------------------------------------------
 INSTALLING A CATALOG
--------------------------------------------------------------------------------
Copy the compiled catalog to either of locale.library's search paths:

    LOCALE:Catalogs/deutsch/SetupSync.catalog      (system-wide)
    PROGDIR:Catalogs/deutsch/SetupSync.catalog     (next to the SetupSync binary)

Set your preferred language in the Locale Preferences and relaunch SetupSync.


--------------------------------------------------------------------------------
 EDITING SetupSync.cd (developers)
--------------------------------------------------------------------------------
  * ALWAYS append new messages at the END of the file, never insert in the
    middle - string ids are positional and must stay stable so existing
    translated catalogs keep matching.
  * Encode line breaks as \n, tabs as \t, embedded quotes as \", backslash as \\,
    other Latin-1 characters as \xNN.
  * One logical string per message (use \n for internal newlines).
  * Run `make strings` (or just `make`) after editing to regenerate the header.
================================================================================
