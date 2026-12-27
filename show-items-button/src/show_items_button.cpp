#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <D2RLPlugin/api.h>
#include "embedded_sprites.h"

#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

static constexpr D2RL::PluginInfo kPluginInfo {
	.infoSize    = D2RL::PluginInfoSize,
	.abiVersion  = D2RL_PLUGIN_ABI_VERSION,
	.id          = "show-items-button",
	.name        = "Show Items HUD Button",
	.version     = "2.1.2",
	.author      = "Juni",
	.description = "Replaces the HUD Party button with an interactive Show Items toggle indicator.",
	.flags       = D2RL::PluginFlags::Client,
	.reserved    = { 0, 0, 0, 0 },
};

static constexpr const char* kPanelLocalId  = "ShowItemsButton";
static constexpr const char* kPanelFullName = "show-items-button/ShowItemsButton";
static constexpr const char* kEventTarget   = "ShowItemsButton";
static constexpr const char* kEventCommand  = "Toggle";

static constexpr char kDefaultConfigToml[] =
	"# Show Items HUD Button settings\n"
	"# Restart D2R after editing this file.\n"
	"\n"
	"[show-items-button]\n"
	"# Set false to disable the HUD button without removing the plugin.\n"
	"enabled = true\n"
	"\n"
	"# Optional fine-tuning offset (in HD UI pixels) on top of automatic docking\n"
	"# onto the native HUD Party button slot.\n"
	"offset_x = 0\n"
	"offset_y = 0\n"
	"\n"
	"# Key tapped when clicking the button to toggle D2R's Show Items.\n"
	"# Examples: \"LAlt\", \"RAlt\", \"Space\", \"Tab\", \"Z\", \"F5\", or a hex VK code like \"0xA4\".\n"
	"toggle_key = \"LAlt\"\n";

// Exact native MiniMenuParty slot inside hudpanelhd.json:
// HUDPanel (-1454, -412) + MiniMenu (716, 330) + MiniMenuParty (352, -6) = (-386, -88)
constexpr int kFallbackX   = -386;
constexpr int kFallbackY   = -88;
constexpr int kButtonSize  = 72;

bool        g_cfgEnabled   = true;
int         g_cfgOffsetX   = 0;
int         g_cfgOffsetY   = 0;
UINT        g_cfgToggleVk  = VK_LMENU;
std::string g_cfgToggleKey = "LAlt";
std::string g_panelLayoutJson;

static UINT ParseToggleKey(const std::string& raw) noexcept {
	std::string s;
	s.reserve(raw.size());
	for (char c : raw) {
		if (c == '"' || c == '\'' || c == ' ' || c == '\t') continue;
		s.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
	}
	if (s.empty() || s == "LALT" || s == "ALT") return VK_LMENU;
	if (s == "RALT")                            return VK_RMENU;
	if (s == "LCTRL" || s == "LCONTROL" || s == "CTRL") return VK_LCONTROL;
	if (s == "RCTRL" || s == "RCONTROL")        return VK_RCONTROL;
	if (s == "LSHIFT" || s == "SHIFT")          return VK_LSHIFT;
	if (s == "RSHIFT")                          return VK_RSHIFT;
	if (s == "SPACE")                           return VK_SPACE;
	if (s == "TAB")                             return VK_TAB;
	if (s.size() == 1 && ((s[0] >= 'A' && s[0] <= 'Z') || (s[0] >= '0' && s[0] <= '9'))) {
		return static_cast<UINT>(s[0]);
	}
	if (s.size() >= 2 && s[0] == 'F') {
		long fn = std::strtol(s.c_str() + 1, nullptr, 10);
		if (fn >= 1 && fn <= 12) return static_cast<UINT>(VK_F1 + (fn - 1));
	}
	char* endPtr = nullptr;
	unsigned long v = std::strtoul(s.c_str(), &endPtr, 0);
	if (endPtr != s.c_str() && v > 0 && v < 256) {
		return static_cast<UINT>(v);
	}
	return VK_LMENU;
}

