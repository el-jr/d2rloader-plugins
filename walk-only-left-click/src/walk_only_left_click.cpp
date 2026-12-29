#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <D2RLPlugin/api.h>

#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

static constexpr D2RL::PluginInfo kPluginInfo {
	.infoSize    = D2RL::PluginInfoSize,
	.abiVersion  = D2RL_PLUGIN_ABI_VERSION,
	.id          = "walk-only-left-click",
	.name        = "Walk Only Left Click",
	.version     = "1.1.2",
	.author      = "Juni",
	.description = "Turns Throw (left click) into Walk/Interact Only: ignores monsters and corpses, keeps portals, shrines, objects, ground items, and NPCs.",
	.flags       = D2RL::PluginFlags::Client | D2RL::PluginFlags::NativeHooks,
	.reserved    = { 0, 0, 0, 0 },
};

static constexpr char kDefaultConfigToml[] =
	"# Walk Only Left Click settings\n"
	"# Restart D2R after editing this file.\n"
	"\n"
	"[walk-only-left-click]\n"
	"# Set false to disable without removing the plugin.\n"
	"enabled = true\n"
	"\n"
	"# Skill ID that acts as Walk/Interact Only on left click (default 2 = Throw).\n"
	"trigger_skill_id = 2\n"
	"\n"
	"# Ignore other players on left click while walking.\n"
	"ignore_players = true\n"
	"\n"
	"# Log filtered clicks (up to 100 entries) to d2rloader/logs/walk-only-left-click.log.\n"
	"debug_log = false\n";

// Verified RVAs for D2R 3.4.95041 (build 95041)
static constexpr uint64_t kRvaHandleLeftClick    = 0x102490;
static constexpr uint64_t kRvaGetUnitType        = 0x34B9D0;
static constexpr uint64_t kRvaIsUnitDead         = 0x34C2C0;
static constexpr uint64_t kRvaGetUnitClassId     = 0x349860;
static constexpr uint64_t kRvaGetUnitGameVersion = 0x34A0E0;
static constexpr uint64_t kRvaGetMonStatsTxtRow  = 0x0976E0;
static constexpr uint64_t kRvaNpcFlagMask        = 0x1D996D4;
static constexpr uint64_t kRvaGetSkillId         = 0x33E080;

static constexpr uint8_t kExpectedHandleLeftClick[14] {
	0x40, 0x57,                   // push rdi
	0x48, 0x83, 0xEC, 0x50,       // sub rsp, 0x50
	0x48, 0x8B, 0xF9,             // mov rdi, rcx
	0xE8, 0x82, 0xEB, 0xFF, 0xFF, // call 0x101020
};

// Unit types
static constexpr uint32_t kUnitPlayer  = 0;
static constexpr uint32_t kUnitMonster = 1;
// 2 = Object (shrines, portals, chests, doors, waypoints, stash)
// 4 = Item (ground items)
// 5 = Tile (stairs, cave entrances, warps)

// Game function pointer types
using HandleLeftClickFn    = void(__fastcall*)(void* ctx);
using GetUnitTypeFn        = uint32_t(__fastcall*)(const void* unit);
using IsUnitDeadFn         = int32_t(__fastcall*)(const void* unit);
using GetUnitClassIdFn     = int32_t(__fastcall*)(const void* unit, const char* file, int32_t line);
using GetUnitGameVersionFn = uint8_t(__fastcall*)(const void* unit);
using GetMonStatsTxtRowFn  = const uint8_t*(__fastcall*)(uint32_t gameVersion, int32_t classId);
using GetSkillIdFn         = uint32_t(__fastcall*)(const void* skill, const char* file, int32_t line);

const D2RL::PluginContext*          g_ctx          = nullptr;
const D2RL::MutationService*        g_mutations    = nullptr;
D2RL::Mutations::TransactionHandle  g_tx           = D2RL::Mutations::InvalidTransactionHandle;
std::atomic<HandleLeftClickFn>      g_origClick    { nullptr };

