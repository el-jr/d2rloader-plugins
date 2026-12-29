#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <D2RLPlugin/api.h>
#include "embedded_sprites.h"
#include "tab_names.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace {

static constexpr D2RL::PluginInfo kPluginInfo {
	.infoSize    = D2RL::PluginInfoSize,
	.abiVersion  = D2RL_PLUGIN_ABI_VERSION,
	.id          = "stash-dropdown",
	.name        = "Stash Dropdown",
	.version     = "1.3.10",
	.author      = "Juni",
	.description = "Scrollable gothic dropdown menu and right-click tab renaming for D2RLoader shared stash pages.",
	.flags       = D2RL::PluginFlags::Client,
	.reserved    = { 0, 0, 0, 0 },
};

// Testing flag: draw a 2px red border around the invisible clickable PAGE #/## trigger area
static constexpr bool kDebugDrawTriggerBorder = false;

static constexpr const char* kDropdownLocalId  = "DropdownPanel";
static constexpr const char* kDropdownFullName = "stash-dropdown/DropdownPanel";
static constexpr const char* kModalLocalId     = "RenameModal";
static constexpr const char* kModalFullName    = "stash-dropdown/RenameModal";
static constexpr const char* kCtrlHintLocalId  = "CtrlHintPanel";
static constexpr const char* kCtrlHintFullName = "stash-dropdown/CtrlHintPanel";
static constexpr const char* kEventTarget      = "StashDropdown";

static constexpr int     kMaxVisibleRows  = 10;
static constexpr int32_t kDropWidth       = 460;
static constexpr int32_t kDropHeight      = 634;
static constexpr int32_t kRowStartX       = 28;
static constexpr int32_t kRowStartY       = 74;
static constexpr int32_t kRowWidth        = 380;
static constexpr int32_t kRowStride       = 54;
static constexpr int32_t kRowBarH         = 48;
static constexpr int32_t kScrollTrackX    = 419;
static constexpr int32_t kScrollTrackTop  = 69;
static constexpr int32_t kScrollTrackBot  = 589;
static constexpr int32_t kScrollThumbW    = 19;
static constexpr int32_t kScrollThumbH    = 25;
static constexpr size_t  kMaxNameChars    = 32;

// ---------------------------------------------------------------------------
// Global Plugin State (UI thread owns UI/panel state; mutex guards tooltip)
// ---------------------------------------------------------------------------
HMODULE g_dllModule = nullptr;
const D2RL::PluginContext* g_ctx = nullptr;

const D2RL::PanelService*       g_panels    = nullptr;
const D2RL::WidgetService*      g_widgets   = nullptr;
const D2RL::ResourceService*    g_resources = nullptr;
const D2RL::InputService*       g_input     = nullptr;
const D2RL::OverlayService*     g_overlay   = nullptr;
const D2RL::ThreadService*      g_threads   = nullptr;
const D2RL::UnitService*        g_units     = nullptr;
const D2RL::SharedEventService* g_events    = nullptr;

D2RL::Panels::RegistrationHandle         g_dropdownPanelHandle = D2RL::Panels::InvalidHandle;
D2RL::Panels::RegistrationHandle         g_modalPanelHandle    = D2RL::Panels::InvalidHandle;
D2RL::Panels::RegistrationHandle         g_ctrlHintPanelHandle = D2RL::Panels::InvalidHandle;
bool                                     g_ctrlHintOpen        = false;
bool                                     g_legendShifted       = false;
int32_t                                  g_legendOrigX         = 0;
int32_t                                  g_legendShiftedX      = 0;
D2RL::Panels::UiStateListenerHandle      g_uiStateListener     = 0;
D2RL::Input::ListenerHandle              g_inputListener       = 0;
D2RL::SharedEvents::ListenerHandle       g_uiMsgListener       = 0;
D2RL::Overlay::CallbackHandle            g_overlayCallback     = 0;
D2RL::Overlay::ListenerHandle            g_overlayListener     = D2RL::Overlay::InvalidListenerHandle;
D2RL::Overlay::FontHandle                g_tooltipFont         = 0;
float                                    g_tooltipCalibScreenH = 0.0f;
float                                    g_tooltipCalibSize    = 0.0f;

std::vector<D2RL::Resources::RegistrationHandle> g_resHandles;

// Tab names & presets persistence
std::string             g_configPath;
std::string             g_presetsTomlPath;
std::string             g_d2rlTomlPath;
StashTabStorage::ModeMap g_tabNames;
std::vector<std::string> g_presets;

// Live stash state (UI thread)
bool     g_stashOpen             = false;
bool     g_onSharedStash         = false;
bool     g_controllerMode        = false;
int      g_geometryRefreshFrames = 0;
int      g_currentPage           = 0;  // 0-based
int      g_totalPages            = 0;  // total shared pages
bool     g_isHardcore            = false;
bool     g_isExpansion           = true;

// Discovered native stash geometry (native UI screen coords)
struct UiBox {
	float x = 0.0f;
	float y = 0.0f;
	float w = 0.0f;
	float h = 0.0f;
	bool  valid = false;
	bool contains(float px, float py) const noexcept {
		return valid && px >= x && px <= (x + w) && py >= y && py <= (y + h);
	}
};

UiBox g_pageTriggerUiBox; // Center "PAGE X / XX" clickable area (excludes < and > arrows)
UiBox g_pageBarUiBox;     // Full "< PAGE X / XX >" area (for width/anchor alignment)
UiBox g_stashGridUiBox;   // Stash 10x10 grid bounds (top = right under GEMS tab)
UiBox g_bankBgUiBox;      // Stash panel background bounds (exact panel origin in UI coords)
float g_bankUiScale = 0.6666667f;

// Dropdown panel state (UI thread)
bool     g_dropdownOpen      = false;
bool     g_selectHoldActive  = false;
bool     g_selectHoldFired   = false;
uint64_t g_selectHoldStartMs = 0;
int   g_scrollOffset      = 0;
int   g_visibleRows       = 0;
int   g_hoveredRow        = -1;
bool  g_scrollbarVisible  = false;
bool  g_draggingThumb     = false;
float g_dragStartUiY      = 0.0f;
int   g_dragStartOffset   = 0;

// Cached dropdown geometry in native UI screen coords (for exact hit-testing)
UiBox g_dropBoxUi;
UiBox g_rowUiBoxes[kMaxVisibleRows];
UiBox g_scrollTrackUi;
UiBox g_scrollThumbUi;

// Rename modal state (UI thread)
bool g_modalOpen               = false;
int  g_renamePageIndex         = -1; // 0-based shared page index being renamed
int  g_presetIndex             = -1;
int  g_modalBtnIdx             = 0; // 0=PresetsBtn, 1=SaveBtn, 2=ResetBtn, 3=CancelBtn
int  g_modalFocusPresetsFrames = 0;

// Multi-step page jump state
std::atomic<int>  g_jumpTargetPage { -1 };
std::atomic<bool> g_jumpQueued     { false };
int               g_jumpSafetySteps = 0;

// Hover tooltip state (shared between UI thread and Overlay render thread)
struct TooltipSnapshot {
	bool        visible = false;
	float       anchorOverlayX = 0.0f;
	float       anchorOverlayY = 0.0f;
	std::string text;
};
std::mutex      g_tooltipMutex;
TooltipSnapshot g_tooltip;
bool            g_hoveringPageTrigger = false;

// Debounce timestamp for UI messages
uint64_t g_lastUiMsgTick = 0;

// ---------------------------------------------------------------------------
// Helpers: Logging & Mode Key
// ---------------------------------------------------------------------------
void logInfo(const char* msg) {
	if (g_ctx) {
		g_ctx->LogInfo(msg);
	}
}

void logWarn(const char* msg) {
	if (g_ctx) {
		g_ctx->LogWarn(msg);
	}
}

std::string currentModeKey() {
	if (g_isHardcore) {
		return g_isExpansion ? "hc_exp" : "hc_classic";
	}
	return g_isExpansion ? "sc_exp" : "sc_classic";
}

void refreshSessionMode() {
	if (!g_units || !g_units->getSessionInfo) return;
	D2RL::Units::SessionInfo info {};
	info.structSize = D2RL::Units::SessionInfoSize;
	if (g_units->getSessionInfo(g_ctx, &info) == D2RL::Units::Result::Success) {
		g_isHardcore  = (info.flags & D2RL::Units::SessionHardcore) != 0;
		g_isExpansion = (info.flags & D2RL::Units::SessionExpansion) != 0;
	}
}

std::string getCustomName(int page0Based) {
	auto modeIt = g_tabNames.find(currentModeKey());
	if (modeIt == g_tabNames.end()) return {};
	auto pageIt = modeIt->second.find(page0Based + 1);
	if (pageIt == modeIt->second.end()) return {};
	return pageIt->second;
}

void setCustomName(int page0Based, const std::string& rawName) {
	std::string trimmed = StashTabStorage::trimUtf8(rawName);
	if (trimmed.size() > kMaxNameChars) {
		trimmed.resize(kMaxNameChars);
	}
	const std::string key = currentModeKey();
	if (trimmed.empty()) {
		auto modeIt = g_tabNames.find(key);
		if (modeIt != g_tabNames.end()) {
			modeIt->second.erase(page0Based + 1);
		}
	} else {
		g_tabNames[key][page0Based + 1] = trimmed;
	}
	StashTabStorage::save(g_configPath, g_tabNames);
}

std::string formatRowLabel(int page0Based) {
	const int pageNum = page0Based + 1;
	std::string custom = getCustomName(page0Based);
	if (!custom.empty()) {
		return std::to_string(pageNum) + ". " + custom;
	}
	return "Page " + std::to_string(pageNum);
}

// ---------------------------------------------------------------------------
// Native Panel Layout JSON Builders
// ---------------------------------------------------------------------------
std::string buildDropdownLayoutJson(bool controller) {
	std::ostringstream ss;
	ss << R"json({
  "type": "Panel",
  "name": "stash-dropdown/DropdownPanel",
  "fields": {
    "priority": 8500,
    "anchor": "$LeftPanelAnchor",
    "rect": ")json" << (controller ? "$ConsoleLeftPanelRect" : "$LeftPanelRect_ExpandedStash") << R"json("
  },
  "children": [
    {
      "type": "RectangleWidget",
      "name": "OriginProbe",
      "fields": {
        "rect": { "x": 0, "y": 0, "width": 2, "height": 2 },
        "color": [0.0, 0.0, 0.0, 0.0]
      }
    },
    {
      "type": "Widget",
      "name": "DropBox",
      "fields": {
        "rect": { "x": 380, "y": 146, "width": 460, "height": 634 }
      },
      "children": [
        {
          "type": "ClickCatcherWidget",
          "name": "ClickBlocker",
          "fields": {
            "rect": { "x": 0, "y": 0, "width": 460, "height": 634 }
          }
        },
        {
          "type": "ImageWidget",
          "name": "AdvDropBg",
          "fields": {
            "rect": { "x": -10, "y": -10 },
            "filename": "d2rloader/stash-dropdown/adv-drop-bg"
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "DropHeader",
          "fields": {
            "rect": { "x": 68, "y": 12, "width": 324, "height": 44 },
            "text": "SHARED STASH",
            "fontType": "16pt",
            "style": {
              "fontFace": "Exocet",
              "alignment": { "h": "center", "v": "center" },
              "fontColor": "$FontColorGoldYellow",
              "pointSize": 25,
              "dropShadow": "$DefaultDropShadow"
            }
          }
        })json";

	for (int i = 0; i < kMaxVisibleRows; ++i) {
		int32_t ry = kRowStartY + i * kRowStride;
		ss << ",\n        {\n"
		   << "          \"type\": \"RectangleWidget\",\n"
		   << "          \"name\": \"RowPlate" << i << "\",\n"
		   << "          \"fields\": {\n"
		   << "            \"rect\": { \"x\": " << kRowStartX << ", \"y\": " << ry << ", \"width\": " << kRowWidth << ", \"height\": " << kRowBarH << " },\n"
		   << "            \"color\": [0.02, 0.02, 0.026, 0.80]\n"
		   << "          }\n"
		   << "        },\n"
		   << "        {\n"
		   << "          \"type\": \"RectangleWidget\",\n"
		   << "          \"name\": \"RowCatchlight" << i << "\",\n"
		   << "          \"fields\": {\n"
		   << "            \"rect\": { \"x\": " << kRowStartX << ", \"y\": " << (ry + kRowBarH) << ", \"width\": " << kRowWidth << ", \"height\": 1 },\n"
		   << "            \"color\": [0.16, 0.16, 0.17, 0.72]\n"
		   << "          }\n"
		   << "        },\n"
		   << "        {\n"
		   << "          \"type\": \"RectangleWidget\",\n"
		   << "          \"name\": \"RowActive" << i << "\",\n"
		   << "          \"fields\": {\n"
		   << "            \"rect\": { \"x\": " << kRowStartX << ", \"y\": " << ry << ", \"width\": " << kRowWidth << ", \"height\": " << kRowBarH << " },\n"
		   << "            \"color\": [0.24, 0.19, 0.10, 0.68]\n"
		   << "          }\n"
		   << "        },\n"
		   << "        {\n"
		   << "          \"type\": \"RectangleWidget\",\n"
		   << "          \"name\": \"RowActiveBar" << i << "\",\n"
		   << "          \"fields\": {\n"
		   << "            \"rect\": { \"x\": " << kRowStartX << ", \"y\": " << ry << ", \"width\": 3, \"height\": " << kRowBarH << " },\n"
		   << "            \"color\": [0.64, 0.56, 0.42, 0.95]\n"
		   << "          }\n"
		   << "        },\n"
		   << "        {\n"
		   << "          \"type\": \"RectangleWidget\",\n"
		   << "          \"name\": \"RowHover" << i << "\",\n"
		   << "          \"fields\": {\n"
		   << "            \"rect\": { \"x\": " << kRowStartX << ", \"y\": " << ry << ", \"width\": " << kRowWidth << ", \"height\": " << kRowBarH << " },\n"
		   << "            \"color\": [0.22, 0.23, 0.27, 0.55]\n"
		   << "          }\n"
		   << "        },\n"
		   << "        {\n"
		   << "          \"type\": \"TextBoxWidget\",\n"
		   << "          \"name\": \"RowTextNorm" << i << "\",\n"
		   << "          \"fields\": {\n"
		   << "            \"rect\": { \"x\": " << (kRowStartX + 12) << ", \"y\": " << ry << ", \"width\": " << (kRowWidth - 20) << ", \"height\": " << kRowBarH << " },\n"
		   << "            \"text\": \"Page " << (i + 1) << "\",\n"
		   << "            \"fontType\": \"16pt\",\n"
		   << "            \"style\": {\n"
		   << "              \"fontFace\": \"Exocet\",\n"
		   << "              \"alignment\": { \"h\": \"left\", \"v\": \"center\" },\n"
		   << "              \"fontColor\": \"$FontColorWhite\",\n"
		   << "              \"pointSize\": 28,\n"
		   << "              \"dropShadow\": \"$DefaultDropShadow\"\n"
		   << "            }\n"
		   << "          }\n"
		   << "        },\n"
		   << "        {\n"
		   << "          \"type\": \"TextBoxWidget\",\n"
		   << "          \"name\": \"RowTextActive" << i << "\",\n"
		   << "          \"fields\": {\n"
		   << "            \"rect\": { \"x\": " << (kRowStartX + 12) << ", \"y\": " << ry << ", \"width\": " << (kRowWidth - 20) << ", \"height\": " << kRowBarH << " },\n"
		   << "            \"text\": \"Page " << (i + 1) << "\",\n"
		   << "            \"fontType\": \"16pt\",\n"
		   << "            \"style\": {\n"
		   << "              \"fontFace\": \"Exocet\",\n"
		   << "              \"alignment\": { \"h\": \"left\", \"v\": \"center\" },\n"
		   << "              \"fontColor\": \"$FontColorGoldYellow\",\n"
		   << "              \"pointSize\": 28,\n"
		   << "              \"dropShadow\": \"$DefaultDropShadow\"\n"
		   << "            }\n"
		   << "          }\n"
		   << "        }";
	}

	ss << R"json(,
        {
          "type": "ImageWidget",
          "name": "ScrollThumb",
          "fields": {
            "rect": { "x": 419, "y": 69 },
            "filename": "d2rloader/stash-dropdown/scroll-thumb"
          }
        }
      ]
    }
  ]
})json";
	return ss.str();
}