static void LoadPluginConfig(const D2RL::PluginContext* ctx) noexcept {
	(void)ctx->EnsureConfig(kDefaultConfigToml);
	char buf[4096] {};
	if (!ctx->ReadConfig(buf, sizeof(buf))) {
		return;
	}
	char* next = nullptr;
	for (char* line = strtok_s(buf, "\r\n", &next); line != nullptr; line = strtok_s(nullptr, "\r\n", &next)) {
		while (*line == ' ' || *line == '\t') ++line;
		if (*line == '\0' || *line == '#' || *line == '[') continue;
		char* eq = std::strchr(line, '=');
		if (eq == nullptr) continue;
		*eq = '\0';
		char* keyEnd = eq;
		while (keyEnd > line && (keyEnd[-1] == ' ' || keyEnd[-1] == '\t')) *--keyEnd = '\0';
		const char* val = eq + 1;
		while (*val == ' ' || *val == '\t') ++val;
		if (std::strcmp(line, "enabled") == 0) {
			g_cfgEnabled = (std::strncmp(val, "true", 4) == 0);
		} else if (std::strcmp(line, "offset_x") == 0) {
			g_cfgOffsetX = static_cast<int>(std::strtol(val, nullptr, 10));
		} else if (std::strcmp(line, "offset_y") == 0) {
			g_cfgOffsetY = static_cast<int>(std::strtol(val, nullptr, 10));
		} else if (std::strcmp(line, "toggle_key") == 0) {
			std::string raw(val);
			if (auto hash = raw.find('#'); hash != std::string::npos) raw.resize(hash);
			g_cfgToggleVk = ParseToggleKey(raw);
			g_cfgToggleKey = raw;
		}
	}
	D2RL::LogInfoF(ctx, "Show Items HUD Button config: enabled=%s, offset=(%d,%d), toggle_vk=0x%02X.",
		g_cfgEnabled ? "true" : "false", g_cfgOffsetX, g_cfgOffsetY, g_cfgToggleVk);
}

static std::string BuildPanelLayoutJson(int x, int y) {
	char buf[2400] {};
	std::snprintf(buf, sizeof(buf),
		"{\n"
		"  \"type\": \"Panel\",\n"
		"  \"name\": \"show-items-button/ShowItemsButton\",\n"
		"  \"fields\": {\n"
		"    \"priority\": 101,\n"
		"    \"anchor\": { \"x\": 0.5, \"y\": 1.0 },\n"
		"    \"rect\": { \"x\": 0, \"y\": 0, \"width\": 0, \"height\": 0 }\n"
		"  },\n"
		"  \"children\": [\n"
		"    {\n"
		"      \"type\": \"RectangleWidget\",\n"
		"      \"name\": \"OriginProbe\",\n"
		"      \"fields\": {\n"
		"        \"rect\": { \"x\": 0, \"y\": 0, \"width\": 100, \"height\": 100 },\n"
		"        \"color\": [0.0, 0.0, 0.0, 0.0]\n"
		"      }\n"
		"    },\n"
		"    {\n"
		"      \"type\": \"ButtonWidget\",\n"
		"      \"name\": \"BtnOn\",\n"
		"      \"fields\": {\n"
		"        \"rect\": { \"x\": %d, \"y\": %d, \"width\": %d, \"height\": %d },\n"
		"        \"filename\": \"d2rloader/show-items-button/eye-on\",\n"
		"        \"normalFrame\": 0,\n"
		"        \"hoveredFrame\": 1,\n"
		"        \"pressedFrame\": 2,\n"
		"        \"disabledFrame\": 3,\n"
		"        \"sound\": \"cursor_select\"\n"
		"      }\n"
		"    },\n"
		"    {\n"
		"      \"type\": \"ButtonWidget\",\n"
		"      \"name\": \"BtnOff\",\n"
		"      \"fields\": {\n"
		"        \"rect\": { \"x\": %d, \"y\": %d, \"width\": %d, \"height\": %d },\n"
		"        \"filename\": \"d2rloader/show-items-button/eye-off\",\n"
		"        \"normalFrame\": 0,\n"
		"        \"hoveredFrame\": 1,\n"
		"        \"pressedFrame\": 2,\n"
		"        \"disabledFrame\": 3,\n"
		"        \"sound\": \"cursor_select\"\n"
		"      }\n"
		"    }\n"
		"  ]\n"
		"}\n",
		x, y, kButtonSize, kButtonSize, x, y, kButtonSize, kButtonSize);
	return std::string(buf);
}

