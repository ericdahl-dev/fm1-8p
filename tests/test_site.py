"""tools/site_build.py: the project page (#356) built from site/ and the factory bank."""
import hashlib
import json
import os
import re
import shutil
import struct
import sys
import tempfile
import unittest
from urllib.parse import parse_qs, urlsplit

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import site_build  # noqa: E402

BASE = "https://ericdahl-dev.github.io/fm1-8p/"


class EmulatorUrlTest(unittest.TestCase):
    def test_points_fm1_emu_at_our_fwsc_by_its_absolute_url(self):
        u = urlsplit(site_build.emu_src(BASE))
        self.assertEqual((u.scheme, u.netloc, u.path), ("https", "joakimeriksson.github.io", "/fm1-emu/"))
        q = parse_qs(u.query)
        self.assertEqual(q["package"], [BASE + "fw/fm1-8p.fwsc"])
        self.assertEqual(q["name"], ["FM1-8P"])
        self.assertEqual(q["embed"], ["1"])

    def test_a_base_without_its_trailing_slash_gives_the_same_url(self):
        self.assertEqual(site_build.emu_src(BASE.rstrip("/")), site_build.emu_src(BASE))

    def test_refuses_a_base_that_is_not_https(self):
        # fm1-emu fetches the package from its own https page: http would be blocked as mixed content
        with self.assertRaises(ValueError):
            site_build.emu_src("http://example.com/fm1-8p/")


def fake_fwsc(identity, tail=b"\x00" * 64):
    """A package-shaped fixture: fm1-dock's identity markers (one byte after each of the first 20 blocks of 0x30)."""
    raw = bytearray(20 * 0x30) + bytearray(tail)
    for i in range(20):
        raw[i * 0x30 + 0x2F] = (ord(identity[i]) + i + 1) & 0xFF if i < len(identity) else 0x7D
    return bytes(raw)


class PackageIdentityTest(unittest.TestCase):
    def test_reads_the_identity_fm1_dock_reads(self):
        self.assertEqual(site_build.product_of(fake_fwsc("FM-1_948")), "FM-1_948")

    def test_our_identity_comes_from_pins_env(self):
        self.assertEqual(site_build.our_identity(ROOT), "FM-1_948")


def fake_dock(name="FM1-8P", abi=2, version=1, size=200):
    """A .dock-shaped fixture: fm1-dock's module header (hb_file_t) as dock.js moduleInfo reads it."""
    raw = bytearray(size)
    struct.pack_into("<III", raw, 0, 0x52425248, abi, 0)
    raw[12:12 + len(name)] = name.encode()
    struct.pack_into("<I", raw, 36, version)
    return bytes(raw)


class DockInfoTest(unittest.TestCase):
    def test_reads_the_abi_and_name_dock_js_reads(self):
        self.assertEqual(site_build.dock_info(fake_dock("FM1-8P", abi=2)), {"abi": 2, "name": "FM1-8P"})

    def test_refuses_a_file_that_is_not_a_module(self):
        with self.assertRaises(ValueError):
            site_build.dock_info(b"\x00" * 100)


class CatalogTest(unittest.TestCase):
    """fw/index.json: what site/install.js reads to install the .fwsc and to add the .dock to fm1-dock."""

    def test_firmware_entry_names_our_file_its_hash_size_identity_and_version(self):
        fwsc = fake_fwsc("FM-1_948")
        fw = site_build.catalog(fwsc, fake_dock(), "abc1234", "FM-1_948")["firmwares"]["fm1-8p"]
        self.assertEqual(fw["name"], "FM1-8P")
        self.assertEqual(fw["file"], "fm1-8p.fwsc")
        self.assertEqual(fw["sha256"], hashlib.sha256(fwsc).hexdigest())
        self.assertEqual(fw["size"], len(fwsc))
        self.assertEqual(fw["product"], "FM-1_948")
        self.assertEqual(fw["version"], "abc1234")

    def test_module_entry_carries_the_abi_and_name_from_the_dock_header(self):
        dock = fake_dock("FM1-8P", abi=2, size=300)
        mod = site_build.catalog(fake_fwsc("FM-1_948"), dock, "abc1234", "FM-1_948")["modules"]["fm1-8p"]
        self.assertEqual(mod["file"], "fm1_8p.dock")
        self.assertEqual(mod["sha256"], hashlib.sha256(dock).hexdigest())
        self.assertEqual(mod["size"], 300)
        self.assertEqual(mod["abi"], 2)
        self.assertEqual(mod["name"], "FM1-8P")
        self.assertEqual(mod["version"], "abc1234")

    def test_refuses_a_package_whose_identity_is_not_ours(self):
        with self.assertRaisesRegex(ValueError, "FM-1_921"):
            site_build.catalog(fake_fwsc("FM-1_921"), fake_dock(), "abc1234", "FM-1_948")