static constexpr char kCtrlHintLayoutJson[] = R"json({
  "type": "Panel",
  "name": "stash-dropdown/CtrlHintPanel",
  "fields": {
    "priority": 8400,
    "anchor": "$LeftPanelAnchor",
    "rect": "$ConsoleLeftPanelRect"
  },
  "children": [
    {
      "type": "RectangleWidget",
      "name": "OriginProbe",
      "fields": {
        "rect": { "x": 0, "y": 0, "width": 2, "height": 2 },
        "color": [0.0, 0.0, 0.0, 0.0]
      }
    },
    {
      "type": "TextBoxWidget",
      "name": "CtrlHintText",
      "fields": {
        "rect": { "x": 0, "y": 0, "width": 900, "height": 103 },
        "text": "",
        "style": {
          "alignment": { "h": "right", "v": "center" },
          "fontColor": "$FontColorLightGray",
          "pointSize": "$MediumFontSize",
          "spacing": { "leading": 1.2, "kerning": 0.95 },
          "dropShadow": "$DefaultDropShadow"
        }
      }
    }
  ]
})json";

static constexpr char kRenameModalLayoutJson[] = R"json({
  "type": "Panel",
  "name": "stash-dropdown/RenameModal",
  "fields": {
    "anchor": { "x": 0.5, "y": 0.5 },
    "priority": 8900
  },
  "children": [
    {
      "type": "ClickCatcherWidget",
      "name": "ModalClickCatcher",
      "fields": {
        "rect": { "x": -3000, "y": -1400, "width": 6000, "height": 2800 }
      }
    },
    {
      "type": "RectangleWidget",
      "name": "ModalScrim",
      "fields": {
        "rect": { "x": -3000, "y": -1400, "width": 6000, "height": 2800 },
        "color": [0.0, 0.0, 0.0, 0.55]
      }
    },
    {
      "type": "ImageWidget",
      "name": "ModalBg",
      "fields": {
        "rect": { "x": -424, "y": -225 },
        "filename": "d2rloader/stash-dropdown/modal-bg"
      }
    },
    {
      "type": "Widget",
      "name": "ModalContent",
      "fields": {
        "rect": { "x": -410, "y": -211, "width": 820, "height": 422 }
      },
      "children": [
        {
          "type": "TextBoxWidget",
          "name": "ModalTitle",
          "fields": {
            "rect": { "x": 60, "y": 29, "width": 700, "height": 60 },
            "text": "RENAME SHARED TAB",
            "fontType": "16pt",
            "style": {
              "fontFace": "Exocet",
              "alignment": { "h": "center", "v": "center" },
              "fontColor": "$FontColorGoldYellow",
              "pointSize": 34,
              "dropShadow": "$DefaultDropShadow"
            }
          }
        },
        {
          "type": "ImageWidget",
          "name": "InputWell",
          "fields": {
            "rect": { "x": 50, "y": 108 },
            "filename": "d2rloader/stash-dropdown/input-well"
          }
        },
        {
          "type": "InputTextBoxWidget",
          "name": "NameInput",
          "fields": {
            "rect": { "x": 110, "y": 126, "width": 600, "height": 46 },
            "maxStringLength": 32,
            "canInsertNewlines": false,
            "backgroundColor": "$FontColorTransparent",
            "fontType": "16pt",
            "fontStyle": {
              "fontFace": "Exocet",
              "alignment": { "h": "left", "v": "center" },
              "fontColor": "$FontColorWhite",
              "pointSize": 30
            },
            "hint": {
              "text": "Enter tab name or use Presets",
              "style": {
                "fontFace": "Exocet",
                "alignment": { "h": "left", "v": "center" },
                "fontColor": "$FontColorLightGray",
                "pointSize": 24
              }
            },
            "navigation": {
              "up": { "name": "NameInput" },
              "down": { "name": "PresetsBtn" },
              "left": { "name": "NameInput" },
              "right": { "name": "NameInput" }
            }
          }
        },
        {
          "type": "ButtonWidget",
          "name": "PresetsBtn",
          "fields": {
            "rect": { "x": 78, "y": 208, "scale": 0.62 },
            "filename": "Panel\\Modals\\ModalButton",
            "pressedFrame": 1,
            "disabledFrame": 2,
            "hoveredFrame": 3,
            "textString": "PRESETS",
            "pointSize": 36,
            "textColor": "$FontColorWhite",
            "sound": "cursor_select",
            "navigation": {
              "up": { "name": "ResetBtn" },
              "down": { "name": "ResetBtn" },
              "left": { "name": "SaveBtn" },
              "right": { "name": "SaveBtn" }
            }
          }
        },
        {
          "type": "ButtonWidget",
          "name": "SaveBtn",
          "fields": {
            "rect": { "x": 426, "y": 208, "scale": 0.62 },
            "filename": "Panel\\Modals\\ModalButton",
            "pressedFrame": 1,
            "disabledFrame": 2,
            "hoveredFrame": 3,
            "textString": "SAVE",
            "pointSize": 36,
            "textColor": "$FontColorWhite",
            "sound": "cursor_select",
            "navigation": {
              "up": { "name": "CancelBtn" },
              "down": { "name": "CancelBtn" },
              "left": { "name": "PresetsBtn" },
              "right": { "name": "PresetsBtn" }
            }
          }
        },
        {
          "type": "ButtonWidget",
          "name": "ResetBtn",
          "fields": {
            "rect": { "x": 78, "y": 300, "scale": 0.62 },
            "filename": "Panel\\Modals\\ModalButton",
            "pressedFrame": 1,
            "disabledFrame": 2,
            "hoveredFrame": 3,
            "textString": "RESET",
            "pointSize": 36,
            "textColor": "$FontColorWhite",
            "sound": "cursor_select",
            "navigation": {
              "up": { "name": "PresetsBtn" },
              "down": { "name": "PresetsBtn" },
              "left": { "name": "CancelBtn" },
              "right": { "name": "CancelBtn" }
            }
          }
        },
        {
          "type": "ButtonWidget",
          "name": "CancelBtn",
          "fields": {
            "rect": { "x": 426, "y": 300, "scale": 0.62 },
            "filename": "Panel\\Modals\\ModalButton",
            "pressedFrame": 1,
            "disabledFrame": 2,
            "hoveredFrame": 3,
            "textString": "CANCEL",
            "pointSize": 36,
            "textColor": "$FontColorWhite",
            "sound": "cursor_select",
            "navigation": {
              "up": { "name": "SaveBtn" },
              "down": { "name": "SaveBtn" },
              "left": { "name": "ResetBtn" },
              "right": { "name": "ResetBtn" }
            }
          }
        }
      ]
    }
  ]
})json";

// ---------------------------------------------------------------------------
// Widget Helpers (UI thread)
// ---------------------------------------------------------------------------
bool readWidgetText(D2RL::Widgets::WidgetHandle h, std::string& out) {
	out.clear();
	if (!g_widgets || !g_widgets->getText || h == D2RL::Widgets::InvalidHandle) return false;
	char buf[256] = {};
	uint32_t req = 0;
	auto r = g_widgets->getText(g_ctx, h, buf, sizeof(buf), &req);
	if (r == D2RL::Widgets::Result::Success) {
		out = buf;
		return true;
	}
	return false;
}

bool readInputText(D2RL::Widgets::WidgetHandle h, std::string& out) {
	out.clear();
	if (!g_widgets || !g_widgets->getInputText || h == D2RL::Widgets::InvalidHandle) return false;
	char buf[256] = {};
	uint32_t req = 0;
	auto r = g_widgets->getInputText(g_ctx, h, buf, sizeof(buf), &req);
	if (r == D2RL::Widgets::Result::Success) {
		out = buf;
		return true;
	}
	return false;
}

bool parsePageSlashText(const std::string& text, int& outCur1Based, int& outTotal) {
	size_t slash = text.find('/');
	if (slash == std::string::npos) return false;

	// Scan backwards from slash for digits
	size_t p = slash;
	while (p > 0 && std::isspace(static_cast<unsigned char>(text[p - 1]))) --p;
	size_t endA = p;
	while (p > 0 && std::isdigit(static_cast<unsigned char>(text[p - 1]))) --p;
	if (p == endA) return false;
	int cur = std::atoi(text.substr(p, endA - p).c_str());

	// Scan forwards from slash for digits
	size_t q = slash + 1;
	while (q < text.size() && std::isspace(static_cast<unsigned char>(text[q]))) ++q;
	size_t startB = q;
	while (q < text.size() && std::isdigit(static_cast<unsigned char>(text[q]))) ++q;
	if (q == startB) return false;
	int total = std::atoi(text.substr(startB, q - startB).c_str());

	if (cur >= 1 && total >= 1 && cur <= total) {
		outCur1Based = cur;
		outTotal     = total;
		return true;
	}
	return false;
}

struct StashScanCtx {
	D2RL::Widgets::WidgetHandle pageTextHandle = D2RL::Widgets::InvalidHandle;
	D2RL::Widgets::WidgetHandle pageNavHandle  = D2RL::Widgets::InvalidHandle;
	D2RL::Widgets::WidgetHandle gridHandle     = D2RL::Widgets::InvalidHandle;
	D2RL::Widgets::WidgetHandle bgHandle       = D2RL::Widgets::InvalidHandle;
	D2RL::Widgets::WidgetHandle leftBtnHandle  = D2RL::Widgets::InvalidHandle;
	D2RL::Widgets::WidgetHandle rightBtnHandle = D2RL::Widgets::InvalidHandle;
	int parsedCur1Based = 0;
	int parsedTotal     = 0;
};

