// Charm Bag — Native D2RLoader Plugin (PluginSDK v0.6.0, pure SDK, zero native hooks)
// Adds a dedicated 10x4 charm inventory with custom companion MPQ art/layouts,
// inventory toggle button, rebindable hotkey, inactive charm tint, and Ctrl+click move.

#include <D2RLPlugin/api.h>

#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr const char* kPluginId      = "charm-bag";
constexpr const char* kPluginName    = "Charm Bag";
constexpr const char* kPluginVersion = "1.2.14";
constexpr uint32_t    kGridWidth     = 10;
constexpr uint32_t    kGridHeight    = 4;

static constexpr D2RL::PluginInfo kPluginInfo {
	.infoSize    = D2RL::PluginInfoSize,
	.abiVersion  = D2RL_PLUGIN_ABI_VERSION,
	.id          = kPluginId,
	.name        = kPluginName,
	.version     = kPluginVersion,
	.author      = "Juni",
	.description = "Dedicated 10x4 charm inventory with Ctrl+click and controller Hold-X quick-move support.",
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
D2RL::Input::ListenerHandle               g_ctrlInputHandle       = 0;
D2RL::ItemInteractions::ListenerHandle    g_itemInteractHandle    = D2RL::ItemInteractions::InvalidHandle;
D2RL::SharedEvents::ListenerHandle        g_uiMsgHandle           = D2RL::SharedEvents::InvalidHandle;
D2RL::Overlay::CallbackHandle             g_overlayHandle         = D2RL::Overlay::InvalidCallbackHandle;
D2RL::Overlay::ListenerHandle             g_overlayListenerHandle = D2RL::Overlay::InvalidListenerHandle;
bool                                      g_boundGemOpen          = false;
bool                                      g_boundCtrlGemOpen      = false;
std::atomic<bool>                         g_gemSyncPending { false };
std::atomic<bool>                         g_stopping { false };
uint64_t                                  g_lastGemSyncFrame      = 0;
bool                                      g_chatGemActivated      = false;
std::chrono::steady_clock::time_point     g_lastGemClick {};

// Controller Hold-X quick-move & native button-legend hint state (UI thread only)
constexpr int64_t                         kHoldXDurationMs        = 280;
constexpr int32_t                         kHoldHintWidthLocal     = 750;
constexpr int32_t                         kHoldHintGapLocal       = 18;
constexpr int32_t                         kLegendShiftRightLocal  = 290;
bool                                      g_xHoldActive           = false;
bool                                      g_xHoldFired            = false;
std::chrono::steady_clock::time_point     g_xHoldStart {};
D2RL::Items::ItemContainer                g_xHoldContainer        = D2RL::Items::ItemContainer::Unknown;
uint32_t                                  g_xHoldRuntimeId        = 0;
bool                                      g_holdHintVisible       = false;
bool                                      g_legendShifted         = false;
int32_t                                   g_legendOrigX           = 0;
int32_t                                   g_legendShiftedX        = 0;
int32_t                                   g_lastHintX             = -99999;
int32_t                                   g_lastHintY             = -99999;
std::string                               g_lastHoldHintText;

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

struct HoldXGameMove {
	D2RL::PlayerHandle         player;
	D2RL::Items::ItemContainer srcContainer;
	uint32_t                   runtimeId;
};

D2RL::ItemHandle FindItemHandleByRuntimeId(const D2RL::PluginContext* ctx, D2RL::PlayerHandle player,
                                           D2RL::Items::ItemContainer container, uint32_t runtimeId) noexcept {
	if (!g_inventory || !g_inventory->forEachInventoryItem || runtimeId == 0) {
		return D2RL::InvalidItemHandle;
	}
	struct Search {
		uint32_t         targetRuntimeId;
		D2RL::ItemHandle found;
	} s { runtimeId, D2RL::InvalidItemHandle };

	const D2RL::Inventory::ItemFilter filter {
		.structSize    = D2RL::Inventory::ItemFilterSize,
		.flags         = 0,
		.containerMask = D2RL::Items::ContainerBit(container),
		.reserved      = 0,
	};
	auto cb = [](const D2RL::PluginContext*, const D2RL::Items::ItemInfo* item, void* ud) noexcept -> D2RL::Inventory::IterationAction {
		auto* sr = static_cast<Search*>(ud);
		if (item && item->runtimeId == sr->targetRuntimeId) {
			sr->found = item->handle;
			return D2RL::Inventory::IterationAction::Stop;
		}
		return D2RL::Inventory::IterationAction::Continue;
	};
	(void)g_inventory->forEachInventoryItem(ctx, player, &filter, cb, &s);
	return s.found;
}

void __cdecl ExecuteHoldXMoveOnGameThread(const D2RL::PluginContext* ctx, void* ud) noexcept {
	auto* req = static_cast<HoldXGameMove*>(ud);
	if (!req) return;
	const HoldXGameMove move = *req;
	delete req;

	if (!ctx || g_stopping.load(std::memory_order_acquire) || !g_inventory || !g_items || !g_items->executeExistingItemTransaction) return;

	const D2RL::ItemHandle itemHandle = FindItemHandleByRuntimeId(ctx, move.player, move.srcContainer, move.runtimeId);
	if (itemHandle == D2RL::InvalidItemHandle) {
		return;
	}

	D2RL::Items::ExistingItemOperation op {};
	op.structSize                  = D2RL::Items::ExistingItemOperationSize;
	op.flags                       = 0;
	op.kind                        = D2RL::Items::ExistingItemOperationKind::Move;
	op.item                        = itemHandle;
	op.move.destination.structSize = D2RL::Items::ItemDestinationSize;
	op.move.destination.flags      = 0;
	op.move.destination.placement  = D2RL::Items::Placement::Automatic;

	if (move.srcContainer == D2RL::Items::ItemContainer::CustomPage) {
		op.move.destination.container        = D2RL::Items::ItemContainer::Inventory;
		op.move.destination.customPageHandle = 0;
	} else if (move.srcContainer == D2RL::Items::ItemContainer::Inventory) {
		op.move.destination.container        = D2RL::Items::ItemContainer::CustomPage;
		op.move.destination.customPageHandle = g_pageHandle;
	} else {
		return;
	}

	D2RL::Items::ExistingItemTransaction tx {
		.structSize     = D2RL::Items::ExistingItemTransactionSize,
		.flags          = 0,
		.player         = move.player,
		.operationCount = 1,
		.reserved       = 0,
		.operations     = &op,
	};
	D2RL::Items::ExistingItemTransactionResult txRes {};
	txRes.structSize = D2RL::Items::ExistingItemTransactionResultSize;

	(void)g_items->executeExistingItemTransaction(ctx, &tx, &txRes);
}

bool QueueCharmQuickMove(const D2RL::PluginContext* ctx, D2RL::PlayerHandle player,
                         D2RL::Items::ItemContainer container, uint32_t runtimeId) noexcept {
	if (!ctx || !g_threads || !g_threads->runOnGameThread || player == D2RL::InvalidPlayerHandle || runtimeId == 0) {
		return false;
	}
	auto* move = new HoldXGameMove { player, container, runtimeId };
	if (g_threads->runOnGameThread(ctx, ExecuteHoldXMoveOnGameThread, move) != D2RL::Threads::Result::Success) {
		delete move;
		return false;
	}
	return true;
}

D2RL::Input::InputEventResult __cdecl OnControllerInput(const D2RL::PluginContext* ctx, D2RL::Input::InputEvent* ev, void*) noexcept {
	if (!ctx || !ev || !g_settings.ctrlClickMove) return D2RL::Input::InputEventResult::Native;
	if (ev->device != D2RL::Input::InputDevice::Controller) return D2RL::Input::InputEventResult::Native;
	if (static_cast<D2RL::Input::ControllerButton>(ev->code) != D2RL::Input::ControllerButton::X) {
		return D2RL::Input::InputEventResult::Native;
	}

	if (ev->kind == D2RL::Input::InputEventKind::Up || ev->kind == D2RL::Input::InputEventKind::Cancel) {
		if (g_xHoldActive) {
			g_xHoldActive = false;
			g_xHoldFired  = false;
			return D2RL::Input::InputEventResult::Consume;
		}
		return D2RL::Input::InputEventResult::Native;
	}

	if (ev->kind != D2RL::Input::InputEventKind::Down) {
		return D2RL::Input::InputEventResult::Native;
	}

	if (!IsCharmPanelOpen() || !g_widgets || !g_items ||
	    !D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceGetUiFocusFieldEnd) || !g_widgets->getUiFocus ||
	    !D2RL::HasItemServiceField(g_items, D2RL::ItemServiceUnitReadsFieldEnd) || !g_items->getItemInfoForUnit) {
		return D2RL::Input::InputEventResult::Native;
	}

	D2RL::Widgets::UiFocus focus {};
	focus.structSize = D2RL::Widgets::UiFocusSize;
	if (g_widgets->getUiFocus(ctx, &focus) != D2RL::Widgets::Result::Success) {
		return D2RL::Input::InputEventResult::Native;
	}

	const D2RL::Widgets::FocusEntry* entry = nullptr;
	if ((focus.focused.flags & D2RL::Widgets::FocusItemSlot) != 0 && focus.focused.item != D2RL::InvalidUnitHandle) {
		entry = &focus.focused;
	} else if ((focus.hovered.flags & D2RL::Widgets::FocusItemSlot) != 0 && focus.hovered.item != D2RL::InvalidUnitHandle) {
		entry = &focus.hovered;
	}

	if (!entry) {
		return D2RL::Input::InputEventResult::Native;
	}

	const auto container = entry->place.container;
	if (container != D2RL::Items::ItemContainer::CustomPage && container != D2RL::Items::ItemContainer::Inventory) {
		return D2RL::Input::InputEventResult::Native;
	}

	D2RL::Items::ItemInfo info {};
	info.structSize = D2RL::Items::ItemInfoSize;
	if (g_items->getItemInfoForUnit(ctx, entry->item, &info) != D2RL::Items::Result::Success || !IsCharmItem(ctx, info)) {
		return D2RL::Input::InputEventResult::Native;
	}

	g_xHoldActive    = true;
	g_xHoldFired     = false;
	g_xHoldStart     = std::chrono::steady_clock::now();
	g_xHoldContainer = container;
	g_xHoldRuntimeId = info.runtimeId;
	return D2RL::Input::InputEventResult::Consume;
}