const D2RL::ResourceService*    g_resources = nullptr;
const D2RL::PanelService*       g_panels    = nullptr;
const D2RL::WidgetService*      g_widgets   = nullptr;
const D2RL::LifecycleService*   g_lifecycle = nullptr;
const D2RL::SharedEventService* g_shared    = nullptr;
const D2RL::ThreadService*      g_threads   = nullptr;
const D2RL::OverlayService*     g_overlay   = nullptr;

D2RL::Panels::RegistrationHandle g_panelHandle = D2RL::Panels::InvalidHandle;

D2RL::Widgets::WidgetHandle g_ourPanel       = D2RL::Widgets::InvalidHandle;
D2RL::Widgets::WidgetHandle g_originProbe    = D2RL::Widgets::InvalidHandle;
D2RL::Widgets::WidgetHandle g_btnOn          = D2RL::Widgets::InvalidHandle;
D2RL::Widgets::WidgetHandle g_btnOff         = D2RL::Widgets::InvalidHandle;
D2RL::Widgets::WidgetHandle g_showItemsPanel = D2RL::Widgets::InvalidHandle;
D2RL::Widgets::WidgetHandle g_hudPanel       = D2RL::Widgets::InvalidHandle;
D2RL::Widgets::WidgetHandle g_partyBtn       = D2RL::Widgets::InvalidHandle;

std::atomic<bool> g_inGame { false };
std::atomic<bool> g_stopping { false };
std::atomic<bool> g_uiSyncPending { false };
std::atomic<bool> g_forceUiRefresh { false };
std::atomic<bool> g_resetHandles { false };

// Threadless state machine for sending the Show Items toggle key
// 0 = idle, 1 = waiting to send key-down, 2 = waiting to send key-up
std::atomic<int> g_tapPhase { 0 };
uint64_t         g_tapAnchorFrame = 0;
uint64_t         g_lastSyncFrame  = 0;

int       g_lastShowState  = -1;
int       g_lastHudVisible = -1;
int       g_dockX          = kFallbackX;
int       g_dockY          = kFallbackY;
int       g_lastDockX      = -99999;
int       g_lastDockY      = -99999;
ULONGLONG g_lastClickTick  = 0;

static void ClearCachedHandles() noexcept {
	g_ourPanel       = D2RL::Widgets::InvalidHandle;
	g_originProbe    = D2RL::Widgets::InvalidHandle;
	g_btnOn          = D2RL::Widgets::InvalidHandle;
	g_btnOff         = D2RL::Widgets::InvalidHandle;
	g_showItemsPanel = D2RL::Widgets::InvalidHandle;
	g_hudPanel       = D2RL::Widgets::InvalidHandle;
	g_partyBtn       = D2RL::Widgets::InvalidHandle;
	g_lastShowState  = -1;
	g_lastHudVisible = -1;
	g_lastDockX      = -99999;
	g_lastDockY      = -99999;
}

static void SendKeyEvent(bool keyUp) noexcept {
	const WORD scan = static_cast<WORD>(MapVirtualKeyW(g_cfgToggleVk, MAPVK_VK_TO_VSC));

	INPUT ev {};
	ev.type       = INPUT_KEYBOARD;
	ev.ki.wVk     = static_cast<WORD>(g_cfgToggleVk);
	ev.ki.wScan   = scan;
	ev.ki.dwFlags = (scan != 0 ? KEYEVENTF_SCANCODE : 0) | (keyUp ? KEYEVENTF_KEYUP : 0);

	SendInput(1, &ev, sizeof(INPUT));
}