void scanStashChildrenRecursive(D2RL::Widgets::WidgetHandle parent, StashScanCtx& scan, int depth) {
	if (depth > 8 || !g_widgets || !g_widgets->forEachChildWidget) return;

	struct WalkData {
		StashScanCtx* scan;
		int           depth;
	} walk { &scan, depth };

	auto cb = [](const D2RL::PluginContext*, const D2RL::Widgets::WidgetInfo* info, void* ud) noexcept -> D2RL::Widgets::Visit {
		auto* wd = static_cast<WalkData*>(ud);
		if (!info || info->widget == D2RL::Widgets::InvalidHandle) {
			return D2RL::Widgets::Visit::Continue;
		}
		std::string name(info->name);
		std::string type(info->typeName);

		if (wd->scan->bgHandle == D2RL::Widgets::InvalidHandle && wd->depth == 0 && name == "background") {
			wd->scan->bgHandle = info->widget;
		}
		if (wd->scan->pageNavHandle == D2RL::Widgets::InvalidHandle && name == "StashNavigation") {
			wd->scan->pageNavHandle = info->widget;
		}

		// Check for stash inventory grid
		if (wd->scan->gridHandle == D2RL::Widgets::InvalidHandle) {
			if (type == "InventoryGridWidget" || name == "grid") {
				D2RL::Widgets::State st {};
				if (g_widgets->getWidgetState(g_ctx, info->widget, &st) == D2RL::Widgets::Result::Success && st.visible) {
					wd->scan->gridHandle = info->widget;
				}
			}
		}

		// Check for "PAGE X / XX" text box (by known native name or any widget whose text has X / Y)
		if (wd->scan->pageTextHandle == D2RL::Widgets::InvalidHandle) {
			std::string txt;
			const bool hasText = readWidgetText(info->widget, txt) && !txt.empty();
			int cur1 = 0, tot = 0;
			if (hasText && parsePageSlashText(txt, cur1, tot)) {
				wd->scan->pageTextHandle  = info->widget;
				wd->scan->parsedCur1Based = cur1;
				wd->scan->parsedTotal     = tot;
			} else if (name == "CurrentSharedStashText") {
				wd->scan->pageTextHandle = info->widget;
			}
		}

		// Check for prev/next page buttons (ButtonWidget in KB+M, ButtonLegendWidget in Gamepad UI)
		std::string lowerName = name;
		std::transform(lowerName.begin(), lowerName.end(), lowerName.begin(),
		               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		if (name == "StashLeftArrow") {
			wd->scan->leftBtnHandle = info->widget;
		} else if (name == "StashRightArrow") {
			wd->scan->rightBtnHandle = info->widget;
		} else if (type == "ButtonWidget" || type == "ButtonLegendWidget") {
			if (lowerName.find("sharedstash") != std::string::npos || lowerName.find("page") != std::string::npos) {
				if (lowerName.find("left") != std::string::npos || lowerName.find("prev") != std::string::npos) {
					wd->scan->leftBtnHandle = info->widget;
				} else if (lowerName.find("right") != std::string::npos || lowerName.find("next") != std::string::npos) {
					wd->scan->rightBtnHandle = info->widget;
				}
			}
		}

		scanStashChildrenRecursive(info->widget, *wd->scan, wd->depth + 1);
		return D2RL::Widgets::Visit::Continue;
	};

	uint32_t visited = 0;
	g_widgets->forEachChildWidget(g_ctx, parent, cb, &walk, &visited);
}

D2RL::Widgets::WidgetHandle findActiveStashPanel() {
	D2RL::Widgets::WidgetHandle h = D2RL::Widgets::InvalidHandle;
	const char* candidates[] = { "BankExpansionLayout", "BankOriginalLayout" };
	for (const char* name : candidates) {
		if (g_widgets->findPanel(g_ctx, name, &h) == D2RL::Widgets::Result::Success) {
			D2RL::Widgets::State st {};
			if (g_widgets->getWidgetState(g_ctx, h, &st) == D2RL::Widgets::Result::Success && st.visible) {
				return h;
			}
			g_widgets->releaseHandle(g_ctx, h);
			h = D2RL::Widgets::InvalidHandle;
		}
	}
	// Fallback: search all root panels for any visible panel containing "Bank" or "Stash"
	struct RootFind {
		D2RL::Widgets::WidgetHandle found = D2RL::Widgets::InvalidHandle;
	} rf;
	auto cb = [](const D2RL::PluginContext*, const D2RL::Widgets::WidgetInfo* info, void* ud) noexcept -> D2RL::Widgets::Visit {
		auto* r = static_cast<RootFind*>(ud);
		if (!info || info->widget == D2RL::Widgets::InvalidHandle) return D2RL::Widgets::Visit::Continue;
		std::string name(info->name);
		if (name.find("Bank") != std::string::npos || name.find("Stash") != std::string::npos) {
			D2RL::Widgets::State st {};
			if (g_widgets->getWidgetState(g_ctx, info->widget, &st) == D2RL::Widgets::Result::Success && st.visible) {
				r->found = info->widget;
				char buf[192];
				std::snprintf(buf, sizeof(buf), "Discovered visible stash panel: '%s' (%s)", info->name, info->typeName);
				logInfo(buf);
				return D2RL::Widgets::Visit::Stop;
			}
		}
		return D2RL::Widgets::Visit::Continue;
	};
	uint32_t count = 0;
	g_widgets->forEachChildWidget(g_ctx, D2RL::Widgets::InvalidHandle, cb, &rf, &count);
	return rf.found;
}

bool refreshStashGeometry() {
	g_pageTriggerUiBox = {};
	g_pageBarUiBox     = {};
	g_stashGridUiBox   = {};

	if (!g_widgets || !g_widgets->findPanel || !g_widgets->getWidgetLayoutRect) return false;

	D2RL::Widgets::WidgetHandle bankPanel = findActiveStashPanel();
	if (bankPanel == D2RL::Widgets::InvalidHandle) {
		logWarn("refreshStashGeometry: no visible Bank/Stash panel found.");
		return false;
	}

	StashScanCtx scan;
	scanStashChildrenRecursive(bankPanel, scan, 0);

	if (scan.parsedTotal >= 1) {
		g_totalPages = scan.parsedTotal;
	} else if (g_totalPages <= 0) {
		int extra = StashTabStorage::readAddSharedTabsFromToml(g_d2rlTomlPath);
		if (extra >= 0) {
			g_totalPages = (g_isExpansion ? 5 : 3) + extra;
		}
	}

	g_bankBgUiBox = {};
	if (scan.bgHandle != D2RL::Widgets::InvalidHandle) {
		D2RL::Widgets::LayoutRect br {};
		br.structSize = D2RL::Widgets::LayoutRectSize;
		if (g_widgets->getWidgetLayoutRect(g_ctx, scan.bgHandle, &br) == D2RL::Widgets::Result::Success && br.scale > 0.001f) {
			g_bankBgUiBox = { br.x, br.y, br.width, br.height, true };
			g_bankUiScale = br.scale;
		}
	}

	if (scan.gridHandle != D2RL::Widgets::InvalidHandle) {
		D2RL::Widgets::LayoutRect gr {};
		gr.structSize = D2RL::Widgets::LayoutRectSize;
		if (g_widgets->getWidgetLayoutRect(g_ctx, scan.gridHandle, &gr) == D2RL::Widgets::Result::Success && gr.width > 10.0f) {
			g_stashGridUiBox = { gr.x, gr.y, gr.width, gr.height, true };
			if (!g_bankBgUiBox.valid && gr.scale > 0.001f) g_bankUiScale = gr.scale;
		}
	}

	if (scan.pageNavHandle != D2RL::Widgets::InvalidHandle) {
		D2RL::Widgets::LayoutRect nr {};
		nr.structSize = D2RL::Widgets::LayoutRectSize;
		if (g_widgets->getWidgetLayoutRect(g_ctx, scan.pageNavHandle, &nr) == D2RL::Widgets::Result::Success && nr.width > 10.0f) {
			g_pageBarUiBox = { nr.x, nr.y, nr.width, nr.height, true };
		}
	}

	if (scan.pageTextHandle != D2RL::Widgets::InvalidHandle) {
		D2RL::Widgets::LayoutRect pr {};
		pr.structSize = D2RL::Widgets::LayoutRectSize;
		if (g_widgets->getWidgetLayoutRect(g_ctx, scan.pageTextHandle, &pr) == D2RL::Widgets::Result::Success && pr.width > 5.0f) {
			g_pageTriggerUiBox = { pr.x, pr.y - 4.0f, pr.width, pr.height + 8.0f, true };
			if (!g_pageBarUiBox.valid) {
				g_pageBarUiBox = g_pageTriggerUiBox;
			}

			if (scan.leftBtnHandle != D2RL::Widgets::InvalidHandle && scan.rightBtnHandle != D2RL::Widgets::InvalidHandle) {
				D2RL::Widgets::LayoutRect lr {}, rr {};
				lr.structSize = D2RL::Widgets::LayoutRectSize;
				rr.structSize = D2RL::Widgets::LayoutRectSize;
				if (g_widgets->getWidgetLayoutRect(g_ctx, scan.leftBtnHandle, &lr) == D2RL::Widgets::Result::Success &&
				    g_widgets->getWidgetLayoutRect(g_ctx, scan.rightBtnHandle, &rr) == D2RL::Widgets::Result::Success) {
					float topEdge = std::min({ lr.y, rr.y, pr.y });
					float botEdge = std::max({ lr.y + lr.height, rr.y + rr.height, pr.y + pr.height });
					float trigL = lr.x + lr.width + 2.0f;
					float trigR = rr.x - 2.0f;
					if (trigR > trigL + 20.0f) {
						g_pageTriggerUiBox = { trigL, topEdge, trigR - trigL, botEdge - topEdge, true };
					}
				}
			}
		}
	}

	if (g_widgets->releaseHandle) {
		if (scan.pageTextHandle != D2RL::Widgets::InvalidHandle) g_widgets->releaseHandle(g_ctx, scan.pageTextHandle);
		if (scan.pageNavHandle != D2RL::Widgets::InvalidHandle)  g_widgets->releaseHandle(g_ctx, scan.pageNavHandle);
		if (scan.gridHandle != D2RL::Widgets::InvalidHandle)     g_widgets->releaseHandle(g_ctx, scan.gridHandle);
		if (scan.bgHandle != D2RL::Widgets::InvalidHandle)       g_widgets->releaseHandle(g_ctx, scan.bgHandle);
		if (scan.leftBtnHandle != D2RL::Widgets::InvalidHandle)  g_widgets->releaseHandle(g_ctx, scan.leftBtnHandle);
		if (scan.rightBtnHandle != D2RL::Widgets::InvalidHandle) g_widgets->releaseHandle(g_ctx, scan.rightBtnHandle);
		g_widgets->releaseHandle(g_ctx, bankPanel);
	}

	char dbg[320];
	std::snprintf(dbg, sizeof(dbg),
	              "refreshStashGeometry: ctrl=%d valid=%d totalPages=%d trigger=(%.1f,%.1f %.1fx%.1f) grid=(%.1f,%.1f %.1fx%.1f)",
	              g_controllerMode ? 1 : 0, g_pageTriggerUiBox.valid ? 1 : 0, g_totalPages,
	              g_pageTriggerUiBox.x, g_pageTriggerUiBox.y, g_pageTriggerUiBox.w, g_pageTriggerUiBox.h,
	              g_stashGridUiBox.x, g_stashGridUiBox.y, g_stashGridUiBox.w, g_stashGridUiBox.h);
	logInfo(dbg);

	return g_pageTriggerUiBox.valid;
}

// ---------------------------------------------------------------------------
// Tooltip Synchronization (UI thread -> Render thread snapshot)
// ---------------------------------------------------------------------------
void updateHoverTooltip() {
	TooltipSnapshot snap;
	if (g_stashOpen && g_onSharedStash && !g_dropdownOpen && !g_modalOpen && g_hoveringPageTrigger && g_pageTriggerUiBox.valid) {
		std::string custom = getCustomName(g_currentPage);
		if (!custom.empty() && g_widgets && g_widgets->uiToOverlayPoint) {
			D2RL::Widgets::Point uiPt {
				g_pageTriggerUiBox.x + g_pageTriggerUiBox.w * 0.5f,
				g_pageTriggerUiBox.y
			};
			D2RL::Widgets::Point ovPt {};
			if (g_widgets->uiToOverlayPoint(g_ctx, &uiPt, &ovPt) == D2RL::Widgets::Result::Success) {
				snap.visible        = true;
				snap.anchorOverlayX = ovPt.x;
				snap.anchorOverlayY = ovPt.y;
				snap.text           = custom;
			}
		}
	}
	std::lock_guard<std::mutex> lock(g_tooltipMutex);
	g_tooltip = std::move(snap);
}

// ---------------------------------------------------------------------------
// Dropdown Panel Rendering & Layout Sync (UI thread)
// ---------------------------------------------------------------------------
void closeRenameModal();

void restoreControllerLegend() {
	if (!g_legendShifted || !g_widgets) return;
	g_legendShifted = false;
	D2RL::Widgets::WidgetHandle overlayH = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findPanel(g_ctx, "ControllerOverlay", &overlayH) != D2RL::Widgets::Result::Success) return;
	D2RL::Widgets::WidgetHandle anchorH = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findWidget(g_ctx, overlayH, "Anchor", &anchorH) == D2RL::Widgets::Result::Success) {
		D2RL::Widgets::WidgetHandle legendH = D2RL::Widgets::InvalidHandle;
		if (g_widgets->findWidget(g_ctx, anchorH, "Legend", &legendH) == D2RL::Widgets::Result::Success) {
			D2RL::Widgets::Rect lr {};
			if (g_widgets->getWidgetRect(g_ctx, legendH, &lr) == D2RL::Widgets::Result::Success &&
			    lr.x == g_legendShiftedX) {
				lr.x = g_legendOrigX;
				g_widgets->setWidgetRect(g_ctx, legendH, &lr);
			}
			g_widgets->releaseHandle(g_ctx, legendH);
		}
		g_widgets->releaseHandle(g_ctx, anchorH);
	}
	g_widgets->releaseHandle(g_ctx, overlayH);
}