class VendoredTest(unittest.TestCase):
    """site/vendor/fm1-dock: fm1-dock's installer, unmodified, at the commit its VENDORED.md names."""
    DIR = os.path.join(ROOT, "site", "vendor", "fm1-dock")

    def test_every_file_matches_the_sha256_its_note_records(self):
        with open(os.path.join(self.DIR, "VENDORED.md"), encoding="utf-8") as fh:
            rows = re.findall(r"^\| `([^`]+)` \| `([0-9a-f]{64})` \|$", fh.read(), re.M)
        self.assertEqual(sorted(r[0] for r in rows),
                         ["LICENSE", "dock.js", "install/fm1install.js", "install/fm1ota.js", "install/ports.js"])
        for rel, sha in rows:
            with open(os.path.join(self.DIR, rel), "rb") as fh:
                self.assertEqual(hashlib.sha256(fh.read()).hexdigest(), sha, rel)

    def test_the_note_names_the_pinned_commit(self):
        with open(os.path.join(self.DIR, "VENDORED.md"), encoding="utf-8") as fh:
            self.assertIn("60a89df6554f6df3823f03a4c893b6715bfef9b5", fh.read())


class PosthogVendoredTest(unittest.TestCase):
    """site/posthog-js: PostHog's browser library, self-hosted unmodified at the version its VENDORED.md names."""
    DIR = os.path.join(ROOT, "site", "posthog-js")

    def note(self):
        with open(os.path.join(self.DIR, "VENDORED.md"), encoding="utf-8") as fh:
            return fh.read()

    def test_every_file_matches_the_sha256_its_note_records(self):
        rows = re.findall(r"^\| `([^`]+)` \| `([0-9a-f]{64})` \|$", self.note(), re.M)
        self.assertEqual(sorted(r[0] for r in rows), ["LICENSE", "module.slim.no-external.js"])
        for rel, sha in rows:
            with open(os.path.join(self.DIR, rel), "rb") as fh:
                self.assertEqual(hashlib.sha256(fh.read()).hexdigest(), sha, rel)

    def test_the_note_names_the_pinned_version_and_its_npm_integrity(self):
        note = self.note()
        self.assertIn("posthog-js@1.447.10", note)
        self.assertIn("sha512-KQnjJxd68NuYqLxK8nqIzII4DquMFQcrMwKrX2MGjfyLbIQKDJN/I3YyqHS1ffYyx3piICpDuz4k4nX9kw3EoQ==", note)

    def test_the_license_is_posthogs_apache_2_0(self):
        with open(os.path.join(self.DIR, "LICENSE"), encoding="utf-8") as fh:
            lic = fh.read()
        self.assertIn("Posthog", lic)
        self.assertIn("Apache License", lic)


