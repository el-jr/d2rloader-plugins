#pragma once

#include <D2RLPlugin/api.h>
#include <D2RLPlugin/mutations.h>
#include <D2RLPlugin/resources.h>

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <vector>

namespace TzEngine {

// ---------------------------------------------------------------------------
// Data Structures & Readable Zone Names
// ---------------------------------------------------------------------------
struct ZoneEntry {
	int         index = 0;
	std::string id;          // e.g. "Act4-ChaosSanctuary"
	std::string displayName; // e.g. "A4: Chaos Sanctuary"
	int         act = 0;     // 1..5
};

inline std::string PrettifyZoneId(const char* rawId, int* outAct = nullptr) {
	if (!rawId || !*rawId) return "Unknown Zone";
	std::string s(rawId);

	// Normalize "ActN_" or "ActN " to "ActN-" for lookup consistency
	if (s.size() > 5 && s.rfind("Act", 0) == 0 && s[3] >= '1' && s[3] <= '5' && (s[4] == '_' || s[4] == ' ')) {
		s[4] = '-';
	}

	int act = 0;
	if (s.rfind("Act1-", 0) == 0) act = 1;
	else if (s.rfind("Act2-", 0) == 0) act = 2;
	else if (s.rfind("Act3-", 0) == 0) act = 3;
	else if (s.rfind("Act4-", 0) == 0) act = 4;
	else if (s.rfind("Act5-", 0) == 0) act = 5;
	if (outAct) *outAct = act;

	// Exact friendly display names for vanilla D2R 3.4 Terror Zones
	struct NameMap { const char* key; const char* pretty; };
	static constexpr NameMap kKnown[] = {
		// Act 1
		{ "Act1-BloodMoor",         "A1: Blood Moor & Den of Evil" },
		{ "Act1-ColdPlains",        "A1: Cold Plains & Cave" },
		{ "Act1-BurialGrounds",     "A1: Burial Grounds & Crypt" },
		{ "Act1-StonyField",        "A1: Stony Field" },
		{ "Act1-Tristram",          "A1: Stony Field & Tristram" },
		{ "Act1-DarkWood",          "A1: Dark Wood & Passage" },
		{ "Act1-BlackMarsh",        "A1: Black Marsh & The Hole" },
		{ "Act1-Tower",             "A1: Black Marsh & Tower" },
		{ "Act1-ForgottenTower",    "A1: Forgotten Tower" },
		{ "Act1-Pit",               "A1: Tamoe Highland & The Pit" },
		{ "Act1-Monastery",         "A1: Tamoe Highland & The Pit" },
		{ "Act1-Jail",              "A1: Barracks & Jail" },
		{ "Act1-Barracks",          "A1: Barracks & Jail" },
		{ "Act1-Cathedral",         "A1: Cathedral & Catacombs" },
		{ "Act1-Catacombs",         "A1: Cathedral & Catacombs" },
		{ "Act1-MooMooFarm",        "A1: The Secret Cow Level" },
		// Act 2
		{ "Act2-Sewers",            "A2: Lut Gholein Sewers" },
		{ "Act2-RockyWaste",        "A2: Rocky Waste & Stony Tomb" },
		{ "Act2-DryHills",          "A2: Dry Hills & Halls of Dead" },
		{ "Act2-FarOasis",          "A2: Far Oasis & Maggot Lair" },
		{ "Act2-LostCity",          "A2: Lost City & Ancient Tunnels" },
		{ "Act2-AncientTunnels",    "A2: Lost City & Ancient Tunnels" },
		{ "Act2-ArcaneSanctuary",   "A2: Arcane Sanctuary & Palace" },
		{ "Act2-Palace",            "A2: Arcane Sanctuary & Palace" },
		{ "Act2-TalRashas",         "A2: Tal Rasha's Tombs & Canyon" },
		{ "Act2-TalRashasTombs",    "A2: Tal Rasha's Tombs & Canyon" },
		{ "Act2-Tombs",             "A2: Tal Rasha's Tombs & Canyon" },
		// Act 3
		{ "Act3-SpiderForest",      "A3: Spider Forest & Cavern" },
		{ "Act3-GreatMarsh",        "A3: Great Marsh" },
		{ "Act3-FlayerJungle",      "A3: Flayer Jungle & Dungeon" },
		{ "Act3-KurastBazaar",      "A3: Kurast Bazaar & Temples" },
		{ "Act3-Kurast",            "A3: Kurast Bazaar & Temples" },
		{ "Act3-Travincal",         "A3: Travincal" },
		{ "Act3-DuranceOfHate",     "A3: Durance of Hate" },
		{ "Act3-Durance",           "A3: Durance of Hate" },
		// Act 4
		{ "Act4-OuterSteppes",      "A4: Outer Steppes & Plains" },
		{ "Act4-CityOfTheDamned",   "A4: City of Damned & River" },
		{ "Act4-RiverOfFlame",      "A4: City of Damned & River" },
		{ "Act4-ChaosSanctuary",    "A4: Chaos Sanctuary" },
		// Act 5
		{ "Act5-BloodyFoothils",    "A5: Bloody Foothills & Frigid" },
		{ "Act5-BloodyFoothills",   "A5: Bloody Foothills & Frigid" },
		{ "Act5-FrigidHighlands",   "A5: Bloody Foothills & Frigid" },
		{ "Act5-ArreatPlateau",     "A5: Arreat Plateau & Acheron" },
		{ "Act5-CrystallinePassage","A5: Crystalline Passage & River" },
		{ "Act5-GlacialTrail",      "A5: Glacial Trail & Drifter" },
		{ "Act5-Halls",             "A5: Nihlathak's Temple & Halls" },
		{ "Act5-NihlathaksTemple",  "A5: Nihlathak's Temple & Halls" },
		{ "Act5-TempleHalls",       "A5: Nihlathak's Temple & Halls" },
		{ "Act5-FrozenTundra",      "A5: Frozen Tundra & Infernal Pit" },
		{ "Act5-AncientsWay",       "A5: Ancients' Way & Icy Cellar" },
		{ "Act5-WorldstoneKeep",    "A5: Worldstone Keep & Throne" },
		{ "Act5-Throne",            "A5: Worldstone Keep & Throne" },
	};

	for (const auto& m : kKnown) {
		if (s == m.key) return m.pretty;
	}

	// Fallback: split CamelCase after "ActN-"
	std::string out;
	size_t pos = 0;
	if (act > 0) {
		out = "A" + std::to_string(act) + ": ";
		pos = 5;
	}
	for (size_t i = pos; i < s.size(); ++i) {
		char c = s[i];
		if (c == '-' || c == '_') {
			out += ' ';
		} else {
			if (i > pos && c >= 'A' && c <= 'Z' && s[i - 1] >= 'a' && s[i - 1] <= 'z') {
				out += ' ';
			}
			out += c;
		}
	}
	return out;
}

// Canonical in-game progression order (Act 1 Den -> Act 5 Worldstone Keep)
inline int ZoneProgressionRank(const ZoneEntry& z) {
	std::string s = z.id;
	if (s.size() > 5 && s.rfind("Act", 0) == 0 && s[3] >= '1' && s[3] <= '5' && (s[4] == '_' || s[4] == ' ')) {
		s[4] = '-';
	}
	struct RankEntry { const char* key; int rank; };
	static constexpr RankEntry kRanks[] = {
		// Act 1
		{ "Act1-BloodMoor",         101 },
		{ "Act1-ColdPlains",        102 },
		{ "Act1-BurialGrounds",     103 },
		{ "Act1-StonyField",        104 },
		{ "Act1-Tristram",          105 },
		{ "Act1-DarkWood",          106 },
		{ "Act1-BlackMarsh",        107 },
		{ "Act1-Tower",             108 },
		{ "Act1-ForgottenTower",    109 },
		{ "Act1-Pit",               110 },
		{ "Act1-Monastery",         111 },
		{ "Act1-Barracks",          112 },
		{ "Act1-Jail",              113 },
		{ "Act1-Cathedral",         114 },
		{ "Act1-Catacombs",         115 },
		{ "Act1-MooMooFarm",        116 },
		// Act 2
		{ "Act2-Sewers",            201 },
		{ "Act2-RockyWaste",        202 },
		{ "Act2-DryHills",          203 },
		{ "Act2-FarOasis",          204 },
		{ "Act2-LostCity",          205 },
		{ "Act2-AncientTunnels",    206 },
		{ "Act2-Palace",            207 },
		{ "Act2-ArcaneSanctuary",   208 },
		{ "Act2-TalRashas",         209 },
		{ "Act2-TalRashasTombs",    210 },
		{ "Act2-Tombs",             211 },
		// Act 3
		{ "Act3-SpiderForest",      301 },
		{ "Act3-GreatMarsh",        302 },
		{ "Act3-FlayerJungle",      303 },
		{ "Act3-Kurast",            304 },
		{ "Act3-KurastBazaar",      305 },
		{ "Act3-Travincal",         306 },
		{ "Act3-Durance",           307 },
		{ "Act3-DuranceOfHate",     308 },
		// Act 4
		{ "Act4-OuterSteppes",      401 },
		{ "Act4-CityOfTheDamned",   402 },
		{ "Act4-RiverOfFlame",      403 },
		{ "Act4-ChaosSanctuary",    404 },
		// Act 5
		{ "Act5-BloodyFoothils",    501 },
		{ "Act5-BloodyFoothills",   501 },
		{ "Act5-FrigidHighlands",   502 },
		{ "Act5-ArreatPlateau",     503 },
		{ "Act5-CrystallinePassage",504 },
		{ "Act5-GlacialTrail",      505 },
		{ "Act5-Halls",             506 },
		{ "Act5-NihlathaksTemple",  507 },
		{ "Act5-TempleHalls",       508 },
		{ "Act5-FrozenTundra",      509 },
		{ "Act5-AncientsWay",       510 },
		{ "Act5-WorldstoneKeep",    511 },
		{ "Act5-Throne",            512 },
	};
	for (const auto& r : kRanks) {
		if (s == r.key) return r.rank;
	}
	return (z.act > 0 ? z.act * 100 : 900) + 99;
}

// Strip leading "A1: " .. "A5: " prefix for compact HUD display
inline std::string ShortZoneName(const std::string& displayName) {
	if (displayName.size() > 4 && displayName[0] == 'A' &&
	    displayName[1] >= '1' && displayName[1] <= '5' &&
	    displayName[2] == ':' && displayName[3] == ' ') {
		return displayName.substr(4);
	}
	return displayName;
}

// ---------------------------------------------------------------------------
// Memory Pattern Scanning Helpers (safe, read-only, bounds-checked)
// ---------------------------------------------------------------------------
struct Pattern {
	uint8_t byte[256] = {};
	bool    fixed[256] = {};
	size_t  size = 0;
};

inline Pattern ParsePattern(const char* text) {
	Pattern p{};
	for (const char* c = text; *c && p.size < sizeof(p.byte);) {
		if (*c == ' ') { ++c; continue; }
		if (c[0] == '?') {
			p.byte[p.size] = 0;
			p.fixed[p.size++] = false;
		} else {
			auto hex = [](char h) -> uint8_t {
				return static_cast<uint8_t>(h <= '9' ? h - '0' : (h | 0x20) - 'a' + 10);
			};
			p.byte[p.size] = static_cast<uint8_t>((hex(c[0]) << 4) | hex(c[1]));
			p.fixed[p.size++] = true;
		}
		c += 2;
	}
	return p;
}

inline bool MatchesPattern(const uint8_t* at, const Pattern& p) {
	for (size_t i = 0; i < p.size; ++i) {
		if (p.fixed[i] && at[i] != p.byte[i]) return false;
	}
	return true;
}

inline int FindPattern(const uint8_t* from, size_t size, const char* text, const uint8_t* first[2]) {
	Pattern p = ParsePattern(text);
	if (!p.size || size < p.size || !p.fixed[0]) return 0;
	int hits = 0;
	const uint8_t* end = from + size - p.size;
	for (const uint8_t* at = from; at <= end; ++at) {
		at = static_cast<const uint8_t*>(std::memchr(at, p.byte[0], static_cast<size_t>(end - at) + 1));
		if (!at) break;
		if (!MatchesPattern(at, p)) continue;
		if (hits < 2) first[hits] = at;
		++hits;
	}
	return hits;
}

inline int32_t ReadI32(const uint8_t* p) {
	int32_t v = 0;
	std::memcpy(&v, p, sizeof(v));
	return v;
}

inline const uint8_t* TargetOfRel32(const uint8_t* callInstr) {
	return callInstr + 5 + ReadI32(callInstr + 1);
}

inline bool IsReadable(const void* p, size_t n) {
	if (!p || !n) return false;
	const auto* at = static_cast<const uint8_t*>(p);
	const uint8_t* end = at + n;
	if (end < at) return false;
	constexpr DWORD kRead = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
	                        PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
	while (at < end) {
		MEMORY_BASIC_INFORMATION mbi{};
		if (!VirtualQuery(at, &mbi, sizeof(mbi)) ||
		    mbi.State != MEM_COMMIT ||
		    (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0 ||
		    (mbi.Protect & kRead) == 0) {
			return false;
		}
		at = static_cast<const uint8_t*>(mbi.BaseAddress) + mbi.RegionSize;
	}
	return true;
}

inline bool GetGameTextSection(uintptr_t base, const uint8_t** outFrom, size_t* outSize) {
	if (!base || !IsReadable(reinterpret_cast<const void*>(base), sizeof(IMAGE_DOS_HEADER))) return false;
	const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
	if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
	const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + static_cast<uintptr_t>(dos->e_lfanew));
	if (!IsReadable(nt, sizeof(*nt)) || nt->Signature != IMAGE_NT_SIGNATURE) return false;
	const auto* sec = IMAGE_FIRST_SECTION(nt);
	if (!IsReadable(sec, nt->FileHeader.NumberOfSections * sizeof(IMAGE_SECTION_HEADER))) return false;
	for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
		if (std::memcmp(sec->Name, ".text\0\0", 8) == 0) {
			*outFrom = reinterpret_cast<const uint8_t*>(base) + sec->VirtualAddress;
			*outSize = sec->Misc.VirtualSize;
			return *outSize >= 0x100000 && IsReadable(*outFrom, *outSize);
		}
	}
	return false;
}

