"""Tests for tools/gate_run.py, the gate's keys and verdict (#335): one place builds every cache key."""
import os
import shutil
import sys
import tempfile
import unittest

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
sys.path.insert(0, os.path.join(ROOT, "tools"))

import gate_run as R  # noqa: E402


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


class RenderKeyTest(unittest.TestCase):
    """A tree's render key: its sources, the case list and every MIDI file the run wrote, the host compiler."""

    def setUp(self):
        self.d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.d)
        self.tree = os.path.join(self.d, "tree")
        for f in ("Makefile", "engine/a.c", "host/m.c", "firmware/f.c", "tools/t.py", "data/x", "examples/e"):
            write(os.path.join(self.tree, f), f)
        self.root = os.path.join(self.d, "root")
        write(os.path.join(self.root, "tools", "gate_cases.py"), "cases")
        self.midi = os.path.join(self.d, "midi")
        write(os.path.join(self.midi, "demo.mid"), "demo")
        write(os.path.join(self.midi, "chords.mid"), "chords")
        self.cc = "cc version 1"

    def key(self, env=None):
        return R.render_key(self.tree, self.root, self.midi, cc=self.cc, env=env or {})

    def test_the_same_inputs_give_the_same_key(self):
        self.assertEqual(self.key(), self.key())
        self.assertRegex(self.key(), r"^[0-9a-f]{16}$")

    def test_a_midi_file_changed_changes_it(self):
        k = self.key()
        write(os.path.join(self.midi, "chords.mid"), "chords, another")
        self.assertNotEqual(self.key(), k)

    def test_a_midi_file_added_changes_it(self):
        k = self.key()
        write(os.path.join(self.midi, "wide.mid"), "wide")
        self.assertNotEqual(self.key(), k)

    def test_the_case_list_changes_it(self):
        k = self.key()
        write(os.path.join(self.root, "tools", "gate_cases.py"), "cases, another")
        self.assertNotEqual(self.key(), k)

    def test_a_source_changes_it(self):
        k = self.key()
        write(os.path.join(self.tree, "engine", "a.c"), "a, another")
        self.assertNotEqual(self.key(), k)

    def test_the_compiler_changes_it(self):
        k = self.key()
        self.cc = "cc version 2"
        self.assertNotEqual(self.key(), k)

    def test_the_cc_and_cflags_strings_change_it(self):
        k = self.key()
        for env in ({"CC": "cc -ffast-math"}, {"CFLAGS": "-O0"}, {"CFLAGS": ""}, {"CFLAGS": "(unset)"}):
            self.assertNotEqual(self.key(env), k, env)

    def test_an_older_tree_without_a_folder_has_a_key_its_own(self):
        k = self.key()
        shutil.rmtree(os.path.join(self.tree, "data"))
        k2 = self.key()
        self.assertRegex(k2, r"^[0-9a-f]{16}$")
        self.assertNotEqual(k2, k)

    def test_a_tree_without_any_source_is_an_error(self):
        shutil.rmtree(self.tree)
        os.makedirs(self.tree)
        with self.assertRaises(ValueError):
            self.key()

    def test_no_midi_is_an_error(self):
        shutil.rmtree(self.midi)
        os.makedirs(self.midi)
        with self.assertRaises(ValueError):
            self.key()


