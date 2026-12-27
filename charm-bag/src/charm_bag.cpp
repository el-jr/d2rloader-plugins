// Charm Bag — Native D2RLoader Plugin (PluginSDK v0.6.0, pure SDK, zero native hooks)
// Adds a dedicated 10x4 charm inventory with custom companion MPQ art/layouts,
// inventory toggle button, rebindable hotkey, inactive charm tint, and Ctrl+click move.

#include <D2RLPlugin/api.h>

#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr const char* kPluginId      = "charm-bag";
constexpr const char* kPluginName    = "Charm Bag";
constexpr const char* kPluginVersion = "1.1.19";
constexpr uint32_t    kGridWidth     = 10;
constexpr uint32_t    kGridHeight    = 4;

static constexpr D2RL::PluginInfo kPluginInfo {
	.infoSize    = D2RL::PluginInfoSize,
	.abiVersion  = D2RL_PLUGIN_ABI_VERSION,
	.id          = kPluginId,
	.name        = kPluginName,
	.version     = kPluginVersion,
	.author      = "Juni",
	.description = "Dedicated 10x4 charm inventory with Ctrl+click support.",
	.flags       = D2RL::PluginFlags::Shared,
	.reserved    = {},
};

struct Settings {
	bool                                           allowInventoryCharms  = false;
	D2RL::Inventory::PlayerPageInactiveCharmTint   inactiveCharmTint     = D2RL::Inventory::PlayerPageInactiveCharmTint::Yellow;
	const char*                                    inactiveCharmTintName = "yellow";
	bool                                           injectInventoryButton = true;
	bool                                           ctrlClickMove         = true;
};

Settings                                  g_settings {};
const D2RL::PluginContext*                g_ctx {};
const D2RL::InventoryService*             g_inventory {};
const D2RL::PanelService*                 g_panels {};
const D2RL::WidgetService*                g_widgets {};
const D2RL::SharedEventService*           g_shared {};
const D2RL::OverlayService*               g_overlay {};
const D2RL::ThreadService*                g_threads {};
const D2RL::InputService*                 g_input {};
const D2RL::ItemService*                  g_items {};
const D2RL::ItemInteractionService*       g_interactions {};

D2RL::Inventory::PageRegistrationHandle   g_pageHandle            = D2RL::Inventory::InvalidHandle;
D2RL::Panels::RegistrationHandle          g_panelHandle           = D2RL::Panels::InvalidHandle;
D2RL::Panels::RegistrationHandle          g_controllerPanelHandle = D2RL::Panels::InvalidHandle;
D2RL::Panels::ControllerRouteHandle       g_controllerRouteHandle = D2RL::Panels::InvalidControllerRouteHandle;
D2RL::Panels::ChildLayoutHandle           g_buttonLayoutHandle    = D2RL::Panels::InvalidChildLayoutHandle;
D2RL::Input::ActionHandle                 g_toggleActionHandle    = D2RL::Input::InvalidHandle;
D2RL::ItemInteractions::ListenerHandle    g_itemInteractHandle    = D2RL::ItemInteractions::InvalidHandle;
D2RL::SharedEvents::ListenerHandle        g_uiMsgHandle           = D2RL::SharedEvents::InvalidHandle;
D2RL::Overlay::CallbackHandle             g_overlayHandle         = D2RL::Overlay::InvalidCallbackHandle;
D2RL::Widgets::WidgetHandle               g_boundGemPanel         = D2RL::Widgets::InvalidHandle;
std::atomic<bool>                         g_gemSyncPending { false };
std::atomic<bool>                         g_stopping { false };
uint64_t                                  g_lastGemSyncFrame      = 0;
bool                                      g_chatGemActivated      = false;
std::chrono::steady_clock::time_point     g_lastGemClick {};

std::string Trim(std::string_view sv) {
	const auto first = sv.find_first_not_of(" \t\r\n");
	if (first == std::string_view::npos) return {};
	const auto last = sv.find_last_not_of(" \t\r\n");
	return std::string(sv.substr(first, last - first + 1));
}

