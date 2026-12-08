"""amigaxdev.ledger's read log (`run --watch PATH`): the ledger puts this directory first on
PYTHONPATH, so every Python process a check starts loads it. It appends to
$AMIGA_LEDGER_READS each file under a watched path ($AMIGA_LEDGER_WATCH, absolute,
colon-separated) that the process opens for reading, and each subprocess argument naming
one (a compiler, assembler or tool reading it), once per process:

  open PATH        a file opened for reading
  arg PATH         a subprocess argument, also its -IPATH and NAME=PATH forms

PATH is absolute, its directory resolved. Paths only: the log never holds file contents. Processes
that are not Python (a shell's cat, make's own reads) are not seen; what they read is
covered only when a Python process names it to them.

A sitecustomize found later on sys.path still runs.
"""
import os
import sys

_LOG = os.environ.get("AMIGA_LEDGER_READS")
_WATCH = tuple(w.rstrip("/") + "/" for w in os.environ.get("AMIGA_LEDGER_WATCH", "").split(":") if w)


def _reading(mode, flags) -> bool:
    if isinstance(mode, str):
        return "r" in mode or "+" in mode
    if isinstance(flags, int):
        return flags & os.O_ACCMODE != os.O_WRONLY
    return True


def _install() -> None:
    seen = set()
    busy = [False]
    dirs = {}

    def real(p):
        d, name = os.path.split(os.path.normpath(p))
        r = dirs.get(d)
        if r is None:
            r = dirs[d] = os.path.realpath(d)
        return os.path.join(r, name)

    def note(kind, path, cwd=None):
        try:
            p = os.fsdecode(path)
        except TypeError:
            return
        if not p:
            return
        p = real(os.path.join(cwd or os.getcwd(), p))
        if not (p + "/").startswith(_WATCH):
            return
        line = f"{kind} {p}\n"
        if line in seen:
            return
        seen.add(line)
        busy[0] = True
        try:
            fd = os.open(_LOG, os.O_WRONLY | os.O_APPEND | os.O_CREAT, 0o644)
            try:
                os.write(fd, line.encode())
            finally:
                os.close(fd)
        finally:
            busy[0] = False

    def hook(event, args):
        if busy[0]:
            return
        if event == "open":
            if isinstance(args[0], (str, bytes, os.PathLike)) and _reading(args[1], args[2]):
                note("open", args[0])
        elif event == "subprocess.Popen":
            argv, cwd = args[1], args[2]
            if isinstance(argv, (str, bytes, os.PathLike)):
                argv = [argv]
            for a in argv or ():
                if isinstance(a, (str, bytes, os.PathLike)):
                    s = os.fsdecode(a)
                    for part in (s, s[2:] if s.startswith("-I") else "", s.partition("=")[2]):
                        if part and "/" in part:
                            note("arg", part, os.fsdecode(cwd) if cwd else None)

    sys.addaudithook(hook)


def _chain() -> None:
    """Run the next sitecustomize on sys.path, as Python would have without this one."""
    import importlib.util
    here = os.path.dirname(os.path.realpath(__file__))
    for d in sys.path:
        if not d or os.path.realpath(d) == here:
            continue
        f = os.path.join(d, "sitecustomize.py")
        if os.path.isfile(f):
            spec = importlib.util.spec_from_file_location("_amigaxdev_next_sitecustomize", f)
            spec.loader.exec_module(importlib.util.module_from_spec(spec))
            return


if _LOG and _WATCH:
    _install()
_chain()
