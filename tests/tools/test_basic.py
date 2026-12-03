import os
import sys
import unittest

import libkcov
from libkcov import cobertura


@unittest.skipUnless(sys.platform.startswith("linux"), "Linux only")
class solib_fifo(libkcov.TestCase):
    def runTest(self):
        rv, output = self.doCmd(self.binaries + "/solib-fifo")
        self.assertEqual(0, rv, output.decode(errors="replace"))


class too_few_arguments(libkcov.TestCase):
    def runTest(self):
        rv, output = self.do(self.kcov + " " + self.outbase + "/kcov")

        assert b"Usage: kcov" in output
        assert rv == 1


class wrong_arguments(libkcov.TestCase):
    def runTest(self):
        rv, output = self.do(
            self.kcov + " --abc=efg " + self.outbase + "/kcov " + self.binaries + "/tests-stripped"
        )

        assert b"kcov: error: Unrecognized option: --abc=efg" in output
        assert rv == 1


class lookup_binary_in_path(libkcov.TestCase):
    @unittest.expectedFailure
    def runTest(self):
        os.environ["PATH"] += os.pathsep + self.sources + "/tests/python"
        noKcovRv, o = self.do(self.sources + "/tests/python/main 5")
        rv, o = self.do(self.kcov + " " + self.outbase + "/kcov " + "main 5")

        dom = cobertura.parseFile(self.outbase + "/kcov/main/cobertura.xml")
        assert cobertura.hitsPerLine(dom, "second.py", 34) == 2
        assert noKcovRv, rv