static void ResolveButtonHandles(const D2RL::PluginContext* ctx) noexcept {
	if (g_ourPanel == D2RL::Widgets::InvalidHandle) {
		g_widgets->findPanel(ctx, kPanelFullName, &g_ourPanel);
	}
	if (g_ourPanel == D2RL::Widgets::InvalidHandle) {
		return;
	}
	const bool hasEventMsg = D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceSetWidgetEventMessageFieldEnd);
	const bool hasTooltip  = D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceSetTooltipTextFieldEnd);
	if (g_originProbe == D2RL::Widgets::InvalidHandle) {
		g_widgets->findWidget(ctx, g_ourPanel, "OriginProbe", &g_originProbe);
	}
	if (g_btnOn == D2RL::Widgets::InvalidHandle) {
		g_widgets->findWidget(ctx, g_ourPanel, "BtnOn", &g_btnOn);
		if (g_btnOn != D2RL::Widgets::InvalidHandle) {
			if (hasEventMsg) g_widgets->setWidgetEventMessage(ctx, g_btnOn, D2RL::Widgets::EventKind::Click, kEventTarget, kEventCommand);
			if (hasTooltip)  g_widgets->setTooltipText(ctx, g_btnOn, "Show Items: ON (Click to Hide)");
		}
	}
	if (g_btnOff == D2RL::Widgets::InvalidHandle) {
		g_widgets->findWidget(ctx, g_ourPanel, "BtnOff", &g_btnOff);
		if (g_btnOff != D2RL::Widgets::InvalidHandle) {
			if (hasEventMsg) g_widgets->setWidgetEventMessage(ctx, g_btnOff, D2RL::Widgets::EventKind::Click, kEventTarget, kEventCommand);
			if (hasTooltip)  g_widgets->setTooltipText(ctx, g_btnOff, "Show Items: OFF (Click to Show)");
		}
	}
}

