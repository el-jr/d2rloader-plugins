#include <D2RLPlugin/api.h>
#include <D2RLPlugin/input.h>
#include <D2RLPlugin/lifecycle.h>
#include <D2RLPlugin/lifecycle_events.h>
#include <D2RLPlugin/mutations.h>
#include <D2RLPlugin/overlay.h>
#include <D2RLPlugin/panels.h>
#include <D2RLPlugin/resources.h>
#include <D2RLPlugin/shared_events.h>
#include <D2RLPlugin/threads.h>
#include <D2RLPlugin/widgets.h>

#include "tz_engine.h"
#include "controller_input.h"
#include "native_tooltip.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

namespace {

constexpr D2RL::PluginInfo kPluginInfo{
	.infoSize    = D2RL::PluginInfoSize,
	.abiVersion  = D2RL_PLUGIN_ABI_VERSION,
	.id          = "terror-zone-manager",
	.name        = "Terror Zone Manager",
	.version     = "2.5.14",
	.author      = "Juni",
	.description = "Read-only daily Terror Zone schedule and multi-zone custom 30-minute rotation for Single Player.",
	.flags       = D2RL::PluginFlags::Client | D2RL::PluginFlags::NativeHooks,
	.reserved    = {},
};

constexpr const char* kBarPanelId      = "terror-zone-manager/TzBar";
constexpr const char* kModalPanelId    = "terror-zone-manager/TzModal";
constexpr const char* kHudClockPanelId = "terror-zone-manager/TzHudClock";
constexpr const char* kEventTarget     = "TzMgr";
constexpr int         kSlotsPerView    = 24; // 2 columns x 12 rows

// Services
const D2RL::PluginContext*      g_ctx       = nullptr;
const D2RL::ResourceService*    g_resources = nullptr;
const D2RL::PanelService*       g_panels    = nullptr;
const D2RL::WidgetService*      g_widgets   = nullptr;
const D2RL::LifecycleService*   g_lifecycle = nullptr;
const D2RL::SharedEventService* g_shared    = nullptr;
const D2RL::ThreadService*      g_threads   = nullptr;
const D2RL::OverlayService*     g_overlay   = nullptr;
const D2RL::InputService*       g_input     = nullptr;
const D2RL::MutationService*    g_mutations = nullptr;

// Registration handles
D2RL::Resources::RegistrationHandle     g_barLayoutRes          = D2RL::Resources::InvalidHandle;
D2RL::Resources::RegistrationHandle     g_modalLayoutRes        = D2RL::Resources::InvalidHandle;
D2RL::Resources::RegistrationHandle     g_hudClockLayoutRes     = D2RL::Resources::InvalidHandle;
D2RL::Resources::RegistrationHandle     g_barCtrlLayoutRes      = D2RL::Resources::InvalidHandle;
D2RL::Resources::RegistrationHandle     g_modalCtrlLayoutRes    = D2RL::Resources::InvalidHandle;
D2RL::Resources::RegistrationHandle     g_hudClockCtrlLayoutRes = D2RL::Resources::InvalidHandle;
D2RL::Panels::RegistrationHandle        g_barPanel          = D2RL::Panels::InvalidHandle;
D2RL::Panels::RegistrationHandle        g_modalPanel        = D2RL::Panels::InvalidHandle;
D2RL::Panels::RegistrationHandle        g_hudClockPanel     = D2RL::Panels::InvalidHandle;
D2RL::Lifecycle::ListenerHandle         g_gameplayLsnReady  = 0;
D2RL::Lifecycle::ListenerHandle         g_gameplayLsnLeft   = 0;
D2RL::Lifecycle::ListenerHandle         g_dataTablesLsn     = 0;
D2RL::SharedEvents::ListenerHandle      g_uiMsgLsn          = 0;
D2RL::Overlay::CallbackHandle           g_frameCb           = 0;
D2RL::Overlay::ListenerHandle           g_tooltipLsn        = D2RL::Overlay::InvalidListenerHandle;
NativeTooltip::Renderer                 g_ctrlTooltip;
std::string                             g_lastBarTip;
D2RL::Input::KeyListenerHandle          g_keyLsn            = 0;

// Dynamic state
std::atomic<bool>     g_stopping{false};
std::atomic<bool>     g_inGame{false};
std::atomic<bool>     g_modalWantOpen{false};
std::atomic<bool>     g_uiSyncPending{false};
std::atomic<bool>     g_resetHandles{false};
std::atomic<bool>     g_modalDirty{true};
std::atomic<uint64_t> g_frameCounter{0};
uint64_t              g_lastSyncFrame  = 0;
int64_t               g_lastClockSec   = 0;
int64_t               g_lastRenderedSlot = -1;
uint64_t              g_lastClickMs    = 0;

// UI thread cached handles & state (never trusted across panel reopen)
D2RL::Widgets::WidgetHandle g_charSelectPanel = D2RL::Widgets::InvalidHandle;
D2RL::Widgets::WidgetHandle g_barWidget       = D2RL::Widgets::InvalidHandle;
D2RL::Widgets::WidgetHandle g_modalWidget     = D2RL::Widgets::InvalidHandle;
D2RL::Widgets::WidgetHandle g_hudClockWidget  = D2RL::Widgets::InvalidHandle;
bool g_barEventsBound       = false;
bool g_modalEventsBound     = false;
bool g_modalActuallyOpened  = false;
std::string g_lastHudClockText;
int  g_barShownState    = -1; // -1 unknown, 0 synced, 1 custom/unsynced
int  g_modalMode        = 1;  // 0 = Today's Zones (read-only), 1 = Select Zones (multi-select)
int  g_lastIsController = -1; // -1 unknown, 0 M&K, 1 controller
int  g_modeSwitchResyncTicks = 0;
ControllerInput::Poller g_controller;
std::atomic<bool>       g_tzBarFocused{false};
std::atomic<uint64_t>   g_suppressSettingsUntilMs{0};
int                     g_selectedSlot = 0;
int  g_halfDay          = 0;  // 0 = AM (00:00..11:30), 1 = PM (12:00..23:30)
int  g_findPage         = 0;  // 0 = zones 0..23, 1 = zones 24..33
int  g_slotZoneIndices[kSlotsPerView] = {};
int  g_slotActiveState[kSlotsPerView] = {}; // -1=init, 0=hidden, 1=btn, 2=btn-act, 3=ro, 4=ro-act
int  g_lastModeRendered = -1;
int  g_lastToggleState  = -1; // 0=ViewPM, 1=ViewAM, 2=NextPage, 3=PrevPage, 4=Hidden
std::string g_footerMessage = "Synced to native schedule. OS clock and .d2s saves are never modified.";

// ---------------------------------------------------------------------------
// Config Persistence (d2rloader/config/terror-zone-manager.toml)
// ---------------------------------------------------------------------------
std::string TrimAscii(const std::string& s) {
	size_t a = 0;
	while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
	size_t b = s.size();
	while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
	return s.substr(a, b - a);
}

void LoadConfig(const D2RL::PluginContext* ctx) noexcept {
	if (!ctx) return;
	(void)ctx->EnsureConfig();
	char buf[8192] = {};
	uint32_t needed = 0;
	if (!ctx->ReadConfig(buf, sizeof(buf) - 1, &needed)) return;

	std::vector<std::string> ids;
	int64_t anchorSlot = 0;

	const char* line = buf;
	while (line && *line) {
		const char* nl = std::strchr(line, '\n');
		std::string row = nl ? std::string(line, static_cast<size_t>(nl - line)) : std::string(line);
		line = nl ? (nl + 1) : nullptr;

		// Strip comment
		size_t hash = row.find('#');
		if (hash != std::string::npos) row.resize(hash);
		row = TrimAscii(row);
		if (row.empty()) continue;

		size_t eq = row.find('=');
		if (eq == std::string::npos) continue;
		std::string key = TrimAscii(row.substr(0, eq));
		std::string val = TrimAscii(row.substr(eq + 1));

		if (key == "selected_zones") {
			if (val.size() >= 2 && val.front() == '"' && val.back() == '"') {
				val = val.substr(1, val.size() - 2);
			}
			size_t pos = 0;
			while (pos < val.size()) {
				size_t comma = val.find(',', pos);
				std::string tok = (comma == std::string::npos)
					? val.substr(pos)
					: val.substr(pos, comma - pos);
				tok = TrimAscii(tok);
				if (!tok.empty()) ids.push_back(std::move(tok));
				if (comma == std::string::npos) break;
				pos = comma + 1;
			}
		} else if (key == "rotation_anchor_slot") {
			anchorSlot = std::strtoll(val.c_str(), nullptr, 10);
		}
	}

	TzEngine::SetCustomZonesFromConfig(std::move(ids), anchorSlot);

	const auto snap = TzEngine::GetCustomRotationSnapshot(TzEngine::RealUnixTime());
	char msg[192];
	std::snprintf(msg, sizeof(msg),
		"TZ Manager: loaded config (%zu custom zones, anchor=%lld)",
		snap.count, static_cast<long long>(snap.anchorSlot));
	D2RL::LogInfo(ctx, msg);

	if (snap.active) {
		if (snap.count == 1) {
			g_footerMessage = "Custom lock active: " + TzEngine::DisplayNameForZoneId(snap.activeId) +
				". Click RESYNC TIME to return to native schedule.";
		} else {
			g_footerMessage = "Custom rotation active (" + std::to_string(snap.count) +
				" zones, rotating every " + std::to_string(TzEngine::g_eng.slotDurationMinutes) + "m on :00 / :30).";
		}
	}
}

void SaveConfig(const D2RL::PluginContext* ctx) noexcept {
	if (!ctx) return;
	const auto snap = TzEngine::GetCustomRotationSnapshot(TzEngine::RealUnixTime());
	std::string csv;
	for (size_t i = 0; i < snap.ids.size(); ++i) {
		if (i > 0) csv += ',';
		csv += snap.ids[i];
	}

	std::string toml;
	toml.reserve(512 + csv.size());
	toml += "# Terror Zone Manager - configuration\n";
	toml += "# Custom Terror Zone rotation for Diablo II: Resurrected Single Player.\n";
	toml += "# Does NOT modify your operating system clock or .d2s save file timestamps.\n\n";
	toml += "# Comma-separated list of selected Terror Zone IDs in rotation order (empty = synced to native schedule).\n";
	toml += "selected_zones = \"";
	toml += csv;
	toml += "\"\n\n";
	toml += "# Unix timestamp of the 30-minute slot where rotation started (0 = synced).\n";
	toml += "rotation_anchor_slot = ";
	toml += std::to_string(snap.active ? snap.anchorSlot : 0LL);
	toml += "\n";

	(void)ctx->WriteConfig(toml.c_str());
}

// ---------------------------------------------------------------------------
// Time & Formatting Helpers
// ---------------------------------------------------------------------------
bool ToLocalTm(int64_t unixSec, std::tm* out) noexcept {
	std::time_t tt = static_cast<std::time_t>(unixSec);
	return localtime_s(out, &tt) == 0;
}

int64_t LocalMidnightUnix(int dayOffset) noexcept {
	std::tm t{};
	if (!ToLocalTm(TzEngine::RealUnixTime(), &t)) return TzEngine::FloorToSlot(TzEngine::RealUnixTime());
	t.tm_hour = 0;
	t.tm_min  = 0;
	t.tm_sec  = 0;
	t.tm_isdst = -1;
	t.tm_mday += dayOffset;
	return static_cast<int64_t>(std::mktime(&t));
}

std::string FormatDateTime(int64_t unixSec) {
	std::tm t{};
	if (!ToLocalTm(unixSec, &t)) return "----";
	char buf[64];
	std::strftime(buf, sizeof(buf), "%b %d, %Y  %H:%M:%S", &t);
	return buf;
}

std::string FormatDateHeading(int64_t midnightUnix) {
	std::tm t{};
	if (!ToLocalTm(midnightUnix, &t)) return "----";
	char buf[64];
	std::strftime(buf, sizeof(buf), "%A, %b %d, %Y", &t);
	return buf;
}

std::string FormatSlotHHMM(int64_t unixSec) {
	std::tm t{};
	if (!ToLocalTm(unixSec, &t)) return "--:--";
	char buf[16];
	std::snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
	return buf;
}

std::string NativeZoneNameForTimestamp(int64_t unixSec) {
	TzEngine::EnsureFallbackZones();
	int idx = TzEngine::ComputeZoneIndexForSlot(TzEngine::FloorToSlot(unixSec));
	if (idx >= 0 && idx < static_cast<int>(TzEngine::g_eng.zones.size())) {
		return TzEngine::g_eng.zones[static_cast<size_t>(idx)].displayName;
	}
	return "Unknown Zone";
}

// ---------------------------------------------------------------------------
// Layout JSON Generators
// ---------------------------------------------------------------------------
std::string BuildHudClockLayoutJson() {
	return R"json({
  "type": "Panel",
  "name": "terror-zone-manager/TzHudClock",
  "fields": {
    "priority": 100,
    "anchor": { "x": 1.0, "y": 0.0 },
    "rect": { "x": -750, "y": 32, "width": 700, "height": 40 }
  },
  "children": [
    {
      "type": "TextBoxWidget",
      "name": "TzClockText",
      "fields": {
        "rect": { "x": 0, "y": 0, "width": 700, "height": 40 },
        "text": "",
        "style": {
          "fontFace": "Exocet",
          "pointSize": 25,
          "alignment": { "h": "right", "v": "center" },
          "dropShadow": "$DefaultDropShadow",
          "fontColor": "$FontColorGoldYellow"
        }
      }
    }
  ]
})json";
}

