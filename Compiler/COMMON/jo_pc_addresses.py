#!/usr/bin/env python3
"""
The Mac build's addresses. Between clang's two halves: C -> LLVM's own language (.ll) -> here -> machine code.

    python3 jo_pc_addresses.py in.ll out.ll WINDOW [--section NAME]

Why. jo keeps addresses in 32-bit ints, as the Saturn has them. On Windows and Linux the whole program sits
under 4 GB, so the half that's lost is always 0. A Mac with Apple's processor lets nothing be there. So on
a Mac the Saturn's memories and the stack sit in one piece of 4 GB further up, the "window": number 0x150 is
0x150_00000000 to 0x150_FFFFFFFF. The half that's lost is then always 0x150, and can be put back:

    0x25C00000 (VDP1's memory, as jo writes it)  ->  0x150_25C00000

The program itself can't be there: a Mac puts it where it likes, somewhere else at each start. So its own
addresses (its variables, its functions) are moved into the window as they're made into numbers, and back
out as they're made into pointers. As a number, the program is around 0x50000000, where the Saturn has nothing:

    0x1_04A3C010 (a variable)  ->  0x50004010 in jo's int  ->  0x1_04A3C010

"The program" is all that's within 512 MB of a variable of its own, pc_anchor (pc/posix/pc_system.c).

Where. Every place a number is made into a pointer or a pointer into a number: clang writes each one as
"inttoptr" or "ptrtoint", whatever the C looked like. None of jo's sources or the game's change. One case
hides: a pointer less an address written as a number ("data - (jo_color *)JO_VDP2_CRAM", how far into the
color memory). clang subtracts the number itself, as 64 bits, and no "inttoptr" is left. So a big number met
by a pointer's 64 bits is an address too. (Another would hide: a pointer in memory read as an int, by a cast
of the memory's own address or a union. jo and the game have none; the films would show it.)

What a number becomes (jo_high, below):
    0                           stays 0: a null pointer
    0 in its upper half         the window's put there
    a negative int              the same: C had filled its upper half with 1s
    anything else               stays: a whole pointer already (malloc's memory, SDL's)
and then, if that's one of the program's in the window, it's moved to where the program really is.

--section NAME: the file's variables in a section of that name (a module's: JO_PC_MODULE_SRCS). On Linux
and Windows objcopy does it; a Mac has none.
"""
import re
import sys

HELPER = """
@pc_anchor = external hidden global i8
define internal i64 @jo_program() alwaysinline nounwind {
  %a = ptrtoint ANCHOR @pc_anchor to i64
  %even = and i64 %a, -65536
  %r = sub i64 %even, 536870912
  ret i64 %r
}
define internal i64 @jo_low(i64 %v) alwaysinline nounwind {
  %from = call i64 @jo_program()
  %in = sub i64 %v, %from
  %its = icmp ult i64 %in, 1073741824
  %there = add i64 %in, PROGRAM
  %r = select i1 %its, i64 %there, i64 %v
  ret i64 %r
}
define internal i64 @jo_high(i64 %v) alwaysinline nounwind {
  %top = lshr i64 %v, 31
  %sign = icmp eq i64 %top, 8589934591
  %up = lshr i64 %v, 32
  %bare = icmp eq i64 %up, 0
  %some = icmp ne i64 %v, 0
  %number = and i1 %bare, %some
  %convert = or i1 %number, %sign
  %low = and i64 %v, 4294967295
  %there = or i64 %low, WINDOW
  %w = select i1 %convert, i64 %there, i64 %v
  %in = sub i64 %w, PROGRAM
  %its = icmp ult i64 %in, 1073741824
  %from = call i64 @jo_program()
  %real = add i64 %in, %from
  %r = select i1 %its, i64 %real, i64 %w
  ret i64 %r
}
"""
PROGRAM = 0x30000000  # (as numbers: 1 GB from here, pc_anchor in the middle. Over the Saturn's memories)


def high(v, window):
    """jo_high, for a number known now (a signed 64-bit one, as LLVM writes them)"""
    u = v & (1 << 64) - 1
    if (u >> 32 == 0 and u != 0) or u >> 31 == (1 << 33) - 1:
        u = (u & 0xFFFFFFFF) | window
    if window + PROGRAM <= u < window + PROGRAM + (1 << 30):
        raise ValueError('an address written as a number, where the program is: 0x%x' % u)
    return u


def closing(text, at):
    """Where the bracket that opens at `at` closes"""
    depth = 0
    for i in range(at, len(text)):
        if text[i] == '(':
            depth += 1
        elif text[i] == ')':
            depth -= 1
            if depth == 0:
                return i
    raise ValueError('no end: ' + text[at:at + 80])


