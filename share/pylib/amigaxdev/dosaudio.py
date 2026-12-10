#!/usr/bin/env python3
"""The shared DOS-port audio (share/dos-runtime/audio), vendored at src/audio/ by a port that
keeps its own runtime (see amigaxdev.vendor). A port that vendors the whole runtime
(amigaxdev.dosrt) already has it at src/runtime/audio and does not use this.

    python3 -m amigaxdev.dosaudio verify|diff|sync|baseline|fleet ...

The port gives the audio a port_config.h with the audio options only (share/dos-runtime/PORT.md,
"Audio"); the rhythm-drum kit tool is share/dos-runtime/tools/fm-drum-kit, run from the install.
"""
import sys

from .vendor import Tree, main

TREE = Tree('dos-audio', 'dos-runtime/audio', 'src/audio', 'dosaudio')

if __name__ == '__main__':
    sys.exit(main(TREE))