class PageTest(unittest.TestCase):
    def build(self):
        d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, d)
        site_build.build(ROOT, d, BASE)
        with open(os.path.join(d, "index.html"), encoding="utf-8") as fh:
            return d, fh.read()

    def test_lists_the_32_factory_tones_in_order(self):
        _, html = self.build()
        names = site_build.tone_names(ROOT)
        self.assertEqual(len(names), 32)
        self.assertEqual(names[16], "SOUNDTRACK")
        found = [re.search(rf'<li(?: class="boot")?>{re.escape(site_build.escape(n))}</li>', html) for n in names]
        self.assertNotIn(None, found)
        at = [m.start() for m in found]
        self.assertEqual(at, sorted(at))

    def test_midi_comes_in_over_usb_bluetooth_and_the_jack(self):
        # notes, CC 64 and bend come in from whatever fm1-dock takes in (README "FM-1 firmware: the synth", #470)
        _, html = self.build()
        lead = re.search(r'<p class="hero__lead">([^<]*)</p>', html).group(1)
        step = re.search(r'<h3>Play the 32 tones</h3>\s*<p>([^<]*)</p>', html).group(1)
        faq = re.search(r'<h3>Does FM1-8P run on a real FM-1\?</h3><p>([^<]*)</p>', html).group(1)
        for text in (lead, step, faq):
            self.assertIn("Bluetooth", text)
            self.assertIn("jack", text)
            self.assertNotIn("USB MIDI", text)

    def test_midi_clock_is_said_to_come_over_usb_only(self):
        # fm1-dock doesn't yet pass real-time messages from the jack (interaction.md, "Under MIDI clock", fm1-dock#91)
        _, html = self.build()
        self.assertIn("MIDI clock over USB", html)
        for item in re.findall(r'<(?:li|p)\b[^>]*>(.*?)</(?:li|p)>', html, re.S):
            if "clock" in item and "clock out" not in item:
                self.assertNotIn("Bluetooth", item)
                self.assertNotIn("jack", item)

    def test_the_lfo_card_says_it_moves_the_cutoff_and_the_wheel_adds_depth(self):
        # #410 (54 LFO, the VCF LFO) and page 0C WHEEL (W1-W3)
        _, html = self.build()
        card = re.search(r'<h3 class="t-card">A synth LFO with a delay</h3>\s*<p>([^<]*)</p>', html).group(1)
        for word in ("pitch", "pulse width", "cutoff", "mod wheel"):
            self.assertIn(word, card)

    def device_section(self):
        _, html = self.build()
        start = re.search(r'<section\b[^>]*\bid="device"', html).start()
        return html[start:html.index("</section>", start)]

    def test_the_device_section_lists_what_the_firmware_saves_and_sends(self):
        sec = self.device_section()
        for fact in ("96 user patch slots",             # interaction.md "User patches" (STORE_USER_SLOTS)
                     "waits for silence",               # SAVING 23 WHEN SILENT
                     "Program change",                  # G41
                     "JX or STANDARD",                  # G23
                     "MIDI clock out",                  # G14
                     "one channel or all",              # G11, G12
                     "Membrane", "Night Panel",         # G34
                     "24 semitones",                    # 05 BEND
                     "portamento",                      # 06 PORTA
                     "Velocity curve", "fixed velocity"):  # G31, G32
            self.assertIn(fact, sec)

    def test_the_sequencer_facts_name_step_record_transpose_and_the_next_pattern(self):
        _, html = self.build()
        start = re.search(r'<section\b[^>]*\bid="seq"', html).start()
        sec = html[start:html.index("</section>", start)]
        for fact in ("Step record", "Transpose", "Next pattern"):
            self.assertIn(fact, sec)

    def test_the_two_pages_name_the_same_browsers_for_the_fm1(self):
        # until the installer is tried on Firefox and Chrome for Android (#470), both pages say only what
        # installer.js checks: Web MIDI with SysEx
        _, html = self.build()
        with open(os.path.join(ROOT, "site", "import.html"), encoding="utf-8") as fh:
            imp = fh.read()
        for page in (html, imp):
            self.assertIn("Web MIDI with SysEx", page)
            self.assertIn("The page checks the browser it is opened in", page)
            self.assertNotIn("Android", page)
            self.assertNotIn("on a computer", page)

    def test_marks_tone_17_the_boot_tone_and_no_other(self):
        _, html = self.build()
        self.assertEqual(re.findall(r'<li class="boot">([^<]*)</li>', html), ["SOUNDTRACK"])

    def test_the_hero_screens_read_out_once(self):
        # the hero's collage of FM-1 screens is one picture with one description; its pieces say nothing, and the
        # sets after the first (they cycle) are hidden from screen readers
        _, html = self.build()
        collage = re.search(r'<div class="ly-collage[^"]*" role="img" aria-label="([^"]+)"', html)
        self.assertIsNotNone(collage)
        self.assertIn("FM-1", collage.group(1))
        sets = re.findall(r'<div class="ly-collage__set[^"]*"[^>]*>', html)
        self.assertGreaterEqual(len(sets), 3)
        for tag in sets[1:]:
            self.assertIn('aria-hidden="true"', tag)
        alts = re.findall(r'<div class="ly-piece[^>]*><img [^>]*alt="([^"]*)"', html)
        self.assertEqual(len(alts), 2 * len(sets))
        self.assertEqual(set(alts), {""})

    def test_the_heading_names_the_fm1_and_the_page_names_fm1_8p(self):
        _, html = self.build()
        h1 = re.findall(r'<h1 id="hero-h">([^<]*)</h1>', html)
        self.assertEqual(len(h1), 1)
        self.assertIn("FM-1", h1[0])
        self.assertIn("FM1-8P", re.search(r'<p class="hero__lead">([^<]*)</p>', html).group(1))
        self.assertIn("<title>FM1-8P:", html)

    def test_share_tags_point_at_the_page_and_its_card_by_absolute_url(self):
        d, html = self.build()
        self.assertIn(f'<meta property="og:image" content="{BASE}share.jpg">', html)
        self.assertIn(f'<meta name="twitter:image" content="{BASE}share.jpg">', html)
        self.assertIn(f'<meta property="og:url" content="{BASE}">', html)
        self.assertIn(f'<link rel="canonical" href="{BASE}">', html)
        for name in ("share.jpg", "favicon.svg", "apple-touch-icon.png"):
            self.assertTrue(os.path.isfile(os.path.join(d, name)), name)

    def test_embeds_the_emulator(self):
        _, html = self.build()
        self.assertIn('src="' + site_build.escape(site_build.emu_src(BASE)) + '"', html)

    def test_leaves_no_placeholder_and_copies_the_stylesheet(self):
        d, html = self.build()
        self.assertNotIn("{{", html)
        self.assertTrue(os.path.isfile(os.path.join(d, "style.css")))

    def test_with_the_packages_writes_them_and_their_catalog_into_fw(self):
        src = tempfile.mkdtemp()
        fwsc, dock = os.path.join(src, "a.fwsc"), os.path.join(src, "b.dock")
        with open(fwsc, "wb") as fh:
            fh.write(fake_fwsc("FM-1_948"))
        with open(dock, "wb") as fh:
            fh.write(fake_dock())
        d = tempfile.mkdtemp()
        site_build.build(ROOT, d, BASE, (fwsc, dock, "abc1234"))
        with open(os.path.join(d, "fw", "index.json"), encoding="utf-8") as fh:
            cat = json.load(fh)
        self.assertEqual(cat["firmwares"]["fm1-8p"]["product"], "FM-1_948")
        for name in ("fm1-8p.fwsc", "fm1_8p.dock"):
            self.assertTrue(os.path.isfile(os.path.join(d, "fw", name)), name)

    def test_refuses_to_publish_a_package_of_another_identity(self):
        src = tempfile.mkdtemp()
        fwsc, dock = os.path.join(src, "a.fwsc"), os.path.join(src, "b.dock")
        with open(fwsc, "wb") as fh:
            fh.write(fake_fwsc("FM-1_921"))
        with open(dock, "wb") as fh:
            fh.write(fake_dock())
        d = tempfile.mkdtemp()
        with self.assertRaises(ValueError):
            site_build.build(ROOT, d, BASE, (fwsc, dock, "abc1234"))
        self.assertFalse(os.path.exists(os.path.join(d, "fw", "index.json")))

    def test_copies_the_installer_and_the_vendored_fm1_dock_code(self):
        d, _ = self.build()
        for rel in ("install.js", "installer.js", "vendor/fm1-dock/dock.js", "vendor/fm1-dock/install/fm1install.js",
                    "vendor/fm1-dock/install/fm1ota.js", "vendor/fm1-dock/install/ports.js", "vendor/fm1-dock/LICENSE"):
            self.assertTrue(os.path.isfile(os.path.join(d, rel)), rel)

    def test_copies_the_stats_module_and_the_posthog_library_with_its_license(self):
        d, _ = self.build()
        for rel in ("analytics.js", "posthog-js/module.slim.no-external.js", "posthog-js/LICENSE",
                    "posthog-js/VENDORED.md"):
            self.assertTrue(os.path.isfile(os.path.join(d, rel)), rel)

    def test_the_page_loads_scripts_only_from_its_own_site(self):
        _, html = self.build()
        srcs = re.findall(r"<script\b[^>]*\bsrc=\"([^\"]*)\"", html)
        self.assertIn("install.js", srcs)
        for src in srcs:
            with self.subTest(src):
                self.assertNotRegex(src, r"^(?:[a-z]+:|//|/)")   # a relative path on this site, never another
        self.assertEqual(re.findall(r"<script\b(?![^>]*\bsrc=)", html), [])

    def test_the_footer_says_what_the_usage_stats_count(self):
        _, html = self.build()
        footer = html[html.index("<footer"):]
        self.assertIn("Cookie-free usage stats via PostHog: page visits with your browser, screen size, language, "
                      "the referring site and an approximate location, plus emulator starts and whether installs "
                      "succeed or fail. Nothing about your FM-1 beyond success or failure.",
                      " ".join(re.sub(r"<[^>]+>", "", footer).split()))

    def install_section(self):
        _, html = self.build()
        start = re.search(r'<section\b[^>]*\bid="install"', html).start()
        return html[start:html.index("</section>", start)]

    def test_install_section_says_the_installer_is_not_tested_on_hardware(self):
        self.assertIn("not been tested on an FM-1", self.install_section())

    def test_install_section_has_the_installer_and_the_dock_route(self):
        sec = self.install_section()
        self.assertIn('id="fm1-install-btn"', sec)
        self.assertIn('id="fm1-add-btn"', sec)
        self.assertIn("Add FM1-8P to my fm1-dock", sec)
        self.assertIn('href="fw/fm1_8p.dock"', sec)
        self.assertIn('href="fw/fm1-8p.fwsc"', sec)

    def test_install_section_says_how_to_go_back_and_the_rescue(self):
        sec = self.install_section()
        self.assertIn("https://thefirmwarehub.com/", sec)
        self.assertIn("V15", sec)
        self.assertIn("OCT-", sec)

    def test_install_section_claims_nothing_untested_about_the_rescue(self):
        # what the rescue and safe start do with this page's installer is not tested on a unit yet (#362 review M1)
        sec = self.install_section()
        self.assertNotIn("OCT+", sec)
        self.assertNotIn("this page can install", sec)
        self.assertNotIn("only a sine", sec)

    def test_install_section_names_the_browsers_and_the_identity(self):
        sec = self.install_section()
        self.assertIn("Chrome or Edge", sec)
        self.assertIn("FM-1_948", sec)

    def test_page_loads_the_installer_and_credits_the_vendored_code(self):
        _, html = self.build()
        self.assertIn('<script type="module" src="install.js"></script>', html)
        footer = html[html.index("<footer"):]
        self.assertIn("https://github.com/joakimeriksson/fm1-dock", footer)
        self.assertIn("Leo Kuroshita", footer)
        self.assertIn("Source on GitHub</a>, GPL-3.0-or-later.", footer)   # FM1-8P's own code
        self.assertIn("GPL-3.0-only", footer)                              # the vendored fm1-dock code

    def test_links_the_files_the_workflow_puts_beside_the_page(self):
        _, html = self.build()
        with open(os.path.join(ROOT, ".github", "workflows", "pages.yml"), encoding="utf-8") as fh:
            workflow = fh.read()
        for name in (site_build.FWSC, "fm1_8p.dock"):
            self.assertIn(f'href="fw/{name}"', html)
            self.assertIn(f"build/fm1/{name}", workflow)

    def test_copies_the_patch_import_page_and_its_scripts(self):
        d, _ = self.build()
        for rel in ("import.html", "import.js", "importer.js"):
            self.assertTrue(os.path.isfile(os.path.join(d, rel)), rel)

    def test_links_the_patch_import_page_from_the_install_section(self):
        _, html = self.build()
        sec = html[html.index('id="install"'):html.index('id="play"')]
        self.assertIn('href="import.html"', sec)

    def test_the_import_page_loads_its_scripts_from_its_own_site_and_holds_no_patches(self):
        d, _ = self.build()
        with open(os.path.join(d, "import.html"), encoding="utf-8") as fh:
            page = fh.read()
        srcs = re.findall(r"<script\b[^>]*\bsrc=\"([^\"]*)\"", page)
        self.assertIn("import.js", srcs)
        for src in srcs:
            with self.subTest(src):
                self.assertNotRegex(src, r"^(?:[a-z]+:|//|/)")
        self.assertEqual(re.findall(r"<script\b(?![^>]*\bsrc=)", page), [])
        self.assertNotRegex(page, r'href="[^"]*\.syx"')          # no bank on the site: the user brings the file
        self.assertIn("nowhere else", page)
        self.assertIn("Chrome or Edge", page)
        self.assertIn("Not Safari", page)
        self.assertFalse([f for f in os.listdir(d) if f.endswith(".syx")])

    def test_escapes_tone_names_in_the_page(self):
        real = site_build.tone_names
        site_build.tone_names = lambda root: ["A<B&C"] + real(root)[1:]
        self.addCleanup(setattr, site_build, "tone_names", real)
        _, html = self.build()
        self.assertIn("<li>A&lt;B&amp;C</li>", html)

    def test_escapes_names(self):
        self.assertEqual(site_build.escape('A<B>&"'), "A&lt;B&gt;&amp;&quot;")


