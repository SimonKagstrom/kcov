import os

import libkcov
from libkcov import cobertura


class bash_sh_shebang(libkcov.TestCase):
    def runTest(self):
        rv, o = self.do(
            self.kcov
            + " --bash-handle-sh-invocation "
            + self.outbase
            + "/kcov "
            + self.sources
            + "/tests/bash/shell-main"
        )

        dom = cobertura.parseFile(self.outbase + "/kcov/shell-main/cobertura.xml")
        assert cobertura.hitsPerLine(dom, "sh-shebang.sh", 4) == 1


class bash_sh_shebang_arguments(libkcov.TestCase):
    def runTest(self):
        rv, o = self.do(
            self.kcov
            + " --bash-handle-sh-invocation "
            + self.outbase
            + "/kcov "
            + self.sources
            + "/tests/bash/shell-main"
        )

        dom = cobertura.parseFile(self.outbase + "/kcov/shell-main/cobertura.xml")
        assert cobertura.hitsPerLine(dom, "sh-shebang-args.sh", 4) == 1


class bash_sh_shebang_no_untraced_ps4(libkcov.TestCase):
    def runTest(self):
        rv, o = self.do(
            self.kcov
            + " --bash-handle-sh-invocation "
            + self.outbase
            + "/kcov "
            + self.sources
            + "/tests/bash/shell-main"
        )

        assert b"is not an integer" not in o


class bash_exit_before_child(libkcov.TestCase):
    def runTest(self):
        # kcovKcov shouldn't wait for the background process, so call it with kcovKcov = False
        rv, o = self.do(
            self.kcov
            + " --bash-tracefd-cloexec "
            + self.outbase
            + "/kcov "
            + self.sources
            + "/tests/bash/background-child.sh",
            kcovKcov=False,
            timeout=3.0,
        )
        self.assertEqual(0, rv, "kcov exited unsuccessfully")
        dom = cobertura.parseFile(self.outbase + "/kcov/background-child.sh/cobertura.xml")
        self.assertIsNone(cobertura.hitsPerLine(dom, "background-child.sh", 1))
        self.assertEqual(1, cobertura.hitsPerLine(dom, "background-child.sh", 3))
        self.assertEqual(1, cobertura.hitsPerLine(dom, "background-child.sh", 4))


class bash_ldpreload_multilib(libkcov.TestCase):
    def runTest(self):
        rv, o = self.do(
            self.kcov
            + " --bash-handle-sh-invocation --bash-tracefd-cloexec "
            + self.outbase
            + "/kcov "
            + self.sources
            + "/tests/bash/sh-shebang.sh"
        )
        self.assertEqual(0, rv, "kcov exited unsuccessfully")
        dom = cobertura.parseFile(self.outbase + "/kcov/sh-shebang.sh/cobertura.xml")
        self.assertIsNone(cobertura.hitsPerLine(dom, "sh-shebang.sh", 1))
        self.assertEqual(1, cobertura.hitsPerLine(dom, "sh-shebang.sh", 4))


# Issue #461
class bash_sh_shebang_relative_outdir_and_changed_directory(libkcov.TestCase):
    def runTest(self):
        rv, o = self.do(
            self.kcov
            + " --bash-handle-sh-invocation "
            + os.path.relpath(self.outbase + "/kcov")
            + " "
            + self.sources
            + "/tests/bash/change-directory.sh"
        )

        dom = cobertura.parseFile(self.outbase + "/kcov/change-directory.sh/cobertura.xml")
        assert cobertura.hitsPerLine(dom, "sh-shebang.sh", 4) == 1
        assert b"cannot be preloaded" not in o