void syncCtrlHintPanel() {
	if (!g_panels || !g_widgets || g_ctrlHintPanelHandle == D2RL::Panels::InvalidHandle) return;
	const bool wantOpen = g_stashOpen && g_onSharedStash && g_controllerMode && !g_modalOpen;

	bool actuallyOpen = g_ctrlHintOpen;
	if (g_panels->getPanelInfo) {
		D2RL::Panels::PanelInfo pi {};
		pi.structSize = D2RL::Panels::PanelInfoSize;
		if (g_panels->getPanelInfo(g_ctx, g_ctrlHintPanelHandle, &pi) == D2RL::Panels::Result::Success) {
			actuallyOpen = (pi.presentationState == D2RL::Panels::PresentationState::Open);
		}
	}

	if (!wantOpen) {
		restoreControllerLegend();
		if (actuallyOpen || g_ctrlHintOpen) {
			g_ctrlHintOpen = false;
			if (g_panels->closePanel) {
				g_panels->closePanel(g_ctx, g_ctrlHintPanelHandle);
			}
		}
		return;
	}
	if (!actuallyOpen) {
		g_ctrlHintOpen = true;
		g_panels->openPanel(g_ctx, g_ctrlHintPanelHandle);
	}

	D2RL::Widgets::WidgetHandle overlayH = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findPanel(g_ctx, "ControllerOverlay", &overlayH) != D2RL::Widgets::Result::Success) return;
	D2RL::Widgets::WidgetHandle anchorH = D2RL::Widgets::InvalidHandle;
	D2RL::Widgets::WidgetHandle legendH = D2RL::Widgets::InvalidHandle;
	bool foundLegend = false;
	if (g_widgets->findWidget(g_ctx, overlayH, "Anchor", &anchorH) == D2RL::Widgets::Result::Success) {
		if (g_widgets->findWidget(g_ctx, anchorH, "Legend", &legendH) == D2RL::Widgets::Result::Success) {
			foundLegend = true;
		}
		g_widgets->releaseHandle(g_ctx, anchorH);
	}
	g_widgets->releaseHandle(g_ctx, overlayH);
	if (!foundLegend) return;

	D2RL::Widgets::Rect legendLocal {};
	D2RL::Widgets::ScreenRect legendScreen {};
	const bool gotLocal  = (g_widgets->getWidgetRect(g_ctx, legendH, &legendLocal) == D2RL::Widgets::Result::Success);
	const bool gotScreen = (g_widgets->getWidgetScreenRect &&
	                        g_widgets->getWidgetScreenRect(g_ctx, legendH, &legendScreen) == D2RL::Widgets::Result::Success);

	if (!gotLocal || !gotScreen) {
		g_widgets->releaseHandle(g_ctx, legendH);
		return;
	}

	// Shift native Legend right by halfWidth to keep the combined bottom bar centered with zero vibration
	const int32_t promptHalfW = g_dropdownOpen ? 165 : 195;
	constexpr int32_t kPromptGap = 20;
	if (!g_legendShifted || legendLocal.x != g_legendShiftedX) {
		g_legendOrigX = legendLocal.x;
	}
	g_legendShiftedX = g_legendOrigX + promptHalfW;
	g_legendShifted  = true;
	if (legendLocal.x != g_legendShiftedX) {
		D2RL::Widgets::Rect shifted = legendLocal;
		shifted.x = g_legendShiftedX;
		g_widgets->setWidgetRect(g_ctx, legendH, &shifted);
	}
	g_widgets->releaseHandle(g_ctx, legendH);

	D2RL::Widgets::WidgetHandle panelH = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findPanel(g_ctx, kCtrlHintFullName, &panelH) != D2RL::Widgets::Result::Success) {
		return;
	}

	float panelOriginX = g_bankBgUiBox.valid ? g_bankBgUiBox.x : 0.0f;
	float panelOriginY = g_bankBgUiBox.valid ? g_bankBgUiBox.y : 0.0f;
	float panelScale   = (g_bankUiScale > 0.001f) ? g_bankUiScale : 0.6666667f;
	if (g_widgets->getWidgetLayoutRect) {
		D2RL::Widgets::WidgetHandle probeH = D2RL::Widgets::InvalidHandle;
		if (g_widgets->findWidget(g_ctx, panelH, "OriginProbe", &probeH) == D2RL::Widgets::Result::Success) {
			D2RL::Widgets::LayoutRect pr {};
			pr.structSize = D2RL::Widgets::LayoutRectSize;
			if (g_widgets->getWidgetLayoutRect(g_ctx, probeH, &pr) == D2RL::Widgets::Result::Success && pr.scale > 0.001f) {
				panelOriginX = pr.x;
				panelOriginY = pr.y;
				panelScale   = pr.scale;
			}
			g_widgets->releaseHandle(g_ctx, probeH);
		}
	}

	const float invScale      = 1.0f / panelScale;
	const float shiftedScrX   = legendScreen.x + static_cast<float>(g_legendShiftedX - legendLocal.x) * panelScale;
	constexpr int32_t kHintW  = 900;
	constexpr int32_t kHintH  = 103;
	const int32_t localRightX = static_cast<int32_t>(std::lround((shiftedScrX - panelOriginX) * invScale)) - kPromptGap;
	const int32_t localX      = localRightX - kHintW;
	const int32_t localY      = static_cast<int32_t>(std::lround((legendScreen.y - panelOriginY) * invScale));

	D2RL::Widgets::WidgetHandle textH = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findWidget(g_ctx, panelH, "CtrlHintText", &textH) == D2RL::Widgets::Result::Success) {
		D2RL::Widgets::Rect r { localX, localY, kHintW, kHintH };
		g_widgets->setWidgetRect(g_ctx, textH, &r);

		std::string selGlyph = "Select ";
		if (D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceGetGlyphTextFieldEnd) && g_widgets->getGlyphText) {
			char selBuf[128] = {};
			uint32_t req1 = 0;
			if (g_widgets->getGlyphText(g_ctx, D2RL::Input::ControllerButton::Select, selBuf, sizeof(selBuf), &req1) == D2RL::Widgets::Result::Success && selBuf[0] != '\0') {
				selGlyph = selBuf;
			}
		}
		std::string label = g_dropdownOpen
			? (selGlyph + "Hold to Rename")
			: (selGlyph + "Open Tab Dropdown");
		g_widgets->setText(g_ctx, textH, label.c_str());
		g_widgets->releaseHandle(g_ctx, textH);
	}

	g_widgets->releaseHandle(g_ctx, panelH);
}

void closeDropdown() {
	if (!g_dropdownOpen) return;
	if (g_modalOpen) closeRenameModal();
	g_dropdownOpen     = false;
	g_hoveredRow       = -1;
	g_draggingThumb    = false;
	g_selectHoldActive = false;
	g_selectHoldFired  = false;
	g_dropBoxUi        = {};
	if (g_panels && g_panels->closePanel && g_dropdownPanelHandle != D2RL::Panels::InvalidHandle) {
		g_panels->closePanel(g_ctx, g_dropdownPanelHandle);
	}
	updateHoverTooltip();
}

void syncDropdownWidgets() {
	if (!g_dropdownOpen || !g_widgets) return;

	D2RL::Widgets::WidgetHandle panelH = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findPanel(g_ctx, kDropdownFullName, &panelH) != D2RL::Widgets::Result::Success) {
		return;
	}

	// Read exact (0,0) screen-space origin and scale of DropdownPanel via OriginProbe child
	float panelOriginX = g_bankBgUiBox.valid ? g_bankBgUiBox.x : 0.0f;
	float panelOriginY = g_bankBgUiBox.valid ? g_bankBgUiBox.y : 0.0f;
	float panelScale   = (g_bankUiScale > 0.001f) ? g_bankUiScale : 0.6666667f;
	{
		D2RL::Widgets::WidgetHandle probeH = D2RL::Widgets::InvalidHandle;
		if (g_widgets->findWidget(g_ctx, panelH, "OriginProbe", &probeH) == D2RL::Widgets::Result::Success) {
			D2RL::Widgets::LayoutRect pr {};
			pr.structSize = D2RL::Widgets::LayoutRectSize;
			if (g_widgets->getWidgetLayoutRect(g_ctx, probeH, &pr) == D2RL::Widgets::Result::Success && pr.scale > 0.001f) {
				panelOriginX = pr.x;
				panelOriginY = pr.y;
				panelScale   = pr.scale;
			}
			g_widgets->releaseHandle(g_ctx, probeH);
		}
	}
	const float panelWidthUi = g_bankBgUiBox.valid ? g_bankBgUiBox.w : (1162.0f * panelScale);
	const float invScale     = 1.0f / panelScale;
	const int   total = std::max(1, g_totalPages);
	g_visibleRows      = std::min(total, kMaxVisibleRows);
	g_scrollbarVisible = (total > g_visibleRows);
	const int maxScroll = std::max(0, total - g_visibleRows);
	g_scrollOffset     = std::clamp(g_scrollOffset, 0, maxScroll);

	const int32_t boxW = kDropWidth;
	const int32_t boxH = kDropHeight;

	// Center horizontally over PAGE X / XX bar, bottom right above PAGE X / XX (fits right under GEMS tab)
	int32_t localX = 322;
	int32_t localY = 220;
	if (g_pageBarUiBox.valid) {
		float centerUiX = g_pageBarUiBox.x + g_pageBarUiBox.w * 0.5f;
		float bottomUiY = g_pageBarUiBox.y - 6.0f;
		localX = static_cast<int32_t>(std::lround((centerUiX - panelOriginX) * invScale)) - boxW / 2;
		localY = static_cast<int32_t>(std::lround((bottomUiY - panelOriginY) * invScale)) - boxH;
		// Clamp top so it stays right below the top tab bar (GEMS)
		if (g_stashGridUiBox.valid) {
			int32_t minTopY = static_cast<int32_t>(std::lround((g_stashGridUiBox.y - panelOriginY) * invScale)) + 2;
			if (localY < minTopY) localY = minTopY;
		}
		if (g_bankBgUiBox.valid) {
			int32_t minX = static_cast<int32_t>(std::lround((g_bankBgUiBox.x - panelOriginX) * invScale)) + 20;
			int32_t maxX = static_cast<int32_t>(std::lround((g_bankBgUiBox.x + g_bankBgUiBox.w - panelOriginX) * invScale)) - boxW - 20;
			if (maxX > minX) {
				localX = std::clamp(localX, minX, maxX);
			}
		} else {
			const int32_t panelLocalW = static_cast<int32_t>(std::lround(panelWidthUi * invScale));
			localX = std::clamp(localX, 20, std::max(20, panelLocalW - boxW - 20));
		}
	}

	auto toUiBox = [&](int32_t rx, int32_t ry, int32_t rw, int32_t rh) -> UiBox {
		return UiBox {
			panelOriginX + static_cast<float>(localX + rx) * panelScale,
			panelOriginY + static_cast<float>(localY + ry) * panelScale,
			static_cast<float>(rw) * panelScale,
			static_cast<float>(rh) * panelScale,
			true
		};
	};

	g_dropBoxUi = toUiBox(0, 0, boxW, boxH);

	auto setRectByName = [&](D2RL::Widgets::WidgetHandle parent, const char* name, int32_t x, int32_t y, int32_t w, int32_t h) {
		D2RL::Widgets::WidgetHandle wh = D2RL::Widgets::InvalidHandle;
		if (g_widgets->findWidget(g_ctx, parent, name, &wh) == D2RL::Widgets::Result::Success) {
			D2RL::Widgets::Rect r { x, y, w, h };
			g_widgets->setWidgetRect(g_ctx, wh, &r);
			g_widgets->releaseHandle(g_ctx, wh);
		}
	};
	auto setVisByName = [&](D2RL::Widgets::WidgetHandle parent, const char* name, bool vis) {
		D2RL::Widgets::WidgetHandle wh = D2RL::Widgets::InvalidHandle;
		if (g_widgets->findWidget(g_ctx, parent, name, &wh) == D2RL::Widgets::Result::Success) {
			g_widgets->setWidgetVisible(g_ctx, wh, vis);
			g_widgets->releaseHandle(g_ctx, wh);
		}
	};

	D2RL::Widgets::WidgetHandle dropBoxH = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findWidget(g_ctx, panelH, "DropBox", &dropBoxH) != D2RL::Widgets::Result::Success) {
		g_widgets->releaseHandle(g_ctx, panelH);
		return;
	}

	D2RL::Widgets::Rect boxRect { localX, localY, boxW, boxH };
	g_widgets->setWidgetRect(g_ctx, dropBoxH, &boxRect);

	for (int i = 0; i < kMaxVisibleRows; ++i) {
		char nPlt[32], nCat[32], nAct[32], nBar[32], nHov[32], nTxtN[32], nTxtA[32];
		std::snprintf(nPlt,  sizeof(nPlt),  "RowPlate%d", i);
		std::snprintf(nCat,  sizeof(nCat),  "RowCatchlight%d", i);
		std::snprintf(nAct,  sizeof(nAct),  "RowActive%d", i);
		std::snprintf(nBar,  sizeof(nBar),  "RowActiveBar%d", i);
		std::snprintf(nHov,  sizeof(nHov),  "RowHover%d", i);
		std::snprintf(nTxtN, sizeof(nTxtN), "RowTextNorm%d", i);
		std::snprintf(nTxtA, sizeof(nTxtA), "RowTextActive%d", i);

		if (i < g_visibleRows) {
			const int pageIdx  = g_scrollOffset + i;
			const bool isAct   = (pageIdx == g_currentPage);
			const bool isHov   = (i == g_hoveredRow);
			const int32_t ry   = kRowStartY + i * kRowStride;
			const std::string label = formatRowLabel(pageIdx);

			g_rowUiBoxes[i] = toUiBox(kRowStartX, ry, kRowWidth, kRowBarH);

			setVisByName(dropBoxH, nPlt,  true);
			setVisByName(dropBoxH, nCat,  true);
			setVisByName(dropBoxH, nAct,  isAct);
			setVisByName(dropBoxH, nBar,  isAct);
			setVisByName(dropBoxH, nHov,  isHov);
			setVisByName(dropBoxH, nTxtN, !isAct);
			setVisByName(dropBoxH, nTxtA, isAct);

			D2RL::Widgets::WidgetHandle th = D2RL::Widgets::InvalidHandle;
			if (g_widgets->findWidget(g_ctx, dropBoxH, isAct ? nTxtA : nTxtN, &th) == D2RL::Widgets::Result::Success) {
				g_widgets->setText(g_ctx, th, label.c_str());
				g_widgets->releaseHandle(g_ctx, th);
			}
		} else {
			g_rowUiBoxes[i] = {};
			setVisByName(dropBoxH, nPlt,  false);
			setVisByName(dropBoxH, nCat,  false);
			setVisByName(dropBoxH, nAct,  false);
			setVisByName(dropBoxH, nBar,  false);
			setVisByName(dropBoxH, nHov,  false);
			setVisByName(dropBoxH, nTxtN, false);
			setVisByName(dropBoxH, nTxtA, false);
		}
	}

	// Real Blizzard gold thumb gliding inside the baked-in Advanced Stats scrollbar channel
	if (g_scrollbarVisible) {
		const int32_t trackH   = kScrollTrackBot - kScrollTrackTop;
		const int32_t travel   = std::max(0, trackH - kScrollThumbH);
		const float scrollFrac = (maxScroll > 0) ? (static_cast<float>(g_scrollOffset) / static_cast<float>(maxScroll)) : 0.0f;
		const int32_t thumbY   = kScrollTrackTop + static_cast<int32_t>(std::lround(static_cast<float>(travel) * scrollFrac));

		setRectByName(dropBoxH, "ScrollThumb", kScrollTrackX, thumbY, kScrollThumbW, kScrollThumbH);
		setVisByName(dropBoxH, "ScrollThumb", true);

		g_scrollTrackUi = toUiBox(kScrollTrackX - 4, kScrollTrackTop, kScrollThumbW + 8, trackH);
		g_scrollThumbUi = toUiBox(kScrollTrackX - 4, thumbY - 4, kScrollThumbW + 8, kScrollThumbH + 8);
	} else {
		setVisByName(dropBoxH, "ScrollThumb", false);
		g_scrollTrackUi = g_scrollThumbUi = {};
	}

	g_widgets->releaseHandle(g_ctx, dropBoxH);
	g_widgets->releaseHandle(g_ctx, panelH);
}