std::string BuildBarLayoutJson() {
	return R"json({
  "type": "Panel",
  "name": "terror-zone-manager/TzBar",
  "fields": {
    "priority": 8200,
    "anchor": { "x": 0.5, "y": 1.0 },
    "rect": { "x": -707, "y": -142, "width": 92, "height": 88 }
  },
  "children": [
    {
      "type": "ButtonWidget",
      "name": "TzBtnSynced",
      "fields": {
        "rect": { "x": 0, "y": 0, "width": 92, "height": 88 },
        "filename": "d2rloader/terror-zone-manager/tz-btn-synced",
        "normalFrame": 0,
        "hoveredFrame": 1,
        "pressedFrame": 2,
        "disabledFrame": 3,
        "sound": "cursor_select"
      }
    },
    {
      "type": "ButtonWidget",
      "name": "TzBtnDesynced",
      "fields": {
        "rect": { "x": 0, "y": 0, "width": 92, "height": 88 },
        "filename": "d2rloader/terror-zone-manager/tz-btn-desynced",
        "normalFrame": 0,
        "hoveredFrame": 1,
        "pressedFrame": 2,
        "disabledFrame": 3,
        "sound": "cursor_select"
      }
    },
    {
      "type": "Widget",
      "name": "TzFocusRing",
      "fields": {
        "rect": { "x": 0, "y": 0, "width": 92, "height": 88 },
        "visible": false
      },
      "children": [
        { "type": "RectangleWidget", "name": "TzRingT", "fields": { "rect": { "x": -3, "y": -3, "width": 98, "height": 3 }, "color": [0.96, 0.89, 0.62, 0.98] } },
        { "type": "RectangleWidget", "name": "TzRingB", "fields": { "rect": { "x": -3, "y": 88, "width": 98, "height": 3 }, "color": [0.96, 0.89, 0.62, 0.98] } },
        { "type": "RectangleWidget", "name": "TzRingL", "fields": { "rect": { "x": -3, "y": 0,  "width": 3,  "height": 88 }, "color": [0.96, 0.89, 0.62, 0.98] } },
        { "type": "RectangleWidget", "name": "TzRingR", "fields": { "rect": { "x": 92, "y": 0,  "width": 3,  "height": 88 }, "color": [0.96, 0.89, 0.62, 0.98] } }
      ]
    }
  ]
})json";
}

