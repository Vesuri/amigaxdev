#!/usr/bin/env python3
"""The shared DOS-port runtime, vendored by a port at src/runtime/ (see amigaxdev.vendor).

    python3 -m amigaxdev.dosrt verify|diff|sync|baseline|fleet ...
"""
import sys

from .vendor import Tree, main

TREE = Tree('dos-runtime', 'dos-runtime', 'src/runtime', 'dosrt')

if __name__ == '__main__':
    sys.exit(main(TREE))