std::string Unquote(std::string s) {
	if (const auto hash = s.find('#'); hash != std::string::npos) {
		s = Trim(std::string_view(s).substr(0, hash));
	}
	if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
		s = s.substr(1, s.size() - 2);
	}
	return s;
}

void LoadConfig() noexcept {
	(void)g_ctx->EnsureConfig();
	uint32_t          required = 0;
	std::vector<char> buf(4096);
	if (!g_ctx->ReadConfig(buf.data(), static_cast<uint32_t>(buf.size()), &required)) {
		if (required <= buf.size()) {
			g_ctx->LogWarn("Charm Bag: could not read charm-bag.toml; using defaults.");
			return;
		}
		buf.resize(required);
		if (!g_ctx->ReadConfig(buf.data(), static_cast<uint32_t>(buf.size()), &required)) {
			g_ctx->LogWarn("Charm Bag: could not read charm-bag.toml; using defaults.");
			return;
		}
	}

	const std::string_view text(buf.data(), std::strlen(buf.data()));
	size_t                 pos = 0;
	while (pos < text.size()) {
		size_t end = text.find('\n', pos);
		if (end == std::string_view::npos) end = text.size();
		const std::string line = Trim(text.substr(pos, end - pos));
		pos                    = end + 1;
		if (line.empty() || line[0] == '#' || line[0] == '[') continue;
		const auto eq = line.find('=');
		if (eq == std::string::npos) continue;
		const std::string key = Trim(std::string_view(line).substr(0, eq));
		const std::string val = Unquote(Trim(std::string_view(line).substr(eq + 1)));

		if (key == "allow_inventory_charms") {
			g_settings.allowInventoryCharms = (val == "true");
		} else if (key == "inject_inventory_button") {
			g_settings.injectInventoryButton = (val != "false");
		} else if (key == "ctrl_click_move") {
			g_settings.ctrlClickMove = (val != "false");
		} else if (key == "inactive_charm_tint") {
			if (val == "red") {
				g_settings.inactiveCharmTint     = D2RL::Inventory::PlayerPageInactiveCharmTint::Red;
				g_settings.inactiveCharmTintName = "red";
			} else if (val == "green") {
				g_settings.inactiveCharmTint     = D2RL::Inventory::PlayerPageInactiveCharmTint::Green;
				g_settings.inactiveCharmTintName = "green";
			} else if (val == "blue") {
				g_settings.inactiveCharmTint     = D2RL::Inventory::PlayerPageInactiveCharmTint::Blue;
				g_settings.inactiveCharmTintName = "blue";
			} else if (val == "pale_red") {
				g_settings.inactiveCharmTint     = D2RL::Inventory::PlayerPageInactiveCharmTint::PaleRed;
				g_settings.inactiveCharmTintName = "pale_red";
			} else {
				g_settings.inactiveCharmTint     = D2RL::Inventory::PlayerPageInactiveCharmTint::Yellow;
				g_settings.inactiveCharmTintName = "yellow";
			}
		}
	}
}

auto __cdecl CharmItemPolicy(const D2RL::PluginContext*, const D2RL::Inventory::ItemPolicyRequest* request, void*) noexcept -> D2RL::Inventory::ItemPolicyDecision {
	if (D2RL::Inventory::ItemPolicyRequestMatchesType(request, D2RL::Inventory::MakeItemTypeFourCC("char"))) {
		return D2RL::Inventory::ItemPolicyDecision::Allow;
	}
	return D2RL::Inventory::ItemPolicyDecision::Reject;
}

bool IsCharmPanelOpen() noexcept {
	if (!g_panels || !g_ctx) return false;
	for (const auto handle : { g_panelHandle, g_controllerPanelHandle }) {
		if (handle == D2RL::Panels::InvalidHandle) continue;
		D2RL::Panels::PanelInfo info {};
		info.structSize = D2RL::Panels::PanelInfoSize;
		if (g_panels->getPanelInfo(g_ctx, handle, &info) == D2RL::Panels::Result::Success
		    && info.presentationState == D2RL::Panels::PresentationState::Open) {
			return true;
		}
	}
	return false;
}