std::string BuildModalLayoutJson() {
	std::string j;
	j.reserve(40960);
	j += R"json({
  "type": "Panel",
  "name": "terror-zone-manager/TzModal",
  "fields": {
    "anchor": { "x": 0.5, "y": 0.5 },
    "priority": 8600
  },
  "children": [
    {
      "type": "ClickCatcherWidget",
      "name": "ModalCatcher",
      "fields": {
        "rect": { "x": -3000, "y": -1400, "width": 6000, "height": 2800 }
      }
    },
    {
      "type": "RectangleWidget",
      "name": "ModalScrim",
      "fields": {
        "rect": { "x": -3000, "y": -1400, "width": 6000, "height": 2800 },
        "color": [0.0, 0.0, 0.0, 0.48]
      }
    },
    {
      "type": "ImageWidget",
      "name": "ModalBg",
      "fields": {
        "rect": { "x": -924, "y": -530 },
        "filename": "d2rloader/terror-zone-manager/modal-bg"
      }
    },
    {
      "type": "Widget",
      "name": "Content",
      "fields": {
        "rect": { "x": -909, "y": -515, "width": 1818, "height": 1180 }
      },
      "children": [
        {
          "type": "TextBoxWidget",
          "name": "ModalTitle",
          "fields": {
            "rect": { "x": 260, "y": 54, "width": 1298, "height": 56 },
            "text": "TERROR ZONE MANAGER",
            "style": "$StyleTitleBlock"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "ResyncBtn",
          "fields": {
            "rect": { "x": 351, "y": 1052 },
            "filename": "Panel\\Modals\\ModalButton",
            "normalFrame": 0,
            "pressedFrame": 1,
            "disabledFrame": 2,
            "hoveredFrame": 3,
            "textString": "Resync TZ",
            "text/style": "$StyleFEButtonText",
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "CloseBtn",
          "fields": {
            "rect": { "x": 957, "y": 1052 },
            "filename": "Panel\\Modals\\ModalButton",
            "normalFrame": 0,
            "pressedFrame": 1,
            "disabledFrame": 2,
            "hoveredFrame": 3,
            "textString": "Close",
            "text/style": "$StyleFEButtonText",
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_close_window_hd"
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "StatusSynced",
          "fields": {
            "rect": { "x": 106, "y": 154, "width": 660, "height": 38 },
            "text": "MODE: SYNCED (NATIVE SCHEDULE)",
            "style": {
              "fontFace": "Formal",
              "pointSize": 26,
              "alignment": { "h": "left", "v": "center" },
              "dropShadow": "$DefaultDropShadow",
              "fontColor": "$FontColorGreen"
            }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "StatusDesynced",
          "fields": {
            "rect": { "x": 106, "y": 154, "width": 660, "height": 38 },
            "text": "MODE: CUSTOM ROTATION",
            "style": {
              "fontFace": "Formal",
              "pointSize": 26,
              "alignment": { "h": "left", "v": "center" },
              "dropShadow": "$DefaultDropShadow",
              "fontColor": "$FontColorLightPurple"
            }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "VirtualClockText",
          "fields": {
            "rect": { "x": 1012, "y": 154, "width": 700, "height": 38 },
            "text": "",
            "style": {
              "fontFace": "Formal",
              "pointSize": 24,
              "alignment": { "h": "right", "v": "center" },
              "dropShadow": "$DefaultDropShadow",
              "fontColor": "$FontColorWhite"
            }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "ActiveTzText",
          "fields": {
            "rect": { "x": 106, "y": 198, "width": 1606, "height": 38 },
            "text": "",
            "style": {
              "fontFace": "Formal",
              "pointSize": 25,
              "alignment": { "h": "left", "v": "center" },
              "dropShadow": "$DefaultDropShadow",
              "fontColor": "$FontColorGoldYellow"
            }
          }
        },
        {
          "type": "ButtonWidget",
          "name": "TabFindBtn",
          "fields": {
            "rect": { "x": 76, "y": 256, "width": 300, "height": 72 },
            "filename": "d2rloader/terror-zone-manager/tab-btn",
            "normalFrame": 0, "hoveredFrame": 1, "pressedFrame": 2, "disabledFrame": 3,
            "textString": "SELECT ZONES",
            "text/style": { "fontFace": "Formal", "pointSize": 22, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "TabFindActBtn",
          "fields": {
            "rect": { "x": 76, "y": 256, "width": 300, "height": 72 },
            "filename": "d2rloader/terror-zone-manager/tab-btn-active",
            "normalFrame": 0, "hoveredFrame": 1, "pressedFrame": 2, "disabledFrame": 3,
            "textString": "SELECT ZONES",
            "text/style": { "fontFace": "Formal", "pointSize": 22, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "TabCalBtn",
          "fields": {
            "rect": { "x": 440, "y": 256, "width": 300, "height": 72 },
            "filename": "d2rloader/terror-zone-manager/tab-btn",
            "normalFrame": 0, "hoveredFrame": 1, "pressedFrame": 2, "disabledFrame": 3,
            "textString": "TODAY'S ZONES",
            "text/style": { "fontFace": "Formal", "pointSize": 22, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "TabCalActBtn",
          "fields": {
            "rect": { "x": 440, "y": 256, "width": 300, "height": 72 },
            "filename": "d2rloader/terror-zone-manager/tab-btn-active",
            "normalFrame": 0, "hoveredFrame": 1, "pressedFrame": 2, "disabledFrame": 3,
            "textString": "TODAY'S ZONES",
            "text/style": { "fontFace": "Formal", "pointSize": 22, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "BtnViewPm",
          "fields": {
            "rect": { "x": 1346, "y": 256, "width": 340, "height": 72 },
            "filename": "d2rloader/terror-zone-manager/tab-btn-next",
            "normalFrame": 0, "hoveredFrame": 1, "pressedFrame": 2, "disabledFrame": 1,
            "textString": "",
            "text/style": { "fontFace": "Formal", "pointSize": 22, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "BtnViewAm",
          "fields": {
            "rect": { "x": 990, "y": 256, "width": 340, "height": 72 },
            "filename": "d2rloader/terror-zone-manager/tab-btn-prev",
            "normalFrame": 0, "hoveredFrame": 1, "pressedFrame": 2, "disabledFrame": 1,
            "textString": "",
            "text/style": { "fontFace": "Formal", "pointSize": 22, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "BtnNextPage",
          "fields": {
            "rect": { "x": 1346, "y": 256, "width": 340, "height": 72 },
            "filename": "d2rloader/terror-zone-manager/tab-btn-next",
            "normalFrame": 0, "hoveredFrame": 1, "pressedFrame": 2, "disabledFrame": 1,
            "textString": "",
            "text/style": { "fontFace": "Formal", "pointSize": 22, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "BtnPrevPage",
          "fields": {
            "rect": { "x": 990, "y": 256, "width": 340, "height": 72 },
            "filename": "d2rloader/terror-zone-manager/tab-btn-prev",
            "normalFrame": 0, "hoveredFrame": 1, "pressedFrame": 2, "disabledFrame": 1,
            "textString": "",
            "text/style": { "fontFace": "Formal", "pointSize": 22, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "SubHeaderText",
          "fields": {
            "rect": { "x": 76, "y": 330, "width": 1666, "height": 34 },
            "text": "",
            "style": {
              "fontFace": "Formal",
              "pointSize": 24,
              "alignment": { "h": "center", "v": "center" },
              "dropShadow": "$DefaultDropShadow",
              "fontColor": "$FontColorGoldYellow"
            }
          }
        },
)json";

	// 24 slot rows: 2 columns x 12 rows (790x44 each)
	// Today's Zones uses non-interactive ImageWidgets (Slot%dRo / Slot%dRoAct);
	// Select Zones uses clickable ButtonWidgets (Slot%dBtn / Slot%dActBtn).
	char buf[2560];
	for (int i = 0; i < kSlotsPerView; ++i) {
		int col = i / 12;
		int row = i % 12;
		int x = (col == 0) ? 89 : 939;
		int y = 378 + row * 46;

		std::snprintf(buf, sizeof(buf),
			"        {\n"
			"          \"type\": \"ImageWidget\",\n"
			"          \"name\": \"Slot%dRo\",\n"
			"          \"fields\": {\n"
			"            \"rect\": { \"x\": %d, \"y\": %d, \"width\": 790, \"height\": 44 },\n"
			"            \"filename\": \"d2rloader/terror-zone-manager/slot-ro\"\n"
			"          }\n"
			"        },\n"
			"        {\n"
			"          \"type\": \"ImageWidget\",\n"
			"          \"name\": \"Slot%dRoAct\",\n"
			"          \"fields\": {\n"
			"            \"rect\": { \"x\": %d, \"y\": %d, \"width\": 790, \"height\": 44 },\n"
			"            \"filename\": \"d2rloader/terror-zone-manager/slot-ro-active\"\n"
			"          }\n"
			"        },\n"
			"        {\n"
			"          \"type\": \"ButtonWidget\",\n"
			"          \"name\": \"Slot%dBtn\",\n"
			"          \"fields\": {\n"
			"            \"rect\": { \"x\": %d, \"y\": %d, \"width\": 790, \"height\": 44 },\n"
			"            \"filename\": \"d2rloader/terror-zone-manager/slot-btn\",\n"
			"            \"normalFrame\": 0, \"hoveredFrame\": 1, \"pressedFrame\": 2, \"disabledFrame\": 3,\n"
			"            \"sound\": \"cursor_select\"\n"
			"          }\n"
			"        },\n"
			"        {\n"
			"          \"type\": \"ButtonWidget\",\n"
			"          \"name\": \"Slot%dActBtn\",\n"
			"          \"fields\": {\n"
			"            \"rect\": { \"x\": %d, \"y\": %d, \"width\": 790, \"height\": 44 },\n"
			"            \"filename\": \"d2rloader/terror-zone-manager/slot-btn-active\",\n"
			"            \"normalFrame\": 0, \"hoveredFrame\": 1, \"pressedFrame\": 2, \"disabledFrame\": 3,\n"
			"            \"sound\": \"cursor_select\"\n"
			"          }\n"
			"        },\n"
			"        {\n"
			"          \"type\": \"TextBoxWidget\",\n"
			"          \"name\": \"Slot%dText\",\n"
			"          \"fields\": {\n"
			"            \"rect\": { \"x\": %d, \"y\": %d, \"width\": 754, \"height\": 36 },\n"
			"            \"text\": \"\",\n"
			"            \"style\": {\n"
			"              \"fontFace\": \"Formal\",\n"
			"              \"pointSize\": 22,\n"
			"              \"alignment\": { \"h\": \"left\", \"v\": \"center\" },\n"
			"              \"dropShadow\": \"$DefaultDropShadow\",\n"
			"              \"fontColor\": \"$FontColorWhite\"\n"
			"            }\n"
			"          }\n"
			"        },\n",
			i, x, y, i, x, y, i, x, y, i, x, y, i, x + 18, y + 4);
		j += buf;
	}

	j += R"json(        {
          "type": "ButtonWidget",
          "name": "ModalFocusTrap",
          "fields": {
            "rect": { "x": 0, "y": 0, "width": 1, "height": 1 },
            "navigation": {
              "up": { "panelBoundary": true },
              "down": { "panelBoundary": true },
              "left": { "panelBoundary": true },
              "right": { "panelBoundary": true }
            }
          }
        },
        {
          "type": "RectangleWidget",
          "name": "TodayNowGreen",
          "fields": {
            "rect": { "x": 89, "y": 378, "width": 790, "height": 44 },
            "color": [0.12, 0.58, 0.22, 0.36]
          }
        },
        {
          "type": "RectangleWidget",
          "name": "TodayNowRed",
          "fields": {
            "rect": { "x": 89, "y": 378, "width": 790, "height": 44 },
            "color": [0.68, 0.14, 0.14, 0.38]
          }
        },
        {
          "type": "RectangleWidget",
          "name": "CtrlSlotHighlight",
          "fields": {
            "rect": { "x": 89, "y": 378, "width": 790, "height": 44 },
            "color": [0.78, 0.62, 0.24, 0.28]
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "CtrlGlyphSlotA",
          "fields": {
            "rect": { "x": 825, "y": 378, "width": 48, "height": 44 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 26, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "NavLeftActiveText",
          "fields": {
            "rect": { "x": 1030, "y": 256, "width": 290, "height": 72 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 22, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorGoldYellow", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "NavLeftGrayText",
          "fields": {
            "rect": { "x": 1030, "y": 256, "width": 290, "height": 72 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 22, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorLightGray", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "NavRightActiveText",
          "fields": {
            "rect": { "x": 1356, "y": 256, "width": 290, "height": 72 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 22, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorGoldYellow", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "NavRightGrayText",
          "fields": {
            "rect": { "x": 1356, "y": 256, "width": 290, "height": 72 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 22, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorLightGray", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "CtrlGlyphModeY",
          "fields": {
            "rect": { "x": 380, "y": 268, "width": 56, "height": 48 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 28, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "CtrlGlyphPrevLT",
          "fields": {
            "rect": { "x": 924, "y": 268, "width": 60, "height": 48 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 26, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "CtrlGlyphNextRT",
          "fields": {
            "rect": { "x": 1692, "y": 268, "width": 60, "height": 48 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 26, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "CtrlGlyphResyncX",
          "fields": {
            "rect": { "x": 578, "y": 1140, "width": 56, "height": 48 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 28, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "CtrlGlyphCloseB",
          "fields": {
            "rect": { "x": 1184, "y": 1140, "width": 56, "height": 48 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 28, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "FooterText",
          "fields": {
            "rect": { "x": 76, "y": 948, "width": 1666, "height": 38 },
            "text": "",
            "style": {
              "fontFace": "Formal",
              "pointSize": 24,
              "alignment": { "h": "center", "v": "center" },
              "dropShadow": "$DefaultDropShadow",
              "fontColor": "$FontColorLightBlue"
            }
          }
        }
      ]
    }
  ]
})json";
	return j;
}

// ---------------------------------------------------------------------------
// Widget Helpers (UI Thread Only)
// ---------------------------------------------------------------------------
D2RL::Widgets::WidgetHandle FindChild(const D2RL::PluginContext* ctx, D2RL::Widgets::WidgetHandle parent, const char* name) noexcept {
	D2RL::Widgets::WidgetHandle h = D2RL::Widgets::InvalidHandle;
	if (parent != D2RL::Widgets::InvalidHandle && g_widgets) {
		g_widgets->findWidget(ctx, parent, name, &h);
	}
	return h;
}

void BindClick(const D2RL::PluginContext* ctx, D2RL::Widgets::WidgetHandle parent, const char* name, const char* cmd) noexcept {
	D2RL::Widgets::WidgetHandle h = FindChild(ctx, parent, name);
	if (h != D2RL::Widgets::InvalidHandle) {
		g_widgets->setWidgetEventMessage(ctx, h, D2RL::Widgets::EventKind::Click, kEventTarget, cmd);
	}
}

void SetVisible(const D2RL::PluginContext* ctx, D2RL::Widgets::WidgetHandle parent, const char* name, bool vis) noexcept {
	D2RL::Widgets::WidgetHandle h = FindChild(ctx, parent, name);
	if (h != D2RL::Widgets::InvalidHandle) {
		g_widgets->setWidgetVisible(ctx, h, vis);
	}
}

void SetText(const D2RL::PluginContext* ctx, D2RL::Widgets::WidgetHandle parent, const char* name, const std::string& text) noexcept {
	D2RL::Widgets::WidgetHandle h = FindChild(ctx, parent, name);
	if (h != D2RL::Widgets::InvalidHandle) {
		g_widgets->setText(ctx, h, text.c_str());
	}
}

void SetTooltip(const D2RL::PluginContext* ctx, D2RL::Widgets::WidgetHandle parent, const char* name, const std::string& tip) noexcept {
	D2RL::Widgets::WidgetHandle h = FindChild(ctx, parent, name);
	if (h != D2RL::Widgets::InvalidHandle) {
		g_widgets->setTooltipText(ctx, h, tip.c_str());
	}
}

void ClearCachedHandles() noexcept {
	g_charSelectPanel     = D2RL::Widgets::InvalidHandle;
	g_barWidget           = D2RL::Widgets::InvalidHandle;
	g_modalWidget         = D2RL::Widgets::InvalidHandle;
	g_hudClockWidget      = D2RL::Widgets::InvalidHandle;
	g_barEventsBound      = false;
	g_modalEventsBound    = false;
	g_modalActuallyOpened = false;
	g_lastHudClockText.clear();
	g_barShownState       = -1;
	g_lastModeRendered    = -1;
	g_lastToggleState     = -1;
	g_lastRenderedSlot    = -1;
	for (int i = 0; i < kSlotsPerView; ++i) g_slotActiveState[i] = -1;
}

// ---------------------------------------------------------------------------
// In-Game Top-Right TZ HUD Panel (UI Thread Only)
// Displays "TZ Locked: <Zone>" (1 zone) or "TZ Next: <NextZone>" (2+ zones)
// above D2R's native top-right clock when custom rotation is active.
// ---------------------------------------------------------------------------
std::string FormatTzHudText(int64_t realNow) {
	const auto snap = TzEngine::GetCustomRotationSnapshot(realNow);
	if (!snap.active) return "";

	if (snap.count == 1) {
		const std::string activeShort = TzEngine::ShortZoneName(TzEngine::DisplayNameForZoneId(snap.activeId));
		return "TZ Locked: " + activeShort;
	}

	const std::string nextShort = TzEngine::ShortZoneName(TzEngine::DisplayNameForZoneId(snap.nextId));
	return "TZ Next: " + nextShort;
}

void SyncHudClockOnUiThread(const D2RL::PluginContext* ctx, bool inGame) noexcept {
	if (!ctx || !g_panels || !g_widgets || g_hudClockPanel == D2RL::Panels::InvalidHandle) return;

	const bool wantHud = inGame &&
	                     TzEngine::g_eng.isSinglePlayer.load(std::memory_order_acquire) &&
	                     TzEngine::IsCustomMode();

	D2RL::Panels::PanelInfo info{};
	info.structSize = D2RL::Panels::PanelInfoSize;
	const bool haveInfo  = g_panels->getPanelInfo(ctx, g_hudClockPanel, &info) == D2RL::Panels::Result::Success;
	const bool clockOpen = haveInfo && info.presentationState == D2RL::Panels::PresentationState::Open;

	if (wantHud) {
		if (!clockOpen) {
			if (haveInfo && info.presentationState == D2RL::Panels::PresentationState::Unknown) {
				g_panels->closePanel(ctx, g_hudClockPanel);
			}
			g_hudClockWidget = D2RL::Widgets::InvalidHandle;
			g_lastHudClockText.clear();
			g_panels->openPanel(ctx, g_hudClockPanel);
		} else {
			if (g_hudClockWidget == D2RL::Widgets::InvalidHandle) {
				g_widgets->findPanel(ctx, kHudClockPanelId, &g_hudClockWidget);
			}
			if (g_hudClockWidget != D2RL::Widgets::InvalidHandle) {
				const std::string text = FormatTzHudText(TzEngine::RealUnixTime());
				if (!text.empty() && text != g_lastHudClockText) {
					SetText(ctx, g_hudClockWidget, "TzClockText", text);
					g_lastHudClockText = text;
				}
			}
		}
	} else if (clockOpen || (haveInfo && info.presentationState != D2RL::Panels::PresentationState::Closed)) {
		g_panels->closePanel(ctx, g_hudClockPanel);
		g_hudClockWidget = D2RL::Widgets::InvalidHandle;
		g_lastHudClockText.clear();
	}
}

bool g_loggedBarOpen = false;

// ---------------------------------------------------------------------------
// Modal Rendering (UI Thread Only)
// ---------------------------------------------------------------------------
void ApplySlotVisualState(const D2RL::PluginContext* ctx, int i, int wantState) noexcept {
	if (g_slotActiveState[i] == wantState) return;
	char ro[24], roAct[24], btn[24], btnAct[24];
	std::snprintf(ro,     sizeof(ro),     "Slot%dRo",     i);
	std::snprintf(roAct,  sizeof(roAct),  "Slot%dRoAct",  i);
	std::snprintf(btn,    sizeof(btn),    "Slot%dBtn",    i);
	std::snprintf(btnAct, sizeof(btnAct), "Slot%dActBtn", i);

	SetVisible(ctx, g_modalWidget, ro,     wantState == 3);
	SetVisible(ctx, g_modalWidget, roAct,  wantState == 4);
	SetVisible(ctx, g_modalWidget, btn,    wantState == 1);
	SetVisible(ctx, g_modalWidget, btnAct, wantState == 2);
	g_slotActiveState[i] = wantState;
}

void RefreshModalContents(const D2RL::PluginContext* ctx, bool fullRefresh) noexcept {
	if (g_modalWidget == D2RL::Widgets::InvalidHandle) return;
	TzEngine::EnsureFallbackZones();

	const int64_t realNow  = TzEngine::RealUnixTime();
	const int64_t dur      = TzEngine::SlotDurationSeconds();
	const int64_t realSlot = TzEngine::FloorToSlot(realNow);
	const int64_t remSec   = (realSlot + dur) - realNow;
	const auto    snap     = TzEngine::GetCustomRotationSnapshot(realNow);

	if (realSlot != g_lastRenderedSlot) {
		g_lastRenderedSlot = realSlot;
		fullRefresh = true;
	}

	// Always update live clock + countdown + mode header
	SetVisible(ctx, g_modalWidget, "StatusSynced",   !snap.active);
	SetVisible(ctx, g_modalWidget, "StatusDesynced",  snap.active);
	if (snap.active) {
		if (snap.count == 1) {
			SetText(ctx, g_modalWidget, "StatusDesynced", "MODE: CUSTOM LOCK (1 ZONE)");
		} else {
			SetText(ctx, g_modalWidget, "StatusDesynced",
				"MODE: CUSTOM ROTATION (" + std::to_string(snap.count) + " ZONES)");
		}
	}
	SetText(ctx, g_modalWidget, "VirtualClockText", "Time: " + FormatDateTime(realNow));

	char activeBuf[320];
	if (!snap.active) {
		std::snprintf(activeBuf, sizeof(activeBuf), "Active TZ: %s  (%lldm %02llds left)",
			NativeZoneNameForTimestamp(realNow).c_str(),
			static_cast<long long>(remSec / 60),
			static_cast<long long>(remSec % 60));
	} else if (snap.count == 1) {
		const std::string activeName = TzEngine::DisplayNameForZoneId(snap.activeId);
		std::snprintf(activeBuf, sizeof(activeBuf), "Active TZ: %s  (Locked — %lldm %02llds to refresh)",
			activeName.c_str(),
			static_cast<long long>(remSec / 60),
			static_cast<long long>(remSec % 60));
	} else {
		const std::string activeName = TzEngine::DisplayNameForZoneId(snap.activeId);
		const std::string nextShort  = TzEngine::ShortZoneName(TzEngine::DisplayNameForZoneId(snap.nextId));
		std::snprintf(activeBuf, sizeof(activeBuf), "Active TZ: %s  (%lldm %02llds)   |   Next: %s",
			activeName.c_str(),
			static_cast<long long>(remSec / 60),
			static_cast<long long>(remSec % 60),
			nextShort.c_str());
	}
	SetText(ctx, g_modalWidget, "ActiveTzText", activeBuf);
	SetText(ctx, g_modalWidget, "FooterText", g_footerMessage);

	if (!fullRefresh) return;

	// Update mode tabs only when mode changes (prevents hover glitch)
	if (g_lastModeRendered != g_modalMode) {
		const bool calMode = (g_modalMode == 0);
		SetVisible(ctx, g_modalWidget, "TabCalBtn",     !calMode);
		SetVisible(ctx, g_modalWidget, "TabCalActBtn",   calMode);
		SetVisible(ctx, g_modalWidget, "TabFindBtn",     calMode);
		SetVisible(ctx, g_modalWidget, "TabFindActBtn", !calMode);
		g_lastModeRendered = g_modalMode;
	}

	if (g_modalMode == 0) {
		// TODAY'S ZONES VIEW (READ-ONLY)
		const int64_t dayStart = LocalMidnightUnix(0);
		const int slotsPerDay = static_cast<int>(86400 / dur);
		const bool needsHalfToggle = (slotsPerDay > kSlotsPerView);
		const int wantToggle = needsHalfToggle ? 0 : 4;
		if (g_lastToggleState != wantToggle) {
			SetVisible(ctx, g_modalWidget, "BtnViewPm",   wantToggle == 0);
			SetVisible(ctx, g_modalWidget, "BtnViewAm",   wantToggle == 0);
			SetVisible(ctx, g_modalWidget, "BtnNextPage", false);
			SetVisible(ctx, g_modalWidget, "BtnPrevPage", false);
			g_lastToggleState = wantToggle;
		}

		const int startSlotIdx = needsHalfToggle ? (g_halfDay * kSlotsPerView) : 0;
		const std::string rangeLabel = needsHalfToggle
			? (g_halfDay == 0 ? "AM (00:00 - 11:30)" : "PM (12:00 - 23:30)")
			: "Full Day (24h)";
		const std::string statusNote = snap.active
			? ("Native schedule (overridden by " + std::to_string(snap.count) +
			   (snap.count == 1 ? " custom zone)" : " custom zones)"))
			: "Native schedule (read-only)";
		SetText(ctx, g_modalWidget, "SubHeaderText",
			FormatDateHeading(dayStart) + "   |   " + rangeLabel + "   —   " + statusNote);

		bool foundNowOnPage = false;
		for (int i = 0; i < kSlotsPerView; ++i) {
			char txt[24];
			std::snprintf(txt, sizeof(txt), "Slot%dText", i);

			const int slotIdx = startSlotIdx + i;
			if (slotIdx < slotsPerDay) {
				const int64_t slotTs = dayStart + static_cast<int64_t>(slotIdx) * dur;
				g_slotZoneIndices[i] = -1;

				const bool isNow = (TzEngine::FloorToSlot(slotTs) == realSlot);
				ApplySlotVisualState(ctx, i, 3);
				SetVisible(ctx, g_modalWidget, txt, true);

				std::string label = "[" + FormatSlotHHMM(slotTs) + "]  " + NativeZoneNameForTimestamp(slotTs);
				SetText(ctx, g_modalWidget, txt, label);

				if (isNow) {
					foundNowOnPage = true;
					const int col = i / 12;
					const int row = i % 12;
					const int rx = (col == 0) ? 89 : 939;
					const int ry = 378 + row * 46;
					const char* hlName = snap.active ? "TodayNowRed" : "TodayNowGreen";
					D2RL::Widgets::WidgetHandle hlH = D2RL::Widgets::InvalidHandle;
					if (g_widgets->findWidget(ctx, g_modalWidget, hlName, &hlH) == D2RL::Widgets::Result::Success &&
					    hlH != D2RL::Widgets::InvalidHandle &&
					    D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceSetWidgetRectFieldEnd)) {
						const D2RL::Widgets::Rect r { rx, ry, 790, 44 };
						g_widgets->setWidgetRect(ctx, hlH, &r);
					}
					SetVisible(ctx, g_modalWidget, "TodayNowGreen", !snap.active);
					SetVisible(ctx, g_modalWidget, "TodayNowRed",    snap.active);
				}
			} else {
				g_slotZoneIndices[i] = -1;
				ApplySlotVisualState(ctx, i, 0);
				SetVisible(ctx, g_modalWidget, txt, false);
			}
		}
		if (!foundNowOnPage) {
			SetVisible(ctx, g_modalWidget, "TodayNowGreen", false);
			SetVisible(ctx, g_modalWidget, "TodayNowRed",   false);
		}
		if (needsHalfToggle) {
			SetText(ctx, g_modalWidget, "NavLeftActiveText",  "AM (00-11)");
			SetText(ctx, g_modalWidget, "NavLeftGrayText",    "AM (00-11)");
			SetText(ctx, g_modalWidget, "NavRightActiveText", "PM (12-23)");
			SetText(ctx, g_modalWidget, "NavRightGrayText",   "PM (12-23)");
			SetVisible(ctx, g_modalWidget, "NavLeftActiveText",  g_halfDay != 0);
			SetVisible(ctx, g_modalWidget, "NavLeftGrayText",    g_halfDay == 0);
			SetVisible(ctx, g_modalWidget, "NavRightActiveText", g_halfDay != 1);
			SetVisible(ctx, g_modalWidget, "NavRightGrayText",   g_halfDay == 1);
		} else {
			SetVisible(ctx, g_modalWidget, "NavLeftActiveText",  false);
			SetVisible(ctx, g_modalWidget, "NavLeftGrayText",    false);
			SetVisible(ctx, g_modalWidget, "NavRightActiveText", false);
			SetVisible(ctx, g_modalWidget, "NavRightGrayText",   false);
		}
	} else {
		// SELECT ZONES VIEW (MULTI-SELECT, IN-GAME PROGRESSION ORDER)
		const std::vector<int> orderedZones = TzEngine::GetZonesInProgressionOrder();
		const int totalZones = static_cast<int>(orderedZones.size());
		const int totalPages = (totalZones + kSlotsPerView - 1) / kSlotsPerView;
		if (g_findPage >= totalPages) g_findPage = 0;
		SetVisible(ctx, g_modalWidget, "TodayNowGreen", false);
		SetVisible(ctx, g_modalWidget, "TodayNowRed",   false);
		if (totalPages > 1) {
			SetText(ctx, g_modalWidget, "NavLeftActiveText",  "PAGE 1");
			SetText(ctx, g_modalWidget, "NavLeftGrayText",    "PAGE 1");
			SetText(ctx, g_modalWidget, "NavRightActiveText", "PAGE 2");
			SetText(ctx, g_modalWidget, "NavRightGrayText",   "PAGE 2");
			SetVisible(ctx, g_modalWidget, "NavLeftActiveText",  g_findPage != 0);
			SetVisible(ctx, g_modalWidget, "NavLeftGrayText",    g_findPage == 0);
			SetVisible(ctx, g_modalWidget, "NavRightActiveText", g_findPage != 1);
			SetVisible(ctx, g_modalWidget, "NavRightGrayText",   g_findPage == 1);
		} else {
			SetVisible(ctx, g_modalWidget, "NavLeftActiveText",  false);
			SetVisible(ctx, g_modalWidget, "NavLeftGrayText",    false);
			SetVisible(ctx, g_modalWidget, "NavRightActiveText", false);
			SetVisible(ctx, g_modalWidget, "NavRightGrayText",   false);
		}

		const int wantToggle = (totalPages > 1) ? 2 : 4;
		if (g_lastToggleState != wantToggle) {
			SetVisible(ctx, g_modalWidget, "BtnViewPm",   false);
			SetVisible(ctx, g_modalWidget, "BtnViewAm",   false);
			SetVisible(ctx, g_modalWidget, "BtnNextPage", wantToggle == 2);
			SetVisible(ctx, g_modalWidget, "BtnPrevPage", wantToggle == 2);
			g_lastToggleState = wantToggle;
		}

		char sub[224];
		std::snprintf(sub, sizeof(sub),
			"Select Zones (Page %d of %d)   —   Click zones to toggle 30m rotation (%zu selected)",
			g_findPage + 1, totalPages > 0 ? totalPages : 1, snap.count);
		SetText(ctx, g_modalWidget, "SubHeaderText", sub);

		const int baseIdx = g_findPage * kSlotsPerView;

		for (int i = 0; i < kSlotsPerView; ++i) {
			char txt[24];
			std::snprintf(txt, sizeof(txt), "Slot%dText", i);

			const int ordPos = baseIdx + i;
			if (ordPos < totalZones) {
				const int zIdx = orderedZones[static_cast<size_t>(ordPos)];
				g_slotZoneIndices[i] = zIdx;
				const auto& z = TzEngine::g_eng.zones[static_cast<size_t>(zIdx)];
				const int order = TzEngine::GetSelectionOrder(z.id);
				const bool isSelected  = (order > 0);
				const bool isActiveNow = (snap.active && snap.activeId == z.id);

				ApplySlotVisualState(ctx, i, isSelected ? 2 : 1);
				SetVisible(ctx, g_modalWidget, txt, true);

				std::string label;
				if (isSelected) {
					label = "[#" + std::to_string(order) + "]  " + z.displayName;
					if (isActiveNow) {
						label += (snap.count == 1) ? "  [LOCKED]" : "  [ACTIVE]";
					}
				} else {
					label = z.displayName;
				}
				SetText(ctx, g_modalWidget, txt, label);
			} else {
				g_slotZoneIndices[i] = -1;
				ApplySlotVisualState(ctx, i, 0);
				SetVisible(ctx, g_modalWidget, txt, false);
			}
		}
	}
}

// ---------------------------------------------------------------------------
// Main UI Sync Callback (UI Thread Only)
// ---------------------------------------------------------------------------
void HandleAction(const char* cmd) noexcept;

void FocusMainMenuWidget(const D2RL::PluginContext* ctx, const char* preferredName) noexcept {
	if (g_lastIsController != 1 || !g_widgets ||
	    !D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceFocusWidgetFieldEnd)) {
		return;
	}
	D2RL::Widgets::WidgetHandle mainMenu = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findPanel(ctx, "MainMenuPanel", &mainMenu) == D2RL::Widgets::Result::Success &&
	    mainMenu != D2RL::Widgets::InvalidHandle) {
		D2RL::Widgets::WidgetHandle targetH = D2RL::Widgets::InvalidHandle;
		if (!preferredName ||
		    g_widgets->findWidget(ctx, mainMenu, preferredName, &targetH) != D2RL::Widgets::Result::Success ||
		    targetH == D2RL::Widgets::InvalidHandle) {
			if (g_widgets->findWidget(ctx, mainMenu, "D2RLoaderSettingsButton", &targetH) != D2RL::Widgets::Result::Success ||
			    targetH == D2RL::Widgets::InvalidHandle) {
				g_widgets->findWidget(ctx, mainMenu, "QuickPlayButton", &targetH);
			}
		}
		if (targetH != D2RL::Widgets::InvalidHandle) {
			(void)g_widgets->focusWidget(ctx, targetH);
		}
	}
}

void RestoreMainMenuControllerFocus(const D2RL::PluginContext* ctx) noexcept {
	FocusMainMenuWidget(ctx, "QuickPlayButton");
}

void UpdateModalControllerGlyphs(const D2RL::PluginContext* ctx) noexcept {
	if (g_modalWidget == D2RL::Widgets::InvalidHandle) return;
	const bool showCtrl = (g_lastIsController == 1);
	if (!showCtrl) {
		SetVisible(ctx, g_modalWidget, "CtrlSlotHighlight", false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphSlotA",    false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphModeY",    false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphPrevLT",   false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphNextRT",   false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphResyncX",  false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphCloseB",   false);
		return;
	}
	auto setGlyph = [&](const char* widgetName, D2RL::Input::ControllerButton btn, const char* fallback) {
		char buf[64] = {};
		uint32_t req = 0;
		if (D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceGetGlyphTextFieldEnd) &&
		    g_widgets->getGlyphText != nullptr &&
		    g_widgets->getGlyphText(ctx, btn, buf, sizeof(buf), &req) == D2RL::Widgets::Result::Success &&
		    buf[0] != '\0') {
			SetText(ctx, g_modalWidget, widgetName, buf);
		} else {
			SetText(ctx, g_modalWidget, widgetName, fallback);
		}
	};
	setGlyph("CtrlGlyphSlotA",   D2RL::Input::ControllerButton::A,            "A");
	setGlyph("CtrlGlyphModeY",   D2RL::Input::ControllerButton::Y,            "Y");
	setGlyph("CtrlGlyphPrevLT",  D2RL::Input::ControllerButton::LeftTrigger,  "LT");
	setGlyph("CtrlGlyphNextRT",  D2RL::Input::ControllerButton::RightTrigger, "RT");
	setGlyph("CtrlGlyphResyncX", D2RL::Input::ControllerButton::X,            "X");
	setGlyph("CtrlGlyphCloseB",  D2RL::Input::ControllerButton::B,            "B");

	SetVisible(ctx, g_modalWidget, "CtrlGlyphModeY",   true);
	SetVisible(ctx, g_modalWidget, "CtrlGlyphPrevLT",  true);
	SetVisible(ctx, g_modalWidget, "CtrlGlyphNextRT",  true);
	SetVisible(ctx, g_modalWidget, "CtrlGlyphResyncX", true);
	SetVisible(ctx, g_modalWidget, "CtrlGlyphCloseB",  true);

	if (g_modalMode == 1) {
		int validCount = 0;
		for (int i = 0; i < kSlotsPerView; ++i) {
			if (g_slotZoneIndices[i] >= 0) validCount = i + 1;
		}
		if (validCount > 0) {
			if (g_selectedSlot < 0) g_selectedSlot = 0;
			if (g_selectedSlot >= validCount) g_selectedSlot = validCount - 1;
			const int col = g_selectedSlot / 12;
			const int row = g_selectedSlot % 12;
			const int x = (col == 0) ? 89 : 939;
			const int y = 378 + row * 46;
			D2RL::Widgets::WidgetHandle hlH = D2RL::Widgets::InvalidHandle;
			if (g_widgets->findWidget(ctx, g_modalWidget, "CtrlSlotHighlight", &hlH) == D2RL::Widgets::Result::Success &&
			    hlH != D2RL::Widgets::InvalidHandle &&
			    D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceSetWidgetRectFieldEnd)) {
				const D2RL::Widgets::Rect r { x, y, 790, 44 };
				g_widgets->setWidgetRect(ctx, hlH, &r);
			}
			D2RL::Widgets::WidgetHandle aH = D2RL::Widgets::InvalidHandle;
			if (g_widgets->findWidget(ctx, g_modalWidget, "CtrlGlyphSlotA", &aH) == D2RL::Widgets::Result::Success &&
			    aH != D2RL::Widgets::InvalidHandle &&
			    D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceSetWidgetRectFieldEnd)) {
				const D2RL::Widgets::Rect r { x + 736, y, 48, 44 };
				g_widgets->setWidgetRect(ctx, aH, &r);
			}
			SetVisible(ctx, g_modalWidget, "CtrlSlotHighlight", true);
			SetVisible(ctx, g_modalWidget, "CtrlGlyphSlotA",    true);
		} else {
			SetVisible(ctx, g_modalWidget, "CtrlSlotHighlight", false);
			SetVisible(ctx, g_modalWidget, "CtrlGlyphSlotA",    false);
		}
	} else {
		SetVisible(ctx, g_modalWidget, "CtrlSlotHighlight", false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphSlotA",    false);
	}
}

void PollModalControllerOnUiThread(const D2RL::PluginContext* ctx) noexcept {
	if (!g_controller.IsAvailable() || g_modalWidget == D2RL::Widgets::InvalidHandle) return;
	if (!g_controller.Poll(g_frameCounter.load(std::memory_order_relaxed)) || !g_controller.AnyPressed()) return;

	if (g_controller.Pressed(ControllerInput::kBtnB)) {
		HandleAction("CloseModal");
		RestoreMainMenuControllerFocus(ctx);
		return;
	}
	if (g_controller.Pressed(ControllerInput::kBtnX)) {
		HandleAction("Resync");
		return;
	}
	if (g_controller.Pressed(ControllerInput::kBtnY)) {
		HandleAction(g_modalMode == 1 ? "ModeCal" : "ModeFind");
		return;
	}
	if (g_controller.Pressed(ControllerInput::kBtnLeftTrigger)) {
		HandleAction(g_modalMode == 0 ? "ViewAm" : "Page1");
		g_selectedSlot = 0;
		return;
	}
	if (g_controller.Pressed(ControllerInput::kBtnRightTrigger)) {
		HandleAction(g_modalMode == 0 ? "ViewPm" : "Page2");
		g_selectedSlot = 0;
		return;
	}
	if (g_modalMode == 1) {
		int validCount = 0;
		for (int i = 0; i < kSlotsPerView; ++i) {
			if (g_slotZoneIndices[i] >= 0) validCount = i + 1;
		}
		if (validCount <= 0) return;

		bool moved = false;
		if (g_controller.Pressed(ControllerInput::kBtnDpadUp)) {
			g_selectedSlot = (g_selectedSlot - 1 + validCount) % validCount;
			moved = true;
		} else if (g_controller.Pressed(ControllerInput::kBtnDpadDown)) {
			g_selectedSlot = (g_selectedSlot + 1) % validCount;
			moved = true;
		} else if (g_controller.Pressed(ControllerInput::kBtnDpadLeft)) {
			if (g_selectedSlot >= 12) {
				g_selectedSlot -= 12;
				moved = true;
			}
		} else if (g_controller.Pressed(ControllerInput::kBtnDpadRight)) {
			if (g_selectedSlot + 12 < validCount) {
				g_selectedSlot += 12;
				moved = true;
			}
		} else if (g_controller.Pressed(ControllerInput::kBtnA)) {
			char cmd[24];
			std::snprintf(cmd, sizeof(cmd), "Pick%d", g_selectedSlot);
			HandleAction(cmd);
			return;
		}
		if (moved) {
			UpdateModalControllerGlyphs(ctx);
		}
	}
}

bool IsSeedBarRingVisible(const D2RL::PluginContext* ctx) noexcept {
	if (!g_widgets || !D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceGetWidgetStateFieldEnd)) return false;
	D2RL::Widgets::WidgetHandle seedBar = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findPanel(ctx, "map-seed-manager/SeedBar", &seedBar) != D2RL::Widgets::Result::Success ||
	    seedBar == D2RL::Widgets::InvalidHandle) {
		return false;
	}
	const char* rings[2] = { "RerollFocusRing", "SeedsFocusRing" };
	for (const char* name : rings) {
		D2RL::Widgets::WidgetHandle h = D2RL::Widgets::InvalidHandle;
		if (g_widgets->findWidget(ctx, seedBar, name, &h) == D2RL::Widgets::Result::Success &&
		    h != D2RL::Widgets::InvalidHandle) {
			D2RL::Widgets::State st{};
			if (g_widgets->getWidgetState(ctx, h, &st) == D2RL::Widgets::Result::Success && st.visible) {
				return true;
			}
		}
	}
	return false;
}

void PollBarControllerOnUiThread(const D2RL::PluginContext* ctx, bool wantBar) noexcept {
	static bool g_prevSeedRingVisible = false;

	auto updateCtrlTooltip = [&](bool show) {
		if (!show || g_barWidget == D2RL::Widgets::InvalidHandle || g_lastBarTip.empty() ||
		    !D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceGetWidgetScreenRectFieldEnd)) {
			g_ctrlTooltip.Clear();
			return;
		}
		D2RL::Widgets::WidgetHandle btnH = D2RL::Widgets::InvalidHandle;
		const char* btnName = (g_barShownState == 1) ? "TzBtnDesynced" : "TzBtnSynced";
		if (g_widgets->findWidget(ctx, g_barWidget, btnName, &btnH) == D2RL::Widgets::Result::Success &&
		    btnH != D2RL::Widgets::InvalidHandle) {
			D2RL::Widgets::ScreenRect sr{};
			if (g_widgets->getWidgetScreenRect(ctx, btnH, &sr) == D2RL::Widgets::Result::Success) {
				D2RL::Widgets::Point uiPt { sr.x + sr.width * 0.5f, sr.y };
				D2RL::Widgets::Point ovPt = uiPt;
				if (D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceUiToOverlayPointFieldEnd) &&
				    g_widgets->uiToOverlayPoint) {
					(void)g_widgets->uiToOverlayPoint(ctx, &uiPt, &ovPt);
				}
				g_ctrlTooltip.Set(true, g_lastBarTip, ovPt.x, ovPt.y);
				return;
			}
		}
		g_ctrlTooltip.Clear();
	};

	auto clearFocus = [&]() {
		if (g_tzBarFocused.exchange(false, std::memory_order_acq_rel)) {
			if (g_barWidget != D2RL::Widgets::InvalidHandle) {
				SetVisible(ctx, g_barWidget, "TzFocusRing", false);
			}
		}
		g_ctrlTooltip.Clear();
	};

	auto clearNativeFocus = [&]() {
		if (g_widgets && D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceClearFocusFieldEnd)) {
			(void)g_widgets->clearFocus(ctx);
		}
	};

	if (!wantBar || g_lastIsController != 1 || !g_controller.IsAvailable() ||
	    g_barWidget == D2RL::Widgets::InvalidHandle ||
	    !D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceGetUiFocusFieldEnd)) {
		clearFocus();
		g_prevSeedRingVisible = false;
		return;
	}

	const bool curSeedRingVisible = IsSeedBarRingVisible(ctx);
	const bool seedRingActive     = curSeedRingVisible || g_prevSeedRingVisible;
	g_prevSeedRingVisible         = curSeedRingVisible;

	D2RL::Widgets::UiFocus focus{};
	focus.structSize = D2RL::Widgets::UiFocusSize;
	const bool focusOk = (g_widgets->getUiFocus(ctx, &focus) == D2RL::Widgets::Result::Success);
	const bool hasFocus = focusOk && ((focus.focused.flags & D2RL::Widgets::FocusPresent) != 0);
	const bool onSettingsBtn = hasFocus && (std::strcmp(focus.focused.widgetName, "D2RLoaderSettingsButton") == 0);

	if (hasFocus && !onSettingsBtn) {
		clearFocus();
		g_controller.Poll(g_frameCounter.load(std::memory_order_relaxed));
		return;
	}

	const bool tzFocused = g_tzBarFocused.load(std::memory_order_acquire);
	if (!tzFocused && !onSettingsBtn) {
		g_controller.Poll(g_frameCounter.load(std::memory_order_relaxed));
		return;
	}

	if (!g_controller.Poll(g_frameCounter.load(std::memory_order_relaxed)) || !g_controller.AnyPressed()) {
		return;
	}

	if (!tzFocused) {
		if (g_controller.Pressed(ControllerInput::kBtnDpadLeft) && !seedRingActive) {
			g_tzBarFocused.store(true, std::memory_order_release);
			SetVisible(ctx, g_barWidget, "TzFocusRing", true);
			updateCtrlTooltip(true);
			clearNativeFocus();
		}
	} else {
		if (g_controller.Pressed(ControllerInput::kBtnDpadRight) ||
		    g_controller.Pressed(ControllerInput::kBtnB)) {
			clearFocus();
			FocusMainMenuWidget(ctx, "D2RLoaderSettingsButton");
		} else if (g_controller.Pressed(ControllerInput::kBtnDpadUp)) {
			clearFocus();
			FocusMainMenuWidget(ctx, "QuickPlayButton");
		} else if (g_controller.Pressed(ControllerInput::kBtnA)) {
			g_suppressSettingsUntilMs.store(GetTickCount64() + 500, std::memory_order_release);
			clearFocus();
			HandleAction("OpenModal");
		}
	}
}

void SyncUiOnUiThread(const D2RL::PluginContext* ctx, void*) noexcept {
	g_uiSyncPending.store(false, std::memory_order_release);
	if (!ctx || g_stopping.load(std::memory_order_acquire)) return;

	if (g_resetHandles.exchange(false, std::memory_order_acq_rel)) {
		ClearCachedHandles();
		g_lastIsController = -1;
		g_modeSwitchResyncTicks = 0;
	}

	// Detect live M&K <-> Controller input mode switches: D2R reloads panel layouts and
	// recreates widgets from JSON, wiping runtime-bound Click event messages and handles.
	if (D2RL::HasPanelServiceField(g_panels, D2RL::PanelServiceGetUiStateFieldEnd)) {
		D2RL::Panels::UiState uiState{};
		uiState.structSize = D2RL::Panels::UiStateSize;
		if (g_panels->getUiState(ctx, &uiState) == D2RL::Panels::Result::Success) {
			const int curController = (uiState.flags & D2RL::Panels::UiControllerInput) != 0 ? 1 : 0;
			if (g_lastIsController != -1 && curController != g_lastIsController) {
				ClearCachedHandles();
				g_modeSwitchResyncTicks = 6;
			}
			g_lastIsController = curController;
		}
	}
	if (g_modeSwitchResyncTicks > 0) {
		--g_modeSwitchResyncTicks;
		ClearCachedHandles();
	}

	const bool inGame = g_inGame.load(std::memory_order_acquire);
	SyncHudClockOnUiThread(ctx, inGame);

	// Only show the TZ bar when CharacterSelectPanel is actually visible (matches map-seed-manager)
	bool charSelectVisible = false;
	if (!inGame) {
		if (g_charSelectPanel == D2RL::Widgets::InvalidHandle) {
			g_widgets->findPanel(ctx, "CharacterSelectPanel", &g_charSelectPanel);
		}
		if (g_charSelectPanel != D2RL::Widgets::InvalidHandle &&
		    D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceGetWidgetStateFieldEnd)) {
			D2RL::Widgets::State st{};
			if (g_widgets->getWidgetState(ctx, g_charSelectPanel, &st) == D2RL::Widgets::Result::Success) {
				charSelectVisible = st.visible;
			} else {
				g_charSelectPanel = D2RL::Widgets::InvalidHandle;
			}
		}
	}

	const bool wantModal = charSelectVisible && g_modalWantOpen.load(std::memory_order_acquire);

	// 1. Trigger Bar under PLAY (visible on Character Select only)
	const bool wantBar = charSelectVisible && !wantModal;
	D2RL::Panels::PanelInfo barInfo{};
	barInfo.structSize = D2RL::Panels::PanelInfoSize;
	const bool haveBarInfo = g_panels->getPanelInfo(ctx, g_barPanel, &barInfo) == D2RL::Panels::Result::Success;
	const bool barOpen = haveBarInfo && barInfo.presentationState == D2RL::Panels::PresentationState::Open;

	if (wantBar) {
		if (!barOpen) {
			if (haveBarInfo && barInfo.presentationState == D2RL::Panels::PresentationState::Unknown) {
				g_panels->closePanel(ctx, g_barPanel);
			}
			g_barWidget      = D2RL::Widgets::InvalidHandle;
			g_barEventsBound = false;
			g_barShownState  = -1;
			g_panels->openPanel(ctx, g_barPanel);
		} else {
			if (g_barWidget == D2RL::Widgets::InvalidHandle) {
				g_widgets->findPanel(ctx, kBarPanelId, &g_barWidget);
			}
			if (g_barWidget != D2RL::Widgets::InvalidHandle) {
				if (!g_barEventsBound) {
					BindClick(ctx, g_barWidget, "TzBtnSynced",   "OpenModal");
					BindClick(ctx, g_barWidget, "TzBtnDesynced", "OpenModal");
					const bool tzFoc = g_tzBarFocused.load(std::memory_order_acquire);
					SetVisible(ctx, g_barWidget, "TzFocusRing", tzFoc);
					g_barEventsBound = true;
				}
				const int64_t realNow = TzEngine::RealUnixTime();
				const auto snap = TzEngine::GetCustomRotationSnapshot(realNow);
				const int wantState = snap.active ? 1 : 0;
				if (g_barShownState != wantState) {
					SetVisible(ctx, g_barWidget, "TzBtnSynced",   wantState == 0);
					SetVisible(ctx, g_barWidget, "TzBtnDesynced", wantState == 1);
					g_barShownState = wantState;
				}

				const int64_t rem = (TzEngine::FloorToSlot(realNow) + TzEngine::SlotDurationSeconds()) - realNow;
				const std::string remStr = (rem >= 60) ? (std::to_string(rem / 60) + "m") : "<1m";
				std::string tip;
				if (!snap.active) {
					tip = "Terror Zone Manager (Synced)\nActive: " +
						NativeZoneNameForTimestamp(realNow) + " (" + remStr + " left)\nClick to view today's zones or select custom rotation";
				} else if (snap.count == 1) {
					tip = "Terror Zone Manager (Custom Lock)\nLocked: " +
						TzEngine::DisplayNameForZoneId(snap.activeId) + "\nClick to edit zones or resync";
				} else {
					tip = "Terror Zone Manager (Custom Rotation: " + std::to_string(snap.count) + " zones)\nActive: " +
						TzEngine::DisplayNameForZoneId(snap.activeId) + " (" + remStr + " left)\nNext: " +
						TzEngine::DisplayNameForZoneId(snap.nextId) + "\nClick to edit zones or resync";
				}
				g_lastBarTip = tip;
				SetTooltip(ctx, g_barWidget, "TzBtnSynced",   tip);
				SetTooltip(ctx, g_barWidget, "TzBtnDesynced", tip);
			}
		}
	} else if (barOpen || (haveBarInfo && barInfo.presentationState != D2RL::Panels::PresentationState::Closed)) {
		g_panels->closePanel(ctx, g_barPanel);
		g_barWidget      = D2RL::Widgets::InvalidHandle;
		g_barEventsBound = false;
		g_barShownState  = -1;
	}

	PollBarControllerOnUiThread(ctx, wantBar && barOpen);

	// 2. Center Modal
	D2RL::Panels::PanelInfo modalInfo{};
	modalInfo.structSize = D2RL::Panels::PanelInfoSize;
	const bool haveModalInfo = g_panels->getPanelInfo(ctx, g_modalPanel, &modalInfo) == D2RL::Panels::Result::Success;
	const bool modalOpen = haveModalInfo && modalInfo.presentationState == D2RL::Panels::PresentationState::Open;

	// If D2R closed the modal natively (e.g. via ESC / CloseOnEscape), sync our state instead of reopening it!
	if (g_modalActuallyOpened && !modalOpen) {
		g_modalActuallyOpened = false;
		g_modalWantOpen.store(false, std::memory_order_release);
		g_modalWidget      = D2RL::Widgets::InvalidHandle;
		g_modalEventsBound = false;
		return;
	}

	if (wantModal) {
		if (!modalOpen) {
			if (haveModalInfo && modalInfo.presentationState == D2RL::Panels::PresentationState::Unknown) {
				g_panels->closePanel(ctx, g_modalPanel);
			}
			g_panels->openPanel(ctx, g_modalPanel);
			g_modalWidget         = D2RL::Widgets::InvalidHandle;
			g_modalEventsBound    = false;
			g_modalActuallyOpened = false;
			g_lastModeRendered    = -1;
			g_lastToggleState     = -1;
			g_lastRenderedSlot    = -1;
			for (int i = 0; i < kSlotsPerView; ++i) g_slotActiveState[i] = -1;
			g_modalDirty.store(true, std::memory_order_release);
		} else {
			g_modalActuallyOpened = true;
			if (g_modalWidget == D2RL::Widgets::InvalidHandle) {
				g_widgets->findPanel(ctx, kModalPanelId, &g_modalWidget);
			}
			if (g_modalWidget != D2RL::Widgets::InvalidHandle) {
				if (!g_modalEventsBound) {
					BindClick(ctx, g_modalWidget, "CloseBtn",      "CloseModal");
					BindClick(ctx, g_modalWidget, "ResyncBtn",     "Resync");
					BindClick(ctx, g_modalWidget, "TabCalBtn",     "ModeCal");
					BindClick(ctx, g_modalWidget, "TabCalActBtn",  "ModeCal");
					BindClick(ctx, g_modalWidget, "TabFindBtn",    "ModeFind");
					BindClick(ctx, g_modalWidget, "TabFindActBtn", "ModeFind");
					BindClick(ctx, g_modalWidget, "BtnViewPm",     "ViewPm");
					BindClick(ctx, g_modalWidget, "BtnViewAm",     "ViewAm");
					BindClick(ctx, g_modalWidget, "BtnNextPage",   "Page2");
					BindClick(ctx, g_modalWidget, "BtnPrevPage",   "Page1");
					for (int i = 0; i < kSlotsPerView; ++i) {
						char nBtn[24], aBtn[24], cmd[24];
						std::snprintf(nBtn, sizeof(nBtn), "Slot%dBtn", i);
						std::snprintf(aBtn, sizeof(aBtn), "Slot%dActBtn", i);
						std::snprintf(cmd,  sizeof(cmd),  "Pick%d", i);
						BindClick(ctx, g_modalWidget, nBtn, cmd);
						BindClick(ctx, g_modalWidget, aBtn, cmd);
					}
					g_modalEventsBound = true;
					g_modalDirty.store(true, std::memory_order_release);
					if (g_lastIsController == 1 &&
					    D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceFocusWidgetFieldEnd)) {
						D2RL::Widgets::WidgetHandle trapH = D2RL::Widgets::InvalidHandle;
						if (g_widgets->findWidget(ctx, g_modalWidget, "ModalFocusTrap", &trapH) == D2RL::Widgets::Result::Success &&
						    trapH != D2RL::Widgets::InvalidHandle) {
							(void)g_widgets->focusWidget(ctx, trapH);
						}
					}
				}
				const bool full = g_modalDirty.exchange(false, std::memory_order_acq_rel);
				RefreshModalContents(ctx, full);
				UpdateModalControllerGlyphs(ctx);
				PollModalControllerOnUiThread(ctx);
			}
		}
	} else if (modalOpen) {
		g_panels->closePanel(ctx, g_modalPanel);
		g_modalWidget         = D2RL::Widgets::InvalidHandle;
		g_modalEventsBound    = false;
		g_modalActuallyOpened = false;
		RestoreMainMenuControllerFocus(ctx);
	}
}

void RequestUiSync() noexcept {
	if (!g_threads || !g_ctx || g_stopping.load(std::memory_order_acquire)) return;
	bool expected = false;
	if (g_uiSyncPending.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
		if (g_threads->runOnUiThread(g_ctx, SyncUiOnUiThread, nullptr) != D2RL::Threads::Result::Success) {
			g_uiSyncPending.store(false, std::memory_order_release);
		}
	}
}

// ---------------------------------------------------------------------------
// Action Handling (UI Messages)
// ---------------------------------------------------------------------------
void HandleAction(const char* cmd) noexcept {
	if (!cmd || !*cmd) return;

	// 30 ms duplicate-message debounce
	const uint64_t nowMs = GetTickCount64();
	if (nowMs - g_lastClickMs < 30) return;
	g_lastClickMs = nowMs;

	if (std::strcmp(cmd, "OpenModal") == 0) {
		TzEngine::RefreshZonesFromLiveConfig();
		// Auto-select AM/PM matching current real time
		std::tm t{};
		if (ToLocalTm(TzEngine::RealUnixTime(), &t)) {
			g_halfDay = (t.tm_hour >= 12) ? 1 : 0;
		}
		g_modalWantOpen.store(true, std::memory_order_release);
		g_modalDirty.store(true, std::memory_order_release);
		RequestUiSync();
		return;
	}
	if (std::strcmp(cmd, "CloseModal") == 0) {
		g_modalWantOpen.store(false, std::memory_order_release);
		RequestUiSync();
		return;
	}
	if (std::strcmp(cmd, "Resync") == 0) {
		TzEngine::ClearCustomZones();
		SaveConfig(g_ctx);
		std::tm t{};
		if (ToLocalTm(TzEngine::RealUnixTime(), &t)) g_halfDay = (t.tm_hour >= 12) ? 1 : 0;
		g_footerMessage = "Resynced to native schedule! Active TZ: " + NativeZoneNameForTimestamp(TzEngine::RealUnixTime());
		g_modalDirty.store(true, std::memory_order_release);
		RequestUiSync();
		return;
	}
	if (std::strcmp(cmd, "ModeCal") == 0) {
		g_modalMode = 0;
		g_modalDirty.store(true, std::memory_order_release);
		RequestUiSync();
		return;
	}
	if (std::strcmp(cmd, "ModeFind") == 0) {
		g_modalMode = 1;
		g_modalDirty.store(true, std::memory_order_release);
		RequestUiSync();
		return;
	}
	if (std::strcmp(cmd, "ViewAm") == 0 || std::strcmp(cmd, "Page1") == 0) {
		if (g_modalMode == 0) {
			if (g_halfDay != 0) {
				g_halfDay = 0;
				g_modalDirty.store(true, std::memory_order_release);
				RequestUiSync();
			}
		} else if (g_findPage != 0) {
			g_findPage = 0;
			g_modalDirty.store(true, std::memory_order_release);
			RequestUiSync();
		}
		return;
	}
	if (std::strcmp(cmd, "ViewPm") == 0 || std::strcmp(cmd, "Page2") == 0) {
		if (g_modalMode == 0) {
			if (g_halfDay != 1) {
				g_halfDay = 1;
				g_modalDirty.store(true, std::memory_order_release);
				RequestUiSync();
			}
		} else if (g_findPage != 1) {
			g_findPage = 1;
			g_modalDirty.store(true, std::memory_order_release);
			RequestUiSync();
		}
		return;
	}
	if (std::strcmp(cmd, "ToggleHalf") == 0) {
		if (g_modalMode == 0) {
			g_halfDay = 1 - g_halfDay;
		} else {
			const int totalPages = (static_cast<int>(TzEngine::g_eng.zones.size()) + kSlotsPerView - 1) / kSlotsPerView;
			if (totalPages > 1) g_findPage = (g_findPage + 1) % totalPages;
		}
		g_modalDirty.store(true, std::memory_order_release);
		RequestUiSync();
		return;
	}
	if (std::strncmp(cmd, "Pick", 4) == 0) {
		if (g_modalMode != 1) return; // Today's Zones tab is strictly read-only
		const int idx = std::atoi(cmd + 4);
		if (idx < 0 || idx >= kSlotsPerView) return;

		const int zIdx = g_slotZoneIndices[idx];
		if (zIdx < 0 || zIdx >= static_cast<int>(TzEngine::g_eng.zones.size())) return;

		const int64_t realNow = TzEngine::RealUnixTime();
		const auto& z = TzEngine::g_eng.zones[static_cast<size_t>(zIdx)];
		const bool added = TzEngine::ToggleZoneSelection(z.id, realNow);
		SaveConfig(g_ctx);

		const auto snap = TzEngine::GetCustomRotationSnapshot(realNow);
		if (!snap.active) {
			g_footerMessage = "All custom zones cleared — synced back to native schedule.";
		} else if (snap.count == 1) {
			g_footerMessage = std::string(added ? "Selected " : "Removed ") + z.displayName +
				"  —  Locked to " + TzEngine::DisplayNameForZoneId(snap.activeId) + " (1 zone).";
		} else {
			g_footerMessage = std::string(added ? "Added " : "Removed ") + z.displayName +
				"  —  " + std::to_string(snap.count) + " zones rotating every " +
				std::to_string(TzEngine::g_eng.slotDurationMinutes) + "m on :00 / :30.";
		}
		g_modalDirty.store(true, std::memory_order_release);
		RequestUiSync();
	}
}

// ---------------------------------------------------------------------------
// Callbacks
// ---------------------------------------------------------------------------
D2RL::SharedEvents::UiMessageAction __cdecl OnUiMessage(const D2RL::PluginContext*,
                                                        const D2RL::SharedEvents::UiMessageEvent* ev,
                                                        void*) noexcept {
	if (!ev || !ev->target || !ev->command) return D2RL::SharedEvents::UiMessageAction::Continue;

	if (g_modalWantOpen.load(std::memory_order_acquire) &&
	    (std::strcmp(ev->target, "CharacterSelect") == 0 ||
	     std::strcmp(ev->target, "MainMenuHD") == 0)) {
		// Allow D2R's internal layout-reload / refresh messages through so M&K <-> Gamepad
		// switching re-initializes the Offline tab and character list cleanly.
		if (std::strcmp(ev->command, "SelectTab") == 0 ||
		    std::strcmp(ev->command, "CheckUpdateLinks") == 0 ||
		    std::strcmp(ev->command, "UpdateCharacterInfo") == 0 ||
		    std::strcmp(ev->command, "UpdateButtonLegend") == 0) {
			return D2RL::SharedEvents::UiMessageAction::Continue;
		}
		return D2RL::SharedEvents::UiMessageAction::Consume;
	}
	if ((g_tzBarFocused.load(std::memory_order_acquire) ||
	     GetTickCount64() < g_suppressSettingsUntilMs.load(std::memory_order_acquire)) &&
	    std::strcmp(ev->target, "PanelManager") == 0 &&
	    std::strcmp(ev->command, "OpenPanel") == 0 &&
	    ev->text && std::strcmp(ev->text, "D2RLoaderSettingsPanel") == 0) {
		return D2RL::SharedEvents::UiMessageAction::Consume;
	}
	if (std::strcmp(ev->target, kEventTarget) == 0) {
		HandleAction(ev->command);
		return D2RL::SharedEvents::UiMessageAction::Consume;
	}
	if (std::strcmp(ev->target, "PanelManager") == 0 &&
	    std::strcmp(ev->command, "ClosePanel") == 0 &&
	    ev->text && std::strcmp(ev->text, kModalPanelId) == 0) {
		g_modalWantOpen.store(false, std::memory_order_release);
		RequestUiSync();
	}
	if (std::strcmp(ev->target, "FrontEndNavigation") == 0) {
		if (std::strcmp(ev->command, "ToGame") == 0) {
			g_modalWantOpen.store(false, std::memory_order_release);
			TzEngine::ResetActiveGameState();
		} else if (std::strcmp(ev->command, "ToFrontEnd") == 0) {
			g_inGame.store(false, std::memory_order_release);
			TzEngine::ResetActiveGameState();
			g_resetHandles.store(true, std::memory_order_release);
			RequestUiSync();
		}
	}
	// Track Single Player vs Multiplayer cleanly (Note: SelectTab "1" is D2R's Offline tab!)
	if (std::strcmp(ev->target, "CharacterSelect") == 0 && std::strncmp(ev->command, "LoadCharacter", 13) == 0) {
		TzEngine::g_eng.isSinglePlayer.store(true, std::memory_order_release);
	} else if (std::strcmp(ev->target, "MainMenuHD") == 0 && std::strcmp(ev->command, "Multiplayer") == 0) {
		TzEngine::g_eng.isSinglePlayer.store(false, std::memory_order_release);
	} else if (std::strcmp(ev->target, "MainMenuHD") == 0 && std::strcmp(ev->command, "Play") == 0) {
		TzEngine::g_eng.isSinglePlayer.store(true, std::memory_order_release);
	}
	return D2RL::SharedEvents::UiMessageAction::Continue;
}

void __cdecl OnGameplayEvent(const D2RL::PluginContext*,
                             const D2RL::Lifecycle::GameplayEvent* ev,
                             void*) noexcept {
	if (!ev) return;
	switch (ev->kind) {
		case D2RL::Lifecycle::GameplayEventKind::LocalPlayerReady:
			g_inGame.store(true, std::memory_order_release);
			TzEngine::g_eng.inGame.store(true, std::memory_order_release);
			g_modalWantOpen.store(false, std::memory_order_release);
			g_resetHandles.store(true, std::memory_order_release);
			RequestUiSync();
			break;
		case D2RL::Lifecycle::GameplayEventKind::GameLeft:
			g_inGame.store(false, std::memory_order_release);
			TzEngine::ResetActiveGameState();
			g_resetHandles.store(true, std::memory_order_release);
			RequestUiSync();
			break;
		default:
			break;
	}
}

void __cdecl OnDataTablesLoaded(const D2RL::PluginContext* ctx,
                                const D2RL::Lifecycle::DataTablesLoadedEvent*,
                                void*) noexcept {
	TzEngine::InitEngineHooks(ctx, g_mutations, g_resources);
	TzEngine::EnsureFallbackZones();
	RequestUiSync();
}

void __cdecl OnFrame(const D2RL::PluginContext*, const D2RL::Overlay::Frame*, void*) noexcept {
	if (g_stopping.load(std::memory_order_acquire)) return;
	const uint64_t f = g_frameCounter.fetch_add(1, std::memory_order_relaxed) + 1;

	const int64_t nowSec = TzEngine::RealUnixTime();
	const bool secTicked = (nowSec != g_lastClockSec);
	if (secTicked) g_lastClockSec = nowSec;

	const bool modalOpen = g_modalWantOpen.load(std::memory_order_acquire);
	const bool inGameCustom = g_inGame.load(std::memory_order_acquire) &&
	                          TzEngine::g_eng.isSinglePlayer.load(std::memory_order_acquire) &&
	                          TzEngine::IsCustomMode();
	const uint64_t step = modalOpen ? 10 : 15;
	if (((modalOpen || inGameCustom) && secTicked) || f >= g_lastSyncFrame + step) {
		g_lastSyncFrame = f;
		RequestUiSync();
	}
}

D2RL::Input::KeyEventResult __cdecl OnKeyEvent(const D2RL::PluginContext*,
                                               const D2RL::Input::KeyEvent* ev,
                                               void*) noexcept {
	if (!ev || !g_modalWantOpen.load(std::memory_order_acquire)) {
		return D2RL::Input::KeyEventResult::Continue;
	}
	if (ev->virtualKey == VK_ESCAPE) {
		if (ev->kind == D2RL::Input::KeyEventKind::Down) {
			g_modalWantOpen.store(false, std::memory_order_release);
			RequestUiSync();
		}
		return D2RL::Input::KeyEventResult::Continue;
	}
	// Prevent Enter from launching Character Select's Play button while modal is open
	if (ev->virtualKey == VK_RETURN) {
		return D2RL::Input::KeyEventResult::Block;
	}
	return D2RL::Input::KeyEventResult::Continue;
}

} // namespace

// ---------------------------------------------------------------------------
// Plugin Entrypoints
// ---------------------------------------------------------------------------
D2RL_PLUGIN_EXPORT auto D2RLoaderGetPluginInfo() noexcept -> const D2RL::PluginInfo* {
	return &kPluginInfo;
}

D2RL_PLUGIN_EXPORT auto D2RLoaderLoadPlugin(const D2RL::PluginContext* context) noexcept -> bool {
	if (!context) return false;
	g_ctx = context;

	if (context->QueryService(&g_resources) != D2RL::ServiceQueryResult::Success ||
	    context->QueryService(&g_panels)    != D2RL::ServiceQueryResult::Success ||
	    context->QueryService(&g_widgets)   != D2RL::ServiceQueryResult::Success ||
	    context->QueryService(&g_lifecycle) != D2RL::ServiceQueryResult::Success ||
	    context->QueryService(&g_shared)    != D2RL::ServiceQueryResult::Success ||
	    context->QueryService(&g_threads)   != D2RL::ServiceQueryResult::Success ||
	    context->QueryService(&g_overlay)   != D2RL::ServiceQueryResult::Success ||
	    context->QueryService(&g_input)     != D2RL::ServiceQueryResult::Success) {
		D2RL::LogError(context, "TZ Manager: required D2RLoader services unavailable.");
		return false;
	}
	(void)context->QueryService(&g_mutations);

	LoadConfig(context);
	g_controller.Init();
	TzEngine::EnsureFallbackZones();

	// 1. Register layout resources BEFORE registering panels
	const std::string barJson      = BuildBarLayoutJson();
	const std::string modalJson    = BuildModalLayoutJson();
	const std::string hudClockJson = BuildHudClockLayoutJson();

	D2RL::Resources::ResourceRegistration barRes{};
	barRes.structSize = D2RL::Resources::ResourceRegistrationSize;
	barRes.path       = "data/global/ui/layouts/terror-zone-manager/TzBarhd.json";
	barRes.bytes      = barJson.data();
	barRes.byteCount  = static_cast<uint32_t>(barJson.size());
	g_resources->registerResource(context, &barRes, &g_barLayoutRes);

	barRes.path = "data/global/ui/layouts/controller/terror-zone-manager/TzBarhd.json";
	g_resources->registerResource(context, &barRes, &g_barCtrlLayoutRes);

	D2RL::Resources::ResourceRegistration modalRes{};
	modalRes.structSize = D2RL::Resources::ResourceRegistrationSize;
	modalRes.path       = "data/global/ui/layouts/terror-zone-manager/TzModalhd.json";
	modalRes.bytes      = modalJson.data();
	modalRes.byteCount  = static_cast<uint32_t>(modalJson.size());
	g_resources->registerResource(context, &modalRes, &g_modalLayoutRes);

	modalRes.path = "data/global/ui/layouts/controller/terror-zone-manager/TzModalhd.json";
	g_resources->registerResource(context, &modalRes, &g_modalCtrlLayoutRes);

	D2RL::Resources::ResourceRegistration hudClockRes{};
	hudClockRes.structSize = D2RL::Resources::ResourceRegistrationSize;
	hudClockRes.path       = "data/global/ui/layouts/terror-zone-manager/TzHudClockhd.json";
	hudClockRes.bytes      = hudClockJson.data();
	hudClockRes.byteCount  = static_cast<uint32_t>(hudClockJson.size());
	g_resources->registerResource(context, &hudClockRes, &g_hudClockLayoutRes);

	hudClockRes.path = "data/global/ui/layouts/controller/terror-zone-manager/TzHudClockhd.json";
	g_resources->registerResource(context, &hudClockRes, &g_hudClockCtrlLayoutRes);

	// 2. Register custom panels
	D2RL::Panels::PanelRegistration barReg{};
	barReg.structSize = D2RL::Panels::PanelRegistrationSize;
	barReg.localId    = "TzBar";
	barReg.flags      = D2RL::Panels::PanelFlags::None;
	g_panels->registerPanel(context, &barReg, &g_barPanel);

	D2RL::Panels::PanelRegistration modalReg{};
	modalReg.structSize = D2RL::Panels::PanelRegistrationSize;
	modalReg.localId    = "TzModal";
	modalReg.flags      = D2RL::Panels::PanelFlags::CloseOnEscape;
	g_panels->registerPanel(context, &modalReg, &g_modalPanel);

	D2RL::Panels::PanelRegistration hudClockReg{};
	hudClockReg.structSize = D2RL::Panels::PanelRegistrationSize;
	hudClockReg.localId    = "TzHudClock";
	hudClockReg.flags      = D2RL::Panels::PanelFlags::None;
	g_panels->registerPanel(context, &hudClockReg, &g_hudClockPanel);

	// 3. Register listeners
	D2RL::SharedEvents::UiMessageListener uiLsn{};
	uiLsn.structSize = D2RL::SharedEvents::UiMessageListenerSize;
	uiLsn.priority   = 50;
	uiLsn.callback   = OnUiMessage;
	g_shared->registerUiMessageListener(context, &uiLsn, &g_uiMsgLsn);

	{
		D2RL::Lifecycle::GameplayEventListener readyLsn{};
		readyLsn.structSize = D2RL::Lifecycle::GameplayEventListenerSize;
		readyLsn.kind       = D2RL::Lifecycle::GameplayEventKind::LocalPlayerReady;
		readyLsn.callback   = OnGameplayEvent;
		g_lifecycle->registerGameplayEventListener(context, &readyLsn, &g_gameplayLsnReady);

		D2RL::Lifecycle::GameplayEventListener leftLsn{};
		leftLsn.structSize = D2RL::Lifecycle::GameplayEventListenerSize;
		leftLsn.kind       = D2RL::Lifecycle::GameplayEventKind::GameLeft;
		leftLsn.callback   = OnGameplayEvent;
		g_lifecycle->registerGameplayEventListener(context, &leftLsn, &g_gameplayLsnLeft);
	}

	if (g_lifecycle->registerDataTablesLoadedListener != nullptr) {
		D2RL::Lifecycle::DataTablesLoadedListener dtLsn{};
		dtLsn.structSize = D2RL::Lifecycle::DataTablesLoadedListenerSize;
		dtLsn.callback   = OnDataTablesLoaded;
		g_lifecycle->registerDataTablesLoadedListener(context, &dtLsn, &g_dataTablesLsn);
	}

	D2RL::Overlay::CallbackRegistration frameReg{};
	frameReg.structSize = D2RL::Overlay::CallbackRegistrationSize;
	frameReg.phase      = D2RL::Overlay::Phase::AfterGameUi;
	frameReg.callback   = OnFrame;
	g_overlay->registerFrameCallback(context, &frameReg, &g_frameCb);

	if (D2RL::HasOverlayServiceField(g_overlay, D2RL::OverlayServiceRegisterFrameListenerFieldEnd) &&
	    g_overlay->registerFrameListener) {
		D2RL::Overlay::FrameListenerRegistration flr{};
		flr.structSize = D2RL::Overlay::FrameListenerRegistrationSize;
		flr.phase      = D2RL::Overlay::Phase::AfterGameUi;
		flr.callback   = [](const D2RL::PluginContext* cbCtx, const D2RL::Overlay::Frame* frame, void*) noexcept -> D2RL::Overlay::FrameResult {
			if (!g_stopping.load(std::memory_order_acquire)) {
				g_ctrlTooltip.Draw(cbCtx, g_overlay, frame);
			}
			return D2RL::Overlay::FrameResult::Drawn;
		};
		(void)g_overlay->registerFrameListener(context, &flr, &g_tooltipLsn);
	}

	if (D2RL::HasInputServiceField(g_input, D2RL::InputServiceRegisterKeyListenerFieldEnd)) {
		D2RL::Input::KeyListenerRegistration keyReg{};
		keyReg.structSize = D2RL::Input::KeyListenerRegistrationSize;
		keyReg.callback   = OnKeyEvent;
		g_input->registerKeyListener(context, &keyReg, &g_keyLsn);
	}

	D2RL::LogInfoF(context, "Terror Zone Manager v%s loaded.", kPluginInfo.version);
	return true;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin(const D2RL::PluginContext* context) noexcept {
	g_stopping.store(true, std::memory_order_release);
	TzEngine::Shutdown(context);
	if (!context) return;

	if (g_overlay && g_tooltipLsn != D2RL::Overlay::InvalidListenerHandle &&
	    D2RL::HasOverlayServiceField(g_overlay, D2RL::OverlayServiceUnregisterListenerFieldEnd) &&
	    g_overlay->unregisterListener) {
		g_overlay->unregisterListener(context, g_tooltipLsn);
		g_tooltipLsn = D2RL::Overlay::InvalidListenerHandle;
	}
	g_ctrlTooltip.Shutdown(context, g_overlay);
	if (g_overlay && g_frameCb)     g_overlay->unregisterFrameCallback(context, g_frameCb);
	if (g_input && g_keyLsn)        g_input->unregisterKeyListener(context, g_keyLsn);
	if (g_shared && g_uiMsgLsn)     g_shared->unregisterUiMessageListener(context, g_uiMsgLsn);
	if (g_lifecycle) {
		if (g_gameplayLsnReady) g_lifecycle->unregisterListener(context, g_gameplayLsnReady);
		if (g_gameplayLsnLeft)  g_lifecycle->unregisterListener(context, g_gameplayLsnLeft);
		if (g_dataTablesLsn)    g_lifecycle->unregisterListener(context, g_dataTablesLsn);
	}
	if (g_panels) {
		if (g_hudClockPanel != D2RL::Panels::InvalidHandle) g_panels->unregisterPanel(context, g_hudClockPanel);
		if (g_modalPanel    != D2RL::Panels::InvalidHandle) g_panels->unregisterPanel(context, g_modalPanel);
		if (g_barPanel      != D2RL::Panels::InvalidHandle) g_panels->unregisterPanel(context, g_barPanel);
	}
	if (g_resources) {
		if (g_hudClockCtrlLayoutRes != D2RL::Resources::InvalidHandle) g_resources->unregisterResource(context, g_hudClockCtrlLayoutRes);
		if (g_modalCtrlLayoutRes    != D2RL::Resources::InvalidHandle) g_resources->unregisterResource(context, g_modalCtrlLayoutRes);
		if (g_barCtrlLayoutRes      != D2RL::Resources::InvalidHandle) g_resources->unregisterResource(context, g_barCtrlLayoutRes);
		if (g_hudClockLayoutRes     != D2RL::Resources::InvalidHandle) g_resources->unregisterResource(context, g_hudClockLayoutRes);
		if (g_modalLayoutRes        != D2RL::Resources::InvalidHandle) g_resources->unregisterResource(context, g_modalLayoutRes);
		if (g_barLayoutRes          != D2RL::Resources::InvalidHandle) g_resources->unregisterResource(context, g_barLayoutRes);
	}
	g_ctx = nullptr;
}