// ---------------------------------------------------------------------------
// Verified Build 3.4.95041 Byte Patterns & Struct Offsets
// ---------------------------------------------------------------------------
constexpr const char* kPatConfigNow =
	"48 89 5C 24 08 57 48 83 EC 20 0F B6 F9 33 C9 48 63 DA E8 ?? ?? ?? ?? 33 D2 48 8B C8 E8 ?? ?? ?? ?? 4C 8B C0 48 "
	"85 C0 75 20 48 8D 15 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 33 C0 48 8B 5C 24 30 48 83 C4 20 5F C3";
constexpr size_t kConfigNowGetOff  = 0x1C;

constexpr const char* kPatConfigGet =
	"40 53 57 41 57 48 83 EC 30 48 89 6C 24 50 48 8B E9 4C 89 64 24 60 4C 8B E2 4C 89 74 24 68 4C 8B 35 ?? ?? ?? ?? 4D "
	"85 F6 75 0C E8 ?? ?? ?? ?? 4C 8B 35 ?? ?? ?? ?? 48 8B 1D ?? ?? ?? ??";

constexpr const char* kPatGameDesecrateZone =
	"40 55 53 41 57 48 8D AC 24 70 F9 FF FF 48 81 EC 90 07 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 60 06 00 00 "
	"44 88 44 24 30 48 8B DA 48 89 54 24 40 4C 8B F9 48 89 4C 24 38 45 84 C0 75 1D 48 8D 4C 24 31 44 88 44 24 31 E8 "
	"?? ?? ?? ?? 84 C0 0F 84 80 05 00 00 CC E9 ?? ?? ?? ?? 83 B9 20 01 00 00 00 0F 84 6D 05 00 00 0F B6 89 06 01 00 "
	"00 80 F9 01 0F 84 5D 05 00 00 41 83 BF 08 01 00 00 00 41 0F B6 97 04 01 00 00 41 0F 95 C0 E8 ?? ?? ?? ?? 84 C0 "
	"0F 84 3C 05 00 00 49 8B CF E8 ?? ?? ?? ?? 85 C0 0F 84 2C 05 00 00";

