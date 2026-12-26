#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Tommy McLeroy. Part of cps2recomp.
"""Translates the game's 68000 program to C++.

  recomp.py --program work/<id>/program.bin --entries work/<id>/entries.txt --out work/<id>/gen

The program is the deciphered ROM (the port writes it: --dump-program). Starting from the reset vector and
the addresses in the entries file (places the game was seen to reach by computed jumps, interrupts and
returns; the port adds to it with --record-entries), every instruction that can be reached by fixed branches
and calls is decoded. The instructions are cut into blocks (a block starts wherever control can arrive) and
the blocks gathered into routines: a call's target starts one, and it takes in what its branches reach.
Each routine becomes a C++ function (runtime/native.h says how they are written).

Output: native_NNN.cpp (the routines), native_decl.h, native_table.cpp (which block is in which routine).
"""

import argparse
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import guess as guesser  # noqa: E402
import m68k  # noqa: E402

ROUTINE_BLOCKS = 600      # a routine takes in at most this many blocks
FILE_LINES = 12000        # about this many lines to a generated file


def find_tables(mem, insns, limit, extended=True):
    """Jump tables the compiler's switch idiom leaves: 'move.w T(pc,dN.w),dM' followed by 'jmp T(pc,dM.w)' (or
    'jsr', a call by the table), the table of 16-bit offsets from T. The table runs up to the first place it sends to."""
    found = []
    for addr, insn in insns.items():
        if not (insn.flow == "jump" and insn.text.startswith("jmp $") or insn.flow == "calli" and insn.text.startswith("jsr $")) \
                or "(pc," not in insn.text:
            continue
        base = int(insn.text[5:insn.text.index("(")], 16)
        targets = []
        at = base
        end = limit
        while at + 2 <= end and len(targets) < 512:
            offset = (mem[at] << 8) | mem[at + 1]
            target = base + m68k.sext16(offset)
            # (offsets go both ways: a table can sit after the code it sends to)
            if target & 1 or target >= limit or abs(target - base) > 0x4000 or target < 0:
                break
            if not extended and target < base:
                break
            if extended and m68k.decode(mem, target).text == "?":
                break  # (not an instruction there: the table ended)
            targets.append(target)
            if target > base:
                end = min(end, target)
            at += 2
        # (one entry is a table too when it sends to just after itself)
        if len(targets) >= 2 or targets == [base + 2]:
            found += targets
            continue
        if not extended:
            continue
        # The other idiom: 'jmp T(pc,dN.w)' straight into a table of branches, one per state ('bra.w x' or 'jmp x.w',
        # 4 bytes; 'bra.s x', 2 bytes; 'jmp x.l', 6 bytes). The table runs while the entries are that branch, and stops
        # at the first place a branch of it sends to (the code after the table).
        first = (mem[base] << 8) | mem[base + 1]
        if first in (0x6000, 0x4EF8):
            step = 4
        elif first == 0x4EF9:
            step = 6
        elif first & 0xFF00 == 0x6000 and first & 0xFF not in (0, 0xFF):
            step = 2
        else:
            continue
        at, end, entries = base, limit, []
        while at + step <= end and len(entries) < 256:
            word = (mem[at] << 8) | mem[at + 1]
            if step == 4 and word == 0x6000:
                target = at + 2 + m68k.sext16((mem[at + 2] << 8) | mem[at + 3])
            elif step == 4 and word == 0x4EF8:
                target = m68k.sext16((mem[at + 2] << 8) | mem[at + 3]) & 0xFFFFFF
            elif step == 6 and word == 0x4EF9:
                target = int.from_bytes(mem[at + 2:at + 6], "big") & 0xFFFFFF
            elif step == 2 and word & 0xFF00 == 0x6000 and word & 0xFF not in (0, 0xFF):
                target = at + 2 + ((word & 0xFF) - 256 if word & 0x80 else word & 0xFF)
            else:
                break
            if target & 1 or target >= limit:
                break
            entries.append(at)
            if target > at:
                end = min(end, target)
            at += step
        found += entries
    return found


def table_entries(mem, base, limit):
    """What a jump into the table at base can reach: a table of branches ('bra.w'/'jmp x.w' 4 bytes, 'jmp x.l' 6,
    'bra.s' 2: its entries) or of 16-bit offsets from base (their targets, either way of base). Up to the first place
    an entry sends to past the table, or the first entry that is neither."""
    if base & 1 or base + 4 > min(len(mem), limit):
        return []
    first = (mem[base] << 8) | mem[base + 1]
    entries, at, end = [], base, limit
    if first in (0x6000, 0x4EF8, 0x4EF9) or (first & 0xFF00 == 0x6000 and first & 0xFF not in (0, 0xFF)):
        step = 4 if first in (0x6000, 0x4EF8) else 6 if first == 0x4EF9 else 2
        while at + step <= end and len(entries) < 256:
            word = (mem[at] << 8) | mem[at + 1]
            if step == 4 and word == 0x6000:
                target = at + 2 + m68k.sext16((mem[at + 2] << 8) | mem[at + 3])
            elif step == 4 and word == 0x4EF8:
                target = m68k.sext16((mem[at + 2] << 8) | mem[at + 3]) & 0xFFFFFF
            elif step == 6 and word == 0x4EF9:
                target = int.from_bytes(mem[at + 2:at + 6], "big") & 0xFFFFFF
            elif step == 2 and word & 0xFF00 == 0x6000 and word & 0xFF not in (0, 0xFF):
                target = at + 2 + ((word & 0xFF) - 256 if word & 0x80 else word & 0xFF)
            else:
                break
            if target & 1 or target >= limit:
                break
            entries.append(at)
            if target > at:
                end = min(end, target)
            at += step
        return entries
    while at + 2 <= end and len(entries) < 512:
        target = base + m68k.sext16((mem[at] << 8) | mem[at + 1])
        if target & 1 or target >= limit or target < 0 or abs(target - base) > 0x4000:
            break
        if m68k.decode(mem, target).text == "?":
            break
        entries.append(target)
        if target > base:
            end = min(end, target)
        at += 2
    return entries if len(entries) >= 2 else []