static void SyncUiOnUiThread(const D2RL::PluginContext* ctx, void*) noexcept {
	g_uiSyncPending.store(false, std::memory_order_release);

	if (ctx == nullptr || g_stopping.load(std::memory_order_acquire) || !g_cfgEnabled) {
		return;
	}

	if (g_resetHandles.exchange(false, std::memory_order_acq_rel)) {
		ClearCachedHandles();
	}

	D2RL::Panels::PanelInfo panelInfo {};
	panelInfo.structSize = D2RL::Panels::PanelInfoSize;
	const bool havePanelInfo =
		g_panels->getPanelInfo(ctx, g_panelHandle, &panelInfo) == D2RL::Panels::Result::Success;
	const bool isOpen =
		havePanelInfo && panelInfo.presentationState == D2RL::Panels::PresentationState::Open;

	if (!g_inGame.load(std::memory_order_acquire)) {
		if (!havePanelInfo || panelInfo.presentationState != D2RL::Panels::PresentationState::Closed) {
			g_panels->closePanel(ctx, g_panelHandle);
		}
		ClearCachedHandles();
		return;
	}

	const bool forceRefresh = g_forceUiRefresh.exchange(false, std::memory_order_acq_rel);

	if (!isOpen) {
		if (havePanelInfo && panelInfo.presentationState == D2RL::Panels::PresentationState::Unknown) {
			g_panels->closePanel(ctx, g_panelHandle);
		}
		ClearCachedHandles();
		if (g_panels->openPanel(ctx, g_panelHandle) == D2RL::Panels::Result::Success) {
			ResolveButtonHandles(ctx);
			D2RL::LogInfo(ctx, "Show Items HUD Button: HUD button panel opened.");
		} else {
			return;
		}
	} else if (forceRefresh) {
		ClearCachedHandles();
		ResolveButtonHandles(ctx);
	}

	if (g_btnOn == D2RL::Widgets::InvalidHandle || g_btnOff == D2RL::Widgets::InvalidHandle) {
		ResolveButtonHandles(ctx);
		if (g_btnOn == D2RL::Widgets::InvalidHandle || g_btnOff == D2RL::Widgets::InvalidHandle) {
			return;
		}
	}

	bool hudVisible = true;
	if (g_hudPanel == D2RL::Widgets::InvalidHandle) {
		g_widgets->findPanel(ctx, "HudPanel", &g_hudPanel);
	}
	if (g_hudPanel != D2RL::Widgets::InvalidHandle &&
	    D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceGetWidgetStateFieldEnd)) {
		D2RL::Widgets::State hudState {};
		if (g_widgets->getWidgetState(ctx, g_hudPanel, &hudState) == D2RL::Widgets::Result::Success) {
			hudVisible = hudState.visible;
		}
	}

	// Auto-dock onto live MiniMenuParty slot inside HudPanel and hide native Party button underneath
	if (g_hudPanel != D2RL::Widgets::InvalidHandle) {
		if (g_partyBtn == D2RL::Widgets::InvalidHandle) {
			D2RL::Widgets::WidgetHandle miniMenu = D2RL::Widgets::InvalidHandle;
			if (g_widgets->findWidget(ctx, g_hudPanel, "MiniMenu", &miniMenu) == D2RL::Widgets::Result::Success &&
			    miniMenu != D2RL::Widgets::InvalidHandle) {
				g_widgets->findWidget(ctx, miniMenu, "MiniMenuParty", &g_partyBtn);
			}
			if (g_partyBtn == D2RL::Widgets::InvalidHandle) {
				g_widgets->findWidget(ctx, g_hudPanel, "MiniMenuParty", &g_partyBtn);
			}
		}
		if (g_partyBtn != D2RL::Widgets::InvalidHandle) {
			g_widgets->setWidgetVisible(ctx, g_partyBtn, false);
			if (g_originProbe != D2RL::Widgets::InvalidHandle &&
			    D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceGetWidgetScreenRectFieldEnd)) {
				D2RL::Widgets::ScreenRect partyRect {};
				D2RL::Widgets::ScreenRect probeRect {};
				if (g_widgets->getWidgetScreenRect(ctx, g_partyBtn, &partyRect) == D2RL::Widgets::Result::Success &&
				    g_widgets->getWidgetScreenRect(ctx, g_originProbe, &probeRect) == D2RL::Widgets::Result::Success &&
				    probeRect.width > 1.0f) {
					const float scale = probeRect.width / 100.0f;
					g_dockX = static_cast<int>(std::lround((partyRect.x - probeRect.x) / scale)) + g_cfgOffsetX;
					g_dockY = static_cast<int>(std::lround((partyRect.y - probeRect.y) / scale)) + g_cfgOffsetY;
				}
			}
		}
	}

	bool showItemsOn = false;
	if (g_showItemsPanel == D2RL::Widgets::InvalidHandle) {
		g_widgets->findPanel(ctx, "ShowItemsPanel", &g_showItemsPanel);
	}
	if (g_showItemsPanel != D2RL::Widgets::InvalidHandle &&
	    D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceGetWidgetStateFieldEnd)) {
		D2RL::Widgets::State showState {};
		if (g_widgets->getWidgetState(ctx, g_showItemsPanel, &showState) == D2RL::Widgets::Result::Success) {
			showItemsOn = showState.visible;
		}
	}

	const int curShow = showItemsOn ? 1 : 0;
	const int curHud  = hudVisible ? 1 : 0;
	if (curShow != g_lastShowState || curHud != g_lastHudVisible || g_dockX != g_lastDockX || g_dockY != g_lastDockY) {
		g_lastShowState  = curShow;
		g_lastHudVisible = curHud;
		g_lastDockX      = g_dockX;
		g_lastDockY      = g_dockY;
		const bool showOn  = hudVisible && showItemsOn;
		const bool showOff = hudVisible && !showItemsOn;
		const bool hasRect = D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceSetWidgetRectFieldEnd);
		const bool hasTip  = D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceSetTooltipTextFieldEnd);
		const D2RL::Widgets::Rect activeRect { g_dockX, g_dockY, kButtonSize, kButtonSize };
		const D2RL::Widgets::Rect hiddenRect { -9999, -9999, 0, 0 };
		const char* tip = showItemsOn ? "Show Items: ON (Click to Hide)" : "Show Items: OFF (Click to Show)";
		if (g_btnOn != D2RL::Widgets::InvalidHandle) {
			if (hasRect) g_widgets->setWidgetRect(ctx, g_btnOn, showOn ? &activeRect : &hiddenRect);
			g_widgets->setWidgetVisible(ctx, g_btnOn, showOn);
			if (hasTip) g_widgets->setTooltipText(ctx, g_btnOn, tip);
		}
		if (g_btnOff != D2RL::Widgets::InvalidHandle) {
			if (hasRect) g_widgets->setWidgetRect(ctx, g_btnOff, showOff ? &activeRect : &hiddenRect);
			g_widgets->setWidgetVisible(ctx, g_btnOff, showOff);
			if (hasTip) g_widgets->setTooltipText(ctx, g_btnOff, tip);
		}
	}
}