class BootToneTest(unittest.TestCase):
    """The tone the page marks as the boot tone is the one the firmware boots on: PATCH_SOUNDTRACK in
    firmware/patches.h, 0-based, so tone PATCH_SOUNDTRACK + 1 (#356)."""

    def fake_root(self, header):
        d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, d)
        os.makedirs(os.path.join(d, "firmware"))
        with open(os.path.join(d, "firmware", "patches.h"), "w", encoding="utf-8") as fh:
            fh.write(header)
        return d

    def test_reads_the_boot_patch_from_the_firmware(self):
        root = self.fake_root("#define PATCH_COUNT 32u\n#define PATCH_SOUNDTRACK 3u  /* tone 4 */\n")
        self.assertEqual(site_build.boot_tone(root), 4)

    def test_refuses_a_header_without_the_boot_patch(self):
        with self.assertRaises(ValueError):
            site_build.boot_tone(self.fake_root("#define PATCH_COUNT 32u\n"))

    def test_refuses_a_boot_tone_outside_the_bank(self):
        real = site_build.tone_names
        site_build.tone_names = lambda root: real(root)[:8]
        self.addCleanup(setattr, site_build, "tone_names", real)
        d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, d)
        with self.assertRaisesRegex(ValueError, "boot tone 17"):
            site_build.build(ROOT, d, BASE)

    def test_the_page_marks_reads_out_and_names_the_firmwares_boot_tone(self):
        n = site_build.boot_tone(ROOT)
        name = site_build.escape(site_build.tone_names(ROOT)[n - 1])
        d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, d)
        site_build.build(ROOT, d, BASE)
        with open(os.path.join(d, "index.html"), encoding="utf-8") as fh:
            html = fh.read()
        self.assertEqual(re.findall(r'<li class="boot">([^<]*)</li>', html), [name])
        self.assertIn(f"<span>{n} {name} at boot</span>", html)
        self.assertIn(f"It boots on {n}, {name}.", html)

