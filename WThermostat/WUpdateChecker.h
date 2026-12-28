#ifndef W_UPDATE_CHECKER_H
#define W_UPDATE_CHECKER_H

#ifndef MINIMAL

#include "Arduino.h"
#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include "../lib/WAdapter/WAdapter/WDevice.h"
#include "../lib/WAdapter/WAdapter/WNetwork.h"
#include "WClock.h"

const byte UPD_SETTINGS_MAGIC   = 0xA6;
const byte UPD_FLAG_ENABLED     = 0x01;
const byte UPD_FLAG_PRERELEASE  = 0x02;
const byte UPD_DEFAULT_HOUR     = 3;
const byte UPD_DEFAULT_MINUTE   = 0;
const byte UPD_URL_MAXLEN       = 96;
const size_t UPD_SUMMARY_MAXLEN = 250;
const size_t UPD_VER_MAXLEN     = 40;
const size_t UPD_RELURL_MAXLEN  = 128;

const char* ID_UPDATE PROGMEM   = "update";
const char* NAME_UPDATE PROGMEM = "Firmware Updates";

const char* PROP_UPD_MAGIC PROGMEM  = "updMagic";
const char* PROP_UPD_FLAGS PROGMEM  = "updFlags";
const char* PROP_UPD_HOUR PROGMEM   = "updHour";
const char* PROP_UPD_MINUTE PROGMEM = "updMinute";
const char* PROP_UPD_URL PROGMEM    = "updUrl";

const char DEFAULT_GITHUB_LATEST_URL[] PROGMEM = "https://api.github.com/repos/gabrielemur/WThermostatBeca-gmg/releases/latest";
const char DEFAULT_GITHUB_ALL_URL[]    PROGMEM = "https://api.github.com/repos/gabrielemur/WThermostatBeca-gmg/releases?per_page=5";

const static char MQTT_HASS_AUTODISCOVERY_UPDATE[] PROGMEM = R"=====({"name":"Firmware Update","def_ent_id":"update.%s_firmware","uniq_id":"%s","dev_cla":"firmware","ent_cat":"diagnostic","dev":{"ids":["%s"]},"~":"%s","avty_t":"~/tele/LWT","pl_avail":"Online","pl_not_avail":"Offline","stat_t":"~/stat/things/update/properties"})=====";

const static char HTTP_UPDATE_HINT[] PROGMEM = R"=====(
<div class="hint-box">
Checks GitHub Releases nightly using the local clock (NTP). Leave URL empty to use the default repository API.
</div>
)=====";

class WUpdateChecker : public WDevice {
public:
	WUpdateChecker(WNetwork* network, WClock* wClock)
		: WDevice(network, ID_UPDATE, NAME_UPDATE, network->getIdx(), DEVICE_TYPE_NETWORK),
		  wClock(wClock) {
		this->providingConfigPage = true;
		this->configNeedsReboot = false;
		this->mainDevice = false;
		this->setVisibility(NONE);
		this->pendingSave = false;
		this->checking = false;
		this->manualCheckRequested = false;
		this->updateAvailable = false;
		this->hasChecked = false;
		this->lastCheckDay = 0;
		this->lastAttemptMs = 0;
		this->dailyRetryCount = 0;

		this->latestVersion[0] = '\0';
		this->releaseUrl[0] = '\0';
		this->changelog[0] = '\0';
		this->lastCheckStr[0] = '\0';
		this->lastError[0] = '\0';

		// Settings appended AFTER WMdnsDevice so existing EEPROM offsets stay intact.
		// Total allocated here: 1 + 1 + 1 + 1 + 96 = 100 bytes (494 / 512 bytes total).
		this->updMagic  = network->getSettings()->setByte(PROP_UPD_MAGIC, UPD_SETTINGS_MAGIC);
		this->updFlags  = network->getSettings()->setByte(PROP_UPD_FLAGS, UPD_FLAG_ENABLED);
		this->updHour   = network->getSettings()->setByte(PROP_UPD_HOUR, UPD_DEFAULT_HOUR);
		this->updMinute = network->getSettings()->setByte(PROP_UPD_MINUTE, UPD_DEFAULT_MINUTE);
		this->updUrl    = network->getSettings()->setString(PROP_UPD_URL, UPD_URL_MAXLEN, "");
		this->updMagic->setSettingsNotification(nullptr);
		this->updFlags->setSettingsNotification(nullptr);
		this->updHour->setSettingsNotification(nullptr);
		this->updMinute->setSettingsNotification(nullptr);
		this->updUrl->setSettingsNotification(nullptr);

		if (this->updMagic->getByte() != UPD_SETTINGS_MAGIC) {
			this->updMagic->setByte(UPD_SETTINGS_MAGIC);
			this->updFlags->setByte(UPD_FLAG_ENABLED);
			this->updHour->setByte(UPD_DEFAULT_HOUR);
			this->updMinute->setByte(UPD_DEFAULT_MINUTE);
			this->updUrl->setString("");
			this->pendingSave = true;
		} else {
			if (this->updHour->getByte() > 23) {
				this->updHour->setByte(UPD_DEFAULT_HOUR);
				this->pendingSave = true;
			}
			if (this->updMinute->getByte() > 59) {
				this->updMinute->setByte(UPD_DEFAULT_MINUTE);
				this->pendingSave = true;
			}
		}
	}