void TickHoldXOnUiThread(const D2RL::PluginContext* ctx) noexcept {
	if (!g_xHoldActive || g_xHoldFired || !ctx) return;
	if (!IsCharmPanelOpen()) {
		g_xHoldActive = false;
		return;
	}
	const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
	                           std::chrono::steady_clock::now() - g_xHoldStart).count();
	if (elapsedMs < kHoldXDurationMs) return;

	g_xHoldFired = true;
	if (!g_inventory || !g_inventory->getLocalPlayer) return;

	D2RL::PlayerHandle player = D2RL::InvalidPlayerHandle;
	if (g_inventory->getLocalPlayer(ctx, &player) != D2RL::Inventory::Result::Success ||
	    player == D2RL::InvalidPlayerHandle) {
		return;
	}

	(void)QueueCharmQuickMove(ctx, player, g_xHoldContainer, g_xHoldRuntimeId);
}

auto __cdecl OnItemInteraction(const D2RL::PluginContext* ctx, const D2RL::ItemInteractions::ItemInteractionEvent* event, void*) noexcept -> D2RL::ItemInteractions::Decision {
	if (!g_settings.ctrlClickMove || !event || !g_inventory || !g_items) {
		return D2RL::ItemInteractions::Decision::Continue;
	}
	if (event->action != D2RL::ItemInteractions::Action::Activate) {
		return D2RL::ItemInteractions::Decision::Continue;
	}
	if (!IsCharmPanelOpen()) {
		return D2RL::ItemInteractions::Decision::Continue;
	}
	if (event->inputSource != D2RL::ItemInteractions::InputSource::Controller) {
		// KB+M Ctrl+click is handled natively by D2RCore for bound custom player pages
		return D2RL::ItemInteractions::Decision::Continue;
	}

	D2RL::Items::ItemInfo info {};
	info.structSize = D2RL::Items::ItemInfoSize;
	const bool isCharm = (g_items->getItemInfo(ctx, event->item, &info) == D2RL::Items::Result::Success) && IsCharmItem(ctx, info);
	if (!isCharm) {
		return D2RL::ItemInteractions::Decision::Continue;
	}

	uint32_t held    = 0;
	uint32_t pressed = 0;
	float    lt      = 0.0f;
	if (g_input && D2RL::HasInputServiceField(g_input, D2RL::InputServiceGetControllerStateFieldEnd) && g_input->getControllerState) {
		D2RL::Input::ControllerState cs {};
		cs.structSize = D2RL::Input::ControllerStateSize;
		if (g_input->getControllerState(ctx, D2RL::Input::ControllerView::Device, &cs) == D2RL::Input::Result::Success) {
			held    = cs.held;
			pressed = cs.pressed;
			lt      = cs.leftTrigger;
		}
	}
	const uint32_t btns  = held | pressed;
	const bool     hasLT = (btns & static_cast<uint32_t>(D2RL::Input::ControllerButton::LeftTrigger)) != 0 || lt > 0.3f;
	if (!hasLT) {
		return D2RL::ItemInteractions::Decision::Continue;
	}

	if (QueueCharmQuickMove(ctx, event->player, event->container, info.runtimeId)) {
		return D2RL::ItemInteractions::Decision::Consume;
	}
	return D2RL::ItemInteractions::Decision::Continue;
}