class FontsTest(unittest.TestCase):
    """The page's fonts are self-hosted under site/fonts/, one folder per family, each with its license (#356)."""

    def font_urls(self):
        with open(os.path.join(ROOT, "site", "style.css"), encoding="utf-8") as fh:
            return re.findall(r"""url\(\s*["']?(?:\./)?(fonts/[^"')]+)["']?\s*\)""", fh.read())

    def test_the_stylesheet_uses_self_hosted_fonts(self):
        self.assertTrue(self.font_urls())

    def test_every_font_the_stylesheet_names_is_there_with_its_open_font_license(self):
        for rel in self.font_urls():
            with self.subTest(rel):
                self.assertTrue(os.path.isfile(os.path.join(ROOT, "site", rel)))
                lic = os.path.join(ROOT, "site", os.path.dirname(rel), "OFL.txt")
                self.assertTrue(os.path.isfile(lic), lic)
                with open(lic, encoding="utf-8") as fh:
                    self.assertIn("SIL Open Font License, Version 1.1", fh.read())

    def test_the_page_loads_no_font_or_style_from_another_site(self):
        with open(os.path.join(ROOT, "site", "style.css"), encoding="utf-8") as fh:
            css = fh.read()
        self.assertEqual(re.findall(r"""url\(\s*["']?(?:[a-z]+:|//)""", css), [])
        self.assertNotIn("@import", css)
        with open(os.path.join(ROOT, "site", "index.html"), encoding="utf-8") as fh:
            links = re.findall(r"<link\b[^>]*>", fh.read())
        self.assertIn('<link rel="stylesheet" href="style.css">', links)
        for link in links:
            with self.subTest(link):
                href = re.search(r'\bhref="([^"]*)"', link).group(1)
                if 'rel="canonical"' in link:   # the page's own address, filled in by tools/site_build.py
                    self.assertEqual(href, "{{BASE_URL}}")
                    continue
                self.assertNotRegex(href, r"^(?:[a-z]+:|//|/)")   # no font, style or preconnect to another site
        # the design kit's stylesheets (site/assets) load nothing from another site either
        for d, _, files in os.walk(os.path.join(ROOT, "site", "assets")):
            for f in files:
                if f.endswith(".css"):
                    with open(os.path.join(d, f), encoding="utf-8") as fh:
                        kit = fh.read()
                    with self.subTest(f):
                        self.assertEqual(re.findall(r"""url\(\s*["']?(?:https?:|//)""", kit), [])
                        self.assertNotIn("@import", kit)

    def test_every_font_file_matches_the_sha256_recorded_beside_it(self):
        # the files are Fontsource's, unmodified: SHA256SUMS beside them holds them to that
        fonts = os.path.join(ROOT, "site", "fonts")
        with open(os.path.join(fonts, "SHA256SUMS"), encoding="utf-8") as fh:
            rows = dict((rel, sha) for sha, rel in re.findall(r"^([0-9a-f]{64})  (\S+\.woff2)$", fh.read(), re.M))
        files = sorted(os.path.relpath(os.path.join(d, f), fonts).replace(os.sep, "/")
                       for d, _, names in os.walk(fonts) for f in names if f.endswith(".woff2"))
        self.assertEqual(sorted(rows), files)
        for rel in files:
            with open(os.path.join(fonts, rel), "rb") as fh:
                self.assertEqual(hashlib.sha256(fh.read()).hexdigest(), rows[rel], rel)

    def test_the_build_copies_the_fonts_and_their_licenses(self):
        d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, d)
        site_build.build(ROOT, d, BASE)
        for rel in self.font_urls():
            with self.subTest(rel):
                self.assertTrue(os.path.isfile(os.path.join(d, rel)))
                self.assertTrue(os.path.isfile(os.path.join(d, os.path.dirname(rel), "OFL.txt")))


if __name__ == "__main__":
    unittest.main()