bool IsCharmCode(uint32_t code) noexcept {
	return code == D2RL::Items::MakeItemCode("cm1")
	    || code == D2RL::Items::MakeItemCode("cm2")
	    || code == D2RL::Items::MakeItemCode("cm3");
}

bool IsCharmItem(const D2RL::PluginContext* ctx, const D2RL::Items::ItemInfo& info) noexcept {
	if (g_items && D2RL::HasItemServiceField(g_items, D2RL::ItemServiceUnitReadsFieldEnd) && g_items->isItemClassOfType) {
		bool isCharm = false;
		if (g_items->isItemClassOfType(ctx, info.classId, D2RL::Inventory::MakeItemTypeFourCC("char"), &isCharm) == D2RL::Items::Result::Success) {
			return isCharm;
		}
	}
	return IsCharmCode(info.code);
}

void __cdecl OnItemMoveComplete(const D2RL::PluginContext*, const D2RL::Inventory::ItemMoveResult*, void*) noexcept {}

auto __cdecl OnItemInteraction(const D2RL::PluginContext* ctx, const D2RL::ItemInteractions::ItemInteractionEvent* event, void*) noexcept -> D2RL::ItemInteractions::Decision {
	if (!g_settings.ctrlClickMove || !event || !g_inventory || !g_items) {
		return D2RL::ItemInteractions::Decision::Continue;
	}
	if (event->action != D2RL::ItemInteractions::Action::Activate) {
		return D2RL::ItemInteractions::Decision::Continue;
	}
	if ((event->modifiers & D2RL::ItemInteractions::ModifierBit(D2RL::ItemInteractions::Modifier::Control)) == 0) {
		return D2RL::ItemInteractions::Decision::Continue;
	}
	if (!IsCharmPanelOpen()) {
		return D2RL::ItemInteractions::Decision::Continue;
	}
	if (!D2RL::HasInventoryServiceField(g_inventory, D2RL::InventoryServiceItemMoveFieldEnd) || !g_inventory->requestItemMove) {
		return D2RL::ItemInteractions::Decision::Continue;
	}

	D2RL::Items::ItemPlace target {};
	target.structSize = D2RL::Items::ItemPlaceSize;
	target.owner      = 0; // local player in client scope
	target.placement  = D2RL::Items::Placement::Automatic;

	D2RL::Items::ItemInfo info {};
	info.structSize = D2RL::Items::ItemInfoSize;
	if (g_items->getItemInfo(ctx, event->item, &info) != D2RL::Items::Result::Success || !IsCharmItem(ctx, info)) {
		return D2RL::ItemInteractions::Decision::Continue;
	}

	if (event->container == D2RL::Items::ItemContainer::Inventory) {
		target.container        = D2RL::Items::ItemContainer::CustomPage;
		target.customPageHandle = g_pageHandle;
	} else if (event->container == D2RL::Items::ItemContainer::CustomPage) {
		target.container = D2RL::Items::ItemContainer::Inventory;
	} else {
		return D2RL::ItemInteractions::Decision::Continue;
	}

	D2RL::Inventory::ItemMoveRequest req {
		.structSize = D2RL::Inventory::ItemMoveRequestSize,
		.flags      = 0,
		.item       = event->item,
		.target     = target,
		.quantity   = 0,
		.reserved   = 0,
		.callback   = OnItemMoveComplete,
		.userData   = nullptr,
	};
	uint64_t requestId = 0;
	if (g_inventory->requestItemMove(ctx, &req, &requestId) == D2RL::Inventory::Result::Success) {
		return D2RL::ItemInteractions::Decision::Consume;
	}
	return D2RL::ItemInteractions::Decision::Continue;
}

void __cdecl ToggleOnUiThread(const D2RL::PluginContext* ctx, void* userData) noexcept {
	if (!g_panels || g_panelHandle == D2RL::Panels::InvalidHandle) return;
	const auto mode = reinterpret_cast<uintptr_t>(userData);
	if (mode == 1) {
		(void)g_panels->openPanel(ctx, g_panelHandle);
	} else if (mode == 2) {
		(void)g_panels->closePanel(ctx, g_panelHandle);
	} else {
		(void)g_panels->togglePanel(ctx, g_panelHandle);
	}
}

