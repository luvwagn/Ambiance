#!/usr/bin/env python3
"""Find inline OS calls whose register arguments a helper call can clobber.

GCC (m68k-amigaos, -Os) can move a library helper call such as __mulsi3
(32-bit multiply on the 68000) or strlen between loading an inline OS
call's register arguments (a0/a1/d0/d1, base in a6) and the call itself.
The helper then clobbers a0/a1/d0/d1 and the OS call gets garbage: this
made CopyMem copy from UtilityBase onto the stack when list entries were
18 bytes (count * 18 became a __mulsi3 call).

The pattern in the compiler's assembly, all in one straight run of code (no
label or branch between: GCC 13.4's bug was within one basic block): one of
the scratch registers d0/d1/a0/a1 set, a load into a6, a jsr/bsr to anything
other than a6@(...) (after the a6 load, the setting before or after it), then
the #APP block of the OS call, with that register not set again after the
call. A call before the arguments are loaded, or with the arguments in
d2-d7/a2-a5 (which calls preserve), is harmless: GCC 16.2-rc28 makes both (a
helper called after a6 is loaded, the arguments loaded after it). A base GCC
keeps in a6 across earlier code, a6 being preserved by calls, is harmless.
Usage: check_syscalls.py file.s ...  (exit 1 if any are found);
check_syscalls.py --selftest checks the rule on the cases below.
"""
import re
import sys

SCRATCH = ("d0", "d1", "a0", "a1")
LOAD_A6 = re.compile(r"^\s+move(a)?\.l\s+[^,]+,a6\s*$")
CALL = re.compile(r"^\s+(jsr|jbsr|bsr)\s+(\S+)")
APP = re.compile(r"^#APP")
LABEL = re.compile(r"^[A-Za-z_.$][\w.$]*:")
BRANCH = re.compile(r"^\s+(j(?!sr)[a-z]+|b(?!sr)[a-z]{1,3}|db[a-z]+)\s")   # jeq, jra, bne, dbra...
INSN = re.compile(r"^\s+([a-z][\w.]*)\s+(.*?)\s*$")


def operands(s):
    """Split an operand list at its top-level commas."""
    out, depth, cur = [], 0, ""
    for ch in s:
        if ch in "([":
            depth += 1
        elif ch in ")]":
            depth -= 1
        if ch == "," and depth == 0:
            out.append(cur.strip())
            cur = ""
        else:
            cur += ch
    out.append(cur.strip())
    return out


def regs_in_list(s):
    """The registers a movem list (d0-d1/a0) names."""
    rs = set()
    for part in s.split("/"):
        m = re.fullmatch(r"([da])([0-7])-([da])([0-7])", part)
        if m and m.group(1) == m.group(3):
            rs |= {f"{m.group(1)}{n}" for n in range(int(m.group(2)), int(m.group(4)) + 1)}
        elif re.fullmatch(r"[da][0-7]", part):
            rs.add(part)
    return rs


def written(line):
    """The scratch registers an instruction writes (as its destination)."""
    m = INSN.match(line)
    if not m:
        return set()
    op, ops = m.group(1), operands(m.group(2))
    if op.startswith("exg"):
        return {o for o in ops if o in SCRATCH}
    if op.startswith("movem") and len(ops) == 2:
        return regs_in_list(ops[1]) & set(SCRATCH)
    if op.startswith(("cmp", "tst", "btst", "pea", "chk")):     # read only
        return set()
    d = ops[-1]
    return {d} if d in SCRATCH else set()