class HostCcTest(unittest.TestCase):
    """The host compiler a render key names: its version line and the binary itself (#322)."""

    def setUp(self):
        self.d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.d)

    def cc(self, name, extra=""):
        path = os.path.join(self.d, name)
        write(path, '#!/bin/sh\ncase "$1" in -print-prog-name=*) echo "${1#-print-prog-name=}"; exit 0;;\n'
              '-print-libgcc-file-name) echo libgcc.a; exit 0;; esac\necho \'cc version 1\'\n' + extra)
        os.chmod(path, 0o755)
        return path

    def test_a_rebuilt_compiler_of_the_same_version_is_another_compiler(self):
        cc = self.cc("cc")
        a = R.host_cc({"CC": cc})
        self.cc("cc", "# rebuilt\n")
        self.assertNotEqual(R.host_cc({"CC": cc}), a)

    def test_another_compiler_on_the_path_with_the_same_version_is_another_compiler(self):
        one, two = os.path.join(self.d, "one"), os.path.join(self.d, "two")
        for folder, extra in ((one, ""), (two, "# another\n")):
            os.makedirs(folder)
            path = os.path.join(folder, "cc")
            write(path, '#!/bin/sh\ncase "$1" in -print*) echo libgcc.a; exit 0;; esac\necho \'cc version 1\'\n' + extra)
            os.chmod(path, 0o755)
        a = R.host_cc({"PATH": one})
        self.assertNotEqual(R.host_cc({"PATH": two}), a)

    def test_cc_with_flags_is_known_by_its_first_word(self):
        cc = os.path.join(self.d, "cc")
        write(cc, '#!/bin/sh\ncase "$2$1" in *-print*) echo libgcc.a; exit 0;; esac\n'
              '[ "$1" = -m64 ] && echo "cc version 1, 64-bit" || echo "cc version 1"\n')
        os.chmod(cc, 0o755)
        a = R.host_cc({"CC": cc + " -m64"})
        self.assertIn(R.G.binary_identity(cc), a)
        self.assertNotEqual(a, R.host_cc({"CC": cc}))

    def test_a_linked_compiler_is_known_by_what_it_links_to(self):
        real, link = self.cc("gcc"), os.path.join(self.d, "cc")
        os.symlink(real, link)
        a = R.host_cc({"CC": link})
        self.cc("gcc", "# rebuilt\n")
        self.assertNotEqual(R.host_cc({"CC": link}), a)

    def test_it_still_names_the_version_line(self):
        self.assertIn("cc version 1", R.host_cc({"CC": self.cc("cc")}))

    def test_a_compiler_that_is_not_there_stops_it(self):
        with self.assertRaises(OSError):
            R.host_cc({"CC": os.path.join(self.d, "missing-cc")})