constexpr size_t kConfigZonesOff     = 0x250;
constexpr size_t kConfigZoneCountOff = 0x258;
constexpr size_t kZoneStructSize     = 0x3E8;
constexpr size_t kZoneNameOff        = 0x04;
constexpr size_t kZoneNameSize       = 0x7C;
constexpr size_t kConfigReadSize     = 0x278;

using ConfigGetFn     = void*(__fastcall*)(int64_t now, uint8_t* changed);
using GameDesecrateFn = void(__fastcall*)(void* game, void* zone, uint8_t type);

// ---------------------------------------------------------------------------
// Engine State & Custom Zone Rotation
// ---------------------------------------------------------------------------
struct EngineState {
	const D2RL::PluginContext*     ctx = nullptr;
	const D2RL::MutationService*   mutations = nullptr;
	const D2RL::ResourceService*   resources = nullptr;

	uintptr_t                      gameBase = 0;
	ConfigGetFn                    configGet = nullptr;
	uint64_t                       gdzRva = 0;
	GameDesecrateFn                origGdz = nullptr;
	D2RL::Mutations::TransactionHandle wrapTx = D2RL::Mutations::InvalidTransactionHandle;

	std::atomic<bool>              isSinglePlayer{true};
	std::atomic<bool>              inGame{false};
	std::atomic<bool>              hookInstalled{false};
	std::atomic<bool>              hasCustomZones{false};
	std::atomic<bool>              stopping{false};

	std::mutex                     selectionMutex;
	std::vector<std::string>       selectedZoneIds;     // Selection order (#1, #2, ...)
	int64_t                        rotationAnchorSlot = 0;

	int                            slotDurationMinutes = 30;
	int                            breakDurationMinutes = 0;
	uint64_t                       jsonSeed = 16665365343970128666ULL;
	int64_t                        startTimeUtc = 1764892800; // 2025-12-05 00:00:00 UTC
	std::vector<ZoneEntry>         zones;