	bool needsSave() const {
		return this->pendingSave;
	}

	bool isEnabled() const {
		return (this->updFlags != nullptr) && ((this->updFlags->getByte() & UPD_FLAG_ENABLED) != 0);
	}

	bool includePrereleases() const {
		return (this->updFlags != nullptr) && ((this->updFlags->getByte() & UPD_FLAG_PRERELEASE) != 0);
	}

	byte getCheckHour() const {
		return (this->updHour != nullptr) ? this->updHour->getByte() : UPD_DEFAULT_HOUR;
	}

	byte getCheckMinute() const {
		return (this->updMinute != nullptr) ? this->updMinute->getByte() : UPD_DEFAULT_MINUTE;
	}

	String getCustomUrl() const {
		if (!this->updUrl || this->updUrl->isNull()) return String("");
		String s = String(this->updUrl->c_str());
		s.trim();
		return s;
	}

	String getEffectiveUrl() const {
		String custom = getCustomUrl();
		if (custom.length() > 0) return custom;
		return includePrereleases() ? String(FPSTR(DEFAULT_GITHUB_ALL_URL)) : String(FPSTR(DEFAULT_GITHUB_LATEST_URL));
	}

	void requestManualCheck() {
		this->manualCheckRequested = true;
	}

	void loop(unsigned long now) override {
		if (this->checking) return;

		if (this->manualCheckRequested) {
			this->manualCheckRequested = false;
			if (!network->isWifiConnected()) {
				strlcpy(this->lastError, "WiFi not connected", sizeof(this->lastError));
				return;
			}
			performCheck();
			return;
		}

		if (!isEnabled() || !network->isWifiConnected() || !wClock || !wClock->isValidTime()) {
			return;
		}

		uint32_t today = static_cast<uint32_t>(wClock->getYear()) * 10000UL +
		                 static_cast<uint32_t>(wClock->getMonth()) * 100UL +
		                 static_cast<uint32_t>(wClock->getDay());
		if (today < 20200101UL) return;

		if (this->lastCheckDay == today) {
			return;
		}

		// Reset daily retry counter when a new day starts
		if (this->retryDay != today) {
			this->retryDay = today;
			this->dailyRetryCount = 0;
			this->lastAttemptMs = 0;
		}

		if (this->dailyRetryCount >= 3) {
			this->lastCheckDay = today;
			return;
		}

		if (wClock->isTimeLaterThan(getCheckHour(), getCheckMinute())) {
			// Wait at least 15 minutes between retries
			if (this->dailyRetryCount > 0 && (now - this->lastAttemptMs) < (15UL * 60UL * 1000UL)) {
				return;
			}
			this->lastAttemptMs = now;
			this->dailyRetryCount++;
			bool ok = performCheck();
			if (ok) {
				this->lastCheckDay = today;
			}
		}
	}

