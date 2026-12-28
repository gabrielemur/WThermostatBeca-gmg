#!/usr/bin/env python3
"""UI, API contract, HA MQTT discovery JSON, asset packing, and EEPROM budget tests."""
import collections
import json
import os
import re
import subprocess
import sys
import tempfile
import unittest
from html.parser import HTMLParser

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))


def read_text(*parts: str) -> str:
    with open(os.path.join(ROOT, *parts), "r", encoding="utf-8") as f:
        return f.read()


class _DomCollector(HTMLParser):
    def __init__(self) -> None:
        super().__init__()
        self.ids = []
        self.symbol_ids = set()
        self.use_refs = []
        self.links = []

    def handle_starttag(self, tag, attrs):
        ad = dict(attrs)
        if "id" in ad:
            self.ids.append(ad["id"])
            if tag == "symbol":
                self.symbol_ids.add(ad["id"])
        if tag == "use":
            href = ad.get("href") or ad.get("xlink:href")
            if href and href.startswith("#"):
                self.use_refs.append(href[1:])
        if tag == "a" and "href" in ad:
            self.links.append(ad["href"])


class TestWebUi(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.home_html = read_text("ui", "home.html")
        cls.home_js = read_text("ui", "home.js")
        cls.dom = _DomCollector()
        cls.dom.feed(cls.home_html)

    def test_no_duplicate_ids_in_home_html(self):
        dups = [k for k, v in collections.Counter(self.dom.ids).items() if v > 1]
        self.assertEqual(dups, [], f"Duplicate HTML IDs in ui/home.html: {dups}")

    def test_all_svg_icon_refs_exist(self):
        missing = sorted(set(self.dom.use_refs) - self.dom.symbol_ids)
        self.assertEqual(missing, [], f"Missing SVG <symbol> definitions: {missing}")

    def test_required_navigation_and_controls(self):
        for path in ("/thermostat_schedules", "/thermostat", "/clock", "/wifi", "/logging", "/info", "/firmware", "/update"):
            self.assertIn(path, self.dom.links, f"Missing nav link to {path} in ui/home.html")
        for elem_id in ("wt-upd-check", "wt-hass-add", "wt-hass-del", "wt-toast"):
            self.assertIn(elem_id, self.dom.ids, f"Missing element #{elem_id} in ui/home.html")

    def test_home_js_selectors_match_home_html(self):
        js_ids = set(re.findall(r"WT\.\$\('#([^']+)'\)", self.home_js))
        missing = sorted(i for i in js_ids if i not in self.dom.ids)
        self.assertEqual(missing, [], f"Selectors in ui/home.js missing from ui/home.html: {missing}")

    def test_home_js_api_routes_registered_in_firmware(self):
        routes_js = set(re.findall(r"['\"](/api/[a-zA-Z0-9_/]+)['\"]", self.home_js))
        fw_src = "\n".join([
            read_text("WThermostat", "WBecaDevice.h"),
            read_text("WThermostat", "WUpdateChecker.h"),
            read_text("WThermostat", "WMdns.h"),
        ])
        missing = sorted(r for r in routes_js if f'"{r}"' not in fw_src)
        self.assertEqual(missing, [], f"API routes referenced by ui/home.js not found in firmware: {missing}")

    def test_home_js_balanced_delimiters(self):
        # Quick structural check without requiring Node.js
        stripped = re.sub(r"//.*", "", self.home_js)
        stripped = re.sub(r"'(?:\\.|[^'\\])*'|\"(?:\\.|[^\"\\])*\"", "", stripped)
        for o, c in (("{", "}"), ("(", ")"), ("[", "]")):
            self.assertEqual(stripped.count(o), stripped.count(c), f"Unbalanced {o}{c} in ui/home.js")

    def test_web_assets_packer_runs_and_fits_budget(self):
        with tempfile.TemporaryDirectory() as tmp:
            proc = subprocess.run(
                [sys.executable, os.path.join(ROOT, "pio", "web_assets.py"), "--out", tmp],
                capture_output=True,
                text=True,
                check=True,
            )
            header_path = os.path.join(tmp, "web_assets_gz.h")
            self.assertTrue(os.path.exists(header_path))
            with open(header_path, "r", encoding="utf-8") as fh:
                header = fh.read()
            for sym in (
                "GMG_HOME_HTML_GZ",
                "GMG_STYLE_CSS_GZ",
                "GMG_COMMON_JS_GZ",
                "GMG_HOME_JS_GZ",
                "GMG_SCHEDULES_JS_GZ",
                "GMG_WEBLOG_JS_GZ",
                "GMG_FAVICON_SVG_GZ",
            ):
                self.assertIn(sym, header, f"Missing packed asset symbol {sym}")
            sizes = {k: int(v) for k, v in re.findall(r"(GMG_[A-Z_]+_GZ)=(\d+)B", proc.stdout)}
            total_gz = sum(sizes.values())
            self.assertLess(total_gz, 32 * 1024, f"Packed web assets exceed 32 KiB gzip budget: {total_gz} B")


class TestHomeAssistantDiscovery(unittest.TestCase):
    def test_update_discovery_template_is_valid_json(self):
        src = read_text("WThermostat", "WUpdateChecker.h")
        m = re.search(r'MQTT_HASS_AUTODISCOVERY_UPDATE\[\]\s+PROGMEM\s*=\s*R"=====\((.*?)\)=====";', src, re.S)
        self.assertIsNotNone(m, "MQTT_HASS_AUTODISCOVERY_UPDATE not found")
        payload = m.group(1) % ("living_room", "living_room_firmware", "AABBCCDDEEFF", "wthermostat/living_room")
        doc = json.loads(payload)
        self.assertEqual(doc["dev_cla"], "firmware")
        self.assertEqual(doc["stat_t"], "~/stat/things/update/properties")
        self.assertEqual(doc["ent_cat"], "diagnostic")

    def test_beca_discovery_templates_are_valid_json(self):
        src = read_text("WThermostat", "WBecaDevice.h")
        templates = re.findall(r'const static char (MQTT_HASS_AUTODISCOVERY_[A-Z]+)\[\]\s+PROGMEM\s*=\s*R"=====\((.*?)\)=====";', src, re.S)
        self.assertGreaterEqual(len(templates), 6)
        sample_args = {
            "MQTT_HASS_AUTODISCOVERY_CLIMATE": ("lr", "lr_climate", "AABB", "LR", "BHT-002-GxLW", "2026.12.7-beta1-gmg", "10.0.0.2", "wt/lr", "0.5"),
            "MQTT_HASS_AUTODISCOVERY_AIRCO": ("lr", "lr_climate", "AABB", "LR", "BAC-002-ALW", "2026.12.7-beta1-gmg", "10.0.0.2", "wt/lr", "0.5"),
            "MQTT_HASS_AUTODISCOVERY_SWITCH": ("Child Lock", "lr", "locked", "lr_locked", "mdi:lock", "AABB", "wt/lr", "locked", "locked"),
        }
        for name, raw in templates:
            args = sample_args.get(name, ("lr", "lr_uid", "AABB", "wt/lr"))
            doc = json.loads(raw % args)
            self.assertIn("uniq_id", doc, f"{name} missing uniq_id")
            self.assertIn("dev", doc, f"{name} missing dev")


class TestEepromBudget(unittest.TestCase):
    def test_total_eeprom_usage_within_512_bytes(self):
        settings_hdr = read_text("lib", "WAdapter", "WAdapter", "WSettings.h")
        m_size = re.search(r"const int EEPROM_SIZE\s*=\s*(\d+);", settings_hdr)
        self.assertIsNotNone(m_size)
        eeprom_size = int(m_size.group(1))

        # Authoritative byte budget matching WThermostat.cpp registration order.
        # Header: byte 0 (network flag) + byte 1 (app flag) = 2 bytes.
        sections = {
            "header": 2,
            "WNetwork": 16 + 32 + 32 + 1 + 32 + 5 + 16 + 32 + 32 + 15 * 5,
            "WClock": 32 + 6 + 14 + 14,
            "WBecaDevice": 13,
            "WLogDevice": 6,
            "WMdnsDevice": 1 + 1 + 32,
            "WUpdateChecker": 1 + 1 + 1 + 1 + 96,
        }
        total = sum(sections.values())
        self.assertLessEqual(total, eeprom_size, f"EEPROM overflow: {total} > {eeprom_size} ({sections})")

        # Cross-check UPD_URL_MAXLEN matches what we budgeted
        upd_hdr = read_text("WThermostat", "WUpdateChecker.h")
        m_url = re.search(r"const byte UPD_URL_MAXLEN\s*=\s*(\d+);", upd_hdr)
        self.assertIsNotNone(m_url)
        self.assertEqual(int(m_url.group(1)), 96)


if __name__ == "__main__":
    unittest.main(verbosity=2)