static void __cdecl OnOverlayFrame(const D2RL::PluginContext* ctx, const D2RL::Overlay::Frame* frame, void*) noexcept {
	if (ctx == nullptr || frame == nullptr || g_stopping.load(std::memory_order_acquire)) {
		return;
	}
	if (!g_inGame.load(std::memory_order_acquire)) {
		return;
	}

	const uint64_t f = frame->frameNumber;

	// Advance threadless Alt key-tap state machine
	const int phase = g_tapPhase.load(std::memory_order_acquire);
	if (phase == 1) {
		if (g_tapAnchorFrame == 0) {
			g_tapAnchorFrame = f;
		} else if (f >= g_tapAnchorFrame + 2) {
			SendKeyEvent(false);
			g_tapAnchorFrame = f;
			g_tapPhase.store(2, std::memory_order_release);
		}
	} else if (phase == 2) {
		if (f >= g_tapAnchorFrame + 2) {
			SendKeyEvent(true);
			g_tapAnchorFrame = 0;
			g_tapPhase.store(0, std::memory_order_release);
		}
	}

	// Queue UI state sync every 3 frames (~30-50ms)
	if (f >= g_lastSyncFrame + 3 && g_threads != nullptr) {
		bool expected = false;
		if (g_uiSyncPending.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
			g_lastSyncFrame = f;
			if (g_threads->runOnUiThread(ctx, SyncUiOnUiThread, nullptr) != D2RL::Threads::Result::Success) {
				g_uiSyncPending.store(false, std::memory_order_release);
			}
		}
	}
}

static void __cdecl OnGameplayEvent(const D2RL::PluginContext* context, const D2RL::Lifecycle::GameplayEvent* event, void*) noexcept {
	if (context == nullptr || !D2RL::Lifecycle::HasGameplayEventField(event, D2RL::Lifecycle::GameplayEventRequiredSize)) {
		return;
	}

	switch (event->kind) {
		case D2RL::Lifecycle::GameplayEventKind::LocalPlayerReady:
			g_inGame.store(true, std::memory_order_release);
			g_forceUiRefresh.store(true, std::memory_order_release);
			g_resetHandles.store(true, std::memory_order_release);
			g_lastSyncFrame = 0;
			if (g_threads != nullptr) {
				g_threads->runOnUiThread(context, SyncUiOnUiThread, nullptr);
			}
			break;

		case D2RL::Lifecycle::GameplayEventKind::GameLeft:
			g_inGame.store(false, std::memory_order_release);
			g_resetHandles.store(true, std::memory_order_release);
			g_tapPhase.store(0, std::memory_order_release);
			g_tapAnchorFrame = 0;
			if (g_threads != nullptr) {
				g_threads->runOnUiThread(context, SyncUiOnUiThread, nullptr);
			}
			break;

		default:
			break;
	}
}

