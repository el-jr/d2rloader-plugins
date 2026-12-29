#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <D2RLPlugin/api.h>
#include "embedded_sprites.h"

#include <atomic>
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
	.name        = "Show Items HUD Indicator",
	.version     = "2.2.3",
	.author      = "Juni",
	.description = "Displays a non-clickable HUD indicator showing whether Show Items is ON or OFF in M&K and Controller modes.",
	.flags       = D2RL::PluginFlags::Client,
	.reserved    = { 0, 0, 0, 0 },
};

static constexpr const char* kPanelLocalId  = "ShowItemsButton";
static constexpr const char* kPanelFullName = "show-items-button/ShowItemsButton";

static constexpr char kDefaultConfigToml[] =
	"# Show Items HUD Indicator settings\n"
	"# Restart D2R after editing this file.\n"
	"\n"
	"[show-items-button]\n"
	"# Set false to disable the HUD indicator without removing the plugin.\n"
	"enabled = true\n"
	"\n"
	"# Optional fine-tuning offset (in HD UI pixels) on top of automatic docking\n"
	"# onto the native HUD Party button slot in Mouse & Keyboard mode.\n"
	"offset_x = 0\n"
	"offset_y = 0\n"
	"\n"
	"# Optional fine-tuning offset (in HD UI pixels) on top of automatic docking\n"
	"# onto the center ornate square (between RT and belt) in Controller mode.\n"
	"controller_offset_x = 0\n"
	"controller_offset_y = 0\n";

// Exact native MiniMenuParty slot inside hudpanelhd.json (M&K):
// HUDPanel (-1454, -412) + MiniMenu (716, 330) + MiniMenuParty (352, -6) = (-386, -88)
constexpr int kFallbackX           = -386;
constexpr int kFallbackY           = -88;

// Exact native LevelUpButton center ornate square inside controller/hudpanelhd.json:
// HUDPanel (-1473, -417) + LevelUpButton (1411, 265, 124x121) -> centered 72x72 = (-36, -127)
constexpr int kControllerFallbackX = -36;
constexpr int kControllerFallbackY = -127;

constexpr int kIconSize            = 72;

bool        g_cfgEnabled          = true;
int         g_cfgOffsetX          = 0;
int         g_cfgOffsetY          = 0;
int         g_cfgCtrlOffsetX      = 0;
int         g_cfgCtrlOffsetY      = 0;
std::string g_panelLayoutJson;
std::string g_ctrlPanelLayoutJson;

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
		} else if (std::strcmp(line, "controller_offset_x") == 0) {
			g_cfgCtrlOffsetX = static_cast<int>(std::strtol(val, nullptr, 10));
		} else if (std::strcmp(line, "controller_offset_y") == 0) {
			g_cfgCtrlOffsetY = static_cast<int>(std::strtol(val, nullptr, 10));
		}
	}
	D2RL::LogInfoF(ctx, "Show Items HUD Indicator config: enabled=%s, offset=(%d,%d), controller_offset=(%d,%d).",
		g_cfgEnabled ? "true" : "false", g_cfgOffsetX, g_cfgOffsetY, g_cfgCtrlOffsetX, g_cfgCtrlOffsetY);
}

static std::string BuildPanelLayoutJson(int priority, int x, int y) {
	char buf[2048] {};
	std::snprintf(buf, sizeof(buf),
		"{\n"
		"  \"type\": \"Panel\",\n"
		"  \"name\": \"show-items-button/ShowItemsButton\",\n"
		"  \"fields\": {\n"
		"    \"priority\": %d,\n"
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
		"      \"type\": \"ImageWidget\",\n"
		"      \"name\": \"ImgOn\",\n"
		"      \"fields\": {\n"
		"        \"rect\": { \"x\": %d, \"y\": %d, \"width\": %d, \"height\": %d },\n"
		"        \"filename\": \"d2rloader/show-items-button/eye-on\",\n"
		"        \"frame\": 0\n"
		"      }\n"
		"    },\n"
		"    {\n"
		"      \"type\": \"ImageWidget\",\n"
		"      \"name\": \"ImgOff\",\n"
		"      \"fields\": {\n"
		"        \"rect\": { \"x\": %d, \"y\": %d, \"width\": %d, \"height\": %d },\n"
		"        \"filename\": \"d2rloader/show-items-button/eye-off\",\n"
		"        \"frame\": 0\n"
		"      }\n"
		"    }\n"
		"  ]\n"
		"}\n",
		priority, x, y, kIconSize, kIconSize, x, y, kIconSize, kIconSize);
	return std::string(buf);
}