uint8_t*             g_d2rBase          = nullptr;
GetUnitTypeFn        g_getUnitType      = nullptr;
IsUnitDeadFn         g_isUnitDead       = nullptr;
GetUnitClassIdFn     g_getUnitClassId   = nullptr;
GetUnitGameVersionFn g_getGameVersion   = nullptr;
GetMonStatsTxtRowFn  g_getMonStatsRow   = nullptr;
const uint8_t*       g_npcFlagMaskPtr   = nullptr;
GetSkillIdFn         g_getSkillId       = nullptr;

std::atomic<bool>     g_enabled        { true };
std::atomic<bool>     g_ignorePlayers  { true };
std::atomic<bool>     g_debugLog       { false };
std::atomic<uint32_t> g_triggerSkillId { 2 };
std::atomic<uint32_t> g_logCount       { 0 };
static constexpr uint32_t kMaxLogs     = 100;

static void Logf(const char* fmt, ...) noexcept {
	if (g_ctx == nullptr) return;
	char buf[512];
	va_list args;
	va_start(args, fmt);
	std::vsnprintf(buf, sizeof(buf), fmt, args);
	va_end(args);
	g_ctx->LogInfo(buf);
}

static std::string Trim(std::string s) {
	while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
	while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
	return s;
}

static bool ParseBool(const std::string& val, bool fallback) noexcept {
	std::string lower;
	lower.reserve(val.size());
	for (char c : val) lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
	if (lower == "true" || lower == "1" || lower == "yes" || lower == "on") return true;
	if (lower == "false" || lower == "0" || lower == "no" || lower == "off") return false;
	return fallback;
}

static void LoadConfig() noexcept {
	wchar_t exePath[MAX_PATH] {};
	if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) == 0) return;

	std::wstring dir(exePath);
	const size_t slash = dir.find_last_of(L"\\/");
	if (slash == std::wstring::npos) return;
	dir.resize(slash + 1);

	const std::wstring cfgDir  = dir + L"d2rloader\\config";
	const std::wstring cfgPath = cfgDir + L"\\walk-only-left-click.toml";

	CreateDirectoryW((dir + L"d2rloader").c_str(), nullptr);
	CreateDirectoryW(cfgDir.c_str(), nullptr);

	FILE* f = _wfopen(cfgPath.c_str(), L"rb");
	if (f == nullptr) {
		FILE* out = _wfopen(cfgPath.c_str(), L"wb");
		if (out != nullptr) {
			std::fwrite(kDefaultConfigToml, 1, sizeof(kDefaultConfigToml) - 1, out);
			std::fclose(out);
		}
		return;
	}

	char line[256];
	while (std::fgets(line, sizeof(line), f) != nullptr) {
		std::string s(line);
		const size_t hash = s.find('#');
		if (hash != std::string::npos) s.resize(hash);
		s = Trim(std::move(s));
		if (s.empty() || s.front() == '[') continue;
		const size_t eq = s.find('=');
		if (eq == std::string::npos) continue;
		const std::string key = Trim(s.substr(0, eq));
		const std::string val = Trim(s.substr(eq + 1));

		if (key == "enabled") {
			g_enabled.store(ParseBool(val, true), std::memory_order_relaxed);
		} else if (key == "ignore_players") {
			g_ignorePlayers.store(ParseBool(val, true), std::memory_order_relaxed);
		} else if (key == "debug_log") {
			g_debugLog.store(ParseBool(val, false), std::memory_order_relaxed);
		} else if (key == "trigger_skill_id") {
			char* end = nullptr;
			const unsigned long parsed = std::strtoul(val.c_str(), &end, 0);
			if (end != val.c_str()) {
				g_triggerSkillId.store(static_cast<uint32_t>(parsed), std::memory_order_relaxed);
			}
		}
	}
	std::fclose(f);
}