void scheduleDropdownSync(int retriesLeft = 8) {
	if (!g_threads || !g_threads->runOnUiThread) return;
	struct Retry { int left; };
	auto* st = new Retry { retriesLeft };
	g_threads->runOnUiThread(g_ctx, [](const D2RL::PluginContext*, void* ud) noexcept {
		auto* r = static_cast<Retry*>(ud);
		int left = r->left;
		delete r;
		if (!g_dropdownOpen) return;
		D2RL::Widgets::WidgetHandle ph = D2RL::Widgets::InvalidHandle;
		if (g_widgets && g_widgets->findPanel(g_ctx, kDropdownFullName, &ph) == D2RL::Widgets::Result::Success) {
			g_widgets->releaseHandle(g_ctx, ph);
			syncDropdownWidgets();
		} else if (left > 0) {
			scheduleDropdownSync(left - 1);
		}
	}, st);
}

void openDropdown() {
	if (!g_stashOpen || !g_onSharedStash || !g_panels || g_dropdownPanelHandle == D2RL::Panels::InvalidHandle) return;
	refreshSessionMode();
	refreshStashGeometry();
	if (g_totalPages <= 0) g_totalPages = 1;

	g_dropdownOpen  = true;
	g_hoveredRow    = -1;
	g_draggingThumb = false;

	// Auto-scroll so the currently active page is centered / visible
	const int approxVisible = std::min(g_totalPages, kMaxVisibleRows);
	const int maxScroll     = std::max(0, g_totalPages - approxVisible);
	g_scrollOffset = std::clamp(g_currentPage - approxVisible / 2, 0, maxScroll);
	if (g_controllerMode) {
		g_hoveredRow = std::clamp(g_currentPage - g_scrollOffset, 0, std::max(0, approxVisible - 1));
	}

	auto openRes = g_panels->openPanel(g_ctx, g_dropdownPanelHandle);
	char dbg[160];
	std::snprintf(dbg, sizeof(dbg), "openDropdown: openPanel res=%u totalPages=%d curPage=%d",
	              static_cast<unsigned>(openRes), g_totalPages, g_currentPage);
	logInfo(dbg);
	syncDropdownWidgets();
	scheduleDropdownSync(6);
	updateHoverTooltip();
}

// ---------------------------------------------------------------------------
// Rename Modal (UI thread)
// ---------------------------------------------------------------------------
void bindAndPopulateRenameModal(int retriesLeft) {
	if (!g_modalOpen || !g_widgets) return;

	D2RL::Widgets::WidgetHandle modalH = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findPanel(g_ctx, kModalFullName, &modalH) != D2RL::Widgets::Result::Success) {
		if (retriesLeft > 0 && g_threads && g_threads->runOnUiThread) {
			struct Retry { int left; };
			auto* st = new Retry { retriesLeft - 1 };
			g_threads->runOnUiThread(g_ctx, [](const D2RL::PluginContext*, void* ud) noexcept {
				auto* r = static_cast<Retry*>(ud);
				int next = r->left;
				delete r;
				bindAndPopulateRenameModal(next);
			}, st);
		}
		return;
	}

	D2RL::Widgets::WidgetHandle titleH = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findWidget(g_ctx, modalH, "ModalTitle", &titleH) == D2RL::Widgets::Result::Success) {
		std::string title = "RENAME SHARED TAB #" + std::to_string(g_renamePageIndex + 1);
		g_widgets->setText(g_ctx, titleH, title.c_str());
		g_widgets->releaseHandle(g_ctx, titleH);
	}

	auto bindBtn = [&](const char* name, const char* cmd) {
		D2RL::Widgets::WidgetHandle bh = D2RL::Widgets::InvalidHandle;
		if (g_widgets->findWidget(g_ctx, modalH, name, &bh) == D2RL::Widgets::Result::Success) {
			g_widgets->setWidgetEventMessage(g_ctx, bh, D2RL::Widgets::EventKind::Click, kEventTarget, cmd);
			g_widgets->releaseHandle(g_ctx, bh);
		}
	};
	bindBtn("PresetsBtn", "Presets");
	bindBtn("SaveBtn",    "Save");
	bindBtn("ResetBtn",   "Reset");
	bindBtn("CancelBtn",  "Cancel");

	D2RL::Widgets::WidgetHandle inputH = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findWidget(g_ctx, modalH, "NameInput", &inputH) == D2RL::Widgets::Result::Success) {
		g_widgets->setWidgetEventMessage(g_ctx, inputH, D2RL::Widgets::EventKind::InputReturn, kEventTarget, "Save");
		std::string cur = getCustomName(g_renamePageIndex);
		if (cur.empty()) {
			g_widgets->clearInputText(g_ctx, inputH);
		} else {
			g_widgets->setInputText(g_ctx, inputH, cur.c_str());
		}
		if (!g_controllerMode) {
			g_widgets->focusWidget(g_ctx, inputH);
		}
		g_widgets->releaseHandle(g_ctx, inputH);
	}
	if (g_controllerMode) {
		D2RL::Widgets::WidgetHandle presetsH = D2RL::Widgets::InvalidHandle;
		if (g_widgets->findWidget(g_ctx, modalH, "PresetsBtn", &presetsH) == D2RL::Widgets::Result::Success) {
			g_widgets->focusWidget(g_ctx, presetsH);
			g_widgets->releaseHandle(g_ctx, presetsH);
		}
	}

	g_widgets->releaseHandle(g_ctx, modalH);
}

std::string resolvePresetName(const char* baseName, int excludePage0Based) {
	auto existsOnOtherTab = [&](const std::string& candidate) -> bool {
		auto modeIt = g_tabNames.find(currentModeKey());
		if (modeIt == g_tabNames.end()) return false;
		for (const auto& [page1Based, existing] : modeIt->second) {
			if (page1Based == excludePage0Based + 1) continue;
			if (existing.size() == candidate.size()) {
				bool same = true;
				for (size_t i = 0; i < existing.size(); ++i) {
					if (std::tolower(static_cast<unsigned char>(existing[i])) !=
					    std::tolower(static_cast<unsigned char>(candidate[i]))) {
						same = false;
						break;
					}
				}
				if (same) return true;
			}
		}
		return false;
	};
	std::string base(baseName);
	if (!existsOnOtherTab(base)) return base;
	for (int n = 1; n <= 99; ++n) {
		std::string numbered = base + " " + std::to_string(n);
		if (!existsOnOtherTab(numbered)) return numbered;
	}
	return base;
}

void cycleRenamePreset() {
	if (!g_modalOpen || g_renamePageIndex < 0 || !g_widgets || g_presets.empty()) return;
	g_presetIndex = (g_presetIndex + 1) % static_cast<int>(g_presets.size());
	std::string name = resolvePresetName(g_presets[g_presetIndex].c_str(), g_renamePageIndex);

	D2RL::Widgets::WidgetHandle modalH = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findPanel(g_ctx, kModalFullName, &modalH) == D2RL::Widgets::Result::Success) {
		D2RL::Widgets::WidgetHandle inputH = D2RL::Widgets::InvalidHandle;
		if (g_widgets->findWidget(g_ctx, modalH, "NameInput", &inputH) == D2RL::Widgets::Result::Success) {
			g_widgets->setInputText(g_ctx, inputH, name.c_str());
			g_widgets->releaseHandle(g_ctx, inputH);
		}
		g_widgets->releaseHandle(g_ctx, modalH);
	}
}

void openRenameModal(int page0Based) {
	if (!g_panels || g_modalPanelHandle == D2RL::Panels::InvalidHandle) return;
	// Reload presets TOML so edits take effect immediately without restarting D2R
	if (!g_presetsTomlPath.empty()) {
		g_presets = StashTabStorage::loadOrCreatePresetsToml(g_presetsTomlPath, kMaxNameChars);
	}
	g_renamePageIndex         = page0Based;
	g_presetIndex             = -1;
	g_modalBtnIdx             = 0;
	g_modalOpen               = true;
	g_modalFocusPresetsFrames = g_controllerMode ? 4 : 0;
	g_panels->openPanel(g_ctx, g_modalPanelHandle);
	bindAndPopulateRenameModal(10);
	updateHoverTooltip();
}

void closeRenameModal() {
	if (!g_modalOpen) return;
	g_modalOpen       = false;
	g_renamePageIndex = -1;
	if (g_widgets && g_widgets->clearFocus) {
		g_widgets->clearFocus(g_ctx);
	}
	if (g_panels && g_panels->closePanel && g_modalPanelHandle != D2RL::Panels::InvalidHandle) {
		g_panels->closePanel(g_ctx, g_modalPanelHandle);
	}
	if (g_dropdownOpen) {
		syncDropdownWidgets();
	}
	updateHoverTooltip();
}

void commitRenameFromModal() {
	if (!g_modalOpen || g_renamePageIndex < 0 || !g_widgets) return;
	D2RL::Widgets::WidgetHandle modalH = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findPanel(g_ctx, kModalFullName, &modalH) == D2RL::Widgets::Result::Success) {
		D2RL::Widgets::WidgetHandle inputH = D2RL::Widgets::InvalidHandle;
		if (g_widgets->findWidget(g_ctx, modalH, "NameInput", &inputH) == D2RL::Widgets::Result::Success) {
			std::string text;
			readInputText(inputH, text);
			setCustomName(g_renamePageIndex, text);
			g_widgets->releaseHandle(g_ctx, inputH);
		}
		g_widgets->releaseHandle(g_ctx, modalH);
	}
	closeRenameModal();
}

// ---------------------------------------------------------------------------
// Multi-Step Shared Stash Page Jump (UI thread)
// ---------------------------------------------------------------------------
void stepPageJumpOnUiThread() {
	g_jumpQueued.store(false, std::memory_order_release);
	const int target = g_jumpTargetPage.load(std::memory_order_acquire);
	if (target < 0 || !g_stashOpen || !g_onSharedStash || !g_panels || !g_widgets) {
		g_jumpTargetPage.store(-1, std::memory_order_release);
		return;
	}

	D2RL::Panels::ContainerView view {};
	view.structSize = D2RL::Panels::ContainerViewSize;
	if (g_panels->getContainerView(g_ctx, &view) != D2RL::Panels::Result::Success ||
	    view.kind != D2RL::Panels::ContainerKind::SharedStash) {
		g_jumpTargetPage.store(-1, std::memory_order_release);
		return;
	}

	g_currentPage = static_cast<int>(view.page);
	if (g_currentPage == target || g_jumpSafetySteps <= 0) {
		g_jumpTargetPage.store(-1, std::memory_order_release);
		updateHoverTooltip();
		return;
	}

	const int stepsThisFrame = std::min(std::abs(target - g_currentPage), 12);
	const char* cmd = (target > g_currentPage) ? "SharedStashRight" : "SharedStashLeft";
	D2RL::Widgets::UiAction act {
		.structSize = D2RL::Widgets::UiActionSize,
		.flags      = 0,
		.target     = "BankPanelMessage",
		.command    = cmd,
		.text       = "",
	};

	for (int s = 0; s < stepsThisFrame && g_jumpSafetySteps > 0; ++s) {
		g_widgets->dispatchUiAction(g_ctx, &act);
		--g_jumpSafetySteps;
	}

	// Check if we already reached target synchronously
	view.structSize = D2RL::Panels::ContainerViewSize;
	if (g_panels->getContainerView(g_ctx, &view) == D2RL::Panels::Result::Success &&
	    view.kind == D2RL::Panels::ContainerKind::SharedStash) {
		g_currentPage = static_cast<int>(view.page);
		if (g_currentPage == target) {
			g_jumpTargetPage.store(-1, std::memory_order_release);
		}
	}
	updateHoverTooltip();
}

void startPageJump(int targetPage0Based) {
	if (targetPage0Based < 0 || targetPage0Based == g_currentPage) return;
	g_jumpSafetySteps = std::abs(targetPage0Based - g_currentPage) + 16;
	g_jumpTargetPage.store(targetPage0Based, std::memory_order_release);
	stepPageJumpOnUiThread();
}

// ---------------------------------------------------------------------------
// Callbacks
// ---------------------------------------------------------------------------
void __cdecl onUiStateChanged(const D2RL::PluginContext*, const D2RL::Panels::UiStateEvent* ev, void*) noexcept {
	if (!ev || !ev->state || !ev->container) return;

	const bool stashNowOpen = (ev->state->openStockPanels & (1ULL << static_cast<uint32_t>(D2RL::Panels::StockPanel::Stash))) != 0;
	const bool sharedNow    = stashNowOpen && (ev->container->kind == D2RL::Panels::ContainerKind::SharedStash);
	const bool ctrlNow      = (ev->state->flags & D2RL::Panels::UiControllerInput) != 0;
	const int  pageNow      = static_cast<int>(ev->container->page);

	const bool stashChanged = (stashNowOpen != g_stashOpen) || (sharedNow != g_onSharedStash);
	const bool ctrlChanged  = (ctrlNow != g_controllerMode);
	const bool pageChanged  = (pageNow != g_currentPage);

	g_stashOpen      = stashNowOpen;
	g_onSharedStash  = sharedNow;
	g_controllerMode = ctrlNow;
	g_currentPage    = pageNow;

	if (!g_stashOpen || !g_onSharedStash) {
		g_hoveringPageTrigger   = false;
		g_geometryRefreshFrames = 0;
		g_jumpTargetPage.store(-1, std::memory_order_release);
		if (g_dropdownOpen) closeDropdown();
		if (g_modalOpen)    closeRenameModal();
		syncCtrlHintPanel();
		updateHoverTooltip();
		return;
	}

	if (stashChanged || ctrlChanged) {
		if (ctrlChanged && g_dropdownOpen) {
			closeDropdown();
		}
		char dbg[192];
		std::snprintf(dbg, sizeof(dbg), "onUiStateChanged: stashOpen=%d shared=%d ctrl=%d kind=%u tab=%u page=%u",
		              g_stashOpen ? 1 : 0, g_onSharedStash ? 1 : 0, g_controllerMode ? 1 : 0,
		              static_cast<unsigned>(ev->container->kind), ev->container->tab, ev->container->page);
		logInfo(dbg);
		refreshSessionMode();
		refreshStashGeometry();
		syncCtrlHintPanel();
		// Re-sample for a few frames in case D2R finishes swapping KB+M <-> Gamepad layout a frame later
		g_geometryRefreshFrames = 6;
	}
	if (pageChanged && g_dropdownOpen) {
		syncDropdownWidgets();
	}
	updateHoverTooltip();
}