const D2RL::ResourceService*  g_resources = nullptr;
const D2RL::PanelService*     g_panels    = nullptr;
const D2RL::WidgetService*    g_widgets   = nullptr;
const D2RL::LifecycleService* g_lifecycle = nullptr;
const D2RL::ThreadService*    g_threads   = nullptr;
const D2RL::OverlayService*   g_overlay   = nullptr;
const D2RL::InputService*     g_input     = nullptr;

D2RL::Panels::RegistrationHandle g_panelHandle = D2RL::Panels::InvalidHandle;

D2RL::Widgets::WidgetHandle g_ourPanel       = D2RL::Widgets::InvalidHandle;
D2RL::Widgets::WidgetHandle g_originProbe    = D2RL::Widgets::InvalidHandle;
D2RL::Widgets::WidgetHandle g_imgOn          = D2RL::Widgets::InvalidHandle;
D2RL::Widgets::WidgetHandle g_imgOff         = D2RL::Widgets::InvalidHandle;
D2RL::Widgets::WidgetHandle g_showItemsPanel = D2RL::Widgets::InvalidHandle;
D2RL::Widgets::WidgetHandle g_hudPanel       = D2RL::Widgets::InvalidHandle;
D2RL::Widgets::WidgetHandle g_partyBtn       = D2RL::Widgets::InvalidHandle;
D2RL::Widgets::WidgetHandle g_levelUpBtn     = D2RL::Widgets::InvalidHandle;

std::atomic<bool> g_inGame { false };
std::atomic<bool> g_stopping { false };
std::atomic<bool> g_uiSyncPending { false };
std::atomic<bool> g_forceUiRefresh { false };
std::atomic<bool> g_resetHandles { false };
std::atomic<bool> g_controllerShowItems { false };

std::atomic<uint64_t> g_lastSyncFrame { 0 };
int      g_lastShowState          = -1;
int      g_lastHudVisible         = -1;
int      g_lastIsController       = -1;
int      g_modeSwitchResyncTicks  = 0;
int      g_dockX                  = kFallbackX;
int      g_dockY                  = kFallbackY;
int      g_lastDockX              = -99999;
int      g_lastDockY              = -99999;

static void ClearCachedHandles() noexcept {
	g_ourPanel       = D2RL::Widgets::InvalidHandle;
	g_originProbe    = D2RL::Widgets::InvalidHandle;
	g_imgOn          = D2RL::Widgets::InvalidHandle;
	g_imgOff         = D2RL::Widgets::InvalidHandle;
	g_showItemsPanel = D2RL::Widgets::InvalidHandle;
	g_hudPanel       = D2RL::Widgets::InvalidHandle;
	g_partyBtn       = D2RL::Widgets::InvalidHandle;
	g_levelUpBtn     = D2RL::Widgets::InvalidHandle;
	g_lastShowState  = -1;
	g_lastHudVisible = -1;
	g_lastDockX      = -99999;
	g_lastDockY      = -99999;
}

static void ResolveIndicatorHandles(const D2RL::PluginContext* ctx) noexcept {
	if (g_ourPanel == D2RL::Widgets::InvalidHandle) {
		g_widgets->findPanel(ctx, kPanelFullName, &g_ourPanel);
	}
	if (g_ourPanel == D2RL::Widgets::InvalidHandle) {
		return;
	}
	if (g_originProbe == D2RL::Widgets::InvalidHandle) {
		g_widgets->findWidget(ctx, g_ourPanel, "OriginProbe", &g_originProbe);
	}
	if (g_imgOn == D2RL::Widgets::InvalidHandle) {
		g_widgets->findWidget(ctx, g_ourPanel, "ImgOn", &g_imgOn);
	}
	if (g_imgOff == D2RL::Widgets::InvalidHandle) {
		g_widgets->findWidget(ctx, g_ourPanel, "ImgOff", &g_imgOff);
	}
}