void __cdecl ToggleOnUiThread(const D2RL::PluginContext* ctx, void* userData) noexcept {
	if (!ctx || g_stopping.load(std::memory_order_acquire) || !g_panels || g_panelHandle == D2RL::Panels::InvalidHandle) return;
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
		if (g_widgets->releaseHandle) g_widgets->releaseHandle(ctx, gemOff);
	}
	if (gemOn != D2RL::Widgets::InvalidHandle) {
		if (bindEvents && hasEvt) {
			(void)g_widgets->setWidgetEventMessage(ctx, gemOn, D2RL::Widgets::EventKind::Click, "CharmBag", "ToggleGem");
		}
		if (hasRect) (void)g_widgets->setWidgetRect(ctx, gemOn, g_chatGemActivated ? &activeRect : &hiddenRect);
		(void)g_widgets->setWidgetVisible(ctx, gemOn, g_chatGemActivated);
		if (g_widgets->releaseHandle) g_widgets->releaseHandle(ctx, gemOn);
	}
}

void ApplyControllerChatGemVisualsOnUiThread(const D2RL::PluginContext* ctx, D2RL::Widgets::WidgetHandle panelH, bool bindEvents) noexcept {
	if (!ctx || !g_widgets || panelH == D2RL::Widgets::InvalidHandle) return;
	D2RL::Widgets::WidgetHandle gemBtn = D2RL::Widgets::InvalidHandle;
	D2RL::Widgets::WidgetHandle gemOn  = D2RL::Widgets::InvalidHandle;
	(void)g_widgets->findWidget(ctx, panelH, "charm-bag/ControllerChatGemBtn", &gemBtn);
	(void)g_widgets->findWidget(ctx, panelH, "charm-bag/ControllerChatGemOn", &gemOn);
	const bool hasEvt = D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceSetWidgetEventMessageFieldEnd);
	if (gemBtn != D2RL::Widgets::InvalidHandle) {
		if (bindEvents && hasEvt) {
			(void)g_widgets->setWidgetEventMessage(ctx, gemBtn, D2RL::Widgets::EventKind::Click, "CharmBag", "ToggleGem");
		}
		if (g_widgets->releaseHandle) g_widgets->releaseHandle(ctx, gemBtn);
	}
	if (gemOn != D2RL::Widgets::InvalidHandle) {
		(void)g_widgets->setWidgetVisible(ctx, gemOn, g_chatGemActivated);
		if (g_widgets->releaseHandle) g_widgets->releaseHandle(ctx, gemOn);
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
		g_boundGemOpen = false;
	} else if (!g_boundGemOpen) {
		D2RL::Widgets::WidgetHandle panelH = D2RL::Widgets::InvalidHandle;
		if (g_widgets->findPanel(ctx, "charm-bag/CharmBagPanel", &panelH) == D2RL::Widgets::Result::Success &&
		    panelH != D2RL::Widgets::InvalidHandle) {
			g_boundGemOpen = true;
			ApplyChatGemVisualsOnUiThread(ctx, panelH, true);
			if (g_widgets->releaseHandle) g_widgets->releaseHandle(ctx, panelH);
		}
	}

	D2RL::Panels::PanelInfo ctrlInfo {};
	ctrlInfo.structSize = D2RL::Panels::PanelInfoSize;
	const bool ctrlOpen = (g_controllerPanelHandle != D2RL::Panels::InvalidHandle)
	                   && g_panels->getPanelInfo(ctx, g_controllerPanelHandle, &ctrlInfo) == D2RL::Panels::Result::Success
	                   && ctrlInfo.presentationState == D2RL::Panels::PresentationState::Open;
	if (!ctrlOpen) {
		g_boundCtrlGemOpen = false;
	} else if (!g_boundCtrlGemOpen) {
		D2RL::Widgets::WidgetHandle ctrlPanelH = D2RL::Widgets::InvalidHandle;
		if (g_widgets->findPanel(ctx, "charm-bag/CharmBagControllerPanel", &ctrlPanelH) == D2RL::Widgets::Result::Success &&
		    ctrlPanelH != D2RL::Widgets::InvalidHandle) {
			g_boundCtrlGemOpen = true;
			ApplyControllerChatGemVisualsOnUiThread(ctx, ctrlPanelH, true);
			if (g_widgets->releaseHandle) g_widgets->releaseHandle(ctx, ctrlPanelH);
		}
	}
}