def scan_lines(lines):
    found = []
    func = "?"
    set_before = set()      # scratch registers set in this block so far
    stale = set()           # ...and since overwritten by a call's clobbers
    calls = []
    armed = False           # a6 loaded in this block
    for i, line in enumerate(lines):
        if LABEL.match(line):
            if not line.startswith("L"):
                func = line.rstrip(":")
            set_before, stale, calls, armed = set(), set(), [], False     # a new basic block
            continue
        if BRANCH.match(line):
            set_before, stale, calls, armed = set(), set(), [], False
            continue
        if LOAD_A6.match(line):         # the base: only calls after it count
            armed, stale = True, set()
            continue
        m = CALL.match(line)
        if m and not m.group(2).startswith("a6@"):
            if armed:
                stale |= set_before
            calls.append(m.group(2))
            continue
        if APP.match(line):
            nxt = next((l for l in lines[i + 1:i + 4] if "jsr" in l), "")
            if armed and stale and "a6@" in nxt:
                found.append((func, i + 1, ", ".join(calls), nxt.strip(), sorted(stale)))
            set_before, stale, calls, armed = set(), set(), [], False
            continue
        w = written(line)
        set_before |= w
        stale -= w
    return found


def scan(path):
    return scan_lines(open(path).read().splitlines())


# (assembly, whether it must be found)
SELFTEST = [
    # GCC 13.4's CopyMem: the arguments set, then __mulsi3, then the call
    ("_f:\n\tmove.l _SysBase,a6\n\tmove.l d3,a0\n\tmove.l sp,a1\n\tmove.l d2,-(sp)\n\tpea 18.w\n"
     "\tjsr ___mulsi3\n\taddq.l #8,sp\n#APP\n\tjsr a6@(-624:W)\n#NO_APP\n", True),
    # an argument set before a6 is loaded, then a helper
    ("_f:\n\tmove.l d3,a0\n\tmove.l _SysBase,a6\n\tjsr _strlen\n#APP\n\tjsr a6@(-624:W)\n#NO_APP\n", True),
    # a helper before the base is loaded (GCC keeps the base's load next to the call)
    ("_f:\n\tmoveq #1,d1\n\tjsr _strlen\n\tmove.l _DOSBase,a6\n#APP\n\tjsr a6@(-30:W)\n#NO_APP\n", False),
    # movem into a scratch register, then a helper
    ("_f:\n\tmovem.l (sp),d0-d1\n\tmove.l d4,a6\n\tjsr _x\n#APP\n\tjsr a6@(-30:W)\n#NO_APP\n", True),
    # rc28's net.c: the helper first, then d0/d1 (d2, cleared before it, is preserved)
    ("_f:\n\tmove.l d4,a6\n\tmove.l a5,-(sp)\n\tclr.l d2\n\tjsr _amb_strlcpy\n\tmoveq #2,d0\n"
     "\tmoveq #1,d1\n#APP\n\tjsr a6@(-30:W)\n#NO_APP\n", False),
    # rc28's tls.c: a call with no arguments after a helper
    ("_f:\n\tclr.l -(sp)\n\tmove.l d2,a6\n\tmove.l a5,-(sp)\n\tjsr _own\n#APP\n\tjsr a6@(-0x2a:W)\n#NO_APP\n", False),
    # an argument in a preserved register across the helper
    ("_f:\n\tmove.l d3,a2\n\tmove.l _SysBase,a6\n\tjsr _x\n\tmove.l a2,a1\n#APP\n\tjsr a6@(-414:W)\n#NO_APP\n", False),
    # a compare does not set a register
    ("_f:\n\tcmp.l d0,d1\n\ttst.l a0\n\tjsr _x\n#APP\n\tjsr a6@(-30:W)\n#NO_APP\n", False),
    # a branch between: another block
    ("_f:\n\tmove.l d3,a0\n\tjsr _x\n\tjne L5\n\tmove.l d3,a0\n#APP\n\tjsr a6@(-30:W)\n#NO_APP\n", False),
]


def main():
    if sys.argv[1:] == ["--selftest"]:
        bad = 0
        for n, (asm, want) in enumerate(SELFTEST):
            got = bool(scan_lines(asm.splitlines()))
            if got != want:
                print(f"check_syscalls self-test {n}: found {got}, should be {want}")
                bad += 1
        sys.exit(1 if bad else 0)
    bad = 0
    for path in sys.argv[1:]:
        for func, line, calls, osc, regs in scan(path):
            print(f"{path}:{line}: {func}: {calls} called after {'/'.join(regs)} set for '{osc}'")
            bad += 1
    if bad:
        print(f"{bad} inline OS call(s) can receive clobbered arguments")
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