static auto __cdecl OnUiMessage(const D2RL::PluginContext*, const D2RL::SharedEvents::UiMessageEvent* event, void*) noexcept -> D2RL::SharedEvents::UiMessageAction {
	if (event == nullptr || event->target == nullptr || event->command == nullptr) {
		return D2RL::SharedEvents::UiMessageAction::Continue;
	}

	if (std::strcmp(event->target, kEventTarget) == 0 && std::strcmp(event->command, kEventCommand) == 0) {
		const ULONGLONG nowTick = GetTickCount64();
		if ((nowTick - g_lastClickTick) < 30) {
			return D2RL::SharedEvents::UiMessageAction::Consume;
		}
		g_lastClickTick = nowTick;
		int expected = 0;
		if (g_tapPhase.compare_exchange_strong(expected, 1, std::memory_order_acq_rel)) {
			g_tapAnchorFrame = 0;
		}
		return D2RL::SharedEvents::UiMessageAction::Consume;
	}

	return D2RL::SharedEvents::UiMessageAction::Continue;
}

static bool RegisterStaticResource(const D2RL::PluginContext* ctx, const char* path, const void* bytes, uint64_t byteCount) noexcept {
	const D2RL::Resources::ResourceRegistration reg {
		.structSize = D2RL::Resources::ResourceRegistrationSize,
		.flags      = 0,
		.path       = path,
		.bytes      = bytes,
		.byteCount  = byteCount,
	};
	D2RL::Resources::RegistrationHandle h = D2RL::Resources::InvalidHandle;
	return g_resources->registerResource(ctx, &reg, &h) == D2RL::Resources::Result::Success;
}

} // namespace

D2RL_PLUGIN_EXPORT auto D2RLoaderGetPluginInfo() noexcept -> const D2RL::PluginInfo* {
	return &kPluginInfo;
}