def find_pointer_tables(mem, insns, limit):
    """Tables of routine addresses read just before an indirect jump: 'movea.l T(pc,dN.w),aK' then 'jmp (aK)', or
    'lea T(pc),aN' (or 'lea T,aN') .. 'movea.l 0x0(aN,dM.w),aK' .. 'jmp (aK)' (or 'jsr'). Any number of entries (the
    guesses only take runs of four or more): the table runs while its long words are code addresses."""
    found = []
    order = sorted(insns)
    where = {a: n for n, a in enumerate(order)}
    rx_jump = re.compile(r"^(jmp|jsr) \((a[0-7])\)$")
    rx_pc = re.compile(r"^movea\.l \$([0-9A-F]+)\(pc,d[0-7]\.[wl]\),(a[0-7])$")
    rx_pcw = re.compile(r"^movea\.w \$([0-9A-F]+)\(pc,d[0-7]\.[wl]\),(a[0-7])$")  # (a table of 16-bit addresses)
    rx_idx = re.compile(r"^movea\.l (?:0x0)?\((a[0-7]),d[0-7]\.[wl]\),(a[0-7])$")
    rx_lea = re.compile(r"^lea \$([0-9A-F]+)(?:\(pc\))?,(a[0-7])$")
    rx_regidx = re.compile(r"^(jmp|jsr) (?:0x0)?\((a[0-7]),d[0-7]\.[wl]\)$")
    for addr in order:
        m = rx_regidx.match(insns[addr].text)
        if m:
            # 'lea T(pc),aN' .. 'jmp 0x0(aN,dM.w)': a table at T (branches or offsets); with 'movea.l 0x0(aN,dX.w),aN'
            # between, the bases are the long words of the table the lea names, each a table of its own
            reg, n, through = m.group(2), where[addr], False
            for back in range(1, 10):
                if n - back < 0:
                    break
                prev = order[n - back]
                text = insns[prev].text
                im = rx_idx.match(text)
                if im and im.group(2) == reg and im.group(1) == reg:
                    through = True
                    continue
                lm = rx_lea.match(text)
                if lm and lm.group(2) == reg:
                    table = int(lm.group(1), 16)
                    if through:
                        at = table
                        while at + 4 <= min(len(mem), limit) and at - table < 4 * 256:
                            v = int.from_bytes(mem[at:at + 4], "big")
                            if v & 1 or v >= limit or v < 0x400:
                                break
                            found += table_entries(mem, v, limit) + table_entries(mem, v + 2, limit)
                            at += 4
                    else:
                        found += table_entries(mem, table, limit)
                    break
                if insns[prev].flow not in ("next", "cond", "dbcc"):
                    break
            continue
        m = rx_jump.match(insns[addr].text)
        if not m:
            continue
        reg, table, via = m.group(2), None, None
        n = where[addr]
        for back in range(1, 10):
            if n - back < 0:
                break
            prev = order[n - back]
            text = insns[prev].text
            if via is None:
                pm = rx_pc.match(text)
                if pm and pm.group(2) == reg:
                    table = int(pm.group(1), 16)
                    break
                wm = rx_pcw.match(text)
                if wm and wm.group(2) == reg:
                    at = int(wm.group(1), 16)
                    while at + 2 <= len(mem) and len(found) < 1 << 20 and at - int(wm.group(1), 16) < 512:
                        v = m68k.sext16((mem[at] << 8) | mem[at + 1]) & 0xFFFFFF
                        if v & 1 or v < 0x400 or v >= limit or m68k.decode(mem, v).text == "?":
                            break
                        found.append(v)
                        at += 2
                    break
                im = rx_idx.match(text)
                if im and im.group(2) == reg:
                    via = im.group(1)
                    continue
            else:
                lm = rx_lea.match(text)
                if lm and lm.group(2) == via:
                    table = int(lm.group(1), 16)
                    break
            if insns[prev].flow not in ("next", "cond", "dbcc"):
                break
        if table is None or table & 1 or table + 4 > len(mem):
            continue
        at = table
        while at + 4 <= min(len(mem), limit) and at - table < 4 * 256:
            v = int.from_bytes(mem[at:at + 4], "big")
            if v == 0:  # (an empty slot in a table of handlers)
                at += 4
                continue
            if v & 1 or v >= limit or v < 0x400 or m68k.decode(mem, v).text == "?":
                break
            found.append(v)
            at += 4
    return found


def discover(mem, entries, limit, tables=True, stop=(), extended=True):
    """Decodes everything reachable. Returns (insns by address, block starts, call targets). Nothing is followed into
    the places in `stop` (but for the entries)."""
    insns = {}
    starts = set()
    calls = set()
    work = []
    stop = set(stop) - set(entries)

    def start(addr):
        if addr < limit and not addr & 1 and addr not in starts and addr not in stop:
            starts.add(addr)
            work.append(addr)

    for e in entries:
        start(e)
    seen_tables = set()
    while True:
        while work:
            addr = work.pop()
            while addr not in insns:  # (until it runs into code already decoded)
                insn = insns[addr] = m68k.decode(mem, addr)
                nxt = addr + insn.length
                if insn.flow in ("next", "cond", "dbcc"):
                    if insn.flow != "next":
                        start(insn.target)
                    if nxt >= limit:
                        start(nxt)
                        break
                    addr = nxt
                    continue
                if insn.flow == "branch":
                    start(insn.target)
                elif insn.flow == "call":
                    start(insn.target)
                    if insn.target < limit:
                        calls.add(insn.target)
                    start(nxt)
                elif insn.flow in ("calli", "end"):
                    start(nxt)
                break
        if not tables:
            break
        fresh = find_tables(mem, insns, limit, extended) + (find_pointer_tables(mem, insns, limit) if extended else [])
        fresh = [t for t in fresh if t not in seen_tables]
        if not fresh:
            break
        for t in fresh:
            seen_tables.add(t)
            start(t)
    return insns, starts, calls


class Block:
    def __init__(self, addr):
        self.addr = addr
        self.insns = []
        self.end = addr
        self.succ = []       # blocks control goes to within a routine (branches, running on, after a call)
        self.routine = None