OPENS = re.compile(r'((?:getelementptr|bitcast|inttoptr|zext|sext|trunc|add|sub|mul|and|or|xor|shl|lshr|ashr|icmp \w+)'
                   r'(?: (?:inbounds|nuw|nusw|nsw|exact))*) $')


def around(text, at):
    """The expression that text[at] is directly inside of: where it starts and its bracket, or None"""
    depth = 0
    for i in range(at - 1, -1, -1):
        if text[i] == ')':
            depth += 1
        elif text[i] == '(':
            if depth == 0:
                m = OPENS.search(text, 0, i)
                return (m.start(), i) if m else None
            depth -= 1
    return None


def instruction(opening, inner):
    """An expression, "sub (i32 %a, i32 5)", written as an instruction: "sub i32 %a, 5" """
    if opening.split()[0] in ('add', 'sub', 'mul', 'and', 'or', 'xor', 'shl', 'lshr', 'ashr', 'icmp'):
        inner = re.sub(r'^(i\d+) (.*), \1 ((?:%|-?\d)[\w.]*)$|^(i\d+) ([%\w.-]+), \4 (.*)$',
                       lambda m: '%s %s, %s' % (m.group(1, 2, 3) if m.group(1) else m.group(4, 5, 6)), inner)
    return '%s %s' % (opening, inner)


def unfold(line, out, name):
    """Instructions, into out, for all the expressions with a value worked out (%jo....) in them: they can't be
    expressions now. The innermost first. name: makes a new one. The line with the last ones' names in it"""
    while True:
        inside = [around(line, m.start()) for m in re.finditer(r'%jo\.', line)]
        # (one that has another of them in it waits for that one)
        ready = [e for e in inside if e is not None and not any(
            o is not None and e[1] < o[0] < closing(line, e[1]) for o in inside)
            and 'ptrtoint (' not in line[e[1]:closing(line, e[1])]]
        if not ready:
            return line
        start, bracket = ready[0]
        end = closing(line, bracket)
        inner = line[bracket + 1:end]
        if 'inttoptr (' in LITERAL.sub('', inner):
            raise ValueError('two addresses in one expression: ' + line.strip())
        new = name()
        out.append('  %s = %s\n' % (new, instruction(line[start:bracket].strip(), inner)))
        line = line[:start] + new + line[end + 1:]


NUMBER = re.compile(r'^\s+(%\S+) = ptrtoint (.*) to i(\d+)((?:, ![^"]*)?)$')


def pointers_to_numbers(lines, count):
    """The first pass: each "ptrtoint" by way of jo_low"""
    fresh = 0
    inside = False

    def name():
        nonlocal fresh
        fresh += 1
        return '%%jo.n%d' % fresh

    def low(out, value, bits, result):
        count[4] += 1
        whole = name()
        out.append('  %s = ptrtoint %s to i64\n' % (whole, value))
        if bits == '64':
            out.append('  %s = call i64 @jo_low(i64 %s)\n' % (result, whole))
        else:
            moved = name()
            out.append('  %s = call i64 @jo_low(i64 %s)\n' % (moved, whole))
            out.append('  %s = trunc i64 %s to i%s\n' % (result, moved, bits))
    for line in lines:
        inside = line.startswith('define ') or inside and not line.startswith('}')
        if line.startswith('!') or 'ptrtoint' not in line:
            yield line
            continue
        out = []
        at = 0
        while (at := line.find('ptrtoint (', at)) >= 0:
            # (an instruction's own value can start with a bracket too: a function's type, "ptrtoint (i32)* @f")
            end = closing(line, at + len('ptrtoint '))
            m = re.match(r'(.*) to i(\d+)$', line[at + len('ptrtoint ('):end])
            if not m or 'ptrtoint (' in m.group(1):
                at += 1
                continue
            if not inside or ' = phi ' in line:
                raise ValueError('a pointer made into a number where nothing can be worked out: ' + line.strip())
            new = name()
            low(out, m.group(1), m.group(2), new)
            line = unfold(line[:at] + new + line[end + 1:], out, name)
            at = 0
        m = NUMBER.match(line)
        if m:
            low(out, m.group(2), m.group(3), m.group(1))
        else:
            if 'ptrtoint' in line:
                raise ValueError('a pointer made into a number: how? ' + line.strip())
            out.append(line)
        yield from out


POINTER = re.compile(r'^\s+(%\S+) = call i64 @jo_low\(')
WITH_NUMBER = re.compile(r'^(\s+%\S+ = )(\w+)((?: \w+)*) i64 (\S+), (-?\w[\w.]*|%[\w.]+)(.*)$')
LEAST_ADDRESS = 0x100000


LITERAL = re.compile(r'inttoptr \(i64 (-?\d+) to ')
INSTRUCTION = re.compile(r'^(\s+%\S+ = inttoptr )i(\d+) (.+?) to (.*)$')