auto __cdecl OnToggleAction(const D2RL::PluginContext* ctx, const D2RL::Input::ActionEvent* event, void*) noexcept -> D2RL::Input::ActionResult {
	if (!D2RL::Input::HasActionEventField(event, D2RL::Input::ActionEventRequiredSize)
	    || event->kind != D2RL::Input::ActionEventKind::Pressed) {
		return D2RL::Input::ActionResult::Ignored;
	}
	if (g_threads) {
		(void)g_threads->runOnUiThread(ctx, ToggleOnUiThread, nullptr);
	}
	return D2RL::Input::ActionResult::Handled;
}

auto __cdecl OnConsoleCommand(D2R::Game::Client*, const D2RL::ConsoleCommandContext* cmd, void*) noexcept -> D2RL::ConsoleCommandResult {
	const std::string arg = Trim(cmd && cmd->args ? cmd->args : "");
	uintptr_t         mode = 0;
	if (arg == "open") mode = 1;
	else if (arg == "close") mode = 2;
	else if (arg.empty() || arg == "toggle") mode = 0;
	else {
		cmd->plugin->WriteConsoleMessage("Usage: charmbag [open|close|toggle]");
		return D2RL::ConsoleCommandResult::Failed;
	}
	if (g_threads) {
		(void)g_threads->runOnUiThread(g_ctx, ToggleOnUiThread, reinterpret_cast<void*>(mode));
	}
	return D2RL::ConsoleCommandResult::Handled;
}

void ApplyChatGemVisualsOnUiThread(const D2RL::PluginContext* ctx, D2RL::Widgets::WidgetHandle panelH, bool bindEvents) noexcept {
	if (!ctx || !g_widgets || panelH == D2RL::Widgets::InvalidHandle) return;
	D2RL::Widgets::WidgetHandle gemOff = D2RL::Widgets::InvalidHandle;
	D2RL::Widgets::WidgetHandle gemOn  = D2RL::Widgets::InvalidHandle;
	(void)g_widgets->findWidget(ctx, panelH, "charm-bag/ChatGemOff", &gemOff);
	(void)g_widgets->findWidget(ctx, panelH, "charm-bag/ChatGemOn", &gemOn);
	const bool hasRect = D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceSetWidgetRectFieldEnd);
	const bool hasEvt  = D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceSetWidgetEventMessageFieldEnd);
	const D2RL::Widgets::Rect activeRect { 530, 608, 102, 105 };
	const D2RL::Widgets::Rect hiddenRect { -9999, -9999, 0, 0 };
	if (gemOff != D2RL::Widgets::InvalidHandle) {
		if (bindEvents && hasEvt) {
			(void)g_widgets->setWidgetEventMessage(ctx, gemOff, D2RL::Widgets::EventKind::Click, "CharmBag", "ToggleGem");
		}
		if (hasRect) (void)g_widgets->setWidgetRect(ctx, gemOff, g_chatGemActivated ? &hiddenRect : &activeRect);
		(void)g_widgets->setWidgetVisible(ctx, gemOff, !g_chatGemActivated);
	}
	if (gemOn != D2RL::Widgets::InvalidHandle) {
		if (bindEvents && hasEvt) {
			(void)g_widgets->setWidgetEventMessage(ctx, gemOn, D2RL::Widgets::EventKind::Click, "CharmBag", "ToggleGem");
		}
		if (hasRect) (void)g_widgets->setWidgetRect(ctx, gemOn, g_chatGemActivated ? &activeRect : &hiddenRect);
		(void)g_widgets->setWidgetVisible(ctx, gemOn, g_chatGemActivated);
	}
}