D2RL::SharedEvents::UiMessageAction __cdecl onUiMessage(const D2RL::PluginContext*, const D2RL::SharedEvents::UiMessageEvent* ev, void*) noexcept {
	if (!ev || !ev->target || !ev->command) {
		return D2RL::SharedEvents::UiMessageAction::Continue;
	}
	if (std::strcmp(ev->target, kEventTarget) != 0) {
		return D2RL::SharedEvents::UiMessageAction::Continue;
	}

	const uint64_t now = GetTickCount64();
	if (now - g_lastUiMsgTick < 30) {
		return D2RL::SharedEvents::UiMessageAction::Consume;
	}
	g_lastUiMsgTick = now;

	if (std::strcmp(ev->command, "Presets") == 0) {
		cycleRenamePreset();
		return D2RL::SharedEvents::UiMessageAction::Consume;
	}
	if (std::strcmp(ev->command, "Save") == 0) {
		commitRenameFromModal();
		return D2RL::SharedEvents::UiMessageAction::Consume;
	}
	if (std::strcmp(ev->command, "Reset") == 0) {
		if (g_modalOpen && g_renamePageIndex >= 0) {
			setCustomName(g_renamePageIndex, "");
		}
		closeRenameModal();
		return D2RL::SharedEvents::UiMessageAction::Consume;
	}
	if (std::strcmp(ev->command, "Cancel") == 0) {
		closeRenameModal();
		return D2RL::SharedEvents::UiMessageAction::Consume;
	}
	return D2RL::SharedEvents::UiMessageAction::Continue;
}

void focusRenameModalButton(int idx, bool moveCursor) {
	if (!g_widgets || idx < 0 || idx > 3) return;
	static constexpr const char* kModalBtnNames[4] = { "PresetsBtn", "SaveBtn", "ResetBtn", "CancelBtn" };
	D2RL::Widgets::WidgetHandle modalH = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findPanel(g_ctx, kModalFullName, &modalH) == D2RL::Widgets::Result::Success) {
		D2RL::Widgets::WidgetHandle btnH = D2RL::Widgets::InvalidHandle;
		if (g_widgets->findWidget(g_ctx, modalH, kModalBtnNames[idx], &btnH) == D2RL::Widgets::Result::Success) {
			if (g_widgets->clearFocus) g_widgets->clearFocus(g_ctx);
			g_widgets->focusWidget(g_ctx, btnH);
			if (moveCursor && g_widgets->getWidgetScreenRect) {
				D2RL::Widgets::ScreenRect sr {};
				if (g_widgets->getWidgetScreenRect(g_ctx, btnH, &sr) == D2RL::Widgets::Result::Success &&
				    sr.width > 0.0f && sr.height > 0.0f) {
					HWND hwnd = GetForegroundWindow();
					if (hwnd) {
						POINT pt {
							static_cast<LONG>(sr.x + sr.width * 0.5f),
							static_cast<LONG>(sr.y + sr.height * 0.5f)
						};
						if (ClientToScreen(hwnd, &pt)) {
							SetCursorPos(pt.x, pt.y);
						}
					}
				}
			}
			g_widgets->releaseHandle(g_ctx, btnH);
		}
		g_widgets->releaseHandle(g_ctx, modalH);
	}
}

D2RL::Input::InputEventResult __cdecl onInputEvent(const D2RL::PluginContext*, D2RL::Input::InputEvent* ev, void*) noexcept {
	if (!ev) return D2RL::Input::InputEventResult::Native;

	// 1. Rename modal takes priority for Escape key / Controller input
	if (g_modalOpen) {
		if (ev->device == D2RL::Input::InputDevice::Keyboard &&
		    ev->kind == D2RL::Input::InputEventKind::Down &&
		    ev->code == VK_ESCAPE) {
			closeRenameModal();
			return D2RL::Input::InputEventResult::Consume;
		}
		if (ev->device == D2RL::Input::InputDevice::Controller) {
			const auto btn = static_cast<D2RL::Input::ControllerButton>(ev->code);
			if (btn == D2RL::Input::ControllerButton::B) {
				if (ev->kind == D2RL::Input::InputEventKind::Down) {
					closeRenameModal();
				}
				return D2RL::Input::InputEventResult::Consume;
			}
			if (btn == D2RL::Input::ControllerButton::DPadLeft ||
			    btn == D2RL::Input::ControllerButton::DPadRight) {
				if (ev->kind == D2RL::Input::InputEventKind::Down) {
					g_modalBtnIdx ^= 1;
					focusRenameModalButton(g_modalBtnIdx, true);
				}
				return D2RL::Input::InputEventResult::Consume;
			}
			if (btn == D2RL::Input::ControllerButton::DPadUp ||
			    btn == D2RL::Input::ControllerButton::DPadDown) {
				if (ev->kind == D2RL::Input::InputEventKind::Down) {
					g_modalBtnIdx ^= 2;
					focusRenameModalButton(g_modalBtnIdx, true);
				}
				return D2RL::Input::InputEventResult::Consume;
			}
			if (btn == D2RL::Input::ControllerButton::A) {
				if (ev->kind == D2RL::Input::InputEventKind::Down) {
					if (g_modalBtnIdx == 0) {
						cycleRenamePreset();
					} else if (g_modalBtnIdx == 1) {
						commitRenameFromModal();
					} else if (g_modalBtnIdx == 2) {
						if (g_renamePageIndex >= 0) setCustomName(g_renamePageIndex, "");
						closeRenameModal();
					} else {
						closeRenameModal();
					}
				}
				return D2RL::Input::InputEventResult::Consume;
			}
			// Swallow other controller buttons while RenameModal is open so stash behind it is never triggered
			return D2RL::Input::InputEventResult::Consume;
		}
		return D2RL::Input::InputEventResult::Native;
	}

	if (!g_stashOpen || !g_onSharedStash) {
		return D2RL::Input::InputEventResult::Native;
	}

	// 2. Keyboard Escape closes open dropdown without closing stash
	if (g_dropdownOpen && ev->device == D2RL::Input::InputDevice::Keyboard &&
	    ev->kind == D2RL::Input::InputEventKind::Down && ev->code == VK_ESCAPE) {
		closeDropdown();
		return D2RL::Input::InputEventResult::Consume;
	}

	// 2b. Controller/Gamepad input (Select to open, Hold Select to rename, A to select, B to close, D-Pad Up/Down to navigate)
	if (ev->device == D2RL::Input::InputDevice::Controller) {
		const auto btn = static_cast<D2RL::Input::ControllerButton>(ev->code);

		if (btn == D2RL::Input::ControllerButton::Select) {
			if (ev->kind == D2RL::Input::InputEventKind::Down) {
				if (!g_dropdownOpen) {
					openDropdown();
				} else {
					g_selectHoldActive  = true;
					g_selectHoldFired   = false;
					g_selectHoldStartMs = GetTickCount64();
				}
				return D2RL::Input::InputEventResult::Consume;
			}
			if (ev->kind == D2RL::Input::InputEventKind::Up || ev->kind == D2RL::Input::InputEventKind::Cancel) {
				if (g_selectHoldActive) {
					const bool wasFired = g_selectHoldFired;
					g_selectHoldActive  = false;
					g_selectHoldFired   = false;
					if (!wasFired && g_dropdownOpen) {
						closeDropdown();
					}
					return D2RL::Input::InputEventResult::Consume;
				}
			}
			return D2RL::Input::InputEventResult::Native;
		}

		if (ev->kind != D2RL::Input::InputEventKind::Down) {
			return D2RL::Input::InputEventResult::Native;
		}

		float ux = ev->uiX;
		float uy = ev->uiY;
		if (ux == 0.0f && uy == 0.0f && g_input && g_input->getInputState) {
			D2RL::Input::InputState is {};
			is.structSize = D2RL::Input::InputStateSize;
			if (g_input->getInputState(g_ctx, &is) == D2RL::Input::Result::Success) {
				ux = is.uiX;
				uy = is.uiY;
			}
		}

		if (!g_dropdownOpen) {
			if (!g_pageTriggerUiBox.valid) {
				refreshStashGeometry();
			}
			if (btn == D2RL::Input::ControllerButton::A) {
				if (g_pageTriggerUiBox.contains(ux, uy)) {
					openDropdown();
					return D2RL::Input::InputEventResult::Consume;
				}
			}
			return D2RL::Input::InputEventResult::Native;
		}

		// Dropdown is OPEN on controller
		const int maxScroll = std::max(0, g_totalPages - g_visibleRows);

		if (btn == D2RL::Input::ControllerButton::B) {
			closeDropdown();
			return D2RL::Input::InputEventResult::Consume;
		}
		if (btn == D2RL::Input::ControllerButton::DPadUp) {
			if (g_hoveredRow > 0) {
				--g_hoveredRow;
			} else if (g_scrollOffset > 0) {
				--g_scrollOffset;
			} else if (g_visibleRows > 0) {
				g_hoveredRow = 0;
			}
			syncDropdownWidgets();
			return D2RL::Input::InputEventResult::Consume;
		}
		if (btn == D2RL::Input::ControllerButton::DPadDown) {
			if (g_hoveredRow < 0) {
				g_hoveredRow = 0;
			} else if (g_hoveredRow + 1 < g_visibleRows) {
				++g_hoveredRow;
			} else if (g_scrollOffset < maxScroll) {
				++g_scrollOffset;
			}
			syncDropdownWidgets();
			return D2RL::Input::InputEventResult::Consume;
		}
		if (btn == D2RL::Input::ControllerButton::A) {
			if (g_pageTriggerUiBox.contains(ux, uy)) {
				closeDropdown();
				return D2RL::Input::InputEventResult::Consume;
			}
			for (int i = 0; i < g_visibleRows; ++i) {
				if (g_rowUiBoxes[i].contains(ux, uy)) {
					const int targetPage = g_scrollOffset + i;
					closeDropdown();
					startPageJump(targetPage);
					return D2RL::Input::InputEventResult::Consume;
				}
			}
			if (g_hoveredRow >= 0 && g_hoveredRow < g_visibleRows) {
				const int targetPage = g_scrollOffset + g_hoveredRow;
				closeDropdown();
				startPageJump(targetPage);
				return D2RL::Input::InputEventResult::Consume;
			}
			closeDropdown();
			return D2RL::Input::InputEventResult::Consume;
		}
		return D2RL::Input::InputEventResult::Native;
	}

	if (ev->device != D2RL::Input::InputDevice::Mouse) {
		return D2RL::Input::InputEventResult::Native;
	}

	const float ux = ev->uiX;
	const float uy = ev->uiY;

	// 3. When dropdown is CLOSED: watch hover & left-click on "PAGE X / XX"
	if (!g_dropdownOpen) {
		if (!g_pageTriggerUiBox.valid) {
			refreshStashGeometry();
		}
		if (ev->kind == D2RL::Input::InputEventKind::Move) {
			bool hov = g_pageTriggerUiBox.contains(ux, uy);
			if (hov != g_hoveringPageTrigger) {
				g_hoveringPageTrigger = hov;
				updateHoverTooltip();
			}
			return D2RL::Input::InputEventResult::Native;
		}
		if (ev->kind == D2RL::Input::InputEventKind::Down &&
		    ev->code == static_cast<uint32_t>(D2RL::Input::MouseButton::Left) &&
		    g_pageTriggerUiBox.contains(ux, uy)) {
			openDropdown();
			return D2RL::Input::InputEventResult::Consume;
		}
		return D2RL::Input::InputEventResult::Native;
	}

	// 4. When dropdown is OPEN
	const int maxScroll = std::max(0, g_totalPages - g_visibleRows);

	// Mouse move: handle scrollbar thumb drag or row hover
	if (ev->kind == D2RL::Input::InputEventKind::Move) {
		if (g_draggingThumb && g_scrollbarVisible && maxScroll > 0 && g_scrollTrackUi.h > g_scrollThumbUi.h) {
			float travel = g_scrollTrackUi.h - g_scrollThumbUi.h;
			float deltaY = uy - g_dragStartUiY;
			int newOffset = g_dragStartOffset + static_cast<int>(std::lround((deltaY / travel) * static_cast<float>(maxScroll)));
			newOffset = std::clamp(newOffset, 0, maxScroll);
			if (newOffset != g_scrollOffset) {
				g_scrollOffset = newOffset;
				syncDropdownWidgets();
			}
			return D2RL::Input::InputEventResult::Consume;
		}

		int newHov = -1;
		for (int i = 0; i < g_visibleRows; ++i) {
			if (g_rowUiBoxes[i].contains(ux, uy)) {
				newHov = i;
				break;
			}
		}
		if (newHov != g_hoveredRow) {
			g_hoveredRow = newHov;
			syncDropdownWidgets();
		}
		return g_dropBoxUi.contains(ux, uy) ? D2RL::Input::InputEventResult::Consume
		                                    : D2RL::Input::InputEventResult::Native;
	}

	// Mouse button up/cancel: end thumb drag
	if ((ev->kind == D2RL::Input::InputEventKind::Up || ev->kind == D2RL::Input::InputEventKind::Cancel) &&
	    ev->code == static_cast<uint32_t>(D2RL::Input::MouseButton::Left)) {
		if (g_draggingThumb) {
			g_draggingThumb = false;
			return D2RL::Input::InputEventResult::Consume;
		}
		return g_dropBoxUi.contains(ux, uy) ? D2RL::Input::InputEventResult::Consume
		                                    : D2RL::Input::InputEventResult::Native;
	}

	// Mouse wheel inside dropdown: scroll list and consume
	if (ev->kind == D2RL::Input::InputEventKind::Wheel && g_dropBoxUi.contains(ux, uy)) {
		if (g_scrollbarVisible && ev->wheelSteps != 0) {
			int step = (ev->wheelSteps > 0) ? -3 : 3;
			int next = std::clamp(g_scrollOffset + step, 0, maxScroll);
			if (next != g_scrollOffset) {
				g_scrollOffset = next;
				syncDropdownWidgets();
			}
		}
		return D2RL::Input::InputEventResult::Consume;
	}

	// Mouse button DOWN
	if (ev->kind == D2RL::Input::InputEventKind::Down) {
		const bool isLeft  = (ev->code == static_cast<uint32_t>(D2RL::Input::MouseButton::Left));
		const bool isRight = (ev->code == static_cast<uint32_t>(D2RL::Input::MouseButton::Right));

		// Toggle closed if clicking PAGE X / XX bar again
		if (isLeft && g_pageTriggerUiBox.contains(ux, uy)) {
			closeDropdown();
			return D2RL::Input::InputEventResult::Consume;
		}

		if (g_dropBoxUi.contains(ux, uy)) {
			if (isLeft) {
				// Check scrollbar controls first
				if (g_scrollbarVisible) {
					if (g_scrollThumbUi.contains(ux, uy)) {
						g_draggingThumb   = true;
						g_dragStartUiY    = uy;
						g_dragStartOffset = g_scrollOffset;
						return D2RL::Input::InputEventResult::Consume;
					}
					if (g_scrollTrackUi.contains(ux, uy)) {
						int pageStep = std::max(1, g_visibleRows - 1);
						int next = (uy < g_scrollThumbUi.y) ? (g_scrollOffset - pageStep) : (g_scrollOffset + pageStep);
						g_scrollOffset = std::clamp(next, 0, maxScroll);
						syncDropdownWidgets();
						return D2RL::Input::InputEventResult::Consume;
					}
				}

				// Check rows
				for (int i = 0; i < g_visibleRows; ++i) {
					if (g_rowUiBoxes[i].contains(ux, uy)) {
						const int targetPage = g_scrollOffset + i;
						closeDropdown();
						startPageJump(targetPage);
						return D2RL::Input::InputEventResult::Consume;
					}
				}
			} else if (isRight) {
				for (int i = 0; i < g_visibleRows; ++i) {
					if (g_rowUiBoxes[i].contains(ux, uy)) {
						openRenameModal(g_scrollOffset + i);
						return D2RL::Input::InputEventResult::Consume;
					}
				}
			}
			// Consume any other click inside the dropdown so stash behind it is untouched
			return D2RL::Input::InputEventResult::Consume;
		}

		// Click outside dropdown -> close it (allow click through so < / > or stash works naturally)
		if (isLeft || isRight) {
			closeDropdown();
		}
	}

	return D2RL::Input::InputEventResult::Native;
}

