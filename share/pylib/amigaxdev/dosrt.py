#!/usr/bin/env python3
"""The shared DOS-port runtime, vendored by a port at src/runtime/ (see amigaxdev.vendor).

    python3 -m amigaxdev.dosrt verify|diff|sync|baseline|fleet ...
    python3 -m amigaxdev.dosrt lint PROJECT [--port DIR]... [--names FILE]...
        the vendored tree and the port's option sets (amigaxdev.dosrtlint)
"""
import sys

from .vendor import Tree, main

TREE = Tree('dos-runtime', 'dos-runtime', 'src/runtime', 'dosrt')

if __name__ == '__main__':
    if sys.argv[1:2] == ['lint']:
        from . import dosrtlint
        sys.exit(dosrtlint.project_main(sys.argv[2:]))
    sys.exit(main(TREE))