void HideControllerHoldHintOnUiThread(const D2RL::PluginContext* ctx) noexcept {
	if (!g_holdHintVisible && !g_legendShifted && g_lastHoldHintText.empty()) return;
	if (ctx && g_widgets && g_widgets->findPanel && g_widgets->findWidget) {
		if (g_widgets->setWidgetVisible) {
			D2RL::Widgets::WidgetHandle ctrlPanelH = D2RL::Widgets::InvalidHandle;
			if (g_widgets->findPanel(ctx, "charm-bag/CharmBagControllerPanel", &ctrlPanelH) == D2RL::Widgets::Result::Success &&
			    ctrlPanelH != D2RL::Widgets::InvalidHandle) {
				D2RL::Widgets::WidgetHandle hintH = D2RL::Widgets::InvalidHandle;
				if (g_widgets->findWidget(ctx, ctrlPanelH, "charm-bag/HoldHint", &hintH) == D2RL::Widgets::Result::Success &&
				    hintH != D2RL::Widgets::InvalidHandle) {
					(void)g_widgets->setWidgetVisible(ctx, hintH, false);
					if (g_widgets->releaseHandle) g_widgets->releaseHandle(ctx, hintH);
				}
				if (g_widgets->releaseHandle) g_widgets->releaseHandle(ctx, ctrlPanelH);
			}
		}
		if (g_legendShifted && g_widgets->getWidgetRect && g_widgets->setWidgetRect) {
			D2RL::Widgets::WidgetHandle overlayH = D2RL::Widgets::InvalidHandle;
			if (g_widgets->findPanel(ctx, "ControllerOverlay", &overlayH) == D2RL::Widgets::Result::Success &&
			    overlayH != D2RL::Widgets::InvalidHandle) {
				D2RL::Widgets::WidgetHandle anchorH = D2RL::Widgets::InvalidHandle;
				if (g_widgets->findWidget(ctx, overlayH, "Anchor", &anchorH) == D2RL::Widgets::Result::Success &&
				    anchorH != D2RL::Widgets::InvalidHandle) {
					D2RL::Widgets::WidgetHandle legendH = D2RL::Widgets::InvalidHandle;
					if (g_widgets->findWidget(ctx, anchorH, "Legend", &legendH) == D2RL::Widgets::Result::Success &&
					    legendH != D2RL::Widgets::InvalidHandle) {
						D2RL::Widgets::Rect lr {};
						if (g_widgets->getWidgetRect(ctx, legendH, &lr) == D2RL::Widgets::Result::Success &&
						    lr.x == g_legendShiftedX) {
							lr.x = g_legendOrigX;
							(void)g_widgets->setWidgetRect(ctx, legendH, &lr);
						}
						if (g_widgets->releaseHandle) g_widgets->releaseHandle(ctx, legendH);
					}
					if (g_widgets->releaseHandle) g_widgets->releaseHandle(ctx, anchorH);
				}
				if (g_widgets->releaseHandle) g_widgets->releaseHandle(ctx, overlayH);
			}
		}
	}
	g_holdHintVisible = false;
	g_legendShifted   = false;
	g_lastHintX       = -99999;
	g_lastHintY       = -99999;
	g_lastHoldHintText.clear();
}