void __cdecl SyncChatGemOnUiThread(const D2RL::PluginContext* ctx, void*) noexcept {
	g_gemSyncPending.store(false, std::memory_order_release);
	if (!ctx || !g_widgets || !g_panels || g_stopping.load(std::memory_order_acquire)) return;

	D2RL::Panels::PanelInfo info {};
	info.structSize = D2RL::Panels::PanelInfoSize;
	const bool isOpen = g_panels->getPanelInfo(ctx, g_panelHandle, &info) == D2RL::Panels::Result::Success
	                 && info.presentationState == D2RL::Panels::PresentationState::Open;
	if (!isOpen) {
		g_boundGemPanel = D2RL::Widgets::InvalidHandle;
		return;
	}

	D2RL::Widgets::WidgetHandle panelH = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findPanel(ctx, "charm-bag/CharmBagPanel", &panelH) == D2RL::Widgets::Result::Success &&
	    panelH != D2RL::Widgets::InvalidHandle && panelH != g_boundGemPanel) {
		g_boundGemPanel = panelH;
		ApplyChatGemVisualsOnUiThread(ctx, panelH, true);
	}
}

void __cdecl OnOverlayFrame(const D2RL::PluginContext* ctx, const D2RL::Overlay::Frame* frame, void*) noexcept {
	if (!ctx || !frame || !g_threads || g_stopping.load(std::memory_order_acquire)) return;
	if (frame->frameNumber < g_lastGemSyncFrame + 6) return;
	bool expected = false;
	if (g_gemSyncPending.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
		g_lastGemSyncFrame = frame->frameNumber;
		if (g_threads->runOnUiThread(ctx, SyncChatGemOnUiThread, nullptr) != D2RL::Threads::Result::Success) {
			g_gemSyncPending.store(false, std::memory_order_release);
		}
	}
}

auto __cdecl OnUiMessage(const D2RL::PluginContext* ctx, const D2RL::SharedEvents::UiMessageEvent* event, void*) noexcept -> D2RL::SharedEvents::UiMessageAction {
	if (!ctx || !event || !event->target || !event->command || !g_widgets) {
		return D2RL::SharedEvents::UiMessageAction::Continue;
	}
	if (std::strcmp(event->target, "CharmBag") != 0 || std::strcmp(event->command, "ToggleGem") != 0) {
		return D2RL::SharedEvents::UiMessageAction::Continue;
	}
	const auto now = std::chrono::steady_clock::now();
	if (std::chrono::duration_cast<std::chrono::milliseconds>(now - g_lastGemClick).count() < 30) {
		return D2RL::SharedEvents::UiMessageAction::Consume;
	}
	g_lastGemClick = now;

	g_chatGemActivated = !g_chatGemActivated;
	D2RL::Widgets::WidgetHandle panelH = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findPanel(ctx, "charm-bag/CharmBagPanel", &panelH) == D2RL::Widgets::Result::Success &&
	    panelH != D2RL::Widgets::InvalidHandle) {
		g_boundGemPanel = panelH;
		ApplyChatGemVisualsOnUiThread(ctx, panelH, false);
	}
	ctx->LogInfo(g_chatGemActivated ? "Charm Bag: Gem Activated." : "Charm Bag: Gem Deactivated.");
	return D2RL::SharedEvents::UiMessageAction::Consume;
}

template <typename Service>
bool Query(const D2RL::PluginContext* ctx, const Service** out) noexcept {
	return ctx->QueryService(out) == D2RL::ServiceQueryResult::Success && *out != nullptr;
}

} // namespace

D2RL_PLUGIN_EXPORT auto D2RLoaderGetPluginInfo() noexcept -> const D2RL::PluginInfo* {
	return &kPluginInfo;
}