// Renders the hover tooltip matched 1:1 to D2R's native Withdraw tooltip
// (Exocet white text, 19px cap height / 52px box height at 1440p, 15px H-pad, 16px V-pad, 0.75 black alpha).
// Returns true if drawn.
bool drawHoverTooltip(const D2RL::Overlay::Frame* frame, bool onUiThread) noexcept {
	if (!frame || !g_overlay) return false;

	TooltipSnapshot snap;
	{
		std::lock_guard<std::mutex> lock(g_tooltipMutex);
		snap = g_tooltip;
	}
	if (!snap.visible || snap.text.empty()) return false;

	// Lazily create native Exocet font handle on first draw
	if (g_tooltipFont == 0 && g_overlay->createFont) {
		D2RL::Overlay::FontDescription fd {
			.structSize = D2RL::Overlay::FontDescriptionSize,
			.flags      = D2RL::Overlay::FontFlags::None,
			.source     = D2RL::Overlay::FontSource::GameFace,
			.reserved   = 0,
			.name       = "Exocet",
		};
		g_overlay->createFont(g_ctx, &fd, &g_tooltipFont);
	}

	// Native D2R HD UI scale (0.6667 at 1440p, 0.5 at 1080p, 1.0 at 4K)
	const float scale      = (frame->screenHeight > 1.0f) ? (frame->screenHeight / 2160.0f) : g_bankUiScale;
	const float targetCapH = 28.5f * scale; // 19.0 px cap height at 1440p (native Withdraw)

	const bool useStyled   = (g_tooltipFont != 0 && g_overlay->drawStyledText != nullptr);
	const bool canMeasure  = useStyled && onUiThread && g_overlay->measureStyledText != nullptr;

	// Calibrate Exocet fontSize once per screenHeight so capital glyph height matches native Withdraw exactly
	float fontSize = 54.0f * scale; // Fallback (~36 px at 1440p)
	if (canMeasure) {
		if (std::fabs(frame->screenHeight - g_tooltipCalibScreenH) > 1.0f || g_tooltipCalibSize <= 1.0f) {
			const float trialSize = 54.0f * scale;
			D2RL::Overlay::TextStyle trialStyle {
				.structSize   = D2RL::Overlay::TextStyleSize,
				.flags        = D2RL::Overlay::TextStyleFlags::None,
				.size         = trialSize,
				.alignment    = D2RL::Overlay::TextAlignment::Left,
				.color        = { 1.0f, 1.0f, 1.0f, 1.0f },
				.outlineColor = { 0.0f, 0.0f, 0.0f, 0.0f },
				.shadowColor  = { 0.0f, 0.0f, 0.0f, 0.0f },
				.shadowOffset = { 0.0f, 0.0f },
				.outlineWidth = 0.0f,
				.wrapWidth    = 0.0f,
				.lineSpacing  = 0.0f,
				.reserved     = 0,
			};
			D2RL::Overlay::Rect bW {};
			if (g_overlay->measureStyledText(g_ctx, g_tooltipFont, "W", 1, &trialStyle, &bW) == D2RL::Overlay::Result::Success) {
				const float measuredCapH = bW.bottom - bW.top;
				if (measuredCapH > 1.0f) {
					g_tooltipCalibSize    = trialSize * (targetCapH / measuredCapH);
					g_tooltipCalibScreenH = frame->screenHeight;
				}
			}
		}
		if (g_tooltipCalibSize > 1.0f) {
			fontSize = g_tooltipCalibSize;
		}
	}

	const float shadowOff = std::max(1.0f, 1.5f * scale);
	D2RL::Overlay::TextStyle style {
		.structSize   = D2RL::Overlay::TextStyleSize,
		.flags        = D2RL::Overlay::TextStyleFlags::None,
		.size         = fontSize,
		.alignment    = D2RL::Overlay::TextAlignment::Left,
		.color        = { 1.0f, 1.0f, 1.0f, 1.0f },
		.outlineColor = { 0.0f, 0.0f, 0.0f, 0.0f },
		.shadowColor  = { 0.0f, 0.0f, 0.0f, 0.75f },
		.shadowOffset = { shadowOff, shadowOff },
		.outlineWidth = 0.0f,
		.wrapWidth    = 0.0f,
		.lineSpacing  = 0.0f,
		.reserved     = 0,
	};

	float textW    = static_cast<float>(snap.text.size()) * targetCapH * 0.62f;
	float capH     = targetCapH;
	float inkOffX  = 0.0f;
	float capOffY  = 0.0f;
	float descExt  = 0.0f;

	if (canMeasure) {
		D2RL::Overlay::Rect bText {};
		D2RL::Overlay::Rect bCap {};
		// Measure without shadow so box padding aligns tightly to the white letter ink
		D2RL::Overlay::TextStyle measureStyle = style;
		measureStyle.shadowColor  = { 0.0f, 0.0f, 0.0f, 0.0f };
		measureStyle.shadowOffset = { 0.0f, 0.0f };
		if (g_overlay->measureStyledText(g_ctx, g_tooltipFont, snap.text.c_str(), static_cast<uint32_t>(snap.text.size()), &measureStyle, &bText) == D2RL::Overlay::Result::Success) {
			if (bText.right - bText.left > 1.0f) {
				textW   = bText.right - bText.left;
				inkOffX = bText.left;
			}
		}
		if (g_overlay->measureStyledText(g_ctx, g_tooltipFont, "W", 1, &measureStyle, &bCap) == D2RL::Overlay::Result::Success) {
			if (bCap.bottom - bCap.top > 1.0f) {
				capH    = bCap.bottom - bCap.top;
				capOffY = bCap.top;
				if (bText.bottom > bCap.bottom) {
					descExt = bText.bottom - bCap.bottom;
				}
			}
		}
	} else if (g_overlay->measureText) {
		D2RL::Overlay::MeasureTextRequest mr {
			.structSize = D2RL::Overlay::MeasureTextRequestSize,
			.flags      = 0,
			.canvas     = frame->canvas,
			.textSize   = fontSize,
			.reserved   = 0,
			.text       = snap.text.c_str(),
			.textLength = static_cast<uint32_t>(snap.text.size()),
			.reserved2  = 0,
		};
		D2RL::Overlay::TextMetrics sz {};
		if (g_overlay->measureText(g_ctx, &mr, &sz) == D2RL::Overlay::Result::Success && sz.width > 1.0f) {
			textW = sz.width;
			capH  = sz.height;
		}
	}

	// Native Withdraw tooltip padding: 15px L/R, 16.3px T/B at 1440p -> 52px box height
	const float padX   = 22.5f * scale;
	const float padY   = std::max(24.5f * scale, descExt + 6.0f * scale);
	const float boxW   = textW + padX * 2.0f;
	const float boxH   = capH + padY * 2.0f;
	const float gapY   = 4.0f * scale;
	const float left   = std::clamp(snap.anchorOverlayX - boxW * 0.5f, 8.0f, std::max(8.0f, frame->screenWidth - boxW - 8.0f));
	const float top    = std::max(8.0f, snap.anchorOverlayY - boxH - gapY);

	D2RL::Overlay::Rect boxRect { left, top, left + boxW, top + boxH };

	if (g_overlay->drawFilledRectangle) {
		D2RL::Overlay::FilledRectangleRequest bg {
			.structSize = D2RL::Overlay::FilledRectangleRequestSize,
			.flags      = 0,
			.canvas     = frame->canvas,
			.rect       = boxRect,
			.color      = { 0.0f, 0.0f, 0.0f, 0.75f },
			.rounding   = 0.0f,
			.reserved   = 0,
		};
		g_overlay->drawFilledRectangle(g_ctx, &bg);
	}
	if (useStyled) {
		D2RL::Overlay::Point pos { left + padX - inkOffX, top + padY - capOffY };
		g_overlay->drawStyledText(g_ctx, frame->canvas, g_tooltipFont, snap.text.c_str(), static_cast<uint32_t>(snap.text.size()), &pos, &style);
	} else if (g_overlay->drawText) {
		D2RL::Overlay::TextRequest tr {
			.structSize = D2RL::Overlay::TextRequestSize,
			.flags      = 0,
			.canvas     = frame->canvas,
			.position   = { left + padX, top + padY },
			.color      = { 1.0f, 1.0f, 1.0f, 1.0f },
			.textSize   = fontSize,
			.reserved   = 0,
			.text       = snap.text.c_str(),
			.textLength = static_cast<uint32_t>(snap.text.size()),
			.reserved2  = 0,
		};
		g_overlay->drawText(g_ctx, &tr);
	}
	return true;
}

bool drawTriggerDebugBorder(const D2RL::Overlay::Frame* frame) noexcept {
	if (!kDebugDrawTriggerBorder || !frame || !g_overlay || !g_overlay->drawRectangle ||
	    !g_widgets || !g_widgets->uiToOverlayPoint) {
		return false;
	}
	if (!g_stashOpen || !g_onSharedStash || !g_pageTriggerUiBox.valid) {
		return false;
	}
	D2RL::Widgets::Point uiTL { g_pageTriggerUiBox.x, g_pageTriggerUiBox.y };
	D2RL::Widgets::Point uiBR { g_pageTriggerUiBox.x + g_pageTriggerUiBox.w,
	                            g_pageTriggerUiBox.y + g_pageTriggerUiBox.h };
	D2RL::Widgets::Point ovTL {}, ovBR {};
	if (g_widgets->uiToOverlayPoint(g_ctx, &uiTL, &ovTL) != D2RL::Widgets::Result::Success ||
	    g_widgets->uiToOverlayPoint(g_ctx, &uiBR, &ovBR) != D2RL::Widgets::Result::Success) {
		return false;
	}
	D2RL::Overlay::RectangleRequest rr {
		.structSize = D2RL::Overlay::RectangleRequestSize,
		.flags      = 0,
		.canvas     = frame->canvas,
		.rect       = { ovTL.x, ovTL.y, ovBR.x, ovBR.y },
		.color      = { 1.0f, 0.0f, 0.0f, 1.0f },
		.rounding   = 0.0f,
		.thickness  = 2.0f,
	};
	return g_overlay->drawRectangle(g_ctx, &rr) == D2RL::Overlay::Result::Success;
}

D2RL::Overlay::FrameResult __cdecl onOverlayFrameListener(const D2RL::PluginContext*, const D2RL::Overlay::Frame* frame, void*) noexcept {
	if (!frame || !g_overlay) return D2RL::Overlay::FrameResult::Nothing;

	// Runs on UI thread: drive multi-step page jump directly
	if (g_jumpTargetPage.load(std::memory_order_acquire) >= 0) {
		stepPageJumpOnUiThread();
	}

	if (g_modalOpen && g_modalFocusPresetsFrames > 0 && g_controllerMode && g_widgets) {
		--g_modalFocusPresetsFrames;
		focusRenameModalButton(g_modalBtnIdx, g_modalFocusPresetsFrames == 0);
	}

	if (g_stashOpen && g_onSharedStash && g_controllerMode) {
		if (g_selectHoldActive && !g_selectHoldFired && g_dropdownOpen && !g_modalOpen) {
			if (GetTickCount64() - g_selectHoldStartMs >= 350) {
				g_selectHoldFired  = true;
				g_selectHoldActive = false;
				const int pageToRename = (g_hoveredRow >= 0 && g_hoveredRow < g_visibleRows)
					? (g_scrollOffset + g_hoveredRow)
					: g_currentPage;
				openRenameModal(pageToRename);
			}
		}
		syncCtrlHintPanel();
	}

	// Re-sample stash geometry for a few frames after open or KB+M <-> Gamepad layout swap
	if (g_stashOpen && g_onSharedStash && (g_geometryRefreshFrames > 0 || !g_pageTriggerUiBox.valid)) {
		const UiBox prev = g_pageTriggerUiBox;
		refreshStashGeometry();
		syncCtrlHintPanel();
		if (g_geometryRefreshFrames > 0) {
			--g_geometryRefreshFrames;
		}
		if (prev.valid && g_pageTriggerUiBox.valid &&
		    (std::fabs(prev.x - g_pageTriggerUiBox.x) > 1.0f ||
		     std::fabs(prev.y - g_pageTriggerUiBox.y) > 1.0f ||
		     std::fabs(prev.w - g_pageTriggerUiBox.w) > 1.0f ||
		     std::fabs(prev.h - g_pageTriggerUiBox.h) > 1.0f)) {
			updateHoverTooltip();
		}
	}

	const bool drewBorder  = drawTriggerDebugBorder(frame);
	const bool drewTooltip = drawHoverTooltip(frame, true);
	return (drewBorder || drewTooltip)
		? D2RL::Overlay::FrameResult::Drawn
		: D2RL::Overlay::FrameResult::Nothing;
}