	// Cached D2R recency-weighted native schedule replay
	std::mutex                     scheduleMutex;
	int64_t                        cacheStartTimeUtc = 0;
	int64_t                        cachePeriodSec = 0;
	uint64_t                       cacheSeed = 0;
	size_t                         cacheZoneCount = 0;
	std::vector<double>            cachedWeights;
	std::vector<int>               cachedPicks;
};

inline EngineState g_eng;

inline int64_t RealUnixTime() noexcept {
	return static_cast<int64_t>(std::time(nullptr));
}

inline int64_t SlotDurationSeconds() noexcept {
	int mins = g_eng.slotDurationMinutes;
	if (mins < 1 || mins > 1440) mins = 30;
	return static_cast<int64_t>(mins) * 60;
}

inline int64_t SlotPeriodSeconds() noexcept {
	int breakMins = g_eng.breakDurationMinutes;
	if (breakMins < 0 || breakMins > 1440) breakMins = 0;
	return SlotDurationSeconds() + static_cast<int64_t>(breakMins) * 60;
}

inline int64_t FloorToSlot(int64_t unixSec) noexcept {
	int64_t dur = SlotDurationSeconds();
	if (unixSec >= 0) return (unixSec / dur) * dur;
	return ((unixSec - dur + 1) / dur) * dur;
}

inline bool IsCustomMode() noexcept {
	return g_eng.hasCustomZones.load(std::memory_order_acquire);
}

// Parse "YYYY-MM-DD HH:MM:SS" as UTC Unix seconds (timezone-independent)
inline bool ParseUtcDateTime(const char* s, int64_t* outUnix) noexcept {
	if (!s || !outUnix) return false;
	int y = 0, m = 0, d = 0, hh = 0, mm = 0, ss = 0;
	if (std::sscanf(s, "%d-%d-%d %d:%d:%d", &y, &m, &d, &hh, &mm, &ss) != 6) return false;
	if (m < 1 || m > 12 || d < 1 || d > 31 || hh < 0 || hh > 23 || mm < 0 || mm > 59 || ss < 0 || ss > 60) {
		return false;
	}
	y -= (m <= 2) ? 1 : 0;
	const int64_t era = (y >= 0 ? y : y - 399) / 400;
	const uint64_t yoe = static_cast<uint64_t>(y - era * 400);
	const uint64_t doy = (153 * static_cast<uint64_t>(m + (m > 2 ? -3 : 9)) + 2) / 5 + static_cast<uint64_t>(d) - 1;
	const uint64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	const int64_t days = era * 146097 + static_cast<int64_t>(doe) - 719468;
	*outUnix = days * 86400LL + static_cast<int64_t>(hh) * 3600LL + static_cast<int64_t>(mm) * 60LL + static_cast<int64_t>(ss);
	return true;
}

