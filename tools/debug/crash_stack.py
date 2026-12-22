"""Where a game crash happened, from its minidump.

    pip install minidump
    python tools/debug/crash_stack.py "%LOCALAPPDATA%/GGST/Saved/Crashes/UE4CC-Windows-<id>_0000/UE4Minidump.dmp"

The crash report's own call stack is often useless (ntdll repeated). This prints the exception, the faulting address
as module+offset, the registers, and every value on the crashing thread's stack that points into the game, UE4SS or
the mod (main.dll): return addresses, read top-down, so the first main.dll entry is the mod code nearest the crash.
Offsets in main.dll match the build that crashed: look them up in that build's .pdb (or a map file).
"""
import struct
import sys

try:
    from minidump.minidumpfile import MinidumpFile
except ImportError:
    sys.exit("pip install minidump")

REGS = ["Rax", "Rcx", "Rdx", "Rbx", "Rsp", "Rbp", "Rsi", "Rdi", "R8", "R9", "R10", "R11", "R12", "R13", "R14", "R15", "Rip"]
KEEP = ("ggst", "main.dll", "ue4ss")


def main(argv=None):
    args = argv if argv is not None else sys.argv[1:]
    if len(args) != 1:
        sys.exit(__doc__)
    path = args[0]
    dump = MinidumpFile.parse(path)
    mods = dump.modules.modules

    def where(a):
        for m in mods:
            if m.baseaddress <= a < m.endaddress:
                return f"{m.name.split(chr(92))[-1]}+{a - m.baseaddress:#x}"
        return None

    rec = dump.exception.exception_records[0]
    e = rec.ExceptionRecord
    info = [hex(x) for x in e.ExceptionInformation[:e.NumberParameters]]
    print(f"{e.ExceptionCode} at {where(e.ExceptionAddress) or hex(e.ExceptionAddress)} {info}")
    for m in mods:
        if any(k in m.name.lower() for k in KEEP):
            print(f"  {m.name}  base {m.baseaddress:#x}")
    raw = open(path, "rb").read()
    ctx = raw[rec.ThreadContext.Rva:rec.ThreadContext.Rva + rec.ThreadContext.DataSize]
    regs = dict(zip(REGS, struct.unpack_from("<17Q", ctx, 0x78)))  # x64 CONTEXT: Rax at 0x78
    print("registers:", "  ".join(f"{k}={v:#x}" for k, v in regs.items()))
    print("stack (nearest the crash first):")
    data = dump.get_reader().read(regs["Rsp"], 0x2000)
    for i in range(0, len(data) - 7, 8):
        w = where(struct.unpack_from("<Q", data, i)[0])
        if w and any(k in w.lower() for k in KEEP):
            print(f"  rsp+{i:#06x}  {w}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