D2RL_PLUGIN_EXPORT auto D2RLoaderLoadPlugin(const D2RL::PluginContext* context) noexcept -> bool {
	if (!D2RL::HasContext(context)) return false;
	g_ctx = context;
	LoadConfig();

	if (!Query(context, &g_inventory)
	    || !D2RL::HasInventoryServiceField(g_inventory, D2RL::InventoryServiceConfigurePlayerPageCharmPolicyFieldEnd)
	    || !Query(context, &g_panels)
	    || !D2RL::HasPanelServiceField(g_panels, D2RL::PanelServiceRequiredSize)
	    || !Query(context, &g_threads)
	    || !D2RL::HasThreadServiceField(g_threads, D2RL::ThreadServiceRequiredSize)
	    || !Query(context, &g_input)
	    || !D2RL::HasInputServiceField(g_input, D2RL::InputServiceRequiredSize)) {
		context->LogError("Charm Bag: a required D2RLoader service is unavailable.");
		return false;
	}

	// 1. Register & configure the 10x4 custom player page
	const D2RL::Inventory::PlayerPageRegistration pageReg {
		.structSize = D2RL::Inventory::PlayerPageRegistrationSize,
		.flags      = 0,
		.logicalId  = "charm-bag",
	};
	if (g_inventory->registerPlayerPage(context, &pageReg, &g_pageHandle) != D2RL::Inventory::Result::Success) {
		context->LogError("Charm Bag: failed to register custom player page (is another charm inventory plugin active?).");
		return false;
	}

	const D2RL::Inventory::PlayerPageConfiguration gridCfg {
		.structSize = D2RL::Inventory::PlayerPageConfigurationSize,
		.flags      = 0,
		.width      = kGridWidth,
		.height     = kGridHeight,
	};
	if (g_inventory->configurePlayerPage(context, g_pageHandle, &gridCfg) != D2RL::Inventory::Result::Success) {
		context->LogError("Charm Bag: failed to configure 10x4 grid.");
		return false;
	}

	const D2RL::Inventory::PlayerPageItemPolicy itemPolicy {
		.structSize = D2RL::Inventory::PlayerPageItemPolicySize,
		.flags      = 0,
		.page       = g_pageHandle,
		.callback   = CharmItemPolicy,
		.userData   = nullptr,
	};
	if (g_inventory->configurePlayerPageItemPolicy(context, &itemPolicy) != D2RL::Inventory::Result::Success) {
		context->LogError("Charm Bag: failed to set charm-only item policy.");
		return false;
	}

	const D2RL::Inventory::PlayerPageCharmPolicyConfiguration charmPolicy {
		.structSize                = D2RL::Inventory::PlayerPageCharmPolicyConfigurationSize,
		.flags                     = static_cast<uint32_t>(g_settings.inactiveCharmTint) & D2RL::Inventory::PlayerPageInactiveCharmTintMask,
		.page                      = g_pageHandle,
		.policy                    = g_settings.allowInventoryCharms
		                                 ? D2RL::Inventory::PlayerPageCharmPolicy::StockInventoryAndPlayerPage
		                                 : D2RL::Inventory::PlayerPageCharmPolicy::PlayerPageOnly,
		.reserved                  = 0,
		.requiredInventoryItemCode = 0,
	};
	if (g_inventory->configurePlayerPageCharmPolicy(context, &charmPolicy) != D2RL::Inventory::Result::Success) {
		context->LogError("Charm Bag: failed to set charm activation policy.");
		return false;
	}

	// 2. Register Desktop & Controller Panels and bind InventoryGridWidget
	const D2RL::Panels::PanelRegistration desktopPanel {
		.structSize = D2RL::Panels::PanelRegistrationSize,
		.flags      = D2RL::Panels::PanelFlags::CloseOnEscape | D2RL::Panels::PanelFlags::GameplayLeftSlot,
		.localId    = "CharmBagPanel",
	};
	if (g_panels->registerPanel(context, &desktopPanel, &g_panelHandle) != D2RL::Panels::Result::Success) {
		context->LogError("Charm Bag: failed to register CharmBagPanel.");
		return false;
	}
	const D2RL::Panels::PlayerPageGridBinding desktopBinding {
		.structSize = D2RL::Panels::PlayerPageGridBindingSize,
		.flags      = 0,
		.panel      = g_panelHandle,
		.page       = g_pageHandle,
		.childName  = "charm-bag/InventoryGrid",
	};
	if (g_panels->bindPlayerPageGrid(context, &desktopBinding) != D2RL::Panels::Result::Success) {
		context->LogError("Charm Bag: failed to bind desktop InventoryGrid.");
		return false;
	}

	const D2RL::Panels::PanelRegistration controllerPanel {
		.structSize = D2RL::Panels::PanelRegistrationSize,
		.flags      = D2RL::Panels::PanelFlags::CloseOnEscape | D2RL::Panels::PanelFlags::GameplayLeftSlot,
		.localId    = "CharmBagControllerPanel",
	};
	if (g_panels->registerPanel(context, &controllerPanel, &g_controllerPanelHandle) == D2RL::Panels::Result::Success) {
		const D2RL::Panels::PlayerPageGridBinding ctrlBinding {
			.structSize = D2RL::Panels::PlayerPageGridBindingSize,
			.flags      = 0,
			.panel      = g_controllerPanelHandle,
			.page       = g_pageHandle,
			.childName  = "charm-bag/InventoryGrid",
		};
		if (g_panels->bindPlayerPageGrid(context, &ctrlBinding) == D2RL::Panels::Result::Success) {
			const D2RL::Panels::ControllerRouteRegistration route {
				.structSize        = D2RL::Panels::ControllerRouteRegistrationSize,
				.flags             = D2RL::Panels::ControllerRouteFlags::PairWithPlayerInventory,
				.panel             = g_controllerPanelHandle,
				.placement         = D2RL::Panels::ControllerRoutePlacement::AfterPlayerInventory,
				.reserved          = 0,
				.localizedLabelKey = "@charm-bag:CharmBagPanelTitle",
			};
			(void)g_panels->registerControllerRoute(context, &route, &g_controllerRouteHandle);
		}
	}

	// 3. Inject toggle button into stock Player Inventory
	if (g_settings.injectInventoryButton) {
		const D2RL::Panels::ChildLayoutRegistration btnLayout {
			.structSize = D2RL::Panels::ChildLayoutRegistrationSize,
			.flags      = D2RL::Panels::ChildLayoutFlags::KeyboardMouseOnly,
			.stockPanel = D2RL::Panels::StockPanel::PlayerInventory,
			.reserved   = 0,
			.localId    = "InventoryButton",
		};
		if (g_panels->registerChildLayout(context, &btnLayout, &g_buttonLayoutHandle) != D2RL::Panels::Result::Success) {
			context->LogWarn("Charm Bag: could not inject inventory button.");
		}
	}

	// 4. Register rebindable hotkey (Options -> Controls) & console command
	D2RL::Input::ActionRegistration toggleAction {};
	toggleAction.structSize       = D2RL::Input::ActionRegistrationSize;
	toggleAction.logicalId        = "toggle-panel";
	toggleAction.displayName      = "Toggle Charm Bag";
	toggleAction.category         = "Charm Bag";
	toggleAction.defaultPrimary   = { .key = D2RL::Input::Key::None, .modifier = D2RL::Input::Modifier::None };
	toggleAction.defaultSecondary = { .key = D2RL::Input::Key::None, .modifier = D2RL::Input::Modifier::None };
	toggleAction.callback         = OnToggleAction;
	toggleAction.userData         = nullptr;
	(void)g_input->registerAction(context, &toggleAction, &g_toggleActionHandle);
	(void)context->RegisterConsoleCommand("charmbag", OnConsoleCommand, "Open, close, or toggle the Charm Bag panel.");

	// 5. Cosmetic clickable Chat Gem listener + optional Ctrl+click charm mover (pure SDK v0.6.0)
	if (Query(context, &g_widgets) && Query(context, &g_shared)) {
		const D2RL::SharedEvents::UiMessageListener uiListener {
			.structSize = D2RL::SharedEvents::UiMessageListenerSize,
			.flags      = 0,
			.priority   = 100,
			.reserved   = 0,
			.callback   = OnUiMessage,
			.userData   = nullptr,
		};
		(void)g_shared->registerUiMessageListener(context, &uiListener, &g_uiMsgHandle);
		if (Query(context, &g_overlay) && D2RL::HasOverlayServiceField(g_overlay, D2RL::OverlayServiceRequiredSize)) {
			const D2RL::Overlay::CallbackRegistration overlayReg {
				.structSize = D2RL::Overlay::CallbackRegistrationSize,
				.flags      = 0,
				.phase      = D2RL::Overlay::Phase::AfterGameUi,
				.priority   = 0,
				.callback   = OnOverlayFrame,
				.userData   = nullptr,
			};
			(void)g_overlay->registerFrameCallback(context, &overlayReg, &g_overlayHandle);
		}
	}
	if (g_settings.ctrlClickMove && Query(context, &g_items) && Query(context, &g_interactions)) {
		const D2RL::ItemInteractions::ItemInteractionListener listener {
			.structSize    = D2RL::ItemInteractions::ItemInteractionListenerSize,
			.flags         = 0,
			.priority      = 0,
			.reserved      = 0,
			.callback      = OnItemInteraction,
			.userData      = nullptr,
			.containerMask = D2RL::Items::ContainerBit(D2RL::Items::ItemContainer::Inventory)
			                 | D2RL::Items::ContainerBit(D2RL::Items::ItemContainer::CustomPage),
			.reserved2     = 0,
		};
		(void)g_interactions->registerListener(context, &listener, &g_itemInteractHandle);
	}

	char msg[256];
	std::snprintf(msg, sizeof(msg),
	              "Charm Bag %s loaded (10x4, inventory charms %s, tint=%s, button=%s, ctrl_click=%s).",
	              kPluginVersion,
	              g_settings.allowInventoryCharms ? "enabled" : "disabled",
	              g_settings.inactiveCharmTintName,
	              g_settings.injectInventoryButton ? "on" : "off",
	              g_settings.ctrlClickMove ? "on" : "off");
	context->LogInfo(msg);
	return true;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept {
	g_stopping.store(true, std::memory_order_release);
	if (!g_ctx) return;
	if (g_overlay && g_overlayHandle != D2RL::Overlay::InvalidCallbackHandle) {
		(void)g_overlay->unregisterFrameCallback(g_ctx, g_overlayHandle);
		g_overlayHandle = D2RL::Overlay::InvalidCallbackHandle;
	}
	if (g_shared && g_uiMsgHandle != D2RL::SharedEvents::InvalidHandle) {
		(void)g_shared->unregisterUiMessageListener(g_ctx, g_uiMsgHandle);
		g_uiMsgHandle = D2RL::SharedEvents::InvalidHandle;
	}
	if (g_interactions && g_itemInteractHandle != D2RL::ItemInteractions::InvalidHandle) {
		(void)g_interactions->unregisterListener(g_ctx, g_itemInteractHandle);
		g_itemInteractHandle = D2RL::ItemInteractions::InvalidHandle;
	}
	if (g_input && g_toggleActionHandle != D2RL::Input::InvalidHandle) {
		(void)g_input->unregisterAction(g_ctx, g_toggleActionHandle);
		g_toggleActionHandle = D2RL::Input::InvalidHandle;
	}
	if (g_panels) {
		if (g_buttonLayoutHandle != D2RL::Panels::InvalidChildLayoutHandle) {
			(void)g_panels->unregisterChildLayout(g_ctx, g_buttonLayoutHandle);
			g_buttonLayoutHandle = D2RL::Panels::InvalidChildLayoutHandle;
		}
		if (g_controllerRouteHandle != D2RL::Panels::InvalidControllerRouteHandle) {
			(void)g_panels->unregisterControllerRoute(g_ctx, g_controllerRouteHandle);
			g_controllerRouteHandle = D2RL::Panels::InvalidControllerRouteHandle;
		}
		if (g_controllerPanelHandle != D2RL::Panels::InvalidHandle) {
			(void)g_panels->unregisterPanel(g_ctx, g_controllerPanelHandle);
			g_controllerPanelHandle = D2RL::Panels::InvalidHandle;
		}
		if (g_panelHandle != D2RL::Panels::InvalidHandle) {
			(void)g_panels->unregisterPanel(g_ctx, g_panelHandle);
			g_panelHandle = D2RL::Panels::InvalidHandle;
		}
	}
	if (g_inventory && g_pageHandle != D2RL::Inventory::InvalidHandle) {
		(void)g_inventory->unregisterPlayerPage(g_ctx, g_pageHandle);
		g_pageHandle = D2RL::Inventory::InvalidHandle;
	}
}