	bool publishHassDiscovery(bool removeDiscovery) {
		WStringStream* response = network->getMQTTResponseStream();
		if (!response) return false;
		const char* idx = network->getIdx();
		String entity_slug = sanitizeSlug(idx);
		String mac = network->getMacAddress();
		const char* mqttTopic = network->getMqttTopic();
		String unique_id = String(idx) + F("_firmware");
		String topic = F("homeassistant/update/");
		topic.concat(unique_id);
		topic.concat(F("/config"));
		response->flush();
		if (!removeDiscovery) {
			response->printf_P(MQTT_HASS_AUTODISCOVERY_UPDATE,
				entity_slug.c_str(),
				unique_id.c_str(),
				mac.c_str(),
				mqttTopic
			);
		}
		bool sent = network->publishMqtt(topic.c_str(), response, true);
		response->flush();
		if (sent && !removeDiscovery) {
			publishStateMqtt();
		}
		return sent;
	}

	bool publishStateMqtt() {
		if (!network->isMqttConnected()) return false;
		WStringStream* response = network->getMQTTResponseStream();
		if (!response) return false;

		String installed = network->getFirmwareVersion();
		const char* latest = (this->hasChecked && this->latestVersion[0] != '\0')
			? this->latestVersion
			: installed.c_str();

		String topic = String(network->getMqttTopic()) + F("/stat/things/update/properties");
		response->flush();
		response->print(F("{\"installed_version\":"));
		response->print(jsonEscape(installed.c_str()));
		response->print(F(",\"latest_version\":"));
		response->print(jsonEscape(latest));
		if (this->releaseUrl[0] != '\0') {
			response->print(F(",\"release_url\":"));
			response->print(jsonEscape(this->releaseUrl));
		}
		if (this->changelog[0] != '\0') {
			response->print(F(",\"release_summary\":"));
			response->print(jsonEscape(this->changelog));
		}
		response->print('}');
		bool sent = network->publishMqtt(topic.c_str(), response, true);
		response->flush();
		return sent;
	}

	String buildStatusJson() const {
		String installed = network->getFirmwareVersion();
		String j = F("{");
		j += F("\"enabled\":"); j += isEnabled() ? F("true") : F("false");
		j += F(",\"includePrerelease\":"); j += includePrereleases() ? F("true") : F("false");
		j += F(",\"hour\":"); j += String(getCheckHour());
		j += F(",\"minute\":"); j += String(getCheckMinute());
		j += F(",\"url\":"); j += jsonEscape(getCustomUrl().c_str());
		j += F(",\"effectiveUrl\":"); j += jsonEscape(getEffectiveUrl().c_str());
		j += F(",\"installedVersion\":"); j += jsonEscape(installed.c_str());
		j += F(",\"latestVersion\":"); j += jsonEscape(this->latestVersion);
		j += F(",\"updateAvailable\":"); j += this->updateAvailable ? F("true") : F("false");
		j += F(",\"releaseUrl\":"); j += jsonEscape(this->releaseUrl);
		j += F(",\"changelog\":"); j += jsonEscape(this->changelog);
		j += F(",\"lastCheck\":"); j += jsonEscape(this->lastCheckStr);
		j += F(",\"lastError\":"); j += jsonEscape(this->lastError);
		j += F(",\"checking\":"); j += this->checking ? F("true") : F("false");
		j += F("}");
		return j;
	}

	void webserverInitHook(AsyncWebServer* webServer) override {
		webServer->on("/api/update", HTTP_GET, [this](AsyncWebServerRequest* request) {
			AsyncWebServerResponse* res = request->beginResponse(200, String(F("application/json")), buildStatusJson());
			res->addHeader(F("Cache-Control"), F("no-store, no-cache, must-revalidate"));
			request->send(res);
		});
		webServer->on("/api/update/check", HTTP_POST, [this](AsyncWebServerRequest* request) {
			this->requestManualCheck();
			AsyncWebServerResponse* res = request->beginResponse(202, String(F("application/json")), String(F("{\"queued\":true}")));
			res->addHeader(F("Cache-Control"), F("no-store"));
			request->send(res);
		});
		webServer->on("/api/update/config", HTTP_POST, [this](AsyncWebServerRequest* request) {
			saveConfigParams(request);
			AsyncWebServerResponse* res = request->beginResponse(200, String(F("application/json")), buildStatusJson());
			res->addHeader(F("Cache-Control"), F("no-store"));
			request->send(res);
		});
	}

