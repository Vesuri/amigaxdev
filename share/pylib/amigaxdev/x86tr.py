#!/usr/bin/env python3
"""The shared x86 translator, vendored by a port at translator/ (see amigaxdev.vendor).

    python3 -m amigaxdev.x86tr verify|diff|sync|baseline|fleet ...
    python3 -m amigaxdev.x86tr affected OLD NEW [--trace NAME=DIR]...   (amigaxdev.x86affected)
"""
import sys

from .vendor import Tree, main

TREE = Tree('x86-translator', 'x86-translator/translator', 'translator', 'x86tr')

if __name__ == '__main__':
    if sys.argv[1:2] == ['affected']:
        from .x86affected import main as affected
        sys.exit(affected(sys.argv[2:]))
    sys.exit(main(TREE, epilog="other commands:\n  affected            the checks a change of the "
                  "generated code reaches (amigaxdev.x86affected; affected --help)"))