D2RL_PLUGIN_EXPORT auto D2RLoaderLoadPlugin(const D2RL::PluginContext* context) noexcept -> bool {
	if (context == nullptr) {
		return false;
	}

	if (context->QueryService(&g_resources) != D2RL::ServiceQueryResult::Success ||
	    !D2RL::HasResourceServiceField(g_resources, D2RL::ResourceServiceRequiredSize)) {
		D2RL::LogError(context, "Show Items HUD Button: ResourceService unavailable.");
		return false;
	}
	if (context->QueryService(&g_panels) != D2RL::ServiceQueryResult::Success ||
	    !D2RL::HasPanelServiceField(g_panels, D2RL::PanelServiceRequiredSize)) {
		D2RL::LogError(context, "Show Items HUD Button: PanelService unavailable.");
		return false;
	}
	if (context->QueryService(&g_widgets) != D2RL::ServiceQueryResult::Success ||
	    !D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceRequiredSize)) {
		D2RL::LogError(context, "Show Items HUD Button: WidgetService unavailable.");
		return false;
	}
	if (context->QueryService(&g_lifecycle) != D2RL::ServiceQueryResult::Success ||
	    !D2RL::HasLifecycleServiceField(g_lifecycle, D2RL::LifecycleServiceRequiredSize)) {
		D2RL::LogError(context, "Show Items HUD Button: LifecycleService unavailable.");
		return false;
	}
	if (context->QueryService(&g_shared) != D2RL::ServiceQueryResult::Success ||
	    !D2RL::HasSharedEventServiceField(g_shared, D2RL::SharedEventServiceRequiredSize)) {
		D2RL::LogError(context, "Show Items HUD Button: SharedEventService unavailable.");
		return false;
	}
	if (context->QueryService(&g_threads) != D2RL::ServiceQueryResult::Success ||
	    !D2RL::HasThreadServiceField(g_threads, D2RL::ThreadServiceRequiredSize)) {
		D2RL::LogError(context, "Show Items HUD Button: ThreadService unavailable.");
		return false;
	}
	if (context->QueryService(&g_overlay) != D2RL::ServiceQueryResult::Success ||
	    !D2RL::HasOverlayServiceField(g_overlay, D2RL::OverlayServiceRequiredSize)) {
		D2RL::LogError(context, "Show Items HUD Button: OverlayService unavailable.");
		return false;
	}

	LoadPluginConfig(context);
	g_dockX = kFallbackX + g_cfgOffsetX;
	g_dockY = kFallbackY + g_cfgOffsetY;
	g_panelLayoutJson = BuildPanelLayoutJson(g_dockX, g_dockY);

	if (!RegisterStaticResource(context, "data/hd/global/ui/d2rloader/show-items-button/eye-on.sprite", kEyeOnSprite, sizeof(kEyeOnSprite)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/show-items-button/eye-on.lowend.sprite", kEyeOnLowendSprite, sizeof(kEyeOnLowendSprite)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/show-items-button/eye-off.sprite", kEyeOffSprite, sizeof(kEyeOffSprite)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/show-items-button/eye-off.lowend.sprite", kEyeOffLowendSprite, sizeof(kEyeOffLowendSprite)) ||
	    !RegisterStaticResource(context, "data/global/ui/layouts/show-items-button/ShowItemsButtonhd.json", g_panelLayoutJson.data(), g_panelLayoutJson.size())) {
		D2RL::LogError(context, "Show Items HUD Button: failed to register UI resources.");
		return false;
	}

	const D2RL::Panels::PanelRegistration panelReg {
		.structSize = D2RL::Panels::PanelRegistrationSize,
		.flags      = D2RL::Panels::PanelFlags::None,
		.localId    = kPanelLocalId,
	};
	if (g_panels->registerPanel(context, &panelReg, &g_panelHandle) != D2RL::Panels::Result::Success) {
		D2RL::LogError(context, "Show Items HUD Button: failed to register HUD button panel.");
		return false;
	}

	const D2RL::SharedEvents::UiMessageListener uiListener {
		.structSize = D2RL::SharedEvents::UiMessageListenerSize,
		.flags      = 0,
		.priority   = 100,
		.reserved   = 0,
		.callback   = OnUiMessage,
		.userData   = nullptr,
	};
	D2RL::SharedEvents::ListenerHandle uiListenerHandle = D2RL::SharedEvents::InvalidHandle;
	if (g_shared->registerUiMessageListener(context, &uiListener, &uiListenerHandle) != D2RL::SharedEvents::Result::Success) {
		D2RL::LogError(context, "Show Items HUD Button: failed to register UI message listener.");
		return false;
	}

	for (auto kind : { D2RL::Lifecycle::GameplayEventKind::LocalPlayerReady, D2RL::Lifecycle::GameplayEventKind::GameLeft }) {
		const D2RL::Lifecycle::GameplayEventListener listener {
			.structSize = D2RL::Lifecycle::GameplayEventListenerSize,
			.flags      = 0,
			.kind       = kind,
			.reserved   = 0,
			.callback   = OnGameplayEvent,
			.userData   = nullptr,
		};
		D2RL::Lifecycle::ListenerHandle h = D2RL::Lifecycle::InvalidHandle;
		if (g_lifecycle->registerGameplayEventListener(context, &listener, &h) != D2RL::Lifecycle::Result::Success) {
			D2RL::LogError(context, "Show Items HUD Button: failed to register gameplay lifecycle listener.");
			return false;
		}
	}

	const D2RL::Overlay::CallbackRegistration overlayReg {
		.structSize = D2RL::Overlay::CallbackRegistrationSize,
		.flags      = 0,
		.phase      = D2RL::Overlay::Phase::AfterGameUi,
		.priority   = 0,
		.callback   = OnOverlayFrame,
		.userData   = nullptr,
	};
	D2RL::Overlay::CallbackHandle overlayHandle = D2RL::Overlay::InvalidCallbackHandle;
	if (g_overlay->registerFrameCallback(context, &overlayReg, &overlayHandle) != D2RL::Overlay::Result::Success) {
		D2RL::LogError(context, "Show Items HUD Button: failed to register overlay frame callback.");
		return false;
	}

	g_stopping.store(false, std::memory_order_release);
	D2RL::LogInfoF(context, "Show Items HUD Button %s loaded.", kPluginInfo.version);
	return true;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept {
	g_stopping.store(true, std::memory_order_release);
	g_inGame.store(false, std::memory_order_release);
	g_tapPhase.store(0, std::memory_order_release);
}
