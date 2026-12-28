# WThermostatBeca GMG — Beta & Pre-release Channel

> **Release Policy:** [`README.md`](README.md) always reflects the **latest stable release** only. All future beta builds (`vYYYY.MM.N-betaX-gmg`), UI/API previews, experimental changes, and testing instructions are documented exclusively on this page until promoted to a stable release.

## Current Beta Status

**Active beta pre-release:** **[`2026.12.7-beta1-gmg`](https://github.com/gabrielemur/WThermostatBeca-gmg/releases/tag/v2026.12.7-beta1-gmg)** (`2026-12-28`, branch `feat/firmware-autodiscovery`) · **Diff:** [`v2026.12.6-gmg...v2026.12.7-beta1-gmg`](https://github.com/gabrielemur/WThermostatBeca-gmg/compare/v2026.12.6-gmg...v2026.12.7-beta1-gmg)

* **Nightly GitHub Release Update Check** (`WThermostat/WUpdateChecker.h`): configurable hour/minute (default `03:00` local NTP time), Beta/RC prerelease toggle, custom HTTP/HTTPS release API URL, low-RAM streaming JSON parser, EEPROM-safe (`494 / 512` bytes total with magic byte `0xA6`).
* **Home Assistant native `update` entity**: publishes `homeassistant/update/<idx>_firmware/config` and retained state JSON on `~/stat/things/update/properties` (`installed_version`, `latest_version`, `release_url`, `release_summary`).
* **Web UI & API**: `/update` config page, `GET /api/update`, `POST /api/update/check`, `POST /api/update/config`, **Update check** link and **Check updates** button inside *Maintenance & integrations → System*.
* **Notification-only**: firmware flashing remains manual via `/firmware`.

> **Build Size & OTA Warning (ESP8266 1 MB):**
> * `wthermostat-2026.12.7-beta1-gmg.bin`: **`598,384 B` (584.4 KiB)** / `.bin.gz`: **`431,305 B` (421.2 KiB)** (**+112,704 B / +110.1 KiB** vs `2026.12.6-gmg`, due to `WiFiClientSecure` / BearSSL for direct HTTPS).
> * `wthermostat-minimal-2026.12.7-beta1-gmg.bin`: **`356,496 B` (348.1 KiB)** / `.bin.gz`: **`255,440 B` (249.5 KiB)** (unchanged vs `2026.12.6-gmg`).
> * Because `485 KB + 598 KB` exceeds the 1 MB flash ceiling, **direct OTA from `2026.12.6-gmg` does not fit**; testing requires flashing via `wthermostat-minimal` first (and checking runtime `heap=...`, `maxBlk=...` logs).

Download pre-release binaries from [GitHub Releases (`v2026.12.7-beta1-gmg`)](https://github.com/gabrielemur/WThermostatBeca-gmg/releases/tag/v2026.12.7-beta1-gmg). Stable documentation remains in [`README.md`](README.md).

---

## Versioning & Release Channels

| Channel | Git Tag Pattern | GitHub Flag | Where It Is Documented |
| :--- | :--- | :--- | :--- |
| **Stable** | `vYYYY.MM.N-gmg` (e.g. `v2026.12.1-gmg`) | Latest Release (`prerelease: false`) | [`README.md`](README.md), [`Changes.md`](Changes.md), [`Flashing.md`](Flashing.md) |
| **Beta / RC / Alpha** | `vYYYY.MM.N-betaX-gmg`, `-rcX-gmg`, `-alphaX-gmg` | Pre-release (`prerelease: true`, automated via [`.github/workflows/build.yml`](.github/workflows/build.yml)) | **This page (`BETA.md`)** & GitHub Release notes |

---

## How to Test Future Beta Builds Safely

When a new beta pre-release is published here:

1. **Verify integrity**: compare the downloaded `.bin` / `.bin.gz` SHA-256 hash against the `SHA256SUMS.txt` asset attached to the pre-release.
2. **Reboot before OTA**: open your device Web UI and click **Reboot** first to maximize free heap on the `1 MB` ESP8266.
3. **Upload compressed OTA image**: upload `wthermostat-<beta-version>.bin.gz` via `http://<device_ip>/firmware` (or use `wthermostat-minimal-<beta-version>.bin.gz` as an interim step if free heap is low).
4. **How to roll back cleanly**:
   * You can return to the latest stable `2026.12.x-gmg` build directly via `/firmware` (or via `wthermostat-minimal-*.bin.gz`).
   * To downgrade back to `1.22-fas` or `1.23.beta1-fas`, always follow the two-step procedure in [Flashing.md — Option 4](Flashing.md#option-4-ota-upgrade-from-122-fas--downgrade-via-wthermostat-minimal).
5. **Report beta feedback**: open an issue on [GitHub Issues](https://github.com/gabrielemur/WThermostatBeca-gmg/issues) including the exact firmware version, thermostat model (`BHT-002-GxLW`, `BAC-002-ALW`, etc.), MCU ID from `/info`, and sanitized logs from `/logging_weblog` or MQTT (`tele/log`).

---

## Previous Beta History

| Beta Version | Date | Status | Highlights |
| :--- | :--- | :--- | :--- |
| `2026.12.7-beta1-gmg` | 2026-12-28 | Active pre-release ([`v2026.12.7-beta1-gmg`](https://github.com/gabrielemur/WThermostatBeca-gmg/releases/tag/v2026.12.7-beta1-gmg)) | Nightly GitHub Release update check (`WUpdateChecker.h`), Beta/RC toggle, streaming JSON parser, native Home Assistant MQTT `update` entity with changelog, `/update` config page & API, **Update check** / **Check updates** Web UI controls. `.bin`: `598,384 B` (BearSSL HTTPS). |
| `2026.12.1-beta1-gmg` | 2026-12-10 | Promoted to stable **[`2026.12.1-gmg`](https://github.com/gabrielemur/WThermostatBeca-gmg/releases/tag/v2026.12.1-gmg)** | Modular Dark/Light Web UI (`/config`), 270° SVG rotary dial, HTTP JSON & Control API (`/api/state`, `/api/control`, `/api/hassdiscovery`), tabbed 24h timeline schedule editor with validation/rollback, WebLog controls, and fixed `/things/thermostat/schedules`. |