// D2R offline Terror Zone roll: first 4 bytes (LE uint32) of SHA-1(uint64_le(time ^ seed)) / 2^32
inline double RollFraction(int64_t timeSec, uint64_t seed) noexcept {
	const uint64_t x = static_cast<uint64_t>(timeSec) ^ seed;
	uint8_t block[64] = {};
	for (int i = 0; i < 8; ++i) {
		block[i] = static_cast<uint8_t>((x >> (8 * i)) & 0xFFu);
	}
	block[8]  = 0x80u;
	block[63] = 0x40u; // 64-bit big-endian bit length = 64 bits

	uint32_t w[80];
	for (int i = 0; i < 16; ++i) {
		w[i] = (static_cast<uint32_t>(block[i * 4]) << 24) |
		       (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
		       (static_cast<uint32_t>(block[i * 4 + 2]) << 8) |
		       static_cast<uint32_t>(block[i * 4 + 3]);
	}
	auto rotl32 = [](uint32_t v, unsigned s) noexcept -> uint32_t {
		return (v << s) | (v >> (32u - s));
	};
	for (int i = 16; i < 80; ++i) {
		w[i] = rotl32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
	}

	uint32_t a = 0x67452301u;
	uint32_t b = 0xEFCDAB89u;
	uint32_t c = 0x98BADCFEu;
	uint32_t d = 0x10325476u;
	uint32_t e = 0xC3D2E1F0u;

	for (int i = 0; i < 80; ++i) {
		uint32_t f = 0, k = 0;
		if (i < 20) {
			f = (b & c) | ((~b) & d);
			k = 0x5A827999u;
		} else if (i < 40) {
			f = b ^ c ^ d;
			k = 0x6ED9EBA1u;
		} else if (i < 60) {
			f = (b & c) | (b & d) | (c & d);
			k = 0x8F1BBCDCu;
		} else {
			f = b ^ c ^ d;
			k = 0xCA62C1D6u;
		}
		const uint32_t temp = rotl32(a, 5) + f + e + k + w[i];
		e = d;
		d = c;
		c = rotl32(b, 30);
		b = a;
		a = temp;
	}

	const uint32_t h0 = 0x67452301u + a;
	// First 4 digest bytes are h0 in big-endian; D2R reads them as little-endian uint32
	const uint32_t le32 = ((h0 & 0x000000FFu) << 24) |
	                      ((h0 & 0x0000FF00u) << 8) |
	                      ((h0 & 0x00FF0000u) >> 8) |
	                      ((h0 & 0xFF000000u) >> 24);
	return static_cast<double>(le32) / 4294967296.0;
}

// Exact D2R offline Terror Zone schedule algorithm (recency-weighted replay from start_time_utc)
inline int ComputeZoneIndexForSlot(int64_t slotUnixTime) noexcept {
	const int n = static_cast<int>(g_eng.zones.size());
	if (n <= 0) return -1;
	if (n == 1) return 0;

	const int64_t startTs   = g_eng.startTimeUtc;
	const int64_t zoneSec   = SlotDurationSeconds();
	const int64_t periodSec = SlotPeriodSeconds();
	if (periodSec <= 0) return -1;

	const int64_t delta = slotUnixTime - startTs;
	if (delta < 0) return -1;
	const int64_t slot = delta / periodSec;
	if (g_eng.breakDurationMinutes > 0 && (delta - slot * periodSec) >= zoneSec) {
		return -1; // inside break window
	}
	// Guard against absurd system clock dates (e.g. > 100 years past start)
	if (slot > 2000000) return -1;

	const uint64_t seed = g_eng.jsonSeed ? g_eng.jsonSeed : 16665365343970128666ULL;
	std::lock_guard<std::mutex> lk(g_eng.scheduleMutex);

	if (g_eng.cacheStartTimeUtc != startTs ||
	    g_eng.cachePeriodSec    != periodSec ||
	    g_eng.cacheSeed         != seed ||
	    g_eng.cacheZoneCount    != static_cast<size_t>(n) ||
	    g_eng.cachedWeights.size() != static_cast<size_t>(n)) {
		const double initW = 1.0 / static_cast<double>(n - 1);
		g_eng.cachedWeights.assign(static_cast<size_t>(n), initW);
		const double preRoll = RollFraction(startTs - periodSec, seed);
		int preIdx = static_cast<int>(preRoll * static_cast<double>(n));
		if (preIdx < 0) preIdx = 0;
		if (preIdx >= n) preIdx = n - 1;
		g_eng.cachedWeights[static_cast<size_t>(preIdx)] = 0.0;
		g_eng.cachedPicks.clear();
		g_eng.cacheStartTimeUtc = startTs;
		g_eng.cachePeriodSec    = periodSec;
		g_eng.cacheSeed         = seed;
		g_eng.cacheZoneCount    = static_cast<size_t>(n);
	}

	while (static_cast<int64_t>(g_eng.cachedPicks.size()) <= slot) {
		const int64_t s = static_cast<int64_t>(g_eng.cachedPicks.size());
		const double r = RollFraction(startTs + periodSec * s, seed);
		double cum = 0.0;
		int pick = n - 1;
		double share = 0.0;
		for (int i = 0; i < n; ++i) {
			cum += g_eng.cachedWeights[static_cast<size_t>(i)];
			if (r < cum) {
				pick = i;
				share = g_eng.cachedWeights[static_cast<size_t>(i)] / static_cast<double>(n - 1);
				break;
			}
		}
		for (int i = 0; i < n; ++i) {
			g_eng.cachedWeights[static_cast<size_t>(i)] += share;
		}
		g_eng.cachedWeights[static_cast<size_t>(pick)] = 0.0;
		g_eng.cachedPicks.push_back(pick);
	}

	return g_eng.cachedPicks[static_cast<size_t>(slot)];
}

inline void ResetActiveGameState() noexcept {
	g_eng.inGame.store(false, std::memory_order_release);
}

// ---------------------------------------------------------------------------
// Custom Zone Rotation API (Thread-Safe)
// ---------------------------------------------------------------------------
struct CustomRotationSnapshot {
	bool                     active = false;
	size_t                   count = 0;
	size_t                   activePos = 0;   // 0-based index into ids
	size_t                   nextPos = 0;     // 0-based index into ids
	std::string              activeId;
	std::string              nextId;
	int64_t                  anchorSlot = 0;
	std::vector<std::string> ids;
};

inline CustomRotationSnapshot GetCustomRotationSnapshot(int64_t nowUnix) {
	CustomRotationSnapshot snap{};
	std::lock_guard<std::mutex> lk(g_eng.selectionMutex);
	if (g_eng.selectedZoneIds.empty()) return snap;

	snap.active     = true;
	snap.ids        = g_eng.selectedZoneIds;
	snap.count      = snap.ids.size();
	snap.anchorSlot = g_eng.rotationAnchorSlot;

	const int64_t curSlot = FloorToSlot(nowUnix);
	const int64_t dur     = SlotDurationSeconds();
	const int64_t anchor  = (snap.anchorSlot > 0) ? snap.anchorSlot : curSlot;
	const int64_t delta   = (curSlot - anchor) / dur;
	const int64_t cnt     = static_cast<int64_t>(snap.count);
	const int64_t pos     = ((delta % cnt) + cnt) % cnt;

	snap.activePos = static_cast<size_t>(pos);
	snap.nextPos   = static_cast<size_t>((pos + 1) % cnt);
	snap.activeId  = snap.ids[snap.activePos];
	snap.nextId    = snap.ids[snap.nextPos];
	return snap;
}

inline int GetSelectionOrder(const std::string& zoneId) {
	std::lock_guard<std::mutex> lk(g_eng.selectionMutex);
	for (size_t i = 0; i < g_eng.selectedZoneIds.size(); ++i) {
		if (g_eng.selectedZoneIds[i] == zoneId) {
			return static_cast<int>(i + 1);
		}
	}
	return 0;
}

// Toggles a zone in/out of the custom rotation list. Returns true if now selected, false if removed.
inline bool ToggleZoneSelection(const std::string& zoneId, int64_t nowUnix) {
	if (zoneId.empty()) return false;
	std::lock_guard<std::mutex> lk(g_eng.selectionMutex);
	auto it = std::find(g_eng.selectedZoneIds.begin(), g_eng.selectedZoneIds.end(), zoneId);
	if (it != g_eng.selectedZoneIds.end()) {
		g_eng.selectedZoneIds.erase(it);
		if (g_eng.selectedZoneIds.empty()) {
			g_eng.rotationAnchorSlot = 0;
			g_eng.hasCustomZones.store(false, std::memory_order_release);
		}
		return false;
	}
	if (g_eng.selectedZoneIds.empty()) {
		g_eng.rotationAnchorSlot = FloorToSlot(nowUnix);
	}
	g_eng.selectedZoneIds.push_back(zoneId);
	g_eng.hasCustomZones.store(true, std::memory_order_release);
	return true;
}

inline void ClearCustomZones() {
	std::lock_guard<std::mutex> lk(g_eng.selectionMutex);
	g_eng.selectedZoneIds.clear();
	g_eng.rotationAnchorSlot = 0;
	g_eng.hasCustomZones.store(false, std::memory_order_release);
}

inline void SetCustomZonesFromConfig(std::vector<std::string> ids, int64_t anchorSlot) {
	std::vector<std::string> clean;
	clean.reserve(ids.size());
	for (auto& id : ids) {
		if (id.empty()) continue;
		if (std::find(clean.begin(), clean.end(), id) == clean.end()) {
			clean.push_back(std::move(id));
		}
	}
	std::lock_guard<std::mutex> lk(g_eng.selectionMutex);
	g_eng.selectedZoneIds = std::move(clean);
	if (g_eng.selectedZoneIds.empty()) {
		g_eng.rotationAnchorSlot = 0;
		g_eng.hasCustomZones.store(false, std::memory_order_release);
	} else {
		g_eng.rotationAnchorSlot = (anchorSlot > 0) ? FloorToSlot(anchorSlot) : FloorToSlot(RealUnixTime());
		g_eng.hasCustomZones.store(true, std::memory_order_release);
	}
}

inline std::string DisplayNameForZoneId(const std::string& zoneId) {
	for (const auto& z : g_eng.zones) {
		if (z.id == zoneId) return z.displayName;
	}
	return PrettifyZoneId(zoneId.c_str());
}

inline std::vector<int> GetZonesInProgressionOrder() {
	std::vector<int> order(g_eng.zones.size());
	for (size_t i = 0; i < g_eng.zones.size(); ++i) {
		order[i] = static_cast<int>(i);
	}
	std::stable_sort(order.begin(), order.end(), [](int a, int b) {
		const int ra = ZoneProgressionRank(g_eng.zones[static_cast<size_t>(a)]);
		const int rb = ZoneProgressionRank(g_eng.zones[static_cast<size_t>(b)]);
		if (ra != rb) return ra < rb;
		return g_eng.zones[static_cast<size_t>(a)].displayName < g_eng.zones[static_cast<size_t>(b)].displayName;
	});
	return order;
}

// ---------------------------------------------------------------------------
// Live Game Zone Lookup & GameDesecrateZone Wrapper
// ---------------------------------------------------------------------------
inline void* LookupZonePointerById(const std::string& zoneId, int64_t unixTime) noexcept {
	if (!g_eng.configGet || zoneId.empty()) return nullptr;
	void* cfg = g_eng.configGet(unixTime, nullptr);
	if (!cfg || !IsReadable(cfg, kConfigReadSize)) return nullptr;

	uint8_t* zonesPtr = nullptr;
	uint64_t zoneCount = 0;
	std::memcpy(&zonesPtr, static_cast<const uint8_t*>(cfg) + kConfigZonesOff, sizeof(zonesPtr));
	std::memcpy(&zoneCount, static_cast<const uint8_t*>(cfg) + kConfigZoneCountOff, sizeof(zoneCount));
	if (!zonesPtr || zoneCount == 0 || zoneCount > 256) return nullptr;

	for (uint64_t i = 0; i < zoneCount; ++i) {
		uint8_t* candidate = zonesPtr + static_cast<size_t>(i) * kZoneStructSize;
		if (!IsReadable(candidate, kZoneStructSize)) break;
		char nameBuf[kZoneNameSize + 1] = {};
		std::memcpy(nameBuf, candidate + kZoneNameOff, kZoneNameSize);
		nameBuf[kZoneNameSize] = '\0';
		if (zoneId == nameBuf) {
			return candidate;
		}
	}
	return nullptr;
}

// Wrapped GameDesecrateZone(game, zone, type)
// NOTE: D2R passes `type` as a uint8_t in r8b (`mov r8b, 1`), so upper bits of r8d may be non-zero!
// Never skip/early-return origGdz: on 30-min rollovers D2R clears the old TZ before calling this.
inline void __fastcall WrappedGameDesecrateZone(void* game, void* zone, uint8_t type) noexcept {
	if (g_eng.stopping.load(std::memory_order_acquire)) {
		if (g_eng.origGdz) {
			g_eng.origGdz(game, zone, type);
		}
		return;
	}
	void* effectiveZone = zone;
	const bool isSp       = g_eng.isSinglePlayer.load(std::memory_order_acquire);
	const bool customMode = IsCustomMode();

	// Override timed rotation (type == 1) in Single Player when custom zones are selected
	if (type == 1 && customMode && isSp) {
		const int64_t now = RealUnixTime();
		const CustomRotationSnapshot snap = GetCustomRotationSnapshot(now);
		if (snap.active && !snap.activeId.empty()) {
			void* customZone = LookupZonePointerById(snap.activeId, now);
			if (customZone != nullptr) {
				effectiveZone = customZone;
				if (g_eng.ctx) {
					char msg[256];
					std::snprintf(msg, sizeof(msg),
						"TZ Manager: applied custom rotation TZ '%s' (#%zu of %zu, type=%u)",
						snap.activeId.c_str(), snap.activePos + 1, snap.count, static_cast<unsigned>(type));
					D2RL::LogInfo(g_eng.ctx, msg);
				}
			}
		}
	} else if (g_eng.ctx) {
		char msg[192];
		std::snprintf(msg, sizeof(msg),
			"TZ Manager: pass-through GameDesecrateZone (type=%u, custom=%d, sp=%d)",
			static_cast<unsigned>(type), customMode ? 1 : 0, isSp ? 1 : 0);
		D2RL::LogInfo(g_eng.ctx, msg);
	}

	if (g_eng.origGdz) {
		g_eng.origGdz(game, effectiveZone, type);
	}
}

// Refresh zone list from live game ConfigGet (preferred) or JSON fallback
inline void RefreshZonesFromLiveConfig() {
	if (!g_eng.configGet) return;
	void* cfg = g_eng.configGet(RealUnixTime(), nullptr);
	if (!cfg || !IsReadable(cfg, kConfigReadSize)) return;

	uint8_t* zonesPtr = nullptr;
	uint64_t zoneCount = 0;
	std::memcpy(&zonesPtr, static_cast<const uint8_t*>(cfg) + kConfigZonesOff, sizeof(zonesPtr));
	std::memcpy(&zoneCount, static_cast<const uint8_t*>(cfg) + kConfigZoneCountOff, sizeof(zoneCount));
	if (!zonesPtr || zoneCount == 0 || zoneCount > 256) return;

	std::vector<ZoneEntry> loaded;
	loaded.reserve(static_cast<size_t>(zoneCount));
	for (uint64_t i = 0; i < zoneCount; ++i) {
		const uint8_t* zp = zonesPtr + static_cast<size_t>(i) * kZoneStructSize;
		if (!IsReadable(zp, kZoneNameOff + kZoneNameSize)) break;
		char nameBuf[kZoneNameSize + 1] = {};
		std::memcpy(nameBuf, zp + kZoneNameOff, kZoneNameSize);
		nameBuf[kZoneNameSize] = '\0';
		ZoneEntry e{};
		e.index = static_cast<int>(i);
		e.id = nameBuf;
		e.displayName = PrettifyZoneId(nameBuf, &e.act);
		loaded.push_back(std::move(e));
	}

	if (!loaded.empty()) {
		g_eng.zones = std::move(loaded);
		if (g_eng.ctx) {
			char msg[192];
			std::snprintf(msg, sizeof(msg),
				"TZ Manager: loaded %zu live Terror Zones from game config (slot=%d min).",
				g_eng.zones.size(), g_eng.slotDurationMinutes);
			D2RL::LogInfo(g_eng.ctx, msg);
		}
	}
}

// Parse basic metadata (zone_duration_minutes, seed) from data/hd/global/excel/desecratedzones.json
inline void ReadDesecratedZonesJson() {
	if (!g_eng.ctx || !g_eng.resources) return;
	if (!D2RL::HasResourceServiceField(g_eng.resources, D2RL::ResourceServiceCloseGameFileFieldEnd)) return;

	D2RL::Resources::GameFileHandle fh = D2RL::Resources::InvalidGameFileHandle;
	if (g_eng.resources->openGameFile(g_eng.ctx, "data/hd/global/excel/desecratedzones.json", &fh) != D2RL::Resources::Result::Success) {
		D2RL::LogInfo(g_eng.ctx, "TZ Manager: desecratedzones.json not opened via ResourceService (using live config).");
		return;
	}

	uint64_t fsize = 0;
	if (g_eng.resources->getGameFileSize(g_eng.ctx, fh, &fsize) == D2RL::Resources::Result::Success && fsize > 0 && fsize < 4 * 1024 * 1024) {
		std::string buf(static_cast<size_t>(fsize), '\0');
		uint32_t bytesRead = 0;
		if (g_eng.resources->readGameFile(g_eng.ctx, fh, 0, buf.data(), static_cast<uint32_t>(fsize), &bytesRead) == D2RL::Resources::Result::Success && bytesRead > 0) {
			buf.resize(bytesRead);
			auto findNum = [&](const char* key) -> int64_t {
				size_t p = buf.find(key);
				if (p == std::string::npos) return -1;
				p = buf.find(':', p);
				if (p == std::string::npos) return -1;
				++p;
				while (p < buf.size() && (buf[p] == ' ' || buf[p] == '\t')) ++p;
				return strtoll(buf.c_str() + p, nullptr, 10);
			};
			int64_t dur = findNum("\"zone_duration_minutes\"");
			if (dur >= 1 && dur <= 1440) {
				g_eng.slotDurationMinutes = static_cast<int>(dur);
			}
			int64_t brk = findNum("\"break_duration_minutes\"");
			if (brk >= 0 && brk <= 1440) {
				g_eng.breakDurationMinutes = static_cast<int>(brk);
			}
			size_t stp = buf.find("\"start_time_utc\"");
			if (stp != std::string::npos) {
				stp = buf.find(':', stp);
				if (stp != std::string::npos) {
					size_t q1 = buf.find('"', stp + 1);
					size_t q2 = (q1 != std::string::npos) ? buf.find('"', q1 + 1) : std::string::npos;
					if (q1 != std::string::npos && q2 != std::string::npos && q2 > q1 + 1) {
						std::string tsStr = buf.substr(q1 + 1, q2 - q1 - 1);
						int64_t parsedStart = 0;
						if (ParseUtcDateTime(tsStr.c_str(), &parsedStart)) {
							g_eng.startTimeUtc = parsedStart;
						}
					}
				}
			}
			size_t sp = buf.find("\"seed\"");
			if (sp != std::string::npos) {
				sp = buf.find(':', sp);
				if (sp != std::string::npos) {
					++sp;
					while (sp < buf.size() && (buf[sp] == ' ' || buf[sp] == '\t')) ++sp;
					g_eng.jsonSeed = strtoull(buf.c_str() + sp, nullptr, 10);
				}
			}
			char msg[320];
			std::snprintf(msg, sizeof(msg),
				"TZ Manager: parsed desecratedzones.json (%u bytes) -> start=%lld, dur=%dm, break=%dm, seed=%llu",
				bytesRead,
				static_cast<long long>(g_eng.startTimeUtc),
				g_eng.slotDurationMinutes,
				g_eng.breakDurationMinutes,
				static_cast<unsigned long long>(g_eng.jsonSeed));
			D2RL::LogInfo(g_eng.ctx, msg);
		}
	}
	g_eng.resources->closeGameFile(g_eng.ctx, fh);
}

// Locate D2R's Terror Zone routines and install MutationService::stageFunctionWrap on GameDesecrateZone
inline bool InitEngineHooks(const D2RL::PluginContext* ctx,
                            const D2RL::MutationService* mutations,
                            const D2RL::ResourceService* resources) {
	g_eng.ctx = ctx;
	g_eng.mutations = mutations;
	g_eng.resources = resources;

	ReadDesecratedZonesJson();

	HMODULE exe = GetModuleHandleW(nullptr);
	if (!exe) {
		D2RL::LogWarn(ctx, "TZ Manager: GetModuleHandleW(nullptr) failed.");
		return false;
	}
	g_eng.gameBase = reinterpret_cast<uintptr_t>(exe);

	const uint8_t* textFrom = nullptr;
	size_t textSize = 0;
	if (!GetGameTextSection(g_eng.gameBase, &textFrom, &textSize)) {
		D2RL::LogWarn(ctx, "TZ Manager: could not read D2R.exe .text section.");
		return false;
	}

	const uint8_t* hits[2] = {};
	if (FindPattern(textFrom, textSize, kPatConfigNow, hits) == 1) {
		const uint8_t* cfgGet = TargetOfRel32(hits[0] + kConfigNowGetOff);
		Pattern pCfg = ParsePattern(kPatConfigGet);
		if (cfgGet >= textFrom && cfgGet + pCfg.size <= textFrom + textSize && MatchesPattern(cfgGet, pCfg)) {
			g_eng.configGet = reinterpret_cast<ConfigGetFn>(const_cast<uint8_t*>(cfgGet));
			char msg[192];
			std::snprintf(msg, sizeof(msg), "TZ Manager: found ConfigGet at +0x%llX",
				static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(cfgGet) - g_eng.gameBase));
			D2RL::LogInfo(ctx, msg);
		}
	}

	if (FindPattern(textFrom, textSize, kPatGameDesecrateZone, hits) == 1) {
		g_eng.gdzRva = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(hits[0]) - g_eng.gameBase);
		char msg[160];
		std::snprintf(msg, sizeof(msg), "TZ Manager: found GameDesecrateZone at +0x%llX",
			static_cast<unsigned long long>(g_eng.gdzRva));
		D2RL::LogInfo(ctx, msg);
	} else {
		D2RL::LogWarn(ctx, "TZ Manager: GameDesecrateZone pattern not found on this D2R build; running in UI-only mode.");
		return false;
	}

	RefreshZonesFromLiveConfig();

	// Install MutationService::stageFunctionWrap on GameDesecrateZone
	if (!mutations || !D2RL::HasMutationServiceField(mutations, D2RL::MutationServiceGetFunctionWrapNextFieldEnd)) {
		D2RL::LogWarn(ctx, "TZ Manager: MutationService function wrap API unavailable.");
		return false;
	}

	D2RL::Mutations::TransactionHandle tx = D2RL::Mutations::InvalidTransactionHandle;
	if (mutations->beginTransaction(ctx, &tx) != D2RL::Mutations::Result::Success) {
		D2RL::LogWarn(ctx, "TZ Manager: beginTransaction failed.");
		return false;
	}

	D2RL::Mutations::FunctionWrapRequest req{};
	req.structSize       = D2RL::Mutations::FunctionWrapRequestSize;
	req.flags            = 0;
	req.priority         = 100;
	req.functionRva      = g_eng.gdzRva;
	req.expectedRevision = 0;
	req.wrapper          = reinterpret_cast<void*>(&WrappedGameDesecrateZone);

	D2RL::Mutations::OperationHandle op = D2RL::Mutations::InvalidOperationHandle;
	if (mutations->stageFunctionWrap(ctx, tx, &req, &op) != D2RL::Mutations::Result::Success) {
		mutations->cancelTransaction(ctx, tx);
		D2RL::LogWarn(ctx, "TZ Manager: stageFunctionWrap failed.");
		return false;
	}

	D2RL::Mutations::CommitResult cr{};
	cr.structSize = D2RL::Mutations::CommitResultSize;
	if (mutations->commit(ctx, tx, &cr) != D2RL::Mutations::Result::Success) {
		char emsg[256];
		std::snprintf(emsg, sizeof(emsg),
			"TZ Manager: commitTransaction failed (reason=%u, owner='%s').",
			static_cast<unsigned>(cr.failureReason), cr.ownerPluginId);
		D2RL::LogWarn(ctx, emsg);
		return false;
	}

	void* nextFn = nullptr;
	if (mutations->getFunctionWrapNext(ctx, tx, op, &nextFn) != D2RL::Mutations::Result::Success || !nextFn) {
		D2RL::LogWarn(ctx, "TZ Manager: getFunctionWrapNext failed; reverting transaction.");
		if (D2RL::HasMutationServiceField(mutations, D2RL::MutationServiceRevertTransactionFieldEnd) &&
		    mutations->revertTransaction) {
			mutations->revertTransaction(ctx, tx);
		}
		return false;
	}

	g_eng.origGdz = reinterpret_cast<GameDesecrateFn>(nextFn);
	g_eng.wrapTx  = tx;
	g_eng.hookInstalled.store(true, std::memory_order_release);
	D2RL::LogInfo(ctx, "TZ Manager: successfully wrapped GameDesecrateZone via MutationService.");
	return true;
}

