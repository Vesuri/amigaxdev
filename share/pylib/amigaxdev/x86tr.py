#!/usr/bin/env python3
"""The shared x86 translator, vendored by a port at translator/ (see amigaxdev.vendor).

    python3 -m amigaxdev.x86tr verify|diff|sync|baseline|fleet ...
"""
import sys

from .vendor import Tree, main

TREE = Tree('x86-translator', 'x86-translator/translator', 'translator', 'x86tr')

if __name__ == '__main__':
    sys.exit(main(TREE))