def convert(lines, window, section):
    out = []
    count = [0, 0, 0, 0, 0]  # known now, worked out as it runs, in an expression, less a number, into a number
    symbol = 'ptr'  # (how this clang writes a pointer: by its type, or since version 15 with none)
    fresh = 0
    inside = False
    pointers = set()  # the names of this function's pointers made into 64 bits
    for line in pointers_to_numbers(lines, count):
        if re.search(r'\bi\d+\*', line):
            symbol = 'i8*'
        if line.startswith('define '):
            inside = True
            pointers = set()
        elif line.startswith('}'):
            inside = False
        m = POINTER.match(line)
        if m:
            pointers.add(m.group(1))
        m = WITH_NUMBER.match(line) if pointers else None
        if m and (m.group(4) in pointers) != (m.group(5) in pointers):
            number = m.group(5) if m.group(4) in pointers else m.group(4)
            if re.fullmatch(r'-?\d+', number) and abs(int(number)) >= LEAST_ADDRESS:
                if m.group(2) != 'sub':
                    raise ValueError('a pointer and a number: which is it? ' + line.strip())
                line = '%ssub%s i64 %s, %s%s\n' % (m.group(1), m.group(3), *(
                    str(high(int(x), window)) if x == number else x for x in m.group(4, 5)), m.group(6))
                count[3] += 1
        if line.startswith('!') or 'inttoptr' not in line and not line.startswith('@'):
            out.append(line)  # (the debugger's notes, and all the rest)
            continue

        def literal(m):
            count[0] += 1
            return 'inttoptr (i64 %d to ' % high(int(m.group(1)), window)
        line = LITERAL.sub(literal, line)

        # An expression, "inttoptr (i64 zext (i32 ptrtoint (@x to i32) to i64) to i8*)": worked out by an
        # instruction of its own, on the line before
        at = 0
        while (at := line.find('inttoptr (', at)) >= 0:
            if LITERAL.match(line, at):
                at += 1
                continue
            end = closing(line, at + len('inttoptr '))
            if not inside or ' = phi ' in line:
                raise ValueError('an address where nothing can be worked out: ' + line.strip())
            bits, value, kind = re.match(r'inttoptr \(i(\d+) (.*) to (.*)$', line[at:end]).groups()
            if bits != '64':  # (clang's shortcut for an int made from a pointer, and back)
                out.append('  %%jo.w%d = zext i%s %s to i64\n' % (fresh, bits, value))
                value = '%%jo.w%d' % fresh
            out.append('  %%jo.v%d = call i64 @jo_high(i64 %s)\n' % (fresh, value))
            out.append('  %%jo.p%d = inttoptr i64 %%jo.v%d to %s\n' % (fresh, fresh, kind))
            line = line[:at] + '%%jo.p%d' % fresh + line[end + 1:]
            # What it's inside of ("getelementptr (...)": a field of it) can't be an expression now either
            def name():
                nonlocal fresh
                fresh += 1
                return '%%jo.e%d' % fresh
            line = unfold(line, out, name)
            fresh += 1
            at = 0
            count[2] += 1

        m = INSTRUCTION.match(line)
        if m:
            value = m.group(3)
            if m.group(2) != '64':  # (clang's shortcut for an int made from a pointer, and back)
                out.append('  %%jo.w%d = zext i%s %s to i64\n' % (fresh, m.group(2), value))
                value = '%%jo.w%d' % fresh
            out.append('  %%jo.v%d = call i64 @jo_high(i64 %s)\n' % (fresh, value))
            line = '%si64 %%jo.v%d to %s\n' % (m.group(1), fresh, m.group(4))
            fresh += 1
            count[1] += 1
        elif section and re.match(r'@\S+ = (?!external|.*\bexternal\b)[^={"\[]*\bglobal ', line):
            line, n = re.subn(r'(, align \d+)', r', section "%s"\1' % section, line, count=1)
            if n != 1:
                raise ValueError('a variable with no align: ' + line.strip())
        out.append(line)
    if fresh or count[4]:
        out.append(HELPER.replace('ANCHOR', symbol).replace('WINDOW', str(window))
                   .replace('PROGRAM', str(window + PROGRAM)))
    return out, count


def main():
    source, target, window = sys.argv[1], sys.argv[2], int(sys.argv[3], 0) << 32
    section = sys.argv[5] if len(sys.argv) > 5 and sys.argv[4] == '--section' else None
    with open(source, encoding='utf-8') as f:
        lines, count = convert(f, window, section)
    with open(target, 'w', encoding='utf-8', newline='') as f:
        f.writelines(lines)
    print('%s: %d known, %d worked out, %d in an expression, %d taken from a pointer, %d made into numbers' % ((source,) + tuple(count)))


if __name__ == '__main__':
    main()