void __cdecl onOverlayFrame(const D2RL::PluginContext*, const D2RL::Overlay::Frame* frame, void*) noexcept {
	if (!frame || !g_overlay) return;

	// Drive multi-step page jump safely on UI thread (coalesced)
	if (g_jumpTargetPage.load(std::memory_order_acquire) >= 0 &&
	    !g_jumpQueued.exchange(true, std::memory_order_acq_rel)) {
		if (g_threads && g_threads->runOnUiThread) {
			g_threads->runOnUiThread(g_ctx, [](const D2RL::PluginContext*, void*) noexcept {
				stepPageJumpOnUiThread();
			}, nullptr);
		} else {
			g_jumpQueued.store(false, std::memory_order_release);
		}
	}

	drawHoverTooltip(frame, false);
}

// ---------------------------------------------------------------------------
// Resource Registration Helpers
// ---------------------------------------------------------------------------
bool registerVirtualFile(const char* path, const void* bytes, size_t byteCount) {
	if (!g_resources || !g_resources->registerResource) return false;
	D2RL::Resources::ResourceRegistration reg {
		.structSize = D2RL::Resources::ResourceRegistrationSize,
		.flags      = 0,
		.path       = path,
		.bytes      = bytes,
		.byteCount  = static_cast<uint64_t>(byteCount),
	};
	D2RL::Resources::RegistrationHandle h = D2RL::Resources::InvalidHandle;
	auto r = g_resources->registerResource(g_ctx, &reg, &h);
	if (r != D2RL::Resources::Result::Success) {
		char buf[256];
		std::snprintf(buf, sizeof(buf), "Failed to register resource %s (err=%u)", path, static_cast<unsigned>(r));
		logWarn(buf);
		return false;
	}
	g_resHandles.push_back(h);
	return true;
}

bool registerEmbeddedSpritePair(const char* basePath, const uint8_t* hd, size_t hdSize, const uint8_t* low, size_t lowSize) {
	std::string hdPath  = std::string(basePath) + ".sprite";
	std::string lowPath = std::string(basePath) + ".lowend.sprite";
	return registerVirtualFile(hdPath.c_str(), hd, hdSize) &&
	       registerVirtualFile(lowPath.c_str(), low, lowSize);
}

} // namespace

// ---------------------------------------------------------------------------
// DLL & D2RLoader Entrypoints
// ---------------------------------------------------------------------------
BOOL APIENTRY DllMain(HMODULE hModule, DWORD ulReason, LPVOID) {
	if (ulReason == DLL_PROCESS_ATTACH) {
		g_dllModule = hModule;
		DisableThreadLibraryCalls(hModule);
	}
	return TRUE;
}

extern "C" __declspec(dllexport) const D2RL::PluginInfo* D2RLoaderGetPluginInfo() noexcept {
	return &kPluginInfo;
}

extern "C" __declspec(dllexport) bool D2RLoaderLoadPlugin(const D2RL::PluginContext* context) noexcept {
	if (!context) return false;
	g_ctx = context;

	if (context->QueryService(&g_panels)    != D2RL::ServiceQueryResult::Success ||
	    context->QueryService(&g_widgets)   != D2RL::ServiceQueryResult::Success ||
	    context->QueryService(&g_resources) != D2RL::ServiceQueryResult::Success ||
	    context->QueryService(&g_input)     != D2RL::ServiceQueryResult::Success ||
	    context->QueryService(&g_overlay)   != D2RL::ServiceQueryResult::Success ||
	    context->QueryService(&g_threads)   != D2RL::ServiceQueryResult::Success ||
	    context->QueryService(&g_events)    != D2RL::ServiceQueryResult::Success) {
		logWarn("Required D2RLoader v0.6.0 services unavailable; aborting load.");
		return false;
	}
	(void)context->QueryService(&g_units); // Optional for SC/HC/Classic/Expansion detection

	g_configPath      = StashTabStorage::resolveConfigPath(g_dllModule);
	g_presetsTomlPath = StashTabStorage::resolvePresetsTomlPath(g_dllModule);
	g_d2rlTomlPath    = StashTabStorage::resolveD2RLoaderTomlPath(g_dllModule);
	StashTabStorage::load(g_configPath, g_tabNames);
	g_presets = StashTabStorage::loadOrCreatePresetsToml(g_presetsTomlPath, kMaxNameChars);

	// 1. Register genuine Blizzard-composited HD + lowend sprites (under data/hd/global/ui/ so D2R UI ImageWidgets resolve them)
	using namespace StashEmbeddedSprites;
	if (!registerEmbeddedSpritePair("data/hd/global/ui/d2rloader/stash-dropdown/adv-drop-bg",  kAdvDropBgHd, sizeof(kAdvDropBgHd), kAdvDropBgLow, sizeof(kAdvDropBgLow)) ||
	    !registerEmbeddedSpritePair("data/hd/global/ui/d2rloader/stash-dropdown/modal-bg",     kModalBgHd,   sizeof(kModalBgHd),   kModalBgLow,   sizeof(kModalBgLow))   ||
	    !registerEmbeddedSpritePair("data/hd/global/ui/d2rloader/stash-dropdown/scroll-thumb", kScrollThmHd, sizeof(kScrollThmHd), kScrollThmLow, sizeof(kScrollThmLow)) ||
	    !registerEmbeddedSpritePair("data/hd/global/ui/d2rloader/stash-dropdown/input-well",   kInputWellHd, sizeof(kInputWellHd), kInputWellLow, sizeof(kInputWellLow))) {
		return false;
	}

	// 2. Register native UI panel layouts (both KB+M and Controller/Gamepad)
	const std::string dropdownKbJson   = buildDropdownLayoutJson(false);
	const std::string dropdownCtrlJson = buildDropdownLayoutJson(true);
	if (!registerVirtualFile("data/global/ui/layouts/stash-dropdown/dropdownpanelhd.json", dropdownKbJson.data(), dropdownKbJson.size()) ||
	    !registerVirtualFile("data/global/ui/layouts/controller/stash-dropdown/dropdownpanelhd.json", dropdownCtrlJson.data(), dropdownCtrlJson.size()) ||
	    !registerVirtualFile("data/global/ui/layouts/stash-dropdown/renamemodalhd.json", kRenameModalLayoutJson, std::strlen(kRenameModalLayoutJson)) ||
	    !registerVirtualFile("data/global/ui/layouts/controller/stash-dropdown/renamemodalhd.json", kRenameModalLayoutJson, std::strlen(kRenameModalLayoutJson)) ||
	    !registerVirtualFile("data/global/ui/layouts/stash-dropdown/ctrlhintpanelhd.json", kCtrlHintLayoutJson, std::strlen(kCtrlHintLayoutJson)) ||
	    !registerVirtualFile("data/global/ui/layouts/controller/stash-dropdown/ctrlhintpanelhd.json", kCtrlHintLayoutJson, std::strlen(kCtrlHintLayoutJson))) {
		return false;
	}

	// 3. Register panels
	{
		D2RL::Panels::PanelRegistration reg {
			.structSize = D2RL::Panels::PanelRegistrationSize,
			.flags      = D2RL::Panels::PanelFlags::None,
			.localId    = kDropdownLocalId,
		};
		if (g_panels->registerPanel(g_ctx, &reg, &g_dropdownPanelHandle) != D2RL::Panels::Result::Success) {
			logWarn("Failed to register DropdownPanel.");
			return false;
		}
	}
	{
		D2RL::Panels::PanelRegistration reg {
			.structSize = D2RL::Panels::PanelRegistrationSize,
			.flags      = D2RL::Panels::PanelFlags::TextEntry,
			.localId    = kModalLocalId,
		};
		if (g_panels->registerPanel(g_ctx, &reg, &g_modalPanelHandle) != D2RL::Panels::Result::Success) {
			logWarn("Failed to register RenameModal.");
			return false;
		}
	}
	{
		D2RL::Panels::PanelRegistration reg {
			.structSize = D2RL::Panels::PanelRegistrationSize,
			.flags      = D2RL::Panels::PanelFlags::None,
			.localId    = kCtrlHintLocalId,
		};
		if (g_panels->registerPanel(g_ctx, &reg, &g_ctrlHintPanelHandle) != D2RL::Panels::Result::Success) {
			logWarn("Failed to register CtrlHintPanel.");
		}
	}

	// 4. Register UI state listener (tracks Stash open/close + SharedStash tab/page)
	if (g_panels->registerUiStateListener) {
		D2RL::Panels::UiStateListener ul {
			.structSize = D2RL::Panels::UiStateListenerSize,
			.flags      = 0,
			.priority   = 0,
			.reserved   = 0,
			.callback   = onUiStateChanged,
			.userData   = nullptr,
		};
		g_panels->registerUiStateListener(g_ctx, &ul, &g_uiStateListener);
	}

	// 5. Register low-level input listener (KB+M + Controller)
	if (g_input->registerInputListener) {
		D2RL::Input::InputListenerRegistration ir {
			.structSize = D2RL::Input::InputListenerRegistrationSize,
			.flags      = 0,
			.priority   = 100,
			.reserved   = 0,
			.stage      = D2RL::Input::InputStage::First,
			.devices    = static_cast<uint32_t>(D2RL::Input::InputDeviceMask::Mouse)    |
			              static_cast<uint32_t>(D2RL::Input::InputDeviceMask::Keyboard) |
			              static_cast<uint32_t>(D2RL::Input::InputDeviceMask::Controller),
			.events     = static_cast<uint32_t>(D2RL::Input::InputEventMask::MouseButton)      |
			              static_cast<uint32_t>(D2RL::Input::InputEventMask::MouseMove)        |
			              static_cast<uint32_t>(D2RL::Input::InputEventMask::Wheel)            |
			              static_cast<uint32_t>(D2RL::Input::InputEventMask::Key)              |
			              static_cast<uint32_t>(D2RL::Input::InputEventMask::ControllerButton),
			.reserved1  = 0,
			.callback   = onInputEvent,
			.userData   = nullptr,
		};
		g_input->registerInputListener(g_ctx, &ir, &g_inputListener);
	}

	// 6. Register UI message listener (RenameModal Save/Reset/Cancel/Enter)
	if (g_events->registerUiMessageListener) {
		D2RL::SharedEvents::UiMessageListener ml {
			.structSize = D2RL::SharedEvents::UiMessageListenerSize,
			.flags      = 0,
			.priority   = 0,
			.reserved   = 0,
			.callback   = onUiMessage,
			.userData   = nullptr,
		};
		g_events->registerUiMessageListener(g_ctx, &ml, &g_uiMsgListener);
	}

	// 7. Register overlay frame listener (UI thread, supports exact measureStyledText) with legacy fallback
	if (D2RL::HasOverlayServiceField(g_overlay, D2RL::OverlayServiceRegisterFrameListenerFieldEnd) &&
	    g_overlay->registerFrameListener) {
		D2RL::Overlay::FrameListenerRegistration flr {
			.structSize    = D2RL::Overlay::FrameListenerRegistrationSize,
			.flags         = 0,
			.priority      = 0,
			.reserved      = 0,
			.phase         = D2RL::Overlay::Phase::AfterGameUi,
			.minIntervalMs = 0,
			.callback      = onOverlayFrameListener,
			.userData      = nullptr,
		};
		g_overlay->registerFrameListener(g_ctx, &flr, &g_overlayListener);
	} else if (g_overlay->registerFrameCallback) {
		D2RL::Overlay::CallbackRegistration cr {
			.structSize = D2RL::Overlay::CallbackRegistrationSize,
			.flags      = 0,
			.phase      = D2RL::Overlay::Phase::AfterGameUi,
			.priority   = 0,
			.callback   = onOverlayFrame,
			.userData   = nullptr,
		};
		g_overlay->registerFrameCallback(g_ctx, &cr, &g_overlayCallback);
	}

	logInfo((std::string("Stash Dropdown v") + kPluginInfo.version + " loaded successfully (KB+M + Controller input/layouts).").c_str());
	return true;
}

extern "C" __declspec(dllexport) void D2RLoaderUnloadPlugin(const D2RL::PluginContext* context) noexcept {
	if (!context) return;

	restoreControllerLegend();
	if (g_overlay && D2RL::HasOverlayServiceField(g_overlay, D2RL::OverlayServiceUnregisterListenerFieldEnd) &&
	    g_overlay->unregisterListener && g_overlayListener != D2RL::Overlay::InvalidListenerHandle) {
		g_overlay->unregisterListener(context, g_overlayListener);
		g_overlayListener = D2RL::Overlay::InvalidListenerHandle;
	}
	if (g_overlay && g_overlay->unregisterFrameCallback && g_overlayCallback != 0) {
		g_overlay->unregisterFrameCallback(context, g_overlayCallback);
		g_overlayCallback = 0;
	}
	if (g_overlay && g_overlay->releaseFont && g_tooltipFont != 0) {
		g_overlay->releaseFont(context, g_tooltipFont);
		g_tooltipFont = 0;
	}
	if (g_input && g_input->unregisterListener && g_inputListener != 0) {
		g_input->unregisterListener(context, g_inputListener);
		g_inputListener = 0;
	}
	if (g_events && g_events->unregisterUiMessageListener && g_uiMsgListener != 0) {
		g_events->unregisterUiMessageListener(context, g_uiMsgListener);
		g_uiMsgListener = 0;
	}
	if (g_panels && g_panels->unregisterUiStateListener && g_uiStateListener != 0) {
		g_panels->unregisterUiStateListener(context, g_uiStateListener);
		g_uiStateListener = 0;
	}

	g_dropdownOpen = false;
	g_modalOpen    = false;
	g_ctrlHintOpen = false;
	g_jumpTargetPage.store(-1, std::memory_order_release);
	g_resHandles.clear();
	g_ctx = nullptr;
}