void SyncControllerHoldHintOnUiThread(const D2RL::PluginContext* ctx) noexcept {
	if (!ctx || !g_widgets || !g_items || !g_settings.ctrlClickMove) return;
	if (!D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceGetGlyphTextFieldEnd) ||
	    !g_widgets->getUiFocus || !g_widgets->getGlyphText || !g_widgets->getWidgetScreenRect ||
	    !g_widgets->getWidgetRect || !g_widgets->setWidgetRect || !g_widgets->setText ||
	    !g_widgets->setWidgetVisible || !g_widgets->findPanel || !g_widgets->findWidget ||
	    !D2RL::HasItemServiceField(g_items, D2RL::ItemServiceUnitReadsFieldEnd) || !g_items->getItemInfoForUnit) {
		return;
	}

	// Check if controller Charm Bag panel is open
	D2RL::Panels::PanelInfo pinfo {};
	pinfo.structSize = D2RL::Panels::PanelInfoSize;
	const bool ctrlOpen = (g_controllerPanelHandle != D2RL::Panels::InvalidHandle) &&
	                      (g_panels->getPanelInfo(ctx, g_controllerPanelHandle, &pinfo) == D2RL::Panels::Result::Success) &&
	                      (pinfo.presentationState == D2RL::Panels::PresentationState::Open);
	if (!ctrlOpen) {
		HideControllerHoldHintOnUiThread(ctx);
		return;
	}

	// Check if a charm is currently focused in Charm Bag or Inventory
	D2RL::Widgets::UiFocus focus {};
	focus.structSize = D2RL::Widgets::UiFocusSize;
	if (g_widgets->getUiFocus(ctx, &focus) != D2RL::Widgets::Result::Success) {
		HideControllerHoldHintOnUiThread(ctx);
		return;
	}

	const D2RL::Widgets::FocusEntry* entry = nullptr;
	if ((focus.focused.flags & D2RL::Widgets::FocusItemSlot) != 0 && focus.focused.item != D2RL::InvalidUnitHandle) {
		entry = &focus.focused;
	} else if ((focus.hovered.flags & D2RL::Widgets::FocusItemSlot) != 0 && focus.hovered.item != D2RL::InvalidUnitHandle) {
		entry = &focus.hovered;
	}
	if (!entry) {
		HideControllerHoldHintOnUiThread(ctx);
		return;
	}

	const auto container = entry->place.container;
	if (container != D2RL::Items::ItemContainer::CustomPage && container != D2RL::Items::ItemContainer::Inventory) {
		HideControllerHoldHintOnUiThread(ctx);
		return;
	}

	D2RL::Items::ItemInfo info {};
	info.structSize = D2RL::Items::ItemInfoSize;
	if (g_items->getItemInfoForUnit(ctx, entry->item, &info) != D2RL::Items::Result::Success || !IsCharmItem(ctx, info)) {
		HideControllerHoldHintOnUiThread(ctx);
		return;
	}

	// Build native colored button glyph + label (no space after glyph matches native gap)
	char glyph[64] {};
	if (g_widgets->getGlyphText(ctx, D2RL::Input::ControllerButton::X, glyph, static_cast<uint32_t>(sizeof(glyph)), nullptr) != D2RL::Widgets::Result::Success) {
		HideControllerHoldHintOnUiThread(ctx);
		return;
	}
	const std::string desiredText = std::string(glyph) +
	                                ((container == D2RL::Items::ItemContainer::CustomPage)
	                                     ? "Hold to Move to Inventory"
	                                     : "Hold to Move to Charm Bag");

	// Find CharmBagControllerPanel -> Background (fixed reference at local 0,0) and HoldHint
	D2RL::Widgets::WidgetHandle ctrlPanelH = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findPanel(ctx, "charm-bag/CharmBagControllerPanel", &ctrlPanelH) != D2RL::Widgets::Result::Success ||
	    ctrlPanelH == D2RL::Widgets::InvalidHandle) {
		return;
	}
	D2RL::Widgets::WidgetHandle bgH   = D2RL::Widgets::InvalidHandle;
	D2RL::Widgets::WidgetHandle hintH = D2RL::Widgets::InvalidHandle;
	const bool hasPanelWidgets =
	    g_widgets->findWidget(ctx, ctrlPanelH, "charm-bag/Background", &bgH) == D2RL::Widgets::Result::Success &&
	    bgH != D2RL::Widgets::InvalidHandle &&
	    g_widgets->findWidget(ctx, ctrlPanelH, "charm-bag/HoldHint", &hintH) == D2RL::Widgets::Result::Success &&
	    hintH != D2RL::Widgets::InvalidHandle;

	if (!hasPanelWidgets) {
		if (g_widgets->releaseHandle) {
			if (bgH != D2RL::Widgets::InvalidHandle)   g_widgets->releaseHandle(ctx, bgH);
			if (hintH != D2RL::Widgets::InvalidHandle) g_widgets->releaseHandle(ctx, hintH);
			g_widgets->releaseHandle(ctx, ctrlPanelH);
		}
		return;
	}

	// Find ControllerOverlay -> Anchor -> Legend (we never move Legend, avoiding 0.2s refresh jitter)
	D2RL::Widgets::WidgetHandle overlayH = D2RL::Widgets::InvalidHandle;
	D2RL::Widgets::WidgetHandle anchorH  = D2RL::Widgets::InvalidHandle;
	D2RL::Widgets::WidgetHandle legendH  = D2RL::Widgets::InvalidHandle;
	bool foundLegend = false;
	if (g_widgets->findPanel(ctx, "ControllerOverlay", &overlayH) == D2RL::Widgets::Result::Success &&
	    overlayH != D2RL::Widgets::InvalidHandle) {
		if (g_widgets->findWidget(ctx, overlayH, "Anchor", &anchorH) == D2RL::Widgets::Result::Success &&
		    anchorH != D2RL::Widgets::InvalidHandle) {
			if (g_widgets->findWidget(ctx, anchorH, "Legend", &legendH) == D2RL::Widgets::Result::Success &&
			    legendH != D2RL::Widgets::InvalidHandle) {
				foundLegend = true;
			}
		}
	}

	if (foundLegend) {
		D2RL::Widgets::ScreenRect bgScreen {};
		D2RL::Widgets::ScreenRect anchorScreen {};
		D2RL::Widgets::ScreenRect legendScreen {};
		D2RL::Widgets::Rect       legendLocal {};
		const bool ok =
		    g_widgets->getWidgetScreenRect(ctx, bgH,     &bgScreen)     == D2RL::Widgets::Result::Success &&
		    g_widgets->getWidgetScreenRect(ctx, anchorH, &anchorScreen) == D2RL::Widgets::Result::Success &&
		    g_widgets->getWidgetScreenRect(ctx, legendH, &legendScreen) == D2RL::Widgets::Result::Success &&
		    g_widgets->getWidgetRect(ctx, legendH, &legendLocal)        == D2RL::Widgets::Result::Success &&
		    bgScreen.width > 10.0f;

		if (ok) {
			// Shift Legend right by half our hint width so the combined row stays centered.
			// Track original x so if D2R refreshes Legend every 0.2s, we keep the exact same shifted x.
			if (!g_legendShifted || legendLocal.x != g_legendShiftedX) {
				g_legendOrigX = legendLocal.x;
			}
			g_legendShiftedX = g_legendOrigX + kLegendShiftRightLocal;
			g_legendShifted  = true;
			if (legendLocal.x != g_legendShiftedX) {
				D2RL::Widgets::Rect newLegendRect = legendLocal;
				newLegendRect.x = g_legendShiftedX;
				(void)g_widgets->setWidgetRect(ctx, legendH, &newLegendRect);
			}

			// Compute HoldHint coords from Legend's actual screen X + exact shift delta (zero lag, exact alignment!)
			// charm-bag/Background sits at local (-22, -22) with width 1349 in CharmBagControllerPanelhd.json.
			const float scale = bgScreen.width / 1349.0f;
			const float shiftedLegendScreenX = legendScreen.x + static_cast<float>(g_legendShiftedX - legendLocal.x) * scale;
			const int32_t newX = static_cast<int32_t>(std::lround((shiftedLegendScreenX - bgScreen.x) / scale))
			                   - 22 - kHoldHintWidthLocal - kHoldHintGapLocal;
			const int32_t newY = static_cast<int32_t>(std::lround((legendScreen.y - bgScreen.y) / scale)) - 22;

			if (newX != g_lastHintX || newY != g_lastHintY) {
				D2RL::Widgets::Rect newHintRect { newX, newY, kHoldHintWidthLocal, 103 };
				(void)g_widgets->setWidgetRect(ctx, hintH, &newHintRect);
				g_lastHintX = newX;
				g_lastHintY = newY;
			}

			if (desiredText != g_lastHoldHintText) {
				(void)g_widgets->setText(ctx, hintH, desiredText.c_str());
				g_lastHoldHintText = desiredText;
			}
			if (!g_holdHintVisible) {
				(void)g_widgets->setWidgetVisible(ctx, hintH, true);
				g_holdHintVisible = true;
			}
		}
	}

	if (g_widgets->releaseHandle) {
		if (legendH != D2RL::Widgets::InvalidHandle)  g_widgets->releaseHandle(ctx, legendH);
		if (anchorH != D2RL::Widgets::InvalidHandle)  g_widgets->releaseHandle(ctx, anchorH);
		if (overlayH != D2RL::Widgets::InvalidHandle) g_widgets->releaseHandle(ctx, overlayH);
		g_widgets->releaseHandle(ctx, bgH);
		g_widgets->releaseHandle(ctx, hintH);
		g_widgets->releaseHandle(ctx, ctrlPanelH);
	}
}