inline void Shutdown(const D2RL::PluginContext* ctx) noexcept {
	g_eng.stopping.store(true, std::memory_order_release);
	if (ctx && g_eng.mutations && g_eng.wrapTx != D2RL::Mutations::InvalidTransactionHandle) {
		if (D2RL::HasMutationServiceField(g_eng.mutations, D2RL::MutationServiceRevertTransactionFieldEnd) &&
		    g_eng.mutations->revertTransaction) {
			g_eng.mutations->revertTransaction(ctx, g_eng.wrapTx);
		}
		g_eng.wrapTx = D2RL::Mutations::InvalidTransactionHandle;
	}
	g_eng.hookInstalled.store(false, std::memory_order_release);
	g_eng.ctx       = nullptr;
	g_eng.mutations = nullptr;
	g_eng.resources = nullptr;
}

// Fallback default zone list in exact retail D2R 3.x desecratedzones.json file order
inline void EnsureFallbackZones() {
	if (!g_eng.zones.empty()) return;
	static constexpr const char* kDefaults[] = {
		"Act1-BurialGrounds", "Act1-Catacombs", "Act1-ColdPlains", "Act1-DarkWood",
		"Act1-BloodMoor", "Act1-Jail", "Act1-MooMooFarm", "Act1-Tristram",
		"Act1-Tower", "Act1-Monastery",
		"Act2-Sewers", "Act2-RockyWaste", "Act2-DryHills", "Act2-FarOasis",
		"Act2-LostCity", "Act2-TalRashas", "Act2-ArcaneSanctuary",
		"Act3-SpiderForest", "Act3-GreatMarsh", "Act3-FlayerJungle",
		"Act3-Kurast", "Act3-Travincal", "Act3-DuranceOfHate",
		"Act4_OuterSteppes", "Act4-RiverOfFlame", "Act4-ChaosSanctuary",
		"Act5-BloodyFoothils", "Act5-ArreatPlateau", "Act5-CrystallinePassage",
		"Act5-Halls", "Act5-GlacialTrail", "Act5-AncientsWay",
		"Act5-FrozenTundra", "Act5-WorldstoneKeep"
	};
	for (int i = 0; i < static_cast<int>(sizeof(kDefaults) / sizeof(kDefaults[0])); ++i) {
		ZoneEntry e{};
		e.index = i;
		e.id = kDefaults[i];
		e.displayName = PrettifyZoneId(kDefaults[i], &e.act);
		g_eng.zones.push_back(std::move(e));
	}
}

} // namespace TzEngine