static bool IsTownNpc(const void* unit) noexcept {
	if (unit == nullptr || g_getUnitClassId == nullptr || g_getGameVersion == nullptr ||
	    g_getMonStatsRow == nullptr || g_npcFlagMaskPtr == nullptr) {
		return false;
	}
	const int32_t classId = static_cast<int16_t>(g_getUnitClassId(unit, "walkonly", 1));
	const uint8_t gameVer = g_getGameVersion(unit);
	const uint8_t* row    = g_getMonStatsRow(gameVer, classId);
	if (row == nullptr) return false;
	return (row[0x3D] & *g_npcFlagMaskPtr) != 0;
}

static void __fastcall HookedHandleLeftClick(void* ctx) noexcept {
	if (ctx != nullptr && g_enabled.load(std::memory_order_relaxed)) {
		auto* raw = static_cast<uint8_t*>(ctx);
		void* target = nullptr;
		void* skill  = nullptr;
		std::memcpy(&target, raw + 0x10, sizeof(target));
		std::memcpy(&skill,  raw + 0x28, sizeof(skill));

		if (target != nullptr && skill != nullptr) {
			const uint32_t skillId = g_getSkillId(skill, "walkonly", 2);
			if (skillId == g_triggerSkillId.load(std::memory_order_relaxed)) {
				const uint32_t unitType = g_getUnitType(target);
				bool ignoreTarget = false;
				const char* reason = "keep";

				if (unitType == kUnitMonster) {
					if (g_isUnitDead(target) != 0) {
						ignoreTarget = true;
						reason = "corpse";
					} else if (IsTownNpc(target)) {
						ignoreTarget = false;
						reason = "npc";
					} else {
						ignoreTarget = true;
						reason = "monster";
					}
				} else if (unitType == kUnitPlayer && g_ignorePlayers.load(std::memory_order_relaxed)) {
					if (g_isUnitDead(target) != 0) {
						ignoreTarget = false;
						reason = "player-corpse";
					} else {
						ignoreTarget = true;
						reason = "player";
					}
				}

				if (g_debugLog.load(std::memory_order_relaxed)) {
					const uint32_t n = g_logCount.fetch_add(1, std::memory_order_relaxed);
					if (n < kMaxLogs) {
						Logf("click skill=%u type=%u action=%s (%s)",
						     skillId, unitType, ignoreTarget ? "IGNORE->WALK" : "INTERACT", reason);
					}
				}

				if (ignoreTarget) {
					void* nullTarget = nullptr;
					std::memcpy(raw + 0x10, &nullTarget, sizeof(nullTarget));
				}
			}
		}
	}

	if (const HandleLeftClickFn orig = g_origClick.load(std::memory_order_acquire); orig != nullptr) {
		orig(ctx);
	}
}

static void RevertCommittedTransaction(const D2RL::PluginContext* context) noexcept {
	if (g_mutations == nullptr || g_tx == D2RL::Mutations::InvalidTransactionHandle) return;
	if (D2RL::HasMutationServiceField(g_mutations, D2RL::MutationServiceRevertTransactionFieldEnd) &&
	    g_mutations->revertTransaction != nullptr) {
		g_mutations->revertTransaction(context, g_tx);
	}
	g_tx = D2RL::Mutations::InvalidTransactionHandle;
}

} // namespace

D2RL_PLUGIN_EXPORT const D2RL::PluginInfo* D2RLoaderGetPluginInfo() noexcept {
	return &kPluginInfo;
}

