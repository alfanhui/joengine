#!/usr/bin/env python3
"""Compiler/COMMON/jo_pc_addresses.py: what each way of writing an address becomes (jo_pc_build.sh runs this first)"""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', 'Compiler', 'COMMON'))
from jo_pc_addresses import convert, high  # noqa: E402

WINDOW = 0x150 << 32


def body(*lines, section=None):
    out, _ = convert(['define void @f() {\n'] + [x + '\n' for x in lines] + ['}\n'], WINDOW, section)
    return [x.strip() for x in out[1:out.index('}\n')]]


class HighAddresses(unittest.TestCase):
    def test_numbers(self):
        self.assertEqual(high(0, WINDOW), 0)  # a null pointer stays one
        self.assertEqual(high(0x25C00000, WINDOW), 0x15025C00000)
        self.assertEqual(high(-1, WINDOW), 0x150FFFFFFFF)  # an int below 0: C filled the upper half with 1s
        self.assertEqual(high(-0x200, WINDOW), 0x150FFFFFE00)
        self.assertEqual(high(0x15025C00000, WINDOW), 0x15025C00000)  # done already
        self.assertEqual(high(0x5A2B3000100, WINDOW), 0x5A2B3000100)  # malloc's
        with self.assertRaises(ValueError):  # (the program's, only known as it runs)
            high(0x50000000, WINDOW)

    def test_known_when_compiled(self):
        self.assertEqual(body('  store i16 3, i16* inttoptr (i64 637534208 to i16*), align 2'),
                         ['store i16 3, i16* inttoptr (i64 %d to i16*), align 2' % (WINDOW + 637534208)])
        self.assertEqual(body('  store i16 3, ptr inttoptr (i64 637534208 to ptr), align 2'),  # (a newer clang's)
                         ['store i16 3, ptr inttoptr (i64 %d to ptr), align 2' % (WINDOW + 637534208)])

    def test_worked_out(self):
        self.assertEqual(body('  %3 = inttoptr i64 %2 to i8*, !dbg !5'),
                         ['%jo.v0 = call i64 @jo_high(i64 %2)', '%3 = inttoptr i64 %jo.v0 to i8*, !dbg !5'])

    def test_into_a_number(self):
        self.assertEqual(body('  %3 = ptrtoint i8* %2 to i32, !dbg !5'),
                         ['%jo.n1 = ptrtoint i8* %2 to i64', '%jo.n2 = call i64 @jo_low(i64 %jo.n1)',
                          '%3 = trunc i64 %jo.n2 to i32'])
        self.assertEqual(body('  %3 = ptrtoint i32 (i8*)* %2 to i64'),  # (a function's pointer)
                         ['%jo.n1 = ptrtoint i32 (i8*)* %2 to i64', '%3 = call i64 @jo_low(i64 %jo.n1)'])

    def test_a_symbol_into_a_number(self):
        self.assertEqual(body('  store i32 sub (i32 ptrtoint (i8* @x to i32), i32 5), i32* %1, align 4'),
                         ['%jo.n2 = ptrtoint i8* @x to i64', '%jo.n3 = call i64 @jo_low(i64 %jo.n2)',
                          '%jo.n1 = trunc i64 %jo.n3 to i32', '%jo.n4 = sub i32 %jo.n1, 5',
                          'store i32 %jo.n4, i32* %1, align 4'])
        # (how far from one to another: two of them in one expression)
        self.assertEqual(body('  store i32 trunc (i64 sub (i64 ptrtoint (i8* @y to i64), i64 ptrtoint (i8* @x to i64)) to i32), '
                              'i32* %1, align 4')[-3:],
                         ['%jo.n5 = sub i64 %jo.n1, %jo.n3', '%jo.n6 = trunc i64 %jo.n5 to i32',
                          'store i32 %jo.n6, i32* %1, align 4'])
        with self.assertRaises(ValueError):  # (a variable that starts with one: nothing runs before it)
            convert(['@a = global i32 ptrtoint (i8* @x to i32), align 4\n'], WINDOW, None)

    def test_a_field_of_a_symbol(self):
        self.assertEqual(
            body('  %9 = load i8, i8* getelementptr inbounds (%s, %s* inttoptr (i32 ptrtoint (%s* @x to i32) to %s*), '
                 'i32 0, i32 1), align 4'),
            ['%jo.n2 = ptrtoint %s* @x to i64', '%jo.n3 = call i64 @jo_low(i64 %jo.n2)', '%jo.n1 = trunc i64 %jo.n3 to i32',
             '%jo.w0 = zext i32 %jo.n1 to i64', '%jo.v0 = call i64 @jo_high(i64 %jo.w0)',
             '%jo.n4 = inttoptr i64 %jo.v0 to %s*',
             '%jo.n5 = getelementptr inbounds %s, %s* %jo.n4, i32 0, i32 1', '%9 = load i8, i8* %jo.n5, align 4'])

    def test_taken_from_a_pointer(self):
        """how far into the color memory: the number clang subtracts is an address"""
        self.assertEqual(body('  %4 = ptrtoint i16* %3 to i64, !dbg !1', '  %5 = sub i64 %4, 636485632, !dbg !1')[2],
                         '%%5 = sub i64 %%4, %d, !dbg !1' % (WINDOW + 636485632))
        self.assertEqual(body('  %4 = ptrtoint i16* %3 to i64', '  %5 = sub i64 %4, 8')[2], '%5 = sub i64 %4, 8')
        with self.assertRaises(ValueError):  # not one it knows: the build stops
            body('  %4 = ptrtoint i16* %3 to i64', '  %5 = icmp eq i64 %4, 636485632')

    def test_section(self):
        lines = ['@a = internal global i32 5, align 4, !dbg !3\n', '@b = external global i32, align 4\n',
                 '@c = internal constant i32 5, align 4\n']
        out, _ = convert(lines, WINDOW, 'modvars')
        self.assertEqual(out[0], '@a = internal global i32 5, section "modvars", align 4, !dbg !3\n')
        self.assertEqual(out[1:], lines[1:])


if __name__ == '__main__':
    unittest.main()