def make_blocks(insns, starts):
    blocks = {}
    for s in sorted(starts):
        if s not in insns:
            continue
        block = Block(s)
        addr = s
        while True:
            insn = insns[addr]
            block.insns.append(insn)
            nxt = addr + insn.length
            block.end = nxt
            if insn.flow in ("cond", "dbcc"):
                block.succ.append(insn.target)
            if insn.flow in ("next", "cond", "dbcc"):
                if nxt in starts or nxt not in insns:
                    block.succ.append(nxt)
                    break
                addr = nxt
                continue
            if insn.flow == "branch":
                block.succ.append(insn.target)
            elif insn.flow in ("call", "calli", "end"):
                block.succ.append(nxt)
            break
        blocks[s] = block
    return blocks


def make_routines(blocks, first, rest):
    """Each block goes to one routine. first: the addresses that start routines whatever reaches them (call
    targets); rest: the other places control arrives, which start one only if no routine took them in."""
    routines = []
    pending = list(first) + list(rest)
    done = set()
    for head in first:
        if head in blocks:
            blocks[head].routine = head
    i = 0
    while i < len(pending):
        head = pending[i]
        i += 1
        if head not in blocks or head in done:
            continue
        done.add(head)
        if blocks[head].routine is None:
            blocks[head].routine = head
        elif blocks[head].routine != head:
            continue
        members = [head]
        work = [head]
        while work:
            block = blocks[work.pop()]
            for s in block.succ:
                target = blocks.get(s)
                if target is None or target.routine is not None:
                    continue
                if len(members) >= ROUTINE_BLOCKS:
                    # (too big: what is left starts a routine of its own)
                    target.routine = s
                    pending.append(s)
                    continue
                target.routine = head
                members.append(s)
                work.append(s)
        routines.append((head, sorted(members)))
    return routines


_LIVE_IN = {}   # block address -> flags the block (and what it reaches by branches and running on) reads before writing


def _scan(block, live_in, wanted=None):
    """Walks a block backwards. Returns the flags wanted on entering it; fills `wanted` (per instruction: whether the
    flags it sets are read before being overwritten). Where control goes to a block of the program, what that block
    wants counts; everywhere else (calls, returns, computed jumps, the interpreter) all flags are wanted, the state
    having to be whole there."""
    insns = block.insns
    last = len(insns) - 1
    live = m68k.ALL
    for n in range(last, -1, -1):
        insn = insns[n]
        nxt = insn.addr + insn.length
        if insn.interp:
            after = m68k.ALL
        elif insn.flow == "next":
            after = live_in.get(nxt, m68k.ALL) if n == last else live
        elif insn.flow in ("cond", "dbcc"):
            after = (live_in.get(nxt, m68k.ALL) if n == last else live) | live_in.get(insn.target, m68k.ALL)
        elif insn.flow == "branch":
            after = live_in.get(insn.target, m68k.ALL)
        else:
            after = m68k.ALL
        if wanted is not None:
            wanted[n] = insn.defs & after  # (the mask: emitters set only the flags read later, m68k.flags_of)
        live = (after & ~insn.kills) | insn.uses
        if insn.interp:
            live = m68k.ALL
    return live


def compute_live(blocks, hooks):
    """Flags wanted at the start of every block, to a fixed point (what a block wants is what its exits want, less
    what it writes, plus what it reads). A hook's place wants all of them: the hook's code may look at any."""
    live_in = {addr: 0 for addr in blocks}
    order = sorted(blocks, reverse=True)
    changed = True
    while changed:
        changed = False
        for addr in order:
            value = m68k.ALL if addr in hooks else _scan(blocks[addr], live_in)
            if value != live_in[addr]:
                live_in[addr] = value
                changed = True
    _LIVE_IN.clear()
    _LIVE_IN.update(live_in)


def liveness(block):
    """For each instruction of the block, whether the flags it sets are wanted."""
    wanted = [True] * len(block.insns)
    if _LIVE_IN:
        _scan(block, _LIVE_IN, wanted)
        return wanted
    live = m68k.ALL
    for n in range(len(block.insns) - 1, -1, -1):
        insn = block.insns[n]
        if insn.flow != "next" or insn.interp:
            live = m68k.ALL
        wanted[n] = insn.defs & live
        live = (live & ~insn.kills) | insn.uses
        if insn.interp:
            live = m68k.ALL
    return wanted


def directly(insn, mem, nxt):
    """C++ for the few instructions the translator has no emitter for but that need no interpreter: traps,
    the return from an exception, a constant moved to the status register. None for any other."""
    if not insn.interp or insn.text == "?":
        return None
    op = (mem[insn.addr] << 8) | mem[insn.addr + 1]
    if op == 0x4E73:  # rte
        return ["c.ReturnFromException();", "c.cycles += 20;"]
    if op & 0xFFF0 == 0x4E40:  # trap #n
        return ["c.Trap(%d, 0x%Xu);" % (op & 15, nxt), "c.cycles += 38;"]
    if op == 0x44FC:  # move #value,ccr
        value = ((mem[insn.addr + 2] << 8) | mem[insn.addr + 3]) & 0x1F
        return ["c.pc = 0x%Xu;" % nxt,
                "c.flagC = %s; c.flagV = %s; c.flagZ = %s; c.flagN = %s; c.flagX = %s;" % tuple(
                    "true" if value & b else "false" for b in (1, 2, 4, 8, 16)),
                "c.cycles += 16;"]
    if op & 0xFFF8 == 0x46C0:  # move Dn,sr
        return ["c.pc = 0x%Xu;" % nxt, "c.MoveToSR(static_cast<uint16_t>(c.d[%d]));" % (op & 7), "c.cycles += 12;"]
    if op & 0xF1F8 == 0x81C0:  # divs Dn,Dm (register source)
        src, dst = op & 7, (op >> 9) & 7
        return ["c.pc = 0x%Xu;" % nxt, "{",
            "const int16_t divisor = static_cast<int16_t>(c.d[%d]);" % src,
            "if(!divisor){ c.TranslatedException(5,c.pc);c.flagN=c.flagZ=c.flagV=c.flagC=false;c.cycles+=42; } else {",
            "c.flagZ=c.flagC=false; const int32_t dividend=static_cast<int32_t>(c.d[%d]);" % dst,
            "const int64_t q=static_cast<int64_t>(dividend)/divisor, r=static_cast<int64_t>(dividend)%divisor;",
            "const uint32_t mag=static_cast<uint32_t>(dividend<0?-static_cast<int64_t>(dividend):dividend);",
            "const uint32_t lim=static_cast<uint32_t>(divisor<0?-int32_t(divisor):divisor)<<16;",
            "if(mag>=lim&&divisor!=-0x8000)c.flagN=c.flagV=true;else{c.flagZ=q==0;c.flagV=q!=static_cast<int16_t>(q);",
            "if(c.flagV)c.flagN=true;else{c.d[%d]=uint16_t(q)|(uint32_t(uint16_t(r))<<16);c.flagN=q&0x8000;}}" % dst,
            "c.cycles+=158; } }"]
    if op == 0x46FC:  # move #value,sr
        value = (mem[insn.addr + 2] << 8) | mem[insn.addr + 3]
        return ["c.pc = 0x%Xu;" % nxt, "c.SetSRConst<0x%04X>();" % value, "c.cycles += 16;"]
    return None