D2RL_PLUGIN_EXPORT bool D2RLoaderLoadPlugin(const D2RL::PluginContext* context) noexcept {
	g_ctx = context;
	LoadConfig();

	if (!g_enabled.load(std::memory_order_relaxed)) {
		Logf("Walk Only Left Click %s disabled by config.", kPluginInfo.version);
		return true;
	}

	g_d2rBase = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
	if (g_d2rBase == nullptr) {
		Logf("Failed to locate D2R.exe module base.");
		return false;
	}

	g_getUnitType    = reinterpret_cast<GetUnitTypeFn>(g_d2rBase + kRvaGetUnitType);
	g_isUnitDead     = reinterpret_cast<IsUnitDeadFn>(g_d2rBase + kRvaIsUnitDead);
	g_getUnitClassId = reinterpret_cast<GetUnitClassIdFn>(g_d2rBase + kRvaGetUnitClassId);
	g_getGameVersion = reinterpret_cast<GetUnitGameVersionFn>(g_d2rBase + kRvaGetUnitGameVersion);
	g_getMonStatsRow = reinterpret_cast<GetMonStatsTxtRowFn>(g_d2rBase + kRvaGetMonStatsTxtRow);
	g_npcFlagMaskPtr = reinterpret_cast<const uint8_t*>(g_d2rBase + kRvaNpcFlagMask);
	g_getSkillId     = reinterpret_cast<GetSkillIdFn>(g_d2rBase + kRvaGetSkillId);

	if (context->QueryService(&g_mutations) != D2RL::ServiceQueryResult::Success ||
	    g_mutations == nullptr ||
	    !D2RL::HasMutationServiceField(g_mutations, D2RL::MutationServiceRequiredSize)) {
		Logf("MutationService unavailable.");
		return false;
	}

	if (g_mutations->beginTransaction(context, &g_tx) != D2RL::Mutations::Result::Success) {
		Logf("beginTransaction failed.");
		return false;
	}

	D2RL::Mutations::InlineHookRequest hookReq {};
	hookReq.structSize   = D2RL::Mutations::InlineHookRequestSize;
	hookReq.rva          = kRvaHandleLeftClick;
	hookReq.expected     = kExpectedHandleLeftClick;
	hookReq.expectedSize = sizeof(kExpectedHandleLeftClick);
	hookReq.target       = reinterpret_cast<void*>(&HookedHandleLeftClick);

	D2RL::Mutations::OperationHandle op = D2RL::Mutations::InvalidOperationHandle;
	const auto stageRes = g_mutations->stageInlineHook(context, g_tx, &hookReq, &op);
	if (stageRes != D2RL::Mutations::Result::Success) {
		Logf("stageInlineHook failed: %u", static_cast<unsigned>(stageRes));
		g_mutations->cancelTransaction(context, g_tx);
		g_tx = D2RL::Mutations::InvalidTransactionHandle;
		return false;
	}

	D2RL::Mutations::CommitResult commitRes {};
	commitRes.structSize = D2RL::Mutations::CommitResultSize;
	if (g_mutations->commit(context, g_tx, &commitRes) != D2RL::Mutations::Result::Success) {
		Logf("commit failed: reason=%u", static_cast<unsigned>(commitRes.failureReason));
		g_mutations->cancelTransaction(context, g_tx);
		g_tx = D2RL::Mutations::InvalidTransactionHandle;
		return false;
	}

	void* origPtr = nullptr;
	if (g_mutations->getInlineHookOriginal(context, g_tx, op, &origPtr) != D2RL::Mutations::Result::Success ||
	    origPtr == nullptr) {
		Logf("getInlineHookOriginal failed.");
		RevertCommittedTransaction(context);
		return false;
	}
	g_origClick.store(reinterpret_cast<HandleLeftClickFn>(origPtr), std::memory_order_release);

	Logf("Walk Only Left Click %s loaded (D2R 3.4.95041, trigger_skill_id=%u, ignore_players=%s, debug_log=%s).",
	     kPluginInfo.version,
	     g_triggerSkillId.load(std::memory_order_relaxed),
	     g_ignorePlayers.load(std::memory_order_relaxed) ? "true" : "false",
	     g_debugLog.load(std::memory_order_relaxed) ? "true" : "false");
	return true;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin(const D2RL::PluginContext* context) noexcept {
	RevertCommittedTransaction(context);
	g_origClick.store(nullptr, std::memory_order_release);
	g_mutations = nullptr;
	g_ctx       = nullptr;
}