static void SyncUiOnUiThread(const D2RL::PluginContext* ctx, void*) noexcept {
	g_uiSyncPending.store(false, std::memory_order_release);

	if (ctx == nullptr || g_stopping.load(std::memory_order_acquire) || !g_cfgEnabled) {
		return;
	}

	if (g_resetHandles.exchange(false, std::memory_order_acq_rel)) {
		ClearCachedHandles();
		g_lastIsController = -1;
		g_modeSwitchResyncTicks = 0;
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
		g_lastIsController = -1;
		return;
	}

	// Query live UI state (Controller vs M&K input mode, open panels, pause/NPC dialogs)
	bool haveUiState  = false;
	bool isController = false;
	D2RL::Panels::UiState uiState {};
	if (D2RL::HasPanelServiceField(g_panels, D2RL::PanelServiceGetUiStateFieldEnd)) {
		uiState.structSize = D2RL::Panels::UiStateSize;
		if (g_panels->getUiState(ctx, &uiState) == D2RL::Panels::Result::Success) {
			haveUiState  = true;
			isController = (uiState.flags & D2RL::Panels::UiControllerInput) != 0;
		}
	}

	const int curController = isController ? 1 : 0;
	if (g_lastIsController != -1 && curController != g_lastIsController) {
		// Input mode swapped live (M&K <-> Controller): clear cached handles and re-sample for a few ticks
		ClearCachedHandles();
		g_modeSwitchResyncTicks = 8;
	}
	g_lastIsController = curController;

	if (g_modeSwitchResyncTicks > 0) {
		--g_modeSwitchResyncTicks;
		ClearCachedHandles();
	}

	const bool forceRefresh = g_forceUiRefresh.exchange(false, std::memory_order_acq_rel);

	if (!isOpen) {
		if (havePanelInfo && panelInfo.presentationState == D2RL::Panels::PresentationState::Unknown) {
			g_panels->closePanel(ctx, g_panelHandle);
		}
		ClearCachedHandles();
		if (g_panels->openPanel(ctx, g_panelHandle) == D2RL::Panels::Result::Success) {
			ResolveIndicatorHandles(ctx);
			D2RL::LogInfo(ctx, "Show Items HUD Indicator: HUD indicator panel opened.");
		} else {
			return;
		}
	} else if (forceRefresh) {
		ClearCachedHandles();
		ResolveIndicatorHandles(ctx);
	}

	if (g_imgOn == D2RL::Widgets::InvalidHandle || g_imgOff == D2RL::Widgets::InvalidHandle) {
		ResolveIndicatorHandles(ctx);
		if (g_imgOn == D2RL::Widgets::InvalidHandle || g_imgOff == D2RL::Widgets::InvalidHandle) {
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

	// In Controller mode, hide the HUD indicator whenever a full-screen menu/dialog is open over the HUD
	if (isController && haveUiState) {
		constexpr uint64_t kAutomapBit = 1ULL << static_cast<uint32_t>(D2RL::Panels::StockPanel::Automap);
		const uint64_t nonAutomapPanels = uiState.openStockPanels & ~kAutomapBit;
		const uint32_t blockingFlags =
			D2RL::Panels::UiPauseMenuOpen | D2RL::Panels::UiNpcDialogOpen | D2RL::Panels::UiBlocksWorldActions;
		if (nonAutomapPanels != 0 || (uiState.flags & blockingFlags) != 0) {
			hudVisible = false;
		}
	}

	// Auto-dock onto the appropriate native HUD slot for the active input mode
	const bool hasScreenRect =
		g_originProbe != D2RL::Widgets::InvalidHandle &&
		D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceGetWidgetScreenRectFieldEnd);

	if (isController) {
		g_dockX = kControllerFallbackX + g_cfgCtrlOffsetX;
		g_dockY = kControllerFallbackY + g_cfgCtrlOffsetY;
		if (g_hudPanel != D2RL::Widgets::InvalidHandle) {
			if (g_levelUpBtn == D2RL::Widgets::InvalidHandle) {
				g_widgets->findWidget(ctx, g_hudPanel, "LevelUpButton", &g_levelUpBtn);
			}
			if (g_levelUpBtn != D2RL::Widgets::InvalidHandle && hasScreenRect) {
				D2RL::Widgets::ScreenRect slotRect {};
				D2RL::Widgets::ScreenRect probeRect {};
				if (g_widgets->getWidgetScreenRect(ctx, g_levelUpBtn, &slotRect) == D2RL::Widgets::Result::Success &&
				    g_widgets->getWidgetScreenRect(ctx, g_originProbe, &probeRect) == D2RL::Widgets::Result::Success &&
				    probeRect.width > 1.0f && slotRect.width > 1.0f && slotRect.height > 1.0f) {
					const float scale   = probeRect.width / 100.0f;
					const float centerX = slotRect.x + slotRect.width * 0.5f;
					const float centerY = slotRect.y + slotRect.height * 0.5f;
					g_dockX = static_cast<int>(std::lround((centerX - probeRect.x) / scale - kIconSize * 0.5f)) + g_cfgCtrlOffsetX;
					g_dockY = static_cast<int>(std::lround((centerY - probeRect.y) / scale - kIconSize * 0.5f)) + g_cfgCtrlOffsetY;
				}
			}
		}
	} else {
		g_dockX = kFallbackX + g_cfgOffsetX;
		g_dockY = kFallbackY + g_cfgOffsetY;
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
				if (hasScreenRect) {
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
	}

	bool showItemsOn = false;
	if (isController) {
		// In Controller mode, D2R keeps ShowItemsPanel visible=true at all times (for nearest-item targeting),
		// so we track the toggle state via LB (LeftBumper) presses synced from M&K ShowItemsPanel state.
		showItemsOn = g_controllerShowItems.load(std::memory_order_acquire);
	} else {
		if (g_showItemsPanel == D2RL::Widgets::InvalidHandle) {
			g_widgets->findPanel(ctx, "ShowItemsPanel", &g_showItemsPanel);
		}
		if (g_showItemsPanel != D2RL::Widgets::InvalidHandle &&
		    D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceGetWidgetStateFieldEnd)) {
			D2RL::Widgets::State showState {};
			if (g_widgets->getWidgetState(ctx, g_showItemsPanel, &showState) == D2RL::Widgets::Result::Success) {
				showItemsOn = showState.visible;
			} else {
				g_showItemsPanel = D2RL::Widgets::InvalidHandle;
				g_widgets->findPanel(ctx, "ShowItemsPanel", &g_showItemsPanel);
				if (g_showItemsPanel != D2RL::Widgets::InvalidHandle &&
				    g_widgets->getWidgetState(ctx, g_showItemsPanel, &showState) == D2RL::Widgets::Result::Success) {
					showItemsOn = showState.visible;
				}
			}
		}
		// Keep controller toggle state synced with M&K ground truth
		g_controllerShowItems.store(showItemsOn, std::memory_order_release);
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
		const D2RL::Widgets::Rect activeRect { g_dockX, g_dockY, kIconSize, kIconSize };
		const D2RL::Widgets::Rect hiddenRect { -9999, -9999, 0, 0 };
		bool stale = false;
		if (g_imgOn != D2RL::Widgets::InvalidHandle) {
			if (hasRect && g_widgets->setWidgetRect(ctx, g_imgOn, showOn ? &activeRect : &hiddenRect) != D2RL::Widgets::Result::Success) stale = true;
			if (g_widgets->setWidgetVisible(ctx, g_imgOn, showOn) != D2RL::Widgets::Result::Success) stale = true;
		}
		if (g_imgOff != D2RL::Widgets::InvalidHandle) {
			if (hasRect && g_widgets->setWidgetRect(ctx, g_imgOff, showOff ? &activeRect : &hiddenRect) != D2RL::Widgets::Result::Success) stale = true;
			if (g_widgets->setWidgetVisible(ctx, g_imgOff, showOff) != D2RL::Widgets::Result::Success) stale = true;
		}
		if (stale) {
			ClearCachedHandles();
		}
	}
}

static void __cdecl OnOverlayFrame(const D2RL::PluginContext* ctx, const D2RL::Overlay::Frame* frame, void*) noexcept {
	if (ctx == nullptr || frame == nullptr || !g_cfgEnabled || g_stopping.load(std::memory_order_acquire)) {
		return;
	}
	if (!g_inGame.load(std::memory_order_acquire)) {
		return;
	}

	const uint64_t f = frame->frameNumber;

	// Queue UI state sync every 3 frames (~30-50ms)
	if (f >= g_lastSyncFrame.load(std::memory_order_acquire) + 3 && g_threads != nullptr) {
		bool expected = false;
		if (g_uiSyncPending.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
			g_lastSyncFrame.store(f, std::memory_order_release);
			if (g_threads->runOnUiThread(ctx, SyncUiOnUiThread, nullptr) != D2RL::Threads::Result::Success) {
				g_uiSyncPending.store(false, std::memory_order_release);
			}
		}
	}
}

static void __cdecl OnGameplayEvent(const D2RL::PluginContext* context, const D2RL::Lifecycle::GameplayEvent* event, void*) noexcept {
	if (context == nullptr || g_stopping.load(std::memory_order_acquire) ||
	    !D2RL::Lifecycle::HasGameplayEventField(event, D2RL::Lifecycle::GameplayEventRequiredSize)) {
		return;
	}

	switch (event->kind) {
		case D2RL::Lifecycle::GameplayEventKind::LocalPlayerReady:
			g_inGame.store(true, std::memory_order_release);
			g_controllerShowItems.store(false, std::memory_order_release);
			g_forceUiRefresh.store(true, std::memory_order_release);
			g_resetHandles.store(true, std::memory_order_release);
			g_lastSyncFrame.store(0, std::memory_order_release);
			if (g_threads != nullptr) {
				g_threads->runOnUiThread(context, SyncUiOnUiThread, nullptr);
			}
			break;

		case D2RL::Lifecycle::GameplayEventKind::GameLeft:
			g_inGame.store(false, std::memory_order_release);
			g_controllerShowItems.store(false, std::memory_order_release);
			g_resetHandles.store(true, std::memory_order_release);
			if (g_threads != nullptr) {
				g_threads->runOnUiThread(context, SyncUiOnUiThread, nullptr);
			}
			break;

		default:
			break;
	}
}

static auto __cdecl OnControllerInput(const D2RL::PluginContext* ctx, D2RL::Input::InputEvent* event, void*) noexcept -> D2RL::Input::InputEventResult {
	if (ctx == nullptr || event == nullptr || g_stopping.load(std::memory_order_acquire) || !g_cfgEnabled) {
		return D2RL::Input::InputEventResult::Native;
	}
	if (!g_inGame.load(std::memory_order_acquire)) {
		return D2RL::Input::InputEventResult::Native;
	}
	if (event->kind == D2RL::Input::InputEventKind::Down &&
	    event->code == static_cast<uint32_t>(D2RL::Input::ControllerButton::LeftBumper)) {
		bool canToggle = true;
		if (g_panels != nullptr && D2RL::HasPanelServiceField(g_panels, D2RL::PanelServiceGetUiStateFieldEnd)) {
			D2RL::Panels::UiState uiState {};
			uiState.structSize = D2RL::Panels::UiStateSize;
			if (g_panels->getUiState(ctx, &uiState) == D2RL::Panels::Result::Success) {
				constexpr uint64_t kAutomapBit = 1ULL << static_cast<uint32_t>(D2RL::Panels::StockPanel::Automap);
				const uint64_t nonAutomapPanels = uiState.openStockPanels & ~kAutomapBit;
				const uint32_t blockingFlags =
					D2RL::Panels::UiPauseMenuOpen | D2RL::Panels::UiNpcDialogOpen |
					D2RL::Panels::UiBlocksWorldActions | D2RL::Panels::UiChatOpen | D2RL::Panels::UiTextEntryActive;
				if (nonAutomapPanels != 0 || (uiState.flags & blockingFlags) != 0) {
					canToggle = false;
				}
			}
		}
		if (canToggle) {
			g_controllerShowItems.store(!g_controllerShowItems.load(std::memory_order_acquire), std::memory_order_release);
		}
	}
	return D2RL::Input::InputEventResult::Native;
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
		D2RL::LogError(context, "Show Items HUD Indicator: ResourceService unavailable.");
		return false;
	}
	if (context->QueryService(&g_panels) != D2RL::ServiceQueryResult::Success ||
	    !D2RL::HasPanelServiceField(g_panels, D2RL::PanelServiceRequiredSize)) {
		D2RL::LogError(context, "Show Items HUD Indicator: PanelService unavailable.");
		return false;
	}
	if (context->QueryService(&g_widgets) != D2RL::ServiceQueryResult::Success ||
	    !D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceRequiredSize)) {
		D2RL::LogError(context, "Show Items HUD Indicator: WidgetService unavailable.");
		return false;
	}
	if (context->QueryService(&g_lifecycle) != D2RL::ServiceQueryResult::Success ||
	    !D2RL::HasLifecycleServiceField(g_lifecycle, D2RL::LifecycleServiceRequiredSize)) {
		D2RL::LogError(context, "Show Items HUD Indicator: LifecycleService unavailable.");
		return false;
	}
	if (context->QueryService(&g_threads) != D2RL::ServiceQueryResult::Success ||
	    !D2RL::HasThreadServiceField(g_threads, D2RL::ThreadServiceRequiredSize)) {
		D2RL::LogError(context, "Show Items HUD Indicator: ThreadService unavailable.");
		return false;
	}
	if (context->QueryService(&g_overlay) != D2RL::ServiceQueryResult::Success ||
	    !D2RL::HasOverlayServiceField(g_overlay, D2RL::OverlayServiceRequiredSize)) {
		D2RL::LogError(context, "Show Items HUD Indicator: OverlayService unavailable.");
		return false;
	}
	if (context->QueryService(&g_input) == D2RL::ServiceQueryResult::Success &&
	    D2RL::HasInputServiceField(g_input, D2RL::InputServiceRegisterInputListenerFieldEnd)) {
		const D2RL::Input::InputListenerRegistration inputReg {
			.structSize = D2RL::Input::InputListenerRegistrationSize,
			.flags      = 0,
			.priority   = 0,
			.reserved   = 0,
			.stage      = D2RL::Input::InputStage::First,
			.devices    = static_cast<uint32_t>(D2RL::Input::InputDeviceMask::Controller),
			.events     = static_cast<uint32_t>(D2RL::Input::InputEventMask::ControllerButton),
			.reserved1  = 0,
			.callback   = OnControllerInput,
			.userData   = nullptr,
		};
		D2RL::Input::ListenerHandle inputHandle = D2RL::Input::InvalidListenerHandle;
		if (g_input->registerInputListener(context, &inputReg, &inputHandle) != D2RL::Input::Result::Success) {
			D2RL::LogWarn(context, "Show Items HUD Indicator: failed to register controller input listener.");
		}
	}

	LoadPluginConfig(context);
	g_dockX = kFallbackX + g_cfgOffsetX;
	g_dockY = kFallbackY + g_cfgOffsetY;
	g_panelLayoutJson     = BuildPanelLayoutJson(101, kFallbackX + g_cfgOffsetX, kFallbackY + g_cfgOffsetY);
	g_ctrlPanelLayoutJson = BuildPanelLayoutJson(-2,  kControllerFallbackX + g_cfgCtrlOffsetX, kControllerFallbackY + g_cfgCtrlOffsetY);

	if (!RegisterStaticResource(context, "data/hd/global/ui/d2rloader/show-items-button/eye-on.sprite", kEyeOnSprite, sizeof(kEyeOnSprite)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/show-items-button/eye-on.lowend.sprite", kEyeOnLowendSprite, sizeof(kEyeOnLowendSprite)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/show-items-button/eye-off.sprite", kEyeOffSprite, sizeof(kEyeOffSprite)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/show-items-button/eye-off.lowend.sprite", kEyeOffLowendSprite, sizeof(kEyeOffLowendSprite)) ||
	    !RegisterStaticResource(context, "data/global/ui/layouts/show-items-button/ShowItemsButtonhd.json", g_panelLayoutJson.data(), g_panelLayoutJson.size()) ||
	    !RegisterStaticResource(context, "data/global/ui/layouts/controller/show-items-button/ShowItemsButtonhd.json", g_ctrlPanelLayoutJson.data(), g_ctrlPanelLayoutJson.size())) {
		D2RL::LogError(context, "Show Items HUD Indicator: failed to register UI resources.");
		return false;
	}

	const D2RL::Panels::PanelRegistration panelReg {
		.structSize = D2RL::Panels::PanelRegistrationSize,
		.flags      = D2RL::Panels::PanelFlags::None,
		.localId    = kPanelLocalId,
	};
	if (g_panels->registerPanel(context, &panelReg, &g_panelHandle) != D2RL::Panels::Result::Success) {
		D2RL::LogError(context, "Show Items HUD Indicator: failed to register HUD indicator panel.");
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
			D2RL::LogError(context, "Show Items HUD Indicator: failed to register gameplay lifecycle listener.");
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
		D2RL::LogError(context, "Show Items HUD Indicator: failed to register overlay frame callback.");
		return false;
	}

	g_stopping.store(false, std::memory_order_release);
	D2RL::LogInfoF(context, "Show Items HUD Indicator %s loaded.", kPluginInfo.version);
	return true;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept {
	g_stopping.store(true, std::memory_order_release);
	g_inGame.store(false, std::memory_order_release);
}