	void printConfigPage(AsyncWebServerRequest* request, AsyncResponseStream* page) override {
		network->log()->notice(F("Update checker config page"));
		page->printf_P(HTTP_CONFIG_PAGE_BEGIN, getId());
		page->printf_P(HTTP_CHECKBOX, "updEnabled", isEnabled() ? "checked" : "", " Enable automatic nightly update check");
		page->printf_P(HTTP_CHECKBOX, "updPre", includePrereleases() ? "checked" : "", " Include Beta / RC prereleases");
		page->printf_P(HTTP_TEXT_FIELD_INTEGER, "Check hour (0-23, local time):", "updHour", 2, getCheckHour());
		page->printf_P(HTTP_TEXT_FIELD_INTEGER, "Check minute (0-59):", "updMin", 2, getCheckMinute());
		page->printf_P(HTTP_TEXT_FIELD, "Release API URL (empty = default GitHub):", "updUrl", UPD_URL_MAXLEN, getCustomUrl().c_str());
		page->printf_P(HTTP_UPDATE_HINT);
		page->printf_P(HTTP_CONFIG_SAVE_BUTTON);
		page->printf_P(HTTP_HOME_BUTTON);
	}

	void saveConfigPage(AsyncWebServerRequest* request) override {
		saveConfigParams(request);
	}

	bool hasInfoPage() override {
		return true;
	}

	void printInfoPage(AsyncResponseStream* page) override {
		htmlTableRowTitle(page, F("Auto-Check:"));
		page->print(isEnabled() ? F("Enabled") : F("Disabled"));
		if (isEnabled()) {
			page->printf_P(PSTR(" (%02u:%02u%s)"), getCheckHour(), getCheckMinute(),
				includePrereleases() ? ", Beta/RC" : "");
		}
		htmlTableRowEnd(page);

		htmlTableRowTitle(page, F("Latest Version:"));
		if (this->latestVersion[0] != '\0') {
			page->print(this->latestVersion);
			if (this->updateAvailable) page->print(F(" (update available)"));
		} else {
			page->print(F("-"));
		}
		htmlTableRowEnd(page);

		htmlTableRowTitle(page, F("Last Check:"));
		page->print(this->lastCheckStr[0] != '\0' ? this->lastCheckStr : "-");
		if (this->lastError[0] != '\0') {
			page->print(F(" ("));
			page->print(this->lastError);
			page->print(')');
		}
		htmlTableRowEnd(page);
	}

private:
	struct ParsedVersion {
		int major;
		int minor;
		int patch;
		int preRank; // 1=alpha, 2=beta, 3=rc, 99=stable
		int preNum;
		bool valid;
	};

	WClock* wClock;
	WProperty* updMagic;
	WProperty* updFlags;
	WProperty* updHour;
	WProperty* updMinute;
	WProperty* updUrl;

	bool pendingSave;
	bool checking;
	bool manualCheckRequested;
	bool updateAvailable;
	bool hasChecked;
	uint32_t lastCheckDay;
	uint32_t retryDay = 0;
	unsigned long lastAttemptMs;
	uint8_t dailyRetryCount;

	char latestVersion[UPD_VER_MAXLEN];
	char releaseUrl[UPD_RELURL_MAXLEN];
	char changelog[UPD_SUMMARY_MAXLEN + 1];
	char lastCheckStr[24];
	char lastError[48];

