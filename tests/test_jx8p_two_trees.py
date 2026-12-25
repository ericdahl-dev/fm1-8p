"""tools/jx8p.py loaded from two trees in one Python process: each converter uses its own tree's params,
cutoff_curve and res_top (#434). The match harness loads each tree's jx8p.py with
importlib.util.spec_from_file_location under one name; before #434 the second tree's converter ran with
the first tree's siblings, found in sys.modules, with no error."""
import os
import shutil
import subprocess
import sys
import tempfile
import textwrap
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SIBLINGS = ("params", "cutoff_curve", "res_top")

# loads each tree's jx8p.py as the match harness does, then prints what each one's siblings are
PROBE = textwrap.dedent('''
    import importlib.util, json, os, sys
    out = []
    for tree in sys.argv[1:]:
        spec = importlib.util.spec_from_file_location("jx8p_under_test", os.path.join(tree, "tools", "jx8p.py"))
        jx = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(jx)
        out.append({name: [getattr(getattr(jx, name), "TREE_434", None),
                           os.path.dirname(os.path.abspath(getattr(jx, name).__file__))]
                    for name in ("params", "cutoff_curve", "res_top")})
    import params
    out.append(os.path.dirname(os.path.abspath(params.__file__)))
    print(json.dumps(out))
''')


def tree_copy(base, tag):
    """A copy of the parts of the tree jx8p.py reads on import, each sibling marked with tag."""
    tree = os.path.join(base, tag)
    os.makedirs(os.path.join(tree, "tools"))
    shutil.copy(os.path.join(ROOT, "tools", "jx8p.py"), os.path.join(tree, "tools"))
    for name in SIBLINGS:
        with open(os.path.join(ROOT, "tools", name + ".py")) as f:
            src = f.read()
        with open(os.path.join(tree, "tools", name + ".py"), "w") as f:
            f.write(src + "\nTREE_434 = %r\n" % tag)
    shutil.copytree(os.path.join(ROOT, "engine"), os.path.join(tree, "engine"),
                    ignore=lambda d, names: [n for n in names if not n.endswith(".h")])
    return tree


class TwoTreesTest(unittest.TestCase):
    def setUp(self):
        self.base = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.base)

    def probe(self, *trees):
        import json
        run = subprocess.run([sys.executable, "-B", "-c", PROBE] + list(trees), capture_output=True, text=True,
                             cwd=self.base)
        self.assertEqual(run.returncode, 0, run.stderr)
        return json.loads(run.stdout)

    def test_each_trees_converter_uses_its_own_siblings(self):
        a, b = tree_copy(self.base, "a"), tree_copy(self.base, "b")
        got = self.probe(a, b)
        for tree, tag, seen in ((a, "a", got[0]), (b, "b", got[1])):
            for name in SIBLINGS:
                self.assertEqual(seen[name], [tag, os.path.join(tree, "tools")], (tag, name))

    def test_the_first_tree_keeps_the_plain_names(self):
        # the rest of the process (`import params`) shares the first tree's modules, as before
        a, b = tree_copy(self.base, "a"), tree_copy(self.base, "b")
        got = self.probe(a, b)
        self.assertEqual(got[2], os.path.join(a, "tools"))

    def test_the_same_tree_twice_uses_one_copy_of_its_siblings(self):
        a = tree_copy(self.base, "a")
        got = self.probe(a, a)
        self.assertEqual(got[0], got[1])

    def test_a_sibling_that_fails_to_load_fails_again_on_a_retry(self):
        # a half-run sibling isn't left behind for a retry (in a harness or a REPL) to pick up silently
        a = tree_copy(self.base, "a")
        with open(os.path.join(a, "tools", "params.py"), "a") as f:
            f.write('\nraise RuntimeError("434")\n')
        probe = textwrap.dedent('''
            import importlib.util, os, sys
            got = []
            for attempt in (1, 2):
                spec = importlib.util.spec_from_file_location("jx8p_under_test", os.path.join(sys.argv[1], "tools", "jx8p.py"))
                try:
                    spec.loader.exec_module(importlib.util.module_from_spec(spec))
                    got.append("loaded")
                except RuntimeError:
                    got.append("raised")
            print(" ".join(got))
        ''')
        run = subprocess.run([sys.executable, "-B", "-c", probe, a], capture_output=True, text=True, cwd=self.base)
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertEqual(run.stdout.split(), ["raised", "raised"])


if __name__ == "__main__":
    unittest.main()