class HostCcToolsTest(unittest.TestCase):
    """What a render key names behind the driver (#480): the compiler a wrapper runs, a relative CC from the
    tree make runs in, and the programs and library the driver calls."""

    def setUp(self):
        self.d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.d)
        self.bin = os.path.join(self.d, "bin")
        os.makedirs(self.bin)

    def tool(self, name, body="", folder=None):
        path = os.path.join(folder or self.bin, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        write(path, "#!/bin/sh\n" + body)
        os.chmod(path, 0o755)
        return path

    def driver(self, name="gcc", progs=None, libgcc=None, extra="", folder=None):
        """A driver that prints its version, and for -print-prog-name=X the path in progs (else X bare)."""
        lines = ['for a; do case "$a" in']        # (the print flag comes after CC's words and CFLAGS)
        for prog, out in (progs or {}).items():
            lines.append(f'  -print-prog-name={prog}) echo "{out}"; exit 0;;')
        lines.append('  -print-prog-name=*) echo "${a#-print-prog-name=}"; exit 0;;')
        lines.append(f'  -print-libgcc-file-name) echo "{libgcc or "libgcc.a"}"; exit 0;;')
        lines.append("esac; done")
        lines.append("echo 'gcc version 1'")
        return self.tool(name, "\n".join(lines) + "\n" + extra, folder)

    def env(self, cc):
        return {"CC": cc, "PATH": self.bin}

    def test_a_rebuilt_cc1_behind_the_same_driver_is_another_compiler(self):
        cc1 = self.tool("cc1", folder=os.path.join(self.d, "libexec"))
        gcc = self.driver(progs={"cc1": cc1})
        a = R.host_cc(self.env(gcc))
        self.tool("cc1", "# rebuilt\n", folder=os.path.join(self.d, "libexec"))
        self.assertNotEqual(R.host_cc(self.env(gcc)), a)

    def test_a_rebuilt_assembler_or_linker_found_on_the_path_is_another_compiler(self):
        gcc = self.driver()                     # (prints "as" and "ld" bare: the driver runs them from PATH)
        self.tool("as")
        self.tool("ld")
        a = R.host_cc(self.env(gcc))
        self.tool("ld", "# rebuilt\n")
        b = R.host_cc(self.env(gcc))
        self.assertNotEqual(b, a)
        self.tool("as", "# rebuilt\n")
        self.assertNotEqual(R.host_cc(self.env(gcc)), b)

    def test_a_rebuilt_libgcc_is_another_compiler(self):
        lib = os.path.join(self.d, "lib", "libgcc.a")
        os.makedirs(os.path.dirname(lib))
        write(lib, "one")
        gcc = self.driver(libgcc=lib)
        a = R.host_cc(self.env(gcc))
        write(lib, "two")
        self.assertNotEqual(R.host_cc(self.env(gcc)), a)

    def test_a_program_the_driver_cannot_find_is_named_absent_and_installing_it_changes_the_key(self):
        gcc = self.driver()                     # (no cc1, as or ld anywhere)
        a = R.host_cc(self.env(gcc))
        self.assertIn("as absent", a)
        self.tool("as")
        self.assertNotEqual(R.host_cc(self.env(gcc)), a)

    def test_ccache_is_seen_through_to_the_compiler_named_after_it(self):
        ccache = self.tool("ccache", 'shift; exec "$@"\n')
        self.driver("gcc")
        a = R.host_cc(self.env("ccache gcc"))
        self.assertIn("gcc version 1", a)
        self.driver("gcc", extra="# rebuilt\n")
        b = R.host_cc(self.env("ccache gcc"))
        self.assertNotEqual(b, a)
        self.tool("ccache", 'shift; exec "$@"\n# rebuilt\n')
        self.assertNotEqual(R.host_cc(self.env("ccache gcc")), b)
        self.assertIn(R.G.binary_identity(ccache), R.host_cc(self.env("ccache gcc")))

    def test_sccache_and_distcc_are_wrappers_too(self):
        for w in ("sccache", "distcc"):
            self.tool(w, 'exec "$@"\n')
            self.driver("gcc")
            a = R.host_cc(self.env(w + " gcc"))
            self.driver("gcc", extra="# rebuilt " + w + "\n")
            self.assertNotEqual(R.host_cc(self.env(w + " gcc")), a, w)

    def test_a_wrapper_with_no_compiler_after_it_stops_it(self):
        self.tool("ccache")
        with self.assertRaises(OSError):
            R.host_cc(self.env("ccache"))

    def test_a_rebuilt_collect2_is_another_compiler(self):
        c2 = self.tool("collect2", folder=os.path.join(self.d, "libexec"))
        gcc = self.driver(progs={"collect2": c2})
        a = R.host_cc(self.env(gcc))
        self.tool("collect2", "# rebuilt\n", folder=os.path.join(self.d, "libexec"))
        self.assertNotEqual(R.host_cc(self.env(gcc)), a)

    def test_cflags_choose_the_parts_the_driver_names(self):
        lib32 = os.path.join(self.d, "lib", "32", "libgcc.a")
        os.makedirs(os.path.dirname(lib32))
        write(lib32, "one")
        gcc = self.tool("gcc", 'for a; do [ "$a" = -m32 ] && m32=1; done\nfor a; do case "$a" in\n'
                        f'  -print-libgcc*) [ -n "$m32" ] && echo {lib32} || echo libgcc.a; exit 0;;\n'
                        '  -print-prog-name=*) echo "${a#-print-prog-name=}"; exit 0;; esac; done\necho "gcc version 1"\n')
        env = dict(self.env(gcc), CFLAGS="-m32")
        a = R.host_cc(env)
        write(lib32, "two")
        self.assertNotEqual(R.host_cc(env), a)

    def test_the_linker_fuse_ld_picks_is_in_the_key(self):
        gcc = self.driver()                     # (prints "ld" for ld whatever -fuse-ld says, as gcc and clang do)
        self.tool("ld.alt")
        env = dict(self.env(gcc), CFLAGS="-O2 -fuse-ld=alt")
        a = R.host_cc(env)
        self.assertIn("ld.alt " + R.G.binary_identity(os.path.join(self.bin, "ld.alt")), a)
        self.tool("ld.alt", "# rebuilt\n")
        self.assertNotEqual(R.host_cc(env), a)

    def test_a_linker_path_in_cflags_is_found_in_the_tree(self):
        tree = os.path.join(self.d, "tree")
        gcc = self.driver()
        for flag in ("-fuse-ld=", "--ld-path="):
            ld = self.tool("myld", folder=os.path.join(tree, "tools"))
            env = dict(self.env(gcc), CFLAGS=flag + "tools/myld")
            a = R.host_cc(env, tree)
            self.assertIn(R.G.binary_identity(ld), a, flag)
            self.tool("myld", "# rebuilt\n", folder=os.path.join(tree, "tools"))
            self.assertNotEqual(R.host_cc(env, tree), a, flag)

    def test_a_toolchain_path_with_a_space_is_a_path(self):
        cc1 = self.tool("cc1", folder=os.path.join(self.d, "Xcode 16.app"))
        gcc = self.driver(progs={"cc1": cc1})
        self.assertIn("cc1 " + R.G.binary_identity(cc1), R.host_cc(self.env(gcc)))

    def test_a_driver_that_prints_something_not_a_program_stops_it(self):
        gcc = self.tool("gcc", 'case "$1" in -print*) echo "warning: spec file odd"; exit 0;; esac\n'
                        'echo "gcc version 1"\n')
        with self.assertRaises(OSError):
            R.host_cc(self.env(gcc))

    def test_a_driver_that_fails_a_print_flag_stops_it(self):
        gcc = self.tool("gcc", 'case "$1" in -print*) exit 1;; esac\necho "gcc version 1"\n')
        with self.assertRaises(OSError):
            R.host_cc(self.env(gcc))

    def test_ccache_path_picks_the_compiler_and_is_in_the_key(self):
        self.tool("ccache", 'shift; exec "$@"\n')
        self.driver("gcc")
        new = os.path.join(self.d, "new")
        self.driver("gcc", extra="# the new one\n", folder=new)
        env = dict(self.env("ccache gcc"), CCACHE_PATH=new)
        a = R.host_cc(env)
        self.assertIn(R.G.binary_identity(os.path.join(new, "gcc")), a)
        self.driver("gcc", extra="# rebuilt new\n", folder=new)
        self.assertNotEqual(R.host_cc(env), a)

    def test_a_relative_path_entry_is_found_in_the_tree(self):
        tree = os.path.join(self.d, "tree")
        self.driver("cc", folder=os.path.join(tree, "tbin"))
        old = os.getcwd()
        os.chdir(self.d)
        try:
            a = R.host_cc({"CC": "cc", "PATH": "tbin:" + self.bin}, tree)
        finally:
            os.chdir(old)
        self.assertIn(R.G.binary_identity(os.path.join(tree, "tbin", "cc")), a)

    def test_a_relative_cc_is_found_in_the_tree_make_runs_in(self):
        tree = os.path.join(self.d, "tree")
        mine = self.driver("cc", folder=os.path.join(tree, "bin"))
        self.driver("cc", extra="# the gate's own\n", folder=os.path.join(self.d, "elsewhere", "bin"))
        old = os.getcwd()
        os.chdir(os.path.join(self.d, "elsewhere"))
        try:
            a = R.host_cc({"CC": "bin/cc", "PATH": self.bin}, tree)
        finally:
            os.chdir(old)
        self.assertIn(R.G.binary_identity(os.path.join(tree, "bin", "cc")), a)


class CpuKeyTest(unittest.TestCase):
    """A tree's CPU rows' key: its sources, gate_cpu.sh, the pad, the Python that stages, reads and judges
    the rows, the toggles (their defaults, gate_cpu.sh's) and the FM-1 tools' identity."""

    def setUp(self):
        self.d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.d)
        self.tree = os.path.join(self.d, "tree")
        write(os.path.join(self.tree, "engine", "a.c"), "a")
        self.root = os.path.join(self.d, "root")
        for f in ("gate_cpu.sh", "gate_pad.c", "gate_stage.py", "gate_cpu_records.py", "gate_record.py"):
            write(os.path.join(self.root, "tools", f), f)
        self.env = {}
        self.tools = {"fm1-live": "live sha256 aa", "jieli clang": "clang 1"}

    def key(self):
        return R.cpu_key(self.tree, self.root, os.path.join(self.root, "tools", "gate_cpu.sh"), self.env, self.tools)

    def test_the_same_inputs_give_the_same_key(self):
        self.assertEqual(self.key(), self.key())

    def test_each_file_of_the_rows_changes_it(self):
        for f in ("gate_cpu.sh", "gate_pad.c", "gate_stage.py", "gate_cpu_records.py", "gate_record.py"):
            k = self.key()
            write(os.path.join(self.root, "tools", f), f + ", another")
            self.assertNotEqual(self.key(), k, f)

    def test_each_toggle_changes_it(self):
        for name, v in (("GATE_CPU_LAYOUTS", "0 512"), ("GATE_CPU_HINOTE", "0"), ("GATE_CPU_LIMIT", "50")):
            k = self.key()
            self.env[name] = v
            self.assertNotEqual(self.key(), k, name)

    def test_a_toggle_at_its_default_is_the_toggle_unset(self):
        k = self.key()
        self.env.update(GATE_CPU_LAYOUTS="0 1024 2048 3072", GATE_CPU_HINOTE="1", GATE_CPU_LIMIT="64.8")
        self.assertEqual(self.key(), k)

    def test_a_tool_changes_it(self):
        k = self.key()
        self.tools["fm1-live"] = "live sha256 bb"
        self.assertNotEqual(self.key(), k)