D2RL::Overlay::FrameResult __cdecl OnOverlayFrameListener(const D2RL::PluginContext* ctx, const D2RL::Overlay::Frame* frame, void*) noexcept {
	if (!ctx || !frame || g_stopping.load(std::memory_order_acquire)) return D2RL::Overlay::FrameResult::Nothing;
	TickHoldXOnUiThread(ctx);
	SyncControllerHoldHintOnUiThread(ctx);
	if (frame->frameNumber >= g_lastGemSyncFrame + 6) {
		g_lastGemSyncFrame = frame->frameNumber;
		SyncChatGemOnUiThread(ctx, nullptr);
	}
	return D2RL::Overlay::FrameResult::Nothing;
}

void __cdecl OnOverlayFrame(const D2RL::PluginContext* ctx, const D2RL::Overlay::Frame* frame, void*) noexcept {
	if (!ctx || !frame || !g_threads || g_stopping.load(std::memory_order_acquire)) return;
	if (frame->frameNumber < g_lastGemSyncFrame + 2) return;
	bool expected = false;
	if (g_gemSyncPending.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
		g_lastGemSyncFrame = frame->frameNumber;
		if (g_threads->runOnUiThread(ctx, [](const D2RL::PluginContext* c, void* u) noexcept {
			TickHoldXOnUiThread(c);
			SyncChatGemOnUiThread(c, u);
		}, nullptr) != D2RL::Threads::Result::Success) {
			g_gemSyncPending.store(false, std::memory_order_release);
		}
	}
}