	void saveConfigParams(AsyncWebServerRequest* request) {
		if (!request) return;
		bool enabled = getValueOrEmpty(request, "updEnabled").equals("true") ||
		               getValueOrEmpty(request, "updEnabled").equals("1");
		bool pre     = getValueOrEmpty(request, "updPre").equals("true") ||
		               getValueOrEmpty(request, "updPre").equals("1");
		int h = getValueOrEmpty(request, "updHour").toInt();
		int m = getValueOrEmpty(request, "updMin").toInt();
		if (h < 0 || h > 23) h = UPD_DEFAULT_HOUR;
		if (m < 0 || m > 59) m = UPD_DEFAULT_MINUTE;

		String url = getValueOrEmpty(request, "updUrl");
		url.trim();
		if (url.length() >= UPD_URL_MAXLEN) {
			url = url.substring(0, UPD_URL_MAXLEN - 1);
		}

		byte flags = 0;
		if (enabled) flags |= UPD_FLAG_ENABLED;
		if (pre)     flags |= UPD_FLAG_PRERELEASE;

		this->updMagic->setByte(UPD_SETTINGS_MAGIC);
		this->updFlags->setByte(flags);
		this->updHour->setByte(static_cast<byte>(h));
		this->updMinute->setByte(static_cast<byte>(m));
		this->updUrl->setString(url.c_str());

		// Allow a fresh scheduled check on the same day if user changes schedule/channel
		this->lastCheckDay = 0;
		this->dailyRetryCount = 0;
		this->network->getSettings()->save();
		network->log()->notice(F("Saved update config: enabled=%d, pre=%d, time=%02d:%02d, url='%s'"),
			enabled ? 1 : 0, pre ? 1 : 0, h, m, url.c_str());
	}

	bool performCheck() {
		this->checking = true;
		this->lastError[0] = '\0';
		String url = getEffectiveUrl();
		bool isHttps = url.startsWith(F("https://"));
		bool wantPre = includePrereleases();

		network->log()->notice(F("Update check start: %s (heap=%u, maxBlk=%u)"),
			url.c_str(), ESP.getFreeHeap(), ESP.getMaxFreeBlockSize());

		HTTPClient http;
		WiFiClient plainClient;
		WiFiClientSecure secureClient;
		bool begun = false;

		http.setTimeout(5000);
		http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);

		if (isHttps) {
			secureClient.setInsecure();
			secureClient.setBufferSizes(4096, 512);
			begun = http.begin(secureClient, url);
		} else {
			begun = http.begin(plainClient, url);
		}

		bool ok = false;
		if (!begun) {
			strlcpy(this->lastError, "HTTP begin failed", sizeof(this->lastError));
		} else {
			http.addHeader(F("User-Agent"), F("WThermostatBeca-gmg"));
			http.addHeader(F("Accept"), F("application/vnd.github+json"));
			int httpCode = http.GET();
			if (httpCode == HTTP_CODE_OK) {
				WiFiClient* stream = http.getStreamPtr();
				char tag[UPD_VER_MAXLEN];
				char relUrl[UPD_RELURL_MAXLEN];
				char body[UPD_SUMMARY_MAXLEN + 1];
				if (stream && parseReleaseStream(stream, wantPre, tag, sizeof(tag), relUrl, sizeof(relUrl), body, sizeof(body))) {
					const char* cleanTag = (tag[0] == 'v' || tag[0] == 'V') ? (tag + 1) : tag;
					strlcpy(this->latestVersion, cleanTag, sizeof(this->latestVersion));
					strlcpy(this->releaseUrl, relUrl, sizeof(this->releaseUrl));
					strlcpy(this->changelog, body, sizeof(this->changelog));
					this->hasChecked = true;
					this->updateAvailable = isNewerVersion(network->getFirmwareVersion().c_str(), this->latestVersion);
					updateLastCheckTimestamp();
					network->log()->notice(F("Update check OK: installed=%s latest=%s avail=%d"),
						network->getFirmwareVersion().c_str(), this->latestVersion, this->updateAvailable ? 1 : 0);
					publishStateMqtt();
					ok = true;
				} else {
					strlcpy(this->lastError, "Parse release failed", sizeof(this->lastError));
				}
			} else {
				snprintf(this->lastError, sizeof(this->lastError), "HTTP %d", httpCode);
				network->log()->warning(F("Update check HTTP error: %d"), httpCode);
			}
			http.end();
		}

