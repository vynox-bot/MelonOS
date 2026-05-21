Drop a .wad file here and rebuild MelonOS to run Doom.

Each .wad is embedded into the kernel binary and appears in the VFS under /wads/.
The Doom window will automatically find and load the first .wad it finds.

HOW TO GET A FREE WAD
─────────────────────
Option 1  FreeDoom (open-source, recommended)
  Download: https://freedoom.github.io/download.html
  Use:      freedoom1.wad  (single-player episode, ~30 MB)
        or  freedoom2.wad  (full game, ~45 MB)

Option 2  Doom Shareware (doom1.wad, ~4 MB — commercial freeware)
  Available at many classic DOS game archives.

REBUILD AFTER ADDING A WAD
───────────────────────────
  make clean && make

The disk image (melon.img) is automatically grown to 32 MB to hold
the embedded WAD.  QEMU is launched with 256 MB of RAM so there is
plenty of room for the engine's zone allocator.

NOTE: File names are truncated to 31 characters inside the VFS.
Each .wad placed here occupies one VFS node slot (max 64 total).