# Routine -> unit (0: in the program, n>0: code kept in the ROM as module n, loaded when the game first goes there).
# Translated code goes directly only to its own unit or to the program; anything else returns to the dispatcher.
UNIT = {}
PROMOTE = False
PROMOTE_ONLY = None  # (with PROMOTE: only these routine heads; None: all)
PROMOTE_MAX, PROMOTE_MIN = 6, 3
CACHE_COUNTER = False  # (with PROMOTE: the block count in locals too)
NATIVE_TIME = False
BASE = None  # (register number of a0-a7, its value)


def emit_routine(out, head, members, blocks, mem, hooks=(), native_time=False):
    first_line = len(out)
    def label(addr):
        return "L_%06X" % addr

    def inside(addr):
        return addr in blocks and blocks[addr].routine == head

    def go(addr):
        """Control to the block at addr"""
        if inside(addr):
            return "GOTO(%s, 0x%Xu);" % (label(addr), addr)
        if addr in blocks and same_unit(blocks[addr].routine):
            return "TAIL(fn_%06X, 0x%Xu);" % (blocks[addr].routine, addr)
        return "LEAVE(0x%Xu);" % addr

    def same_unit(routine):
        """Translated code here may go straight to routine (same unit, or the program)"""
        to = UNIT.get(routine, 0)
        return to == 0 or to == UNIT.get(head, 0)

    out.append("void fn_%06X(M68K &c) {" % head)
    # Every table lookup or generated call supplies an exact block address.
    # A native-time routine with just one entry has no dispatch to do.
    if not native_time or len(members) != 1:
        out.append("    switch (c.pc) {")
        for addr in members:
            out.append("    case 0x%X: goto %s;" % (addr, label(addr)))
        out.append("    default: cps2recomp::native::NotHere(c, 0x%Xu);" % head)
        out.append("    }")
    else:
        out.append("    goto %s;" % label(head))
    for index, addr in enumerate(members):
        block = blocks[addr]
        out.append("    BLOCK(%s, 0x%Xu)" % (label(addr), addr))
        if addr in hooks:
            out.append("    HOOK(0x%Xu)" % addr)
        # (the board's bus waits, when the machine counts them: one a word of each instruction, as the interpreter's
        # fetches have them, and a word more where a one-word instruction goes elsewhere, as the 68000 then fetches
        # two words there (M68K::RefillWait); added up over the instructions that run on, and charged before one that
        # may go elsewhere, and at the block's end; the instructions left to the interpreter count their own)
        fetched = 0
        wanted = liveness(block)
        ended = False
        for n, insn in enumerate(block.insns):
            nxt = insn.addr + insn.length
            words = " ".join("%04X" % ((mem[a] << 8) | mem[a + 1]) for a in range(insn.addr, nxt, 2))
            out.append("    // %06X: %-22s %s" % (insn.addr, insn.text, words))
            if not (insn.interp and not directly(insn, mem, nxt)):
                jumps = insn.flow in ("branch", "call", "jump", "calli", "return")
                fetched += insn.length // 2 + (1 if jumps and insn.length == 2 else 0)
            if fetched and (insn.flow != "next" or insn.interp):
                out.append("    c.cycles += c.busWait * %du;" % fetched)
                fetched = 0
            if insn.interp:
                # (the block ends here either way, as it does for the interpreter)
                direct = directly(insn, mem, nxt)
                if direct:
                    op = (mem[insn.addr] << 8) | mem[insn.addr + 1]
                    if op in (0x44FC, 0x46FC) or op & 0xFFF8 == 0x46C0:
                        # A move to the status register: the block goes on unless an interrupt became takable
                        out.append("    SPILL_REGS();")
                        out.extend("    " + line for line in direct)
                        out.append("    RELOAD_REGS();")
                        if op != 0x44FC:  # (the condition codes alone cannot make an interrupt takable)
                            out.append("    if (c.InterruptTakable()) {")
                            out.append("        return;")
                            out.append("    }")
                        continue
                    out.append("    SPILL_REGS();")
                    out.extend("    " + line for line in direct)
                    out.append("    RELOAD_REGS();")
                    if insn.length == 2:  # (a trap or rte that went elsewhere: the refetch, as the interpreter has it)
                        out.append("    if (c.pc != 0x%Xu) {" % nxt)
                        out.append("        c.cycles += c.busWait;")
                        out.append("    }")
                else:
                    out.append("    SPILL_REGS();")
                    if insn.text == "?":
                        out.extend(["#ifdef CPS2RECOMP_N64", "    cps2recomp::native::NotHere(c,0x%Xu);" % insn.addr,
                                    "#else", "    c.Interpret(0x%Xu);" % insn.addr, "#endif"])
                    else:
                        out.append("    c.Interpret(0x%Xu);" % insn.addr)
                    out.append("    RELOAD_REGS();")
                if insn.flow in ("stop", "end"):
                    out.append("    return;")
                    ended = True
                else:
                    out.append("    if (c.pc != 0x%Xu) {" % nxt)
                    out.append("        return;")
                    out.append("    }")
                continue
            lines = insn.emit(wanted[n])
            if insn.flow == "cond":
                out.append("    if (%s) {" % insn.cond)
                out.append("        c.cycles += %d;" % insn.taken)
                if insn.length == 2:
                    out.append("        c.cycles += c.busWait;")
                out.append("        %s" % go(insn.target))
                out.append("    }")
                out.append("    c.cycles += %d;" % insn.not_taken)
                continue
            if insn.flow == "dbcc":
                r = insn.reg
                out.append("    if (%s) {" % insn.cond)
                out.append("        c.cycles += 12;")
                out.append("    } else {")
                out.append("        const uint32_t count = (c.d[%d] - 1) & 0xFFFF;" % r)
                out.append("        Set16(c.d[%d], count);" % r)
                out.append("        if (count != 0xFFFF) {")
                out.append("            c.cycles += 10;")
                out.append("            %s" % go(insn.target))
                out.append("        }")
                out.append("        c.cycles += 14;")
                out.append("    }")
                continue
            out.append("    {")
            for line in lines:
                out.append("        " + line)
            if insn.flow == "branch":
                out.append("        %s" % go(insn.target))
                ended = True
            elif insn.flow == "call":
                target = blocks.get(insn.target)
                if target is None or not same_unit(target.routine):
                    out.append("        LEAVE(0x%Xu);" % insn.target)
                elif inside(nxt):
                    out.append("        CALL(fn_%06X, 0x%Xu, %s, 0x%Xu);" % (target.routine, insn.target, label(nxt), nxt))
                else:
                    out.append("        CALL_AWAY(fn_%06X, 0x%Xu);" % (target.routine, insn.target))
                ended = True
            elif insn.flow in ("jump", "calli", "return"):
                out.append("        LEAVE(to);")
                ended = True
            out.append("    }")
        if fetched:
            out.append("    c.cycles += c.busWait * %du;" % fetched)
        if not ended:
            nxt = block.end
            following = members[index + 1] if index + 1 < len(members) else None
            if nxt == following and inside(nxt):
                out.append("    FALL(0x%Xu);" % nxt)
            else:
                out.append("    %s" % go(nxt))
    out.append("}")
    out.append("")
    if BASE is not None:
        # A register the program sets once and keeps (--base-register): its value written in place, so that what the
        # routine reads and writes through it is at a known address (native.h). Not in a routine that changes it, other
        # than by bringing back what it saved on the stack.
        import re as _re
        n, value = BASE
        body = "\n".join(out[first_line:])
        plain = _re.sub(r"c\.a\[%d\] = R32\(c, address\);" % n, "", body)
        if not _re.search(r"c\.a\[%d\]\s*(=(?!=)|\+=|-=|\|=|&=|\^=|<<=|>>=|\+\+|--)|(Set8|Set16|swap)\([^)]*c\.a\[%d\]" % (n, n), plain):
            parts = _re.split(r"(c\.a\[%d\] = R32\(c, address\);)" % n, body)
            body = "".join(t if i & 1 else t.replace("c.a[%d]" % n, "BASE_A%d(c, 0x%Xu)" % (n, value)) for i, t in enumerate(parts))
            out[first_line:] = body.split("\n")
    if NATIVE_TIME:
        # (the stack is always in work RAM: checked by the host build)
        for i in range(first_line, len(out)):
            if "(c, c.a[7]" in out[i]:
                out[i] = out[i].replace("R32(c, c.a[7])", "POP32(c, c.a[7])").replace("W32(c, c.a[7], ", "PUSH32(c, c.a[7], ")
    if PROMOTE and (PROMOTE_ONLY is None or head in PROMOTE_ONLY):
        # d0-d7/a0-a7 in locals for the whole routine. The machine's copy is written back only where something else can
        # read it (calls of other routines, hooks, traps, status register changes, leaving), and only the registers the
        # routine writes (the others are still equal to the machine's); after a call everything it uses is read again.
        # Every way out goes to one exit at the end of the routine (EXIT_AT), so the stores are there once.
        import re as _re
        body = out[first_line:]
        text = "\n".join(body)
        reg = r"c\.([da])\[([0-7])\]"
        # Only the most used registers of the routine (PROMOTE_MAX): the MIPS keeps about 8 values across the calls the
        # code makes all the time (memory access); more than that went to the stack, and the entry/exit copies of
        # little-used registers cost more than they save (measured on ares-64: 16 registers made the logic 45% slower)
        counts = {}
        for u in _re.findall(reg, text):
            counts[u] = counts.get(u, 0) + 1
        used = sorted(u for u in sorted(counts, key=lambda u: -counts[u])[:PROMOTE_MAX] if counts[u] >= PROMOTE_MIN)
        reg = r"c\.(?=(?:%s))([da])\[([0-7])\]" % "|".join(r"%s\[%s\]" % u for u in used) if used else r"(?!x)x"
        written = set()
        for m in _re.finditer(reg, text):
            before = text[max(0, m.start() - 12):m.start()]
            after = text[m.end():m.end() + 4]
            if (_re.match(r"\s*(=(?!=)|\+=|-=|\|=|&=|\^=|<<=|>>=|\+\+|--)", after)
                    or _re.search(r"(Set8|Set16|swap)\(\s*$", before) or _re.search(r"&\s*$", before)
                    or _re.search(r"swap\([^)]*,\s*$", text[max(0, m.start() - 40):m.start()])):
                written.add((m.group(1), m.group(2)))
        names = ["%s%s" % u for u in used]
        wnames = ["%s%s" % u for u in used if u in written]
        # The block count in locals too (--cache-counter): c.cycles and c.budget change only outside the routine's own
        # code (the dispatcher, hooks, calls), and those are exactly the places the registers are synchronized, so the
        # count is copied back at the same places (and the budget read again after them)
        counter = CACHE_COUNTER and NATIVE_TIME
        cspill = " c.cycles = r_cyc;" if counter else ""
        creload = " r_cyc = c.cycles; r_bud = c.budget;" if counter else ""
        if used:
            text = _re.sub(reg, r"r_\1\2", text)
        text = _re.sub(r"(?m)^(\s*)return;", r"\1goto L_exit;", text)
        pro = ["#undef SPILL_REGS", "#undef RELOAD_REGS", "#undef EXIT_AT",
               "#define SPILL_REGS() do { %s%s } while (0)" % (" ".join("c.%s[%s] = r_%s;" % (n[0], n[1], n) for n in wnames), cspill),
               "#define RELOAD_REGS() do { %s%s } while (0)" % (" ".join("r_%s = c.%s[%s];" % (n, n[0], n[1]) for n in names), creload),
               "#define EXIT_AT(address) do { c.pc = (address); goto L_exit; } while (0)"]
        if counter:
            pro += ["#undef BLOCK_CHECK", "#define BLOCK_CHECK() (++r_cyc >= r_bud)"]
        lines = text.split("\n")
        # (the header line, then the registers in locals, then the rest; the exit just before the closing brace)
        decl = ["    uint32_t %s;" % " ".join("r_%s = c.%s[%s]," % (n, n[0], n[1]) for n in names).rstrip(",")] if names else []
        if counter:
            decl.append("    uint64_t r_cyc = c.cycles, r_bud = c.budget;")
        end = max(i for i, l in enumerate(lines) if l == "}")
        lines[end:end] = ["L_exit:", "    SPILL_REGS();", "    return;"]
        out[first_line:] = pro + [lines[0]] + decl + lines[1:]
        out.append("#undef SPILL_REGS")
        out.append("#undef RELOAD_REGS")
        out.append("#undef EXIT_AT")
        out.append("#define SPILL_REGS()")
        out.append("#define RELOAD_REGS()")
        out.append("#define EXIT_AT(address) do { SPILL_REGS(); c.pc = (address); return; } while (0)")
        if counter:
            out.append("#undef BLOCK_CHECK")
            out.append("#define BLOCK_CHECK() (BLOCK_TICK(c) >= c.budget)")

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--program", required=True)
    ap.add_argument("--entries", default=None)
    ap.add_argument("--out", required=True)
    ap.add_argument("--limit", default=None, help="the end of the code (hex); default: the whole program")
    ap.add_argument("--native-time", action="store_true", help="no 68000 cycle accounting in the generated code")
    ap.add_argument("--promote-regs", action="store_true", help="d0-d7/a0-a7 in locals within a routine (saved where it leaves, calls, or runs a hook)")
    ap.add_argument("--promote-max", type=int, default=6, help="with --promote-regs: at most this many registers a routine")
    ap.add_argument("--promote-min", type=int, default=3, help="with --promote-regs: only registers used at least this often")
    ap.add_argument("--cache-counter", action="store_true", help="with --promote-regs and --native-time: the block count in locals too")
    ap.add_argument("--promote-only", default=None,
                    help="with --promote-regs: only the routines listed in this file (hex addresses, one a line); "
                         "promoting every routine makes the code too big for the N64's memory")
    ap.add_argument("--base-register", default=None,
                    help="aN=HEX: an address register the program sets at its start and never changes (checked by the host build)")
    ap.add_argument("--no-tables", action="store_true", help="do not look for jump tables")
    ap.add_argument("--guess", default=None,
                    help="also translate code found by looking at the program (guess.py); the guesses are kept in this file")
    ap.add_argument("--data", default=None, help="the program as data (the port writes it beside the program)")
    ap.add_argument("--cold-out", default=None,
                    help="with --guess: the code found only by guessing goes here, in groups (gNN/), each to be built as a "
                         "module the N64 loads from the ROM when the game first goes there; also writes cold_index.bin")
    ap.add_argument("--resident", default=None,
                    help="with --cold-out: the routines that stay in RAM, hottest first (one address a line); every other "
                         "routine is cold. Without it, what the entries reach stays in RAM")
    ap.add_argument("--cold-test-range", default=None,
                    help="(teste) LO-HI em hex: rotinas que comecam nessa faixa vao para os grupos frios mesmo sendo vistas, "
                         "para exercitar a carga dos grupos numa rota que passa por elas")
    ap.add_argument("--cold-group", type=int, default=1500, help="about this many 68000 instructions to a group")
    ap.add_argument("--list", default=None, help="write the disassembly of everything decoded here")
    ap.add_argument("--hook-sources", default=None,
                    help="the game's sources (folders, with %s between): translated code stops by for a hook wherever they say "
                         "AddHook(0x...) or AddRewrite(0x...)" % os.pathsep)
    ap.add_argument("--hooks", default=None,
                    help="more places translated code stops by for a hook (files of them, hex, one a line, with %s between)" % os.pathsep)
    ap.add_argument("--places", default=None,
                    help="for sources shared with another game: the list of where the places they name as At(0x...) are in "
                         "this one (a game's family.h: {0x..., 0x...} pairs)")
    args = ap.parse_args()

    global PROMOTE, PROMOTE_ONLY
    PROMOTE = args.promote_regs
    global PROMOTE_MAX, PROMOTE_MIN, CACHE_COUNTER, NATIVE_TIME
    PROMOTE_MAX, PROMOTE_MIN = args.promote_max, args.promote_min
    CACHE_COUNTER, NATIVE_TIME = args.cache_counter, args.native_time
    global BASE
    if args.base_register:
        name, value = args.base_register.split("=")
        BASE = (int(name[1:]), int(value, 16))
    PROMOTE_ONLY = None
    if args.promote_only:
        PROMOTE_ONLY = {int(v.split("#")[0], 16) for v in open(args.promote_only) if v.split("#")[0].strip()}
    mem = open(args.program, "rb").read()
    limit = int(args.limit, 16) if args.limit else len(mem)
    reset = int.from_bytes(mem[4:8], "big")
    entries = [reset]
    if args.entries and os.path.exists(args.entries):
        for line in open(args.entries):
            line = line.split("#")[0].strip()
            if line:
                entries.append(int(line, 16))
    hooks = set()
    folders = [d for d in (args.hook_sources or "").split(os.pathsep) if d and os.path.isdir(d)]
    if folders:
        # AddHook(0x1234, ...), AddRewrite(kName, ...) or HookAt(0x1234), with "kName = 0x1234" somewhere in the sources;
        # a place may be At(0x1234): where that place of the game the sources were written for is in this one
        import re
        places = {}
        if args.places and os.path.exists(args.places):
            # (the list is between the lines "places: begin" and "places: end"; none: the sources' own game)
            text = open(args.places).read()
            if "places: begin" in text and "places: end" in text:
                text = text.split("places: begin", 1)[1].split("places: end", 1)[0]
                places = {int(a, 16): int(b, 16) for a, b in
                          re.findall(r"\{\s*0x([0-9A-Fa-f]+),\s*0x([0-9A-Fa-f]+)\s*\}", text)}

        def at(wrapped, value):
            if not wrapped or not places:
                return value
            if value not in places:
                sys.exit("recomp: the sources name At(0x%06X), and %s does not say where that is" % (value, args.places))
            return places[value]
        texts = [open(os.path.join(d, name)).read() for d in folders for name in sorted(os.listdir(d))
                 if name.endswith((".cpp", ".h"))]
        names = {}
        if args.places and os.path.exists(args.places):
            # (a game's family.h may name places of its own, written as they are: hooks the sources make there)
            names.update((n, int(v, 0)) for n, v in
                         re.findall(r"\b(k\w+)\s*=\s*(0x[0-9A-Fa-f]+|\d+)\b", open(args.places).read()))
        for text in texts:
            names.update((n, at(w, int(v, 16))) for n, w, v in
                         re.findall(r"\b(k\w+)\s*=\s*(?:\w+::)?(At\(\s*)?0x([0-9A-Fa-f]+)", text))
        for text in texts:
            for wrapped, where in re.findall(r"(?:Add(?:Hook|Rewrite)|HookAt)\(\s*(?:HookAt\(\s*)?(?:\w+::)?(At\(\s*)?(0x[0-9A-Fa-f]+|k\w+)",
                                             text):
                if where.startswith("0x"):
                    hooks.add(at(wrapped, int(where, 16)))
                elif where in names:
                    hooks.add(names[where])
                else:
                    sys.exit("recomp: the sources hook %s, and nothing says where that is" % where)
    for path in (args.hooks or "").split(os.pathsep):
        if path and os.path.exists(path):
            hooks |= {int(line, 16) for line in open(path).read().split()}
    hooks = sorted(hooks - {0})  # (0: a place the game does not have, lift.h's kNoPlace)
    entries += hooks  # (a hook's place is a place to translate from)
    entries = [e for e in dict.fromkeys(entries) if e < limit and not e & 1]

    insns, starts, calls = discover(mem, entries, limit, not args.no_tables)
    seen = len(insns)
    # (o que fica na RAM: o codigo que as entradas alcancam com as regras antigas de tabela, como no port de antes;
    # o resto que as regras novas e os palpites acham vai para os grupos frios)
    base_insns = set(discover(mem, entries, limit, not args.no_tables, extended=False)[0]) if args.cold_out else set(insns)
    guessed = []
    if args.guess:
        # (guessing takes a minute or two, so the guesses are kept, and made again when the entries change)
        import hashlib
        key = hashlib.sha1(("%d " % limit + " ".join("%X" % e for e in sorted(entries))).encode()).hexdigest()
        lines = open(args.guess).read().split() if os.path.exists(args.guess) else []
        if lines and lines[0] == key:
            guessed = [int(v, 16) for v in lines[1:]]
        else:
            data = open(args.data, "rb").read() if args.data and os.path.exists(args.data) else mem
            code_end = max(insns) + 0x100 if insns else limit
            guessed = guesser.guess(mem, data, insns, 0x400, min(limit, code_end))
            with open(args.guess, "w") as f:
                f.write(key + "\n" + "".join("%06X\n" % g for g in guessed))
        insns, starts, calls = discover(mem, entries + guessed, limit, not args.no_tables)
    blocks = make_blocks(insns, starts)
    # Routines start at the reset entry and at call targets; then at whatever else nothing took in
    first = [reset] + sorted(calls - {reset})
    routines = make_routines(blocks, first, [e for e in entries + guessed if e not in calls] + sorted(starts))
    leftover = [b.addr for b in blocks.values() if b.routine is None]
    assert not leftover, leftover[:8]
    if not os.environ.get("RECOMP_LOCAL_FLAGS"):
        compute_live(blocks, set(hooks))  # (flags wanted across blocks, not only within one)

    os.makedirs(args.out, exist_ok=True)
    written = set()

    def write(name, text):
        if args.native_time:
            text = re.sub(r"c\.cycles\s*\+=\s*[^;]*;", "", text)
        path = os.path.join(args.out, name)
        written.add(name)
        if not os.path.exists(path) or open(path).read() != text:
            with open(path, "w") as f:
                f.write(text)

    # Cold code: routines none of whose instructions the entries reach (only the guesses do). In the program they would
    # not fit the N64's memory, so they are kept in groups by address, each a module loaded when the game goes there.
    cold_groups = []
    if args.cold_out:
        assert args.guess, "--cold-out needs --guess"
        size = 0
        group = []
        stays = None
        if args.resident:
            stays = {int(l.split()[0], 16): n for n, l in enumerate(open(args.resident)) if l.strip() and l[0] != "#"}
        test_lo, test_hi = (int(v, 16) for v in args.cold_test_range.split("-")) if args.cold_test_range else (0, 0)
        for head, members in sorted(routines, key=lambda r: r[0]):
            forced = test_lo <= head < test_hi
            if stays is not None:
                if head in stays or any(m in hooks for m in members) or head == reset:
                    continue
            elif head in hooks or (not forced and any(i.addr in base_insns for m in members for i in blocks[m].insns)):
                continue
            count = sum(len(blocks[m].insns) for m in members)
            if stays is not None and group and size + count > args.cold_group:
                cold_groups.append(group)
                group, size = [], 0
            group.append((head, members))
            size += count
            if size >= args.cold_group:
                cold_groups.append(group)
                group, size = [], 0
        if group:
            cold_groups.append(group)
        for n, g in enumerate(cold_groups, 1):
            for head, _ in g:
                UNIT[head] = n
    resident = [r for r in routines if UNIT.get(r[0], 0) == 0]
    if args.cold_out and args.resident:
        # (as mais executadas nos primeiros arquivos, que o Makefile compila para velocidade)
        resident.sort(key=lambda r: (stays.get(r[0], len(stays)), r[0]))

    header = ['// Generated by cps2recomp/tools/recomp.py from the game\'s program. Not for the repository.',
              '#include "native.h"', '#include "native_decl.h"', "",
              "using namespace cps2recomp;", "using namespace cps2recomp::native;", ""]
    files = []
    current = list(header)
    for head, members in resident:
        emit_routine(current, head, members, blocks, mem, set(hooks), native_time=args.native_time)
        if len(current) > FILE_LINES:
            files.append(current)
            current = list(header)
    if len(current) > len(header):
        files.append(current)
    for n, lines in enumerate(files):
        write("native_%03d.cpp" % n, "\n".join(lines) + "\n")

    decl = ["// Generated by cps2recomp/tools/recomp.py", "#pragma once", '#include "native.h"', ""]
    decl += ["void fn_%06X(cps2recomp::M68K &c);" % head for head, _ in routines]
    write("native_decl.h", "\n".join(decl) + "\n")

    order = sorted(a for a in blocks if UNIT.get(blocks[a].routine, 0) == 0)
    heads = sorted(set(blocks[a].routine for a in order))
    index = {h: i for i, h in enumerate(heads)}
    assert len(heads) < 65536 and all(blocks[a].end - a < 65536 for a in order)

    def array(ctype, name, values, fmt):
        out = ["static const %s %s[] = {" % (ctype, name)]
        for i in range(0, len(values), 12):
            out.append("    " + ", ".join(fmt % v for v in values[i:i + 12]) + ",")
        return out + ["};", ""]

    table = ["// Generated by cps2recomp/tools/recomp.py", '#include "native.h"', '#include "native_decl.h"', "",
             "namespace cps2recomp {", ""]
    table += array("uint32_t", "kAddresses", order, "0x%X")
    table += array("uint16_t", "kRoutineOf", [index[blocks[a].routine] for a in order], "%d")
    table += array("uint16_t", "kLengths", [blocks[a].end - a for a in order], "%d")
    table += ["static const NativeFn kRoutines[] = {" + ", ".join("fn_%06X" % h for h in heads) + "};", ""]
    table += ["static const uint32_t kHooks[] = {" + "".join("0x%X, " % h for h in hooks) + "0};", "",
              "const NativeCode kNativeCode = {kAddresses, kRoutineOf, kLengths, kRoutines, %d, kHooks, %d};" % (len(order), len(hooks)), "",
              "} // namespace cps2recomp"]
    write("native_table.cpp", "\n".join(table) + "\n")

    for name in os.listdir(args.out):
        if name.startswith("native_") and name not in written:
            os.remove(os.path.join(args.out, name))

    if args.cold_out:
        import shutil
        if os.path.isdir(args.cold_out):
            shutil.rmtree(args.cold_out)
        os.makedirs(args.cold_out)
        index = []
        for n, g in enumerate(cold_groups, 1):
            gdir = os.path.join(args.cold_out, "g%03d" % n)
            os.makedirs(gdir)
            body = list(header)
            parts = []
            for head, members in g:
                emit_routine(body, head, members, blocks, mem, set(hooks), native_time=args.native_time)
                if len(body) > FILE_LINES:
                    parts.append(body)
                    body = list(header)
            if len(body) > len(header):
                parts.append(body)
            for k, lines in enumerate(parts):
                text = "\n".join(lines) + "\n"
                if args.native_time:
                    text = re.sub(r"c\.cycles\s*\+=\s*[^;]*;", "", text)
                open(os.path.join(gdir, "cold_%03d.cpp" % k), "w").write(text)
            gorder = sorted(a for head, members in g for a in members)
            gheads = [head for head, _ in sorted(g)]
            gindex = {h: i for i, h in enumerate(gheads)}
            t = ["// Generated by cps2recomp/tools/recomp.py: the table of cold group %d" % n, '#include "native.h"',
                 '#include "native_decl.h"', "", "namespace cps2recomp {", ""]
            t += array("uint32_t", "kAddresses", gorder, "0x%X")
            t += array("uint16_t", "kRoutineOf", [gindex[blocks[a].routine] for a in gorder], "%d")
            t += array("uint16_t", "kLengths", [blocks[a].end - a for a in gorder], "%d")
            t += ["static const NativeFn kRoutines[] = {" + ", ".join("fn_%06X" % h for h in gheads) + "};", "",
                  "} // namespace cps2recomp", "",
                  'extern "C" const cps2recomp::NativeCode cold_table = {cps2recomp::kAddresses, cps2recomp::kRoutineOf, '
                  'cps2recomp::kLengths, cps2recomp::kRoutines, %d, nullptr, 0};' % len(gorder),
                  "// (no inicio do bloco carregado: onde a tabela esta)",
                  'extern "C" __attribute__((section(".coldhdr"), used)) const cps2recomp::NativeCode *const cold_entry = &cold_table;']
            open(os.path.join(gdir, "cold_table.cpp"), "w").write("\n".join(t) + "\n")
            index += [(a, n) for a in gorder]
        index.sort()
        with open(os.path.join(args.cold_out, "cold_index.bin"), "wb") as f:
            # (endereco do bloco: 24 bits; grupo: 16 bits; em dois vetores para a busca ler so os enderecos)
            for a, _ in index:
                f.write(a.to_bytes(4, "big"))
            for _, n in index:
                f.write(n.to_bytes(2, "big"))
        print("recomp: %d cold routines in %d groups (%d blocks) -> %s"
              % (sum(len(g) for g in cold_groups), len(cold_groups), len(index), args.cold_out))

    if args.list:
        with open(args.list, "w") as f:
            for addr in sorted(insns):
                insn = insns[addr]
                mark = ">" if addr in starts else " "
                f.write("%s%06X  %s%s\n" % (mark, addr, insn.text, "   ; interpreter" if insn.interp else ""))

    count = len(insns)
    by_interp = sum(1 for i in insns.values() if i.interp and not directly(i, mem, i.addr + i.length))
    not_code = sum(1 for i in insns.values() if i.interp and i.text == "?")
    size = sum(i.length for i in insns.values())
    print("recomp: %d entries -> %d instructions (%d bytes) in %d blocks, %d routines, %d files; %d left to the interpreter%s"
          % (len(entries), count, size, len(blocks), len(routines), len(files), by_interp,
             " (%d of them not instructions: data a guess took for code)" % not_code if not_code else ""))
    if args.guess:
        print("        of those, %d instructions from %d guessed entries" % (count - seen, len(guessed)))


if __name__ == "__main__":
    main()