class Fm1ToolsTest(unittest.TestCase):
    """gate_cpu.sh --tools: the FM-1 tools' identity for the CPU key, from the inputs gate_cpu.sh resolves."""

    def setUp(self):
        self.d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.d)
        self.live = os.path.join(self.d, "fm1-live")
        write(self.live, "a live binary")
        self.tc = os.path.join(self.d, "tc")
        clang = os.path.join(self.tc, "pi32v2", "bin", "clang")
        write(clang, "#!/bin/sh\necho 'clang version 9.9 (jieli)'\n")
        os.chmod(clang, 0o755)
        self.dock = os.path.join(self.d, "dock")
        os.makedirs(self.dock)
        self.sdk = os.path.join(self.d, "sdk")
        os.makedirs(self.sdk)

    def test_each_tool_by_its_identity(self):
        t = R.fm1_tools(self.live, self.tc, self.dock)
        self.assertEqual(t["fm1-live"], R.G.binary_identity(self.live))
        clang = os.path.join(self.tc, "pi32v2", "bin", "clang")
        self.assertEqual(t["jieli-clang"], "clang version 9.9 (jieli); " + R.G.binary_identity(clang))
        self.assertEqual(t["fm1-dock"], "not a git checkout")

    def test_a_rebuilt_fm1_live_is_another_tool(self):
        a = R.fm1_tools(self.live, self.tc, self.dock)["fm1-live"]
        write(self.live, "rebuilt")
        self.assertNotEqual(R.fm1_tools(self.live, self.tc, self.dock)["fm1-live"], a)

    def test_a_rebuilt_clang_of_the_same_version_is_another_tool(self):
        a = R.fm1_tools(self.live, self.tc, self.dock)["jieli-clang"]
        clang = os.path.join(self.tc, "pi32v2", "bin", "clang")
        write(clang, "#!/bin/sh\necho 'clang version 9.9 (jieli)'\n# rebuilt\n")
        os.chmod(clang, 0o755)
        self.assertNotEqual(R.fm1_tools(self.live, self.tc, self.dock)["jieli-clang"], a)

    def git_dock(self):
        import subprocess
        g = ["git", "-C", self.dock, "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"]
        env = {k: v for k, v in os.environ.items() if not k.startswith("GIT_")}
        subprocess.run(["git", "init", "-q", self.dock], check=True, env=env)
        write(os.path.join(self.dock, "dock.py"), "v1")
        subprocess.run(g + ["add", "."], check=True, env=env)
        subprocess.run(g + ["commit", "-q", "-m", "1"], check=True, env=env)

    def dock_id(self):
        return R.fm1_tools(self.live, self.tc, self.dock)["fm1-dock"]

    def test_a_dock_edited_twice_is_two_docks(self):
        self.git_dock()
        clean = self.dock_id()
        write(os.path.join(self.dock, "dock.py"), "v2")
        once = self.dock_id()
        write(os.path.join(self.dock, "dock.py"), "v3")
        twice = self.dock_id()
        self.assertEqual(len({clean, once, twice}), 3)

    def test_a_dock_s_new_file_counts_by_its_contents(self):
        self.git_dock()
        write(os.path.join(self.dock, "new.py"), "a")
        a = self.dock_id()
        write(os.path.join(self.dock, "new.py"), "b")
        self.assertNotEqual(self.dock_id(), a)

    def test_a_clang_that_fails_stops_it(self):
        write(os.path.join(self.tc, "pi32v2", "bin", "clang"), "#!/bin/sh\nexit 1\n")
        with self.assertRaises(OSError):
            R.fm1_tools(self.live, self.tc, self.dock)

    def test_gate_cpu_sh_prints_them(self):
        import json
        import subprocess
        env = dict(os.environ, FM1_LIVE=self.live, JIELI_TOOLCHAIN=self.tc, FM1_DOCK=self.dock, AC79_SDK=self.sdk)
        env.pop("FM1_REF", None)
        p = subprocess.run(["sh", os.path.join(ROOT, "tools", "gate_cpu.sh"), "--tools"], env=env,
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual(json.loads(p.stdout), R.fm1_tools(self.live, self.tc, self.dock))

    def test_gate_cpu_sh_without_its_inputs_stops_as_ever(self):
        import subprocess
        env = {k: v for k, v in os.environ.items() if k not in ("FM1_REF", "FM1_LIVE", "JIELI_TOOLCHAIN",
                                                                 "FM1_DOCK", "AC79_SDK")}
        p = subprocess.run(["sh", os.path.join(ROOT, "tools", "gate_cpu.sh"), "--tools"], env=env,
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.assertEqual(p.returncode, 2)
        self.assertIn(b"is not set or missing", p.stderr)


class ClipsTest(unittest.TestCase):
    """The clips compared byte for byte: pass, fail (differs), new, gone; the lines gate.sh printed."""

    def setUp(self):
        self.d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.d)
        self.b, self.h = os.path.join(self.d, "b"), os.path.join(self.d, "h")

    def side(self, o, clips):
        os.makedirs(o, exist_ok=True)
        with open(os.path.join(o, ".cases"), "w") as f:
            for name, wav in clips:
                f.write(f"{name}\tdemo.mid\t--x 1\n")
                if wav is not None:
                    with open(os.path.join(o, name + ".wav"), "wb") as w:
                        w.write(wav)

    def clips(self):
        return R.clip_records(self.b, self.h)

    def test_identical_clips_pass(self):
        self.side(self.b, [("a", b"1"), ("b", b"2")])
        self.side(self.h, [("a", b"1"), ("b", b"2")])
        records, lines = self.clips()
        self.assertEqual([(r["name"], r["status"]) for r in records], [("a", "pass"), ("b", "pass")])
        self.assertEqual(lines, ["0 of 2 clips differ"])

    def test_a_clip_that_differs_fails(self):
        self.side(self.b, [("a", b"1"), ("b", b"2")])
        self.side(self.h, [("a", b"1"), ("b", b"3")])
        records, lines = self.clips()
        self.assertEqual(records[1]["status"], "fail")
        self.assertEqual(lines, ["differs: b", "1 of 2 clips differ"])

    def test_new_and_gone_in_gate_sh_s_order(self):
        self.side(self.b, [("a", b"1"), ("old", b"9"), ("b", b"2")])
        self.side(self.h, [("n1", b"5"), ("a", b"1"), ("b", b"3"), ("n2", b"6")])
        records, lines = self.clips()
        self.assertEqual(lines, ["new: n1", "differs: b", "new: n2", "gone: old",
                                 "1 of 2 clips differ (2 new, not compared)"])
        st = {r["name"]: r["status"] for r in records}
        self.assertEqual(st, {"n1": "new", "a": "pass", "b": "fail", "n2": "new", "old": "gone"})

    def test_a_backslash_in_a_name_is_that_name(self):
        self.side(self.b, [("back\\slash", b"1")])
        self.side(self.h, [("back\\slash", b"1")])
        self.assertEqual(self.clips()[1], ["0 of 1 clips differ"])

    def test_a_base_clip_listed_but_not_rendered_is_an_error(self):
        self.side(self.b, [("a", None)])
        self.side(self.h, [("a", b"1")])
        records, lines = self.clips()
        self.assertEqual(records[0]["status"], "error")
        self.assertIn("listed on the base but not rendered", records[0]["why"])

    def test_a_head_clip_listed_but_not_rendered_is_an_error_not_a_differ(self):
        self.side(self.b, [("a", b"1")])
        self.side(self.h, [("a", None)])
        records, lines = self.clips()
        self.assertEqual(records[0]["status"], "error")
        self.assertIn("listed on HEAD but not rendered", records[0]["why"])

    def test_nothing_on_both_trees_says_so(self):
        self.side(self.b, [("a", b"1")])
        self.side(self.h, [("b", b"1")])
        records, lines = self.clips()
        self.assertEqual(R.G.verdict([("clip", "b")], records, compared=("clip",))[0], 2)


class JudgeTest(unittest.TestCase):
    """judge: the gate's exit from its records, and why, when it could not run."""

    def setUp(self):
        self.d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.d)
        with open(os.path.join(self.d, ".cases"), "w") as f:
            f.write("a\tdemo.mid\t\nb\tdemo.mid\t\n")

    def judge(self, records, cpu=False):
        import contextlib
        import io
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            code = R.judge(records, self.d, cpu)
        return code, err.getvalue()

    def rec(self, name, status, kind="clip"):
        return R.G.record(kind, name, status)

    def test_all_pass_is_0_and_quiet(self):
        self.assertEqual(self.judge([self.rec("a", "pass"), self.rec("b", "pass")]), (0, ""))

    def test_a_clip_that_differs_is_1(self):
        self.assertEqual(self.judge([self.rec("a", "pass"), self.rec("b", "fail")])[0], 1)

    def test_a_name_twice_is_2_and_says_so(self):
        code, err = self.judge([self.rec("a", "pass"), self.rec("a", "pass"), self.rec("b", "pass")])
        self.assertEqual(code, 2)
        self.assertIn("gate: clip a: two records for one name", err)

    def test_head_s_cpu_run_missing_is_2_and_says_so(self):
        code, err = self.judge([self.rec("a", "pass"), self.rec("b", "pass")], cpu=True)
        self.assertEqual(code, 2)
        self.assertIn("gate: cpu-run head: no record", err)

    def test_head_s_cpu_error_beats_a_differing_clip(self):
        code, _ = self.judge([self.rec("a", "fail"), self.rec("b", "pass"), self.rec("head", "error", "cpu-run")],
                             cpu=True)
        self.assertEqual(code, 2)


if __name__ == "__main__":
    unittest.main()