auto __cdecl OnUiMessage(const D2RL::PluginContext* ctx, const D2RL::SharedEvents::UiMessageEvent* event, void*) noexcept -> D2RL::SharedEvents::UiMessageAction {
	if (!ctx || !event || !event->target || !event->command || !g_widgets || g_stopping.load(std::memory_order_acquire)) {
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
		g_boundGemOpen = true;
		ApplyChatGemVisualsOnUiThread(ctx, panelH, false);
		if (g_widgets->releaseHandle) g_widgets->releaseHandle(ctx, panelH);
	}
	D2RL::Widgets::WidgetHandle ctrlPanelH = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findPanel(ctx, "charm-bag/CharmBagControllerPanel", &ctrlPanelH) == D2RL::Widgets::Result::Success &&
	    ctrlPanelH != D2RL::Widgets::InvalidHandle) {
		g_boundCtrlGemOpen = true;
		ApplyControllerChatGemVisualsOnUiThread(ctx, ctrlPanelH, false);
		if (g_widgets->releaseHandle) g_widgets->releaseHandle(ctx, ctrlPanelH);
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
		if (Query(context, &g_overlay)) {
			if (D2RL::HasOverlayServiceField(g_overlay, D2RL::OverlayServiceRegisterFrameListenerFieldEnd) &&
			    g_overlay->registerFrameListener) {
				const D2RL::Overlay::FrameListenerRegistration flr {
					.structSize    = D2RL::Overlay::FrameListenerRegistrationSize,
					.flags         = 0,
					.priority      = 0,
					.reserved      = 0,
					.phase         = D2RL::Overlay::Phase::AfterGameUi,
					.minIntervalMs = 0,
					.callback      = OnOverlayFrameListener,
					.userData      = nullptr,
				};
				(void)g_overlay->registerFrameListener(context, &flr, &g_overlayListenerHandle);
			} else if (D2RL::HasOverlayServiceField(g_overlay, D2RL::OverlayServiceRequiredSize)) {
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

		if (g_input->registerInputListener) {
			const D2RL::Input::InputListenerRegistration ctrlReg {
				.structSize = D2RL::Input::InputListenerRegistrationSize,
				.flags      = 0,
				.priority   = 100,
				.reserved   = 0,
				.stage      = D2RL::Input::InputStage::First,
				.devices    = static_cast<uint32_t>(D2RL::Input::InputDeviceMask::Controller),
				.events     = static_cast<uint32_t>(D2RL::Input::InputEventMask::ControllerButton),
				.reserved1  = 0,
				.callback   = OnControllerInput,
				.userData   = nullptr,
			};
			(void)g_input->registerInputListener(context, &ctrlReg, &g_ctrlInputHandle);
		}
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
	if (g_overlay && D2RL::HasOverlayServiceField(g_overlay, D2RL::OverlayServiceUnregisterListenerFieldEnd) &&
	    g_overlay->unregisterListener && g_overlayListenerHandle != D2RL::Overlay::InvalidListenerHandle) {
		(void)g_overlay->unregisterListener(g_ctx, g_overlayListenerHandle);
		g_overlayListenerHandle = D2RL::Overlay::InvalidListenerHandle;
	}
	if (g_overlay && g_overlayHandle != D2RL::Overlay::InvalidCallbackHandle) {
		(void)g_overlay->unregisterFrameCallback(g_ctx, g_overlayHandle);
		g_overlayHandle = D2RL::Overlay::InvalidCallbackHandle;
	}
	if (g_input && g_input->unregisterListener && g_ctrlInputHandle != 0) {
		(void)g_input->unregisterListener(g_ctx, g_ctrlInputHandle);
		g_ctrlInputHandle = 0;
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
