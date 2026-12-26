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

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>

namespace {

constexpr D2RL::PluginInfo kPluginInfo{
	.infoSize    = D2RL::PluginInfoSize,
	.abiVersion  = D2RL_PLUGIN_ABI_VERSION,
	.id          = "terror-zone-manager",
	.name        = "Terror Zone Manager",
	.version     = "1.3.2",
	.author      = "Juni",
	.description = "Independent Terror Zone clock and daily calendar for Single Player without changing your system clock.",
	.flags       = D2RL::PluginFlags::Client | D2RL::PluginFlags::NativeHooks,
	.reserved    = {},
};

constexpr const char* kBarPanelId      = "terror-zone-manager/TzBar";
constexpr const char* kModalPanelId    = "terror-zone-manager/TzModal";
constexpr const char* kHudClockPanelId = "terror-zone-manager/TzHudClock";
constexpr const char* kEventTarget     = "TzMgr";
constexpr int         kSlotsPerView    = 24; // 2 columns x 12 rows

// Services
const D2RL::PluginContext*     g_ctx       = nullptr;
const D2RL::ResourceService*   g_resources = nullptr;
const D2RL::PanelService*      g_panels    = nullptr;
const D2RL::WidgetService*     g_widgets   = nullptr;
const D2RL::LifecycleService*  g_lifecycle = nullptr;
const D2RL::SharedEventService* g_shared   = nullptr;
const D2RL::ThreadService*     g_threads   = nullptr;
const D2RL::OverlayService*    g_overlay   = nullptr;
const D2RL::InputService*      g_input     = nullptr;
const D2RL::MutationService*   g_mutations = nullptr;

// Registration handles
D2RL::Resources::RegistrationHandle     g_barLayoutRes      = D2RL::Resources::InvalidHandle;
D2RL::Resources::RegistrationHandle     g_modalLayoutRes    = D2RL::Resources::InvalidHandle;
D2RL::Resources::RegistrationHandle     g_hudClockLayoutRes = D2RL::Resources::InvalidHandle;
D2RL::Panels::RegistrationHandle        g_barPanel          = D2RL::Panels::InvalidHandle;
D2RL::Panels::RegistrationHandle        g_modalPanel        = D2RL::Panels::InvalidHandle;
D2RL::Panels::RegistrationHandle        g_hudClockPanel     = D2RL::Panels::InvalidHandle;
D2RL::Lifecycle::ListenerHandle         g_gameplayLsnReady = 0;
D2RL::Lifecycle::ListenerHandle         g_gameplayLsnLeft  = 0;
D2RL::Lifecycle::ListenerHandle         g_dataTablesLsn    = 0;
D2RL::SharedEvents::ListenerHandle      g_uiMsgLsn       = 0;
D2RL::Overlay::CallbackHandle           g_frameCb        = 0;
D2RL::Input::KeyListenerHandle          g_keyLsn         = 0;

// Dynamic state
std::atomic<bool>     g_stopping{false};
std::atomic<bool>     g_inGame{false};
std::atomic<bool>     g_modalWantOpen{false};
std::atomic<bool>     g_uiSyncPending{false};
std::atomic<bool>     g_resetHandles{false};
std::atomic<bool>     g_modalDirty{true};
std::atomic<uint64_t> g_frameCounter{0};
uint64_t              g_lastSyncFrame = 0;
int64_t               g_lastClockSec  = 0;
uint64_t              g_lastClickMs   = 0;

// UI thread cached handles & state (never trusted across panel reopen)
D2RL::Widgets::WidgetHandle g_charSelectPanel = D2RL::Widgets::InvalidHandle;
D2RL::Widgets::WidgetHandle g_barWidget       = D2RL::Widgets::InvalidHandle;
D2RL::Widgets::WidgetHandle g_modalWidget     = D2RL::Widgets::InvalidHandle;
D2RL::Widgets::WidgetHandle g_hudClockWidget  = D2RL::Widgets::InvalidHandle;
bool g_barEventsBound       = false;
bool g_modalEventsBound     = false;
bool g_modalActuallyOpened  = false;
std::string g_lastHudClockText;
int  g_barShownState    = -1; // -1 unknown, 0 synced, 1 desynced
int  g_modalMode        = 0;  // 0 = Daily Calendar, 1 = Find Zone
int  g_dayOffset        = 0;  // days from today (local time)
int  g_halfDay          = 0;  // 0 = AM (00:00..11:30), 1 = PM (12:00..23:30)
int  g_findPage         = 0;  // 0 = zones 0..23, 1 = zones 24..33
int64_t g_slotTimestamps[kSlotsPerView] = {};
int     g_slotZoneIndices[kSlotsPerView] = {};
int     g_slotActiveState[kSlotsPerView] = {};
int     g_lastModeRendered = -1;
int     g_lastToggleState  = -1; // 0=ViewPM, 1=ViewAM, 2=NextPage, 3=PrevPage, 4=Hidden
std::string g_footerMessage = "Synced to native system time. OS clock and .d2s saves are never modified.";

// ---------------------------------------------------------------------------
// Config Persistence (d2rloader/config/terror-zone-manager.toml)
// ---------------------------------------------------------------------------
void LoadConfig(const D2RL::PluginContext* ctx) noexcept {
	if (!ctx) return;
	(void)ctx->EnsureConfig();
	char buf[4096] = {};
	uint32_t needed = 0;
	if (!ctx->ReadConfig(buf, sizeof(buf) - 1, &needed)) return;

	const char* p = std::strstr(buf, "time_offset_seconds");
	if (p) {
		p = std::strchr(p, '=');
		if (p) {
			++p;
			while (*p == ' ' || *p == '\t') ++p;
			int64_t off = std::strtoll(p, nullptr, 10);
			// Sanity clamp to +/- 10 years
			constexpr int64_t kMaxOff = 10LL * 365 * 86400;
			if (off >= -kMaxOff && off <= kMaxOff) {
				TzEngine::g_eng.timeOffsetSeconds.store(off, std::memory_order_release);
			}
		}
	}
	char msg[160];
	std::snprintf(msg, sizeof(msg), "TZ Manager: loaded config time_offset_seconds = %lld",
		static_cast<long long>(TzEngine::g_eng.timeOffsetSeconds.load(std::memory_order_acquire)));
	D2RL::LogInfo(ctx, msg);
}

void SaveConfig(const D2RL::PluginContext* ctx) noexcept {
	if (!ctx) return;
	const int64_t off = TzEngine::g_eng.timeOffsetSeconds.load(std::memory_order_acquire);
	char toml[512];
	std::snprintf(toml, sizeof(toml),
		"# Terror Zone Manager - configuration\n"
		"# Independent Terror Zone clock for Diablo II: Resurrected Single Player.\n"
		"# Does NOT modify your operating system clock or .d2s save file timestamps.\n\n"
		"time_offset_seconds = %lld\n",
		static_cast<long long>(off));
	(void)ctx->WriteConfig(toml);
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

std::string FormatOffset(int64_t offsetSec) {
	if (offsetSec == 0) return "Synced";
	char sign = offsetSec >= 0 ? '+' : '-';
	int64_t a = offsetSec >= 0 ? offsetSec : -offsetSec;
	int64_t days  = a / 86400;
	int64_t hours = (a % 86400) / 3600;
	int64_t mins  = (a % 3600) / 60;
	char buf[64];
	if (days > 0) {
		std::snprintf(buf, sizeof(buf), "%c%lldd %lldh %lldm", sign,
			static_cast<long long>(days), static_cast<long long>(hours), static_cast<long long>(mins));
	} else if (hours > 0) {
		std::snprintf(buf, sizeof(buf), "%c%lldh %02lldm", sign,
			static_cast<long long>(hours), static_cast<long long>(mins));
	} else {
		std::snprintf(buf, sizeof(buf), "%c%lldm", sign, static_cast<long long>(mins));
	}
	return buf;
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

std::string ZoneNameForTimestamp(int64_t unixSec) {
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
    "rect": { "x": -550, "y": 32, "width": 500, "height": 40 }
  },
  "children": [
    {
      "type": "TextBoxWidget",
      "name": "TzClockText",
      "fields": {
        "rect": { "x": 0, "y": 0, "width": 500, "height": 40 },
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
    "rect": { "x": -707, "y": -144, "width": 86, "height": 86 }
  },
  "children": [
    {
      "type": "ButtonWidget",
      "name": "TzBtnSynced",
      "fields": {
        "rect": { "x": 0, "y": 0, "width": 86, "height": 86 },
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
        "rect": { "x": 0, "y": 0, "width": 86, "height": 86 },
        "filename": "d2rloader/terror-zone-manager/tz-btn-desynced",
        "normalFrame": 0,
        "hoveredFrame": 1,
        "pressedFrame": 2,
        "disabledFrame": 3,
        "sound": "cursor_select"
      }
    }
  ]
})json";
}

std::string BuildModalLayoutJson() {
	std::string j;
	j.reserve(32768);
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
        "rect": { "x": -1600, "y": -900, "width": 3200, "height": 1800 }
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
          "name": "CloseBtn",
          "fields": {
            "rect": { "x": 678, "y": 1052 },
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
          "type": "NineTileImageWidget",
          "name": "StatusBg",
          "fields": {
            "rect": { "x": 76, "y": 140, "width": 1666, "height": 112 },
            "filename": "PANEL/TooltipBorder/TooltipBorder",
            "backgroundColor": [0.02, 0.02, 0.03, 0.72],
            "tileScale": 1.0
          }
        },
        {
          "type": "NineTileImageWidget",
          "name": "LeftListWell",
          "fields": {
            "rect": { "x": 76, "y": 356, "width": 816, "height": 578 },
            "filename": "PANEL/TooltipBorder/TooltipBorder",
            "backgroundColor": [0.02, 0.02, 0.03, 0.62],
            "tileScale": 1.0
          }
        },
        {
          "type": "NineTileImageWidget",
          "name": "RightListWell",
          "fields": {
            "rect": { "x": 926, "y": 356, "width": 816, "height": 578 },
            "filename": "PANEL/TooltipBorder/TooltipBorder",
            "backgroundColor": [0.02, 0.02, 0.03, 0.62],
            "tileScale": 1.0
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "StatusSynced",
          "fields": {
            "rect": { "x": 106, "y": 154, "width": 580, "height": 38 },
            "text": "CLOCK: SYNCED (NATIVE TIME)",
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
            "rect": { "x": 106, "y": 154, "width": 580, "height": 38 },
            "text": "CLOCK: DESYNCED",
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
            "rect": { "x": 698, "y": 154, "width": 560, "height": 38 },
            "text": "",
            "style": {
              "fontFace": "Formal",
              "pointSize": 24,
              "alignment": { "h": "left", "v": "center" },
              "dropShadow": "$DefaultDropShadow",
              "fontColor": "$FontColorWhite"
            }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "ActiveTzText",
          "fields": {
            "rect": { "x": 106, "y": 198, "width": 1160, "height": 38 },
            "text": "",
            "style": {
              "fontFace": "Formal",
              "pointSize": 26,
              "alignment": { "h": "left", "v": "center" },
              "dropShadow": "$DefaultDropShadow",
              "fontColor": "$FontColorGoldYellow"
            }
          }
        },
        {
          "type": "ButtonWidget",
          "name": "ResyncBtn",
          "fields": {
            "rect": { "x": 1316, "y": 156, "scale": 0.66 },
            "filename": "Panel\\Modals\\ModalButton",
            "normalFrame": 0,
            "pressedFrame": 1,
            "disabledFrame": 2,
            "hoveredFrame": 3,
            "textString": "RESYNC TIME",
            "text/style": {
              "fontFace": "Formal",
              "pointSize": 38,
              "alignment": { "h": "center", "v": "center" },
              "dropShadow": "$DefaultDropShadow"
            },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "TabCalBtn",
          "fields": {
            "rect": { "x": 76, "y": 264, "width": 240, "height": 50 },
            "filename": "d2rloader/terror-zone-manager/tab-btn",
            "normalFrame": 0, "hoveredFrame": 1, "pressedFrame": 2, "disabledFrame": 3,
            "textString": "CALENDAR",
            "text/style": { "fontFace": "Formal", "pointSize": 23, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "TabCalActBtn",
          "fields": {
            "rect": { "x": 76, "y": 264, "width": 240, "height": 50 },
            "filename": "d2rloader/terror-zone-manager/tab-btn-active",
            "normalFrame": 0, "hoveredFrame": 1, "pressedFrame": 2, "disabledFrame": 3,
            "textString": "CALENDAR",
            "text/style": { "fontFace": "Formal", "pointSize": 23, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "TabFindBtn",
          "fields": {
            "rect": { "x": 330, "y": 264, "width": 240, "height": 50 },
            "filename": "d2rloader/terror-zone-manager/tab-btn",
            "normalFrame": 0, "hoveredFrame": 1, "pressedFrame": 2, "disabledFrame": 3,
            "textString": "FIND ZONE",
            "text/style": { "fontFace": "Formal", "pointSize": 23, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "TabFindActBtn",
          "fields": {
            "rect": { "x": 330, "y": 264, "width": 240, "height": 50 },
            "filename": "d2rloader/terror-zone-manager/tab-btn-active",
            "normalFrame": 0, "hoveredFrame": 1, "pressedFrame": 2, "disabledFrame": 3,
            "textString": "FIND ZONE",
            "text/style": { "fontFace": "Formal", "pointSize": 23, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "PrevDayBtn",
          "fields": {
            "rect": { "x": 698, "y": 264, "width": 240, "height": 50 },
            "filename": "d2rloader/terror-zone-manager/tab-btn",
            "normalFrame": 0, "hoveredFrame": 1, "pressedFrame": 2, "disabledFrame": 3,
            "textString": "< PREV DAY",
            "text/style": { "fontFace": "Formal", "pointSize": 23, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "TodayBtn",
          "fields": {
            "rect": { "x": 952, "y": 264, "width": 240, "height": 50 },
            "filename": "d2rloader/terror-zone-manager/tab-btn",
            "normalFrame": 0, "hoveredFrame": 1, "pressedFrame": 2, "disabledFrame": 3,
            "textString": "TODAY",
            "text/style": { "fontFace": "Formal", "pointSize": 23, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "NextDayBtn",
          "fields": {
            "rect": { "x": 1206, "y": 264, "width": 240, "height": 50 },
            "filename": "d2rloader/terror-zone-manager/tab-btn",
            "normalFrame": 0, "hoveredFrame": 1, "pressedFrame": 2, "disabledFrame": 3,
            "textString": "NEXT DAY >",
            "text/style": { "fontFace": "Formal", "pointSize": 23, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "BtnViewPm",
          "fields": {
            "rect": { "x": 1502, "y": 264, "width": 240, "height": 50 },
            "filename": "d2rloader/terror-zone-manager/tab-btn-active",
            "normalFrame": 0, "hoveredFrame": 1, "pressedFrame": 2, "disabledFrame": 3,
            "textString": "PM (12-23) >",
            "text/style": { "fontFace": "Formal", "pointSize": 22, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "BtnViewAm",
          "fields": {
            "rect": { "x": 1502, "y": 264, "width": 240, "height": 50 },
            "filename": "d2rloader/terror-zone-manager/tab-btn-active",
            "normalFrame": 0, "hoveredFrame": 1, "pressedFrame": 2, "disabledFrame": 3,
            "textString": "< AM (00-11)",
            "text/style": { "fontFace": "Formal", "pointSize": 22, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "BtnNextPage",
          "fields": {
            "rect": { "x": 1502, "y": 264, "width": 240, "height": 50 },
            "filename": "d2rloader/terror-zone-manager/tab-btn-active",
            "normalFrame": 0, "hoveredFrame": 1, "pressedFrame": 2, "disabledFrame": 3,
            "textString": "NEXT PAGE >",
            "text/style": { "fontFace": "Formal", "pointSize": 22, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "BtnPrevPage",
          "fields": {
            "rect": { "x": 1502, "y": 264, "width": 240, "height": 50 },
            "filename": "d2rloader/terror-zone-manager/tab-btn-active",
            "normalFrame": 0, "hoveredFrame": 1, "pressedFrame": 2, "disabledFrame": 3,
            "textString": "< PREV PAGE",
            "text/style": { "fontFace": "Formal", "pointSize": 22, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "SubHeaderText",
          "fields": {
            "rect": { "x": 76, "y": 318, "width": 1666, "height": 34 },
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

	// 24 clickable slot rows: 2 columns x 12 rows (790x44 each)
	char buf[2048];
	for (int i = 0; i < kSlotsPerView; ++i) {
		int col = i / 12;
		int row = i % 12;
		int x = (col == 0) ? 89 : 939;
		int y = 368 + row * 46;

		std::snprintf(buf, sizeof(buf),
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
			i, x, y, i, x, y, i, x + 18, y + 4);
		j += buf;
	}

	j += R"json(        {
          "type": "TextBoxWidget",
          "name": "FooterText",
          "fields": {
            "rect": { "x": 76, "y": 942, "width": 1666, "height": 38 },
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
	for (int i = 0; i < kSlotsPerView; ++i) g_slotActiveState[i] = -1;
}

// ---------------------------------------------------------------------------
// In-Game Top-Right TZ Clock Panel (UI Thread Only)
// Displays "TZ: hh:mm AM/PM" above the native top-right clock when desynced.
// ---------------------------------------------------------------------------
std::string FormatTzHudClock(int64_t unixSec) {
	std::tm t{};
	if (!ToLocalTm(unixSec, &t)) return "";
	int h12 = t.tm_hour % 12;
	if (h12 == 0) h12 = 12;
	const char* ampm = (t.tm_hour >= 12) ? "PM" : "AM";
	char buf[48];
	std::snprintf(buf, sizeof(buf), "TZ: %02d:%02d %s", h12, t.tm_min, ampm);
	return buf;
}

void SyncHudClockOnUiThread(const D2RL::PluginContext* ctx, bool inGame) noexcept {
	if (!ctx || !g_panels || !g_widgets || g_hudClockPanel == D2RL::Panels::InvalidHandle) return;

	const int64_t offset = TzEngine::g_eng.timeOffsetSeconds.load(std::memory_order_acquire);
	const bool wantClock = inGame &&
	                       TzEngine::g_eng.isSinglePlayer.load(std::memory_order_acquire) &&
	                       offset != 0;

	D2RL::Panels::PanelInfo info{};
	info.structSize = D2RL::Panels::PanelInfoSize;
	const bool haveInfo  = g_panels->getPanelInfo(ctx, g_hudClockPanel, &info) == D2RL::Panels::Result::Success;
	const bool clockOpen = haveInfo && info.presentationState == D2RL::Panels::PresentationState::Open;

	if (wantClock) {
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
				const std::string text = FormatTzHudClock(TzEngine::RealUnixTime() + offset);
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
void RefreshModalContents(const D2RL::PluginContext* ctx, bool fullRefresh) noexcept {
	if (g_modalWidget == D2RL::Widgets::InvalidHandle) return;
	TzEngine::EnsureFallbackZones();

	const int64_t realNow  = TzEngine::RealUnixTime();
	const int64_t offset   = TzEngine::g_eng.timeOffsetSeconds.load(std::memory_order_acquire);
	const int64_t virtNow  = realNow + offset;
	const int64_t dur      = TzEngine::SlotDurationSeconds();
	const int64_t virtSlot = TzEngine::FloorToSlot(virtNow);
	const int64_t realSlot = TzEngine::FloorToSlot(realNow);
	const int64_t remSec   = (virtSlot + dur) - virtNow;
	const bool    desynced = (offset != 0);

	// Always update live clock + countdown
	SetVisible(ctx, g_modalWidget, "StatusSynced",   !desynced);
	SetVisible(ctx, g_modalWidget, "StatusDesynced",  desynced);
	if (desynced) {
		SetText(ctx, g_modalWidget, "StatusDesynced", "CLOCK: DESYNCED (" + FormatOffset(offset) + ")");
	}
	SetText(ctx, g_modalWidget, "VirtualClockText", "Clock: " + FormatDateTime(virtNow));

	char activeBuf[256];
	std::snprintf(activeBuf, sizeof(activeBuf), "Active TZ: %s  (%lldm %02llds left)",
		ZoneNameForTimestamp(virtNow).c_str(),
		static_cast<long long>(remSec / 60),
		static_cast<long long>(remSec % 60));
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
		SetVisible(ctx, g_modalWidget, "PrevDayBtn",     calMode);
		SetVisible(ctx, g_modalWidget, "TodayBtn",       calMode);
		SetVisible(ctx, g_modalWidget, "NextDayBtn",     calMode);
		g_lastModeRendered = g_modalMode;
	}

	if (g_modalMode == 0) {
		// DAILY CALENDAR VIEW
		const int64_t dayStart = LocalMidnightUnix(g_dayOffset);
		const int slotsPerDay = static_cast<int>(86400 / dur);
		const bool needsHalfToggle = (slotsPerDay > kSlotsPerView);
		const int wantToggle = needsHalfToggle ? (g_halfDay == 0 ? 0 : 1) : 4;
		if (g_lastToggleState != wantToggle) {
			SetVisible(ctx, g_modalWidget, "BtnViewPm",   wantToggle == 0);
			SetVisible(ctx, g_modalWidget, "BtnViewAm",   wantToggle == 1);
			SetVisible(ctx, g_modalWidget, "BtnNextPage", false);
			SetVisible(ctx, g_modalWidget, "BtnPrevPage", false);
			g_lastToggleState = wantToggle;
		}

		const int startSlotIdx = needsHalfToggle ? (g_halfDay * kSlotsPerView) : 0;
		std::string rangeLabel = needsHalfToggle
			? (g_halfDay == 0 ? "AM (00:00 - 11:30)" : "PM (12:00 - 23:30)")
			: "Full Day (24h)";
		SetText(ctx, g_modalWidget, "SubHeaderText",
			FormatDateHeading(dayStart) + "   |   " + rangeLabel + "   —   Click any slot to set TZ clock");

		for (int i = 0; i < kSlotsPerView; ++i) {
			char nBtn[24], aBtn[24], txt[24];
			std::snprintf(nBtn, sizeof(nBtn), "Slot%dBtn", i);
			std::snprintf(aBtn, sizeof(aBtn), "Slot%dActBtn", i);
			std::snprintf(txt,  sizeof(txt),  "Slot%dText", i);

			const int slotIdx = startSlotIdx + i;
			if (slotIdx < slotsPerDay) {
				const int64_t slotTs = dayStart + static_cast<int64_t>(slotIdx) * dur;
				g_slotTimestamps[i] = slotTs;
				g_slotZoneIndices[i] = TzEngine::ComputeZoneIndexForSlot(TzEngine::FloorToSlot(slotTs));

				const bool isActive = (TzEngine::FloorToSlot(slotTs) == virtSlot);
				const bool isNative = (TzEngine::FloorToSlot(slotTs) == realSlot);

				const int wantState = isActive ? 2 : 1;
				if (g_slotActiveState[i] != wantState) {
					SetVisible(ctx, g_modalWidget, nBtn, !isActive);
					SetVisible(ctx, g_modalWidget, aBtn,  isActive);
					g_slotActiveState[i] = wantState;
				}
				SetVisible(ctx, g_modalWidget, txt, true);

				std::string label = "[" + FormatSlotHHMM(slotTs) + "]  " + ZoneNameForTimestamp(slotTs);
				if (isActive) label += "  [ACTIVE]";
				else if (isNative) label += "  (Now)";
				SetText(ctx, g_modalWidget, txt, label);
			} else {
				g_slotTimestamps[i] = -1;
				g_slotZoneIndices[i] = -1;
				if (g_slotActiveState[i] != 0) {
					SetVisible(ctx, g_modalWidget, nBtn, false);
					SetVisible(ctx, g_modalWidget, aBtn, false);
					g_slotActiveState[i] = 0;
				}
				SetVisible(ctx, g_modalWidget, txt, false);
			}
		}
	} else {
		// FIND ZONE VIEW
		const int totalZones = static_cast<int>(TzEngine::g_eng.zones.size());
		const int totalPages = (totalZones + kSlotsPerView - 1) / kSlotsPerView;
		if (g_findPage >= totalPages) g_findPage = 0;
		const int wantToggle = (totalPages > 1) ? (g_findPage == 0 ? 2 : 3) : 4;
		if (g_lastToggleState != wantToggle) {
			SetVisible(ctx, g_modalWidget, "BtnViewPm",   false);
			SetVisible(ctx, g_modalWidget, "BtnViewAm",   false);
			SetVisible(ctx, g_modalWidget, "BtnNextPage", wantToggle == 2);
			SetVisible(ctx, g_modalWidget, "BtnPrevPage", wantToggle == 3);
			g_lastToggleState = wantToggle;
		}

		char sub[192];
		std::snprintf(sub, sizeof(sub),
			"Find Zone (Page %d of %d)  —  Click any Terror Zone to jump to its next active slot",
			g_findPage + 1, totalPages > 0 ? totalPages : 1);
		SetText(ctx, g_modalWidget, "SubHeaderText", sub);

		const int activeZoneIdx = TzEngine::ComputeZoneIndexForSlot(virtSlot);
		const int baseIdx = g_findPage * kSlotsPerView;

		for (int i = 0; i < kSlotsPerView; ++i) {
			char nBtn[24], aBtn[24], txt[24];
			std::snprintf(nBtn, sizeof(nBtn), "Slot%dBtn", i);
			std::snprintf(aBtn, sizeof(aBtn), "Slot%dActBtn", i);
			std::snprintf(txt,  sizeof(txt),  "Slot%dText", i);

			const int zIdx = baseIdx + i;
			if (zIdx < totalZones) {
				g_slotZoneIndices[i] = zIdx;
				g_slotTimestamps[i]  = -1;
				const bool isActive = (zIdx == activeZoneIdx);
				const int wantState = isActive ? 2 : 1;
				if (g_slotActiveState[i] != wantState) {
					SetVisible(ctx, g_modalWidget, nBtn, !isActive);
					SetVisible(ctx, g_modalWidget, aBtn,  isActive);
					g_slotActiveState[i] = wantState;
				}
				SetVisible(ctx, g_modalWidget, txt, true);

				std::string label = TzEngine::g_eng.zones[static_cast<size_t>(zIdx)].displayName;
				if (isActive) label += "  [ACTIVE]";
				SetText(ctx, g_modalWidget, txt, label);
			} else {
				g_slotZoneIndices[i] = -1;
				g_slotTimestamps[i]  = -1;
				if (g_slotActiveState[i] != 0) {
					SetVisible(ctx, g_modalWidget, nBtn, false);
					SetVisible(ctx, g_modalWidget, aBtn, false);
					g_slotActiveState[i] = 0;
				}
				SetVisible(ctx, g_modalWidget, txt, false);
			}
		}
	}
}

// ---------------------------------------------------------------------------
// Main UI Sync Callback (UI Thread Only)
// ---------------------------------------------------------------------------
void SyncUiOnUiThread(const D2RL::PluginContext* ctx, void*) noexcept {
	g_uiSyncPending.store(false, std::memory_order_release);
	if (!ctx || g_stopping.load(std::memory_order_acquire)) return;

	if (g_resetHandles.exchange(false, std::memory_order_acq_rel)) {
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
			const auto openRes = g_panels->openPanel(ctx, g_barPanel);
			if (!g_loggedBarOpen) {
				g_loggedBarOpen = true;
				bool sprExists = false;
				if (g_resources && D2RL::HasResourceServiceField(g_resources, D2RL::ResourceServiceGameFileExistsFieldEnd)) {
					g_resources->gameFileExists(ctx, "data/hd/global/ui/d2rloader/terror-zone-manager/tz-btn-synced.sprite", &sprExists);
				}
				char msg[200];
				std::snprintf(msg, sizeof(msg), "TZ Manager: openPanel(TzBar) res=%u, tz-btn-synced.sprite exists=%d",
					static_cast<unsigned>(openRes), sprExists ? 1 : 0);
				D2RL::LogInfo(ctx, msg);
			}
		} else {
			if (g_barWidget == D2RL::Widgets::InvalidHandle) {
				g_widgets->findPanel(ctx, kBarPanelId, &g_barWidget);
			}
			if (g_barWidget != D2RL::Widgets::InvalidHandle) {
				if (!g_barEventsBound) {
					BindClick(ctx, g_barWidget, "TzBtnSynced",   "OpenModal");
					BindClick(ctx, g_barWidget, "TzBtnDesynced", "OpenModal");
					g_barEventsBound = true;
				}
				const int64_t off = TzEngine::g_eng.timeOffsetSeconds.load(std::memory_order_acquire);
				const int wantState = (off != 0) ? 1 : 0;
				if (g_barShownState != wantState) {
					SetVisible(ctx, g_barWidget, "TzBtnSynced",   wantState == 0);
					SetVisible(ctx, g_barWidget, "TzBtnDesynced", wantState == 1);
					g_barShownState = wantState;
				}

				const int64_t vNow = TzEngine::VirtualUnixTime();
				const int64_t rem  = (TzEngine::FloorToSlot(vNow) + TzEngine::SlotDurationSeconds()) - vNow;
				std::string tip = (wantState == 1)
					? ("Terror Zone Manager (Desynced " + FormatOffset(off) + ")\nActive: " +
					   ZoneNameForTimestamp(vNow) + " (" + std::to_string(rem / 60) + "m left)\nClick to select zone or resync")
					: ("Terror Zone Manager (Synced)\nActive: " +
					   ZoneNameForTimestamp(vNow) + " (" + std::to_string(rem / 60) + "m left)\nClick to open TZ schedule");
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
					BindClick(ctx, g_modalWidget, "PrevDayBtn",    "PrevDay");
					BindClick(ctx, g_modalWidget, "TodayBtn",      "Today");
					BindClick(ctx, g_modalWidget, "NextDayBtn",    "NextDay");
					BindClick(ctx, g_modalWidget, "BtnViewPm",     "ToggleHalf");
					BindClick(ctx, g_modalWidget, "BtnViewAm",     "ToggleHalf");
					BindClick(ctx, g_modalWidget, "BtnNextPage",   "ToggleHalf");
					BindClick(ctx, g_modalWidget, "BtnPrevPage",   "ToggleHalf");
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
				}
				const bool full = g_modalDirty.exchange(false, std::memory_order_acq_rel);
				RefreshModalContents(ctx, full);
			}
		}
	} else if (modalOpen) {
		g_panels->closePanel(ctx, g_modalPanel);
		g_modalWidget         = D2RL::Widgets::InvalidHandle;
		g_modalEventsBound    = false;
		g_modalActuallyOpened = false;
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
		// Auto-select AM/PM matching current virtual clock
		std::tm t{};
		if (ToLocalTm(TzEngine::VirtualUnixTime(), &t)) {
			g_halfDay = (t.tm_hour >= 12) ? 1 : 0;
		}
		g_dayOffset = 0;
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
		TzEngine::g_eng.timeOffsetSeconds.store(0, std::memory_order_release);
		SaveConfig(g_ctx);
		g_dayOffset = 0;
		std::tm t{};
		if (ToLocalTm(TzEngine::RealUnixTime(), &t)) g_halfDay = (t.tm_hour >= 12) ? 1 : 0;
		g_footerMessage = "Resynced to native system time! Active TZ: " + ZoneNameForTimestamp(TzEngine::RealUnixTime());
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
	if (std::strcmp(cmd, "PrevDay") == 0) {
		g_dayOffset -= 1;
		g_modalDirty.store(true, std::memory_order_release);
		RequestUiSync();
		return;
	}
	if (std::strcmp(cmd, "Today") == 0) {
		g_dayOffset = 0;
		std::tm t{};
		if (ToLocalTm(TzEngine::VirtualUnixTime(), &t)) g_halfDay = (t.tm_hour >= 12) ? 1 : 0;
		g_modalDirty.store(true, std::memory_order_release);
		RequestUiSync();
		return;
	}
	if (std::strcmp(cmd, "NextDay") == 0) {
		g_dayOffset += 1;
		g_modalDirty.store(true, std::memory_order_release);
		RequestUiSync();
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
		const int idx = std::atoi(cmd + 4);
		if (idx < 0 || idx >= kSlotsPerView) return;

		const int64_t realNow = TzEngine::RealUnixTime();
		if (g_modalMode == 0) {
			const int64_t targetSlot = g_slotTimestamps[idx];
			if (targetSlot < 0) return;
			// Set virtual clock directly to the START of the chosen TZ slot (full duration remaining)
			const int64_t slotStart = TzEngine::FloorToSlot(targetSlot);
			const int64_t newOffset = slotStart - realNow;
			TzEngine::g_eng.timeOffsetSeconds.store(newOffset, std::memory_order_release);
			SaveConfig(g_ctx);
			g_footerMessage = "Clock set to start of " + FormatSlotHHMM(slotStart) + " — " +
				ZoneNameForTimestamp(slotStart) + " (full " + std::to_string(TzEngine::g_eng.slotDurationMinutes) + "m, ticking forward).";
		} else {
			const int zIdx = g_slotZoneIndices[idx];
			if (zIdx < 0 || zIdx >= static_cast<int>(TzEngine::g_eng.zones.size())) return;
			const int64_t nextSlot = TzEngine::FindNextSlotForZone(zIdx, realNow);
			if (nextSlot >= 0) {
				const int64_t slotStart = TzEngine::FloorToSlot(nextSlot);
				const int64_t newOffset = slotStart - realNow;
				TzEngine::g_eng.timeOffsetSeconds.store(newOffset, std::memory_order_release);
				SaveConfig(g_ctx);
				g_footerMessage = "Clock set to start of " + TzEngine::g_eng.zones[static_cast<size_t>(zIdx)].displayName +
					" (" + FormatDateTime(slotStart) + ", full " + std::to_string(TzEngine::g_eng.slotDurationMinutes) + "m).";
			}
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
	const bool inGameDesynced = g_inGame.load(std::memory_order_acquire) &&
	                            TzEngine::g_eng.isSinglePlayer.load(std::memory_order_acquire) &&
	                            TzEngine::g_eng.timeOffsetSeconds.load(std::memory_order_acquire) != 0;
	const uint64_t step = modalOpen ? 10 : 15;
	if (((modalOpen || inGameDesynced) && secTicked) || f >= g_lastSyncFrame + step) {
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

	D2RL::Resources::ResourceRegistration modalRes{};
	modalRes.structSize = D2RL::Resources::ResourceRegistrationSize;
	modalRes.path       = "data/global/ui/layouts/terror-zone-manager/TzModalhd.json";
	modalRes.bytes      = modalJson.data();
	modalRes.byteCount  = static_cast<uint32_t>(modalJson.size());
	g_resources->registerResource(context, &modalRes, &g_modalLayoutRes);

	D2RL::Resources::ResourceRegistration hudClockRes{};
	hudClockRes.structSize = D2RL::Resources::ResourceRegistrationSize;
	hudClockRes.path       = "data/global/ui/layouts/terror-zone-manager/TzHudClockhd.json";
	hudClockRes.bytes      = hudClockJson.data();
	hudClockRes.byteCount  = static_cast<uint32_t>(hudClockJson.size());
	g_resources->registerResource(context, &hudClockRes, &g_hudClockLayoutRes);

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

	if (D2RL::HasInputServiceField(g_input, D2RL::InputServiceRegisterKeyListenerFieldEnd)) {
		D2RL::Input::KeyListenerRegistration keyReg{};
		keyReg.structSize = D2RL::Input::KeyListenerRegistrationSize;
		keyReg.callback   = OnKeyEvent;
		g_input->registerKeyListener(context, &keyReg, &g_keyLsn);
	}

	D2RL::LogInfo(context, "Terror Zone Manager v1.3.2 loaded.");
	return true;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin(const D2RL::PluginContext* context) noexcept {
	g_stopping.store(true, std::memory_order_release);
	if (!context) return;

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
		if (g_hudClockLayoutRes != D2RL::Resources::InvalidHandle) g_resources->unregisterResource(context, g_hudClockLayoutRes);
		if (g_modalLayoutRes    != D2RL::Resources::InvalidHandle) g_resources->unregisterResource(context, g_modalLayoutRes);
		if (g_barLayoutRes      != D2RL::Resources::InvalidHandle) g_resources->unregisterResource(context, g_barLayoutRes);
	}
	g_ctx = nullptr;
}