		if (!ok) {
			updateLastCheckTimestamp();
		}
		network->log()->notice(F("Update check end (heap=%u, maxBlk=%u)"),
			ESP.getFreeHeap(), ESP.getMaxFreeBlockSize());
		this->checking = false;
		return ok;
	}

	void updateLastCheckTimestamp() {
		if (wClock && wClock->isValidTime()) {
			snprintf(this->lastCheckStr, sizeof(this->lastCheckStr), "%04d-%02d-%02d %02d:%02d",
				wClock->getYear(), wClock->getMonth(), wClock->getDay(),
				wClock->getHours(), wClock->getMinutes());
		} else {
			snprintf(this->lastCheckStr, sizeof(this->lastCheckStr), "up:%lus", millis() / 1000UL);
		}
	}

	// Read next byte from WiFiClient with a short timeout; returns -1 on EOF/timeout.
	static int readByteTimeout(WiFiClient* s, unsigned long deadlineMs) {
		while (millis() < deadlineMs) {
			if (s->available() > 0) {
				return s->read();
			}
			if (!s->connected()) {
				return s->available() > 0 ? s->read() : -1;
			}
			delay(1);
			yield();
		}
		return -1;
	}

	// Read a JSON string (after the opening '"') into dst, decoding basic escapes.
	static bool readJsonString(WiFiClient* s, unsigned long deadlineMs, char* dst, size_t dstSize, bool flattenNewlines) {
		size_t out = 0;
		bool escaped = false;
		while (true) {
			int c = readByteTimeout(s, deadlineMs);
			if (c < 0) {
				if (dst && dstSize > 0) dst[out] = '\0';
				return false;
			}
			if (escaped) {
				escaped = false;
				char ch = static_cast<char>(c);
				if (ch == 'n') ch = flattenNewlines ? ' ' : '\n';
				else if (ch == 'r') continue;
				else if (ch == 't') ch = ' ';
				else if (ch == 'u') {
					// Skip 4 hex digits and emit space
					for (int i = 0; i < 4; ++i) {
						if (readByteTimeout(s, deadlineMs) < 0) break;
					}
					ch = ' ';
				}
				if (dst && dstSize > 0 && out + 1 < dstSize) {
					dst[out++] = ch;
				}
			} else if (c == '\\') {
				escaped = true;
			} else if (c == '"') {
				if (dst && dstSize > 0) dst[out] = '\0';
				return true;
			} else {
				char ch = static_cast<char>(c);
				if (static_cast<unsigned char>(ch) < 0x20) {
					ch = ' ';
				}
				if (dst && dstSize > 0 && out + 1 < dstSize) {
					dst[out++] = ch;
				}
			}
		}
	}

	// Streaming parser for GitHub release JSON (single object or array of objects).
	// Extracts the first non-draft release matching allowPrerelease.
	static bool parseReleaseStream(WiFiClient* s, bool allowPrerelease,
	                               char* outTag, size_t tagLen,
	                               char* outUrl, size_t urlLen,
	                               char* outBody, size_t bodyLen) {
		unsigned long deadline = millis() + 8000UL;
		int objDepth = 0;
		int arrDepth = 0;
		bool inArrayRoot = false;
		bool started = false;
		bool expectingValue = false;
		bool isDraft = false;
		bool isPre = false;
		char curKey[24];
		curKey[0] = '\0';

		outTag[0] = '\0';
		outUrl[0] = '\0';
		outBody[0] = '\0';

		while (true) {
			int c = readByteTimeout(s, deadline);
			if (c < 0) break;

			if (!started) {
				if (c == '[') { inArrayRoot = true; arrDepth = 1; started = true; continue; }
				if (c == '{') { objDepth = 1; started = true; continue; }
				continue;
			}

			if (c == '{') {
				objDepth++;
				if (objDepth == 1) {
					isDraft = false;
					isPre = false;
					outTag[0] = '\0';
					outUrl[0] = '\0';
					outBody[0] = '\0';
					expectingValue = false;
					curKey[0] = '\0';
				}
				continue;
			}
			if (c == '}') {
				if (objDepth == 1) {
					bool acceptable = (outTag[0] != '\0') && !isDraft && (allowPrerelease || !isPre);
					if (acceptable) {
						return true;
					}
					if (!inArrayRoot) {
						return false;
					}
					outTag[0] = '\0';
					outUrl[0] = '\0';
					outBody[0] = '\0';
				}
				if (objDepth > 0) objDepth--;
				expectingValue = false;
				continue;
			}
			if (c == '[') { arrDepth++; continue; }
			if (c == ']') {
				if (arrDepth > 0) arrDepth--;
				if (inArrayRoot && arrDepth == 0) break;
				continue;
			}

			if (objDepth == 1) {
				if (c == ':') {
					expectingValue = true;
					continue;
				}
				if (c == ',') {
					expectingValue = false;
					curKey[0] = '\0';
					continue;
				}
				if (c == '"') {
					if (!expectingValue) {
						readJsonString(s, deadline, curKey, sizeof(curKey), true);
					} else {
						if (strcmp(curKey, "tag_name") == 0) {
							readJsonString(s, deadline, outTag, tagLen, true);
						} else if (strcmp(curKey, "html_url") == 0) {
							readJsonString(s, deadline, outUrl, urlLen, true);
						} else if (strcmp(curKey, "body") == 0) {
							readJsonString(s, deadline, outBody, bodyLen, true);
						} else {
							readJsonString(s, deadline, nullptr, 0, true);
						}
						expectingValue = false;
					}
					continue;
				}
				if (expectingValue && (c == 't' || c == 'f')) {
					bool val = (c == 't');
					if (strcmp(curKey, "draft") == 0) {
						isDraft = val;
					} else if (strcmp(curKey, "prerelease") == 0) {
						isPre = val;
					}
					// Consume rest of true/false token
					expectingValue = false;
					continue;
				}
			} else if (c == '"') {
				readJsonString(s, deadline, nullptr, 0, true);
			}
		}
		return false;
	}

	static ParsedVersion parseVersion(const char* raw) {
		ParsedVersion v = {0, 0, 0, 99, 0, false};
		if (!raw || !raw[0]) return v;
		const char* p = raw;
		if (*p == 'v' || *p == 'V') p++;

		char* endp = nullptr;
		v.major = static_cast<int>(strtol(p, &endp, 10));
		if (endp == p) return v;
		p = endp;
		if (*p == '.') {
			p++;
			v.minor = static_cast<int>(strtol(p, &endp, 10));
			p = endp;
		}
		if (*p == '.') {
			p++;
			v.patch = static_cast<int>(strtol(p, &endp, 10));
			p = endp;
		}
		v.valid = true;

		if (*p == '-') {
			String suffix = String(p + 1);
			suffix.toLowerCase();
			int idx = -1;
			if ((idx = suffix.indexOf("alpha")) >= 0) {
				v.preRank = 1;
				v.preNum = suffix.substring(idx + 5).toInt();
			} else if ((idx = suffix.indexOf("beta")) >= 0) {
				v.preRank = 2;
				v.preNum = suffix.substring(idx + 4).toInt();
			} else if ((idx = suffix.indexOf("rc")) >= 0) {
				v.preRank = 3;
				v.preNum = suffix.substring(idx + 2).toInt();
			}
		}
		return v;
	}

	static bool isNewerVersion(const char* installedRaw, const char* candidateRaw) {
		ParsedVersion cur = parseVersion(installedRaw);
		ParsedVersion cand = parseVersion(candidateRaw);
		if (!cand.valid) return false;
		if (!cur.valid) return true;

		if (cand.major != cur.major) return cand.major > cur.major;
		if (cand.minor != cur.minor) return cand.minor > cur.minor;
		if (cand.patch != cur.patch) return cand.patch > cur.patch;
		if (cand.preRank != cur.preRank) return cand.preRank > cur.preRank;
		return cand.preNum > cur.preNum;
	}

	static String sanitizeSlug(const char* raw) {
		String out;
		if (!raw) return out;
		for (const char* p = raw; *p; ++p) {
			char c = *p;
			if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
			if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_') {
				out += c;
			} else if (c == '-' || c == ' ') {
				out += '_';
			}
		}
		return out;
	}

	static String jsonEscape(const char* s) {
		String out = F("\"");
		if (s) {
			for (const char* p = s; *p; ++p) {
				unsigned char c = static_cast<unsigned char>(*p);
				if (c == '"' || c == '\\') { out += '\\'; out += static_cast<char>(c); }
				else if (c == '\n') { out += F("\\n"); }
				else if (c == '\r') { out += F("\\r"); }
				else if (c == '\t') { out += F("\\t"); }
				else if (c < 0x20) {
					char hex[8];
					snprintf(hex, sizeof(hex), "\\u%04x", c);
					out += hex;
				} else {
					out += static_cast<char>(c);
				}
			}
		}
		out += '"';
		return out;
	}
};

#endif // !MINIMAL
#endif // W_UPDATE_CHECKER_H
