#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace SeedMgr {

inline constexpr uint32_t kD2sMagic       = 0xAA55AA55U;
inline constexpr size_t   kD2sChecksumOff = 0x0C;
inline constexpr size_t   kD2sStatusOffV105 = 0x14;
inline constexpr size_t   kD2sStatusOffOld  = 0x24;
inline constexpr size_t   kD2sProgOffV105   = 0x15;
inline constexpr size_t   kD2sProgOffOld    = 0x25;
inline constexpr size_t   kD2sDiffOffV105   = 0x98;
inline constexpr size_t   kD2sDiffOffOld    = 0xA8;
inline constexpr size_t   kD2sSeedOffV105   = 0x9B;
inline constexpr size_t   kD2sSeedOffOld    = 0xAB;
inline constexpr size_t   kMaxRecentSeeds = 10;

struct FavoriteSeed {
	uint32_t    seed = 0;
	std::string title;
	std::string difficulty;
};

struct RecentSeed {
	uint32_t    seed = 0;
	std::string lastChar;
	std::string difficulty;
	int64_t     timestamp = 0;
};

struct CharacterInfo {
	std::string  name;
	std::wstring d2sPath;
	uint32_t     seed       = 0;
	std::string  difficulty = "Normal";
	uint64_t     lastWrite  = 0;
};

inline std::string FormatSeedHex(uint32_t seed) {
	char buf[16] {};
	std::snprintf(buf, sizeof(buf), "0x%08X", seed);
	return std::string(buf);
}

inline std::wstring Utf8ToWide(const std::string& s) {
	if (s.empty()) return {};
	int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
	std::wstring out(static_cast<size_t>(len), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), len);
	return out;
}

inline std::string WideToUtf8(const std::wstring& s) {
	if (s.empty()) return {};
	int len = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
	std::string out(static_cast<size_t>(len), '\0');
	WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), len, nullptr, nullptr);
	return out;
}

inline std::wstring GetSavedGamesDir() {
	PWSTR known = nullptr;
	std::wstring dir;
	if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_SavedGames, 0, nullptr, &known)) && known != nullptr) {
		dir = known;
		CoTaskMemFree(known);
		dir += L"\\Diablo II Resurrected";
	}
	return dir;
}

inline std::wstring GetDataDir() {
	wchar_t exePath[MAX_PATH] {};
	DWORD n = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
	std::wstring dir(exePath, n);
	auto pos = dir.find_last_of(L"\\/");
	if (pos != std::wstring::npos) {
		dir.resize(pos);
	}
	dir += L"\\d2rloader\\data";
	CreateDirectoryW(dir.c_str(), nullptr);
	return dir;
}

inline std::wstring GetLibraryJsonPath() {
	return GetDataDir() + L"\\map-seeds.json";
}

inline std::wstring GetD2RLoaderTomlPath() {
	wchar_t exePath[MAX_PATH] {};
	DWORD n = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
	std::wstring dir(exePath, n);
	auto pos = dir.find_last_of(L"\\/");
	if (pos != std::wstring::npos) {
		dir.resize(pos);
	}
	return dir + L"\\d2rloader\\config\\d2rloader.toml";
}

inline uint32_t ComputeD2sChecksum(const std::vector<uint8_t>& data) {
	uint32_t chk = 0;
	for (size_t i = 0; i < data.size(); ++i) {
		uint8_t b = (i >= kD2sChecksumOff && i < kD2sChecksumOff + 4) ? 0 : data[i];
		uint32_t carry = (chk >> 31) & 1U;
		chk = ((chk << 1) + b + carry);
	}
	return chk;
}

inline size_t GetSeedOffsetForVersion(uint32_t version) {
	// D2R 3.4+ (v105) stores map_seed at 0x9B; older D2R (v96-99) used 0xAB.
	return (version >= 100) ? kD2sSeedOffV105 : kD2sSeedOffOld;
}

inline size_t GetDiffOffsetForVersion(uint32_t version) {
	return (version >= 100) ? kD2sDiffOffV105 : kD2sDiffOffOld;
}

inline bool ReadFileBytes(const std::wstring& path, std::vector<uint8_t>& out) {
	HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (h == INVALID_HANDLE_VALUE) return false;
	LARGE_INTEGER sz {};
	if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 16 * 1024 * 1024) {
		CloseHandle(h);
		return false;
	}
	out.resize(static_cast<size_t>(sz.QuadPart));
	DWORD read = 0;
	BOOL ok = ReadFile(h, out.data(), static_cast<DWORD>(out.size()), &read, nullptr);
	CloseHandle(h);
	return ok && read == out.size();
}

inline bool ReadTomlBoolFromSection(const char* section, const char* key, bool defaultVal = false, bool* foundOut = nullptr) {
	if (foundOut) *foundOut = false;
	if (section == nullptr || section[0] == '\0' || key == nullptr || key[0] == '\0') return defaultVal;
	std::vector<uint8_t> bytes;
	if (!ReadFileBytes(GetD2RLoaderTomlPath(), bytes)) return defaultVal;
	std::string text(bytes.begin(), bytes.end());
	size_t pos = 0;
	bool inTargetSection = false;
	const size_t keyLen = std::strlen(key);
	while (pos < text.size()) {
		size_t nl = text.find('\n', pos);
		if (nl == std::string::npos) nl = text.size();
		std::string line = text.substr(pos, nl - pos);
		pos = (nl < text.size()) ? (nl + 1) : text.size();

		size_t s = 0;
		while (s < line.size() && (line[s] == ' ' || line[s] == '\t' || line[s] == '\r')) ++s;
		size_t e = line.size();
		while (e > s && (line[e - 1] == ' ' || line[e - 1] == '\t' || line[e - 1] == '\r')) --e;
		if (s >= e || line[s] == '#') continue;

		if (line[s] == '[') {
			std::string sec = line.substr(s, e - s);
			inTargetSection = (sec == section);
			continue;
		}
		if (!inTargetSection) continue;
		size_t eq = line.find('=', s);
		if (eq == std::string::npos || eq >= e) continue;

		size_t ke = eq;
		while (ke > s && (line[ke - 1] == ' ' || line[ke - 1] == '\t')) --ke;
		if (ke - s == keyLen && line.compare(s, keyLen, key) == 0) {
			size_t vs = eq + 1;
			while (vs < e && (line[vs] == ' ' || line[vs] == '\t')) ++vs;
			if (foundOut) *foundOut = true;
			return line.compare(vs, 4, "true") == 0;
		}
	}
	return defaultVal;
}

inline bool ReadD2RLoaderBoolFromToml(const char* key, bool defaultVal = false) {
	return ReadTomlBoolFromSection("[d2rloader]", key, defaultVal);
}

inline bool ReadAlwaysGenerateNewMapsFromToml(bool defaultVal = false) {
	return ReadD2RLoaderBoolFromToml("always_generate_new_maps", defaultVal);
}

inline bool ReadKeepMapsPerDifficultyFromToml(bool defaultVal = false) {
	return ReadD2RLoaderBoolFromToml("keep_maps_per_difficulty", defaultVal);
}

inline bool WriteFileBytesAtomic(const std::wstring& path, const std::vector<uint8_t>& data) {
	std::wstring tmp = path + L".tmp";
	HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (h == INVALID_HANDLE_VALUE) return false;
	DWORD written = 0;
	BOOL ok = WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &written, nullptr);
	FlushFileBuffers(h);
	CloseHandle(h);
	if (!ok || written != data.size()) {
		DeleteFileW(tmp.c_str());
		return false;
	}
	return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

inline bool ReadD2sSeedAndDifficulty(const std::wstring& d2sPath, uint32_t& outSeed, std::string& outDiff) {
	std::vector<uint8_t> data;
	if (!ReadFileBytes(d2sPath, data) || data.size() < 0xB0) return false;
	uint32_t magic = 0, version = 0;
	std::memcpy(&magic, data.data() + 0, 4);
	std::memcpy(&version, data.data() + 4, 4);
	if (magic != kD2sMagic) return false;
	const size_t seedOff = GetSeedOffsetForVersion(version);
	const size_t diffOff = GetDiffOffsetForVersion(version);
	if (seedOff + 4 > data.size() || diffOff + 3 > data.size()) return false;
	std::memcpy(&outSeed, data.data() + seedOff, 4);

	if ((data[diffOff + 2] & 0x80) != 0)      outDiff = "Hell";
	else if ((data[diffOff + 1] & 0x80) != 0) outDiff = "NM";
	else                                      outDiff = "Normal";
	return true;
}

inline int DifficultyStringToIndex(const std::string& diff) {
	if (diff == "Normal") return 0;
	if (diff == "NM" || diff == "Nightmare") return 1;
	if (diff == "Hell") return 2;
	return -1;
}

inline const char* DifficultyIndexToString(int idx) {
	if (idx == 2) return "Hell";
	if (idx == 1) return "NM";
	return "Normal";
}

inline bool HasUnlockedDifficulty(const std::vector<uint8_t>& data, uint32_t version, int targetIdx) {
	if (targetIdx <= 0) return true;
	const size_t statusOff = (version >= 100) ? kD2sStatusOffV105 : kD2sStatusOffOld;
	const size_t progOff   = (version >= 100) ? kD2sProgOffV105   : kD2sProgOffOld;
	if (statusOff >= data.size() || progOff >= data.size()) return false;
	const bool expansion = (data[statusOff] & 0x20) != 0;
	const uint8_t actsPerDiff = expansion ? 5 : 4;
	return data[progOff] >= static_cast<uint8_t>(targetIdx * actsPerDiff);
}

inline bool WriteD2sSeed(
	const std::wstring& d2sPath,
	uint32_t newSeed,
	const std::string& targetDifficulty = {},
	std::string* outActualDifficulty = nullptr,
	bool* outDiffChanged = nullptr) {
	std::vector<uint8_t> data;
	if (!ReadFileBytes(d2sPath, data) || data.size() < 0xB0) return false;
	uint32_t magic = 0, version = 0;
	std::memcpy(&magic, data.data() + 0, 4);
	std::memcpy(&version, data.data() + 4, 4);
	if (magic != kD2sMagic) return false;
	const size_t off     = GetSeedOffsetForVersion(version);
	const size_t diffOff = GetDiffOffsetForVersion(version);
	if (off + 4 > data.size() || diffOff + 3 > data.size()) return false;

	// One-time safety backup before first modification
	std::wstring bak = d2sPath + L".seedbak";
	if (GetFileAttributesW(bak.c_str()) == INVALID_FILE_ATTRIBUTES) {
		CopyFileW(d2sPath.c_str(), bak.c_str(), TRUE);
	}

	int curIdx = 0;
	if ((data[diffOff + 2] & 0x80) != 0)      curIdx = 2;
	else if ((data[diffOff + 1] & 0x80) != 0) curIdx = 1;

	int finalIdx = curIdx;
	bool diffChanged = false;
	const int targetIdx = DifficultyStringToIndex(targetDifficulty);
	if (targetIdx >= 0 && targetIdx != curIdx && HasUnlockedDifficulty(data, version, targetIdx)) {
		// Switch last-played difficulty to target (Act 1) so D2R keeps the patched map seed instead of re-rolling on difficulty change.
		data[diffOff + 0] = 0x00;
		data[diffOff + 1] = 0x00;
		data[diffOff + 2] = 0x00;
		data[diffOff + static_cast<size_t>(targetIdx)] = 0x80;
		finalIdx = targetIdx;
		diffChanged = true;
	}

	std::memcpy(data.data() + off, &newSeed, 4);
	uint32_t chk = ComputeD2sChecksum(data);
	std::memcpy(data.data() + kD2sChecksumOff, &chk, 4);
	if (!WriteFileBytesAtomic(d2sPath, data)) return false;

	if (outActualDifficulty != nullptr) *outActualDifficulty = DifficultyIndexToString(finalIdx);
	if (outDiffChanged != nullptr)      *outDiffChanged      = diffChanged;
	return true;
}

// Clear stale .map/.ma0..3 files when switching to a different seed so old fog-of-war doesn't overlap.
inline void ClearCharacterMapCache(const std::string& charName) {
	if (charName.empty()) return;
	std::wstring sg = GetSavedGamesDir();
	if (sg.empty()) return;
	std::wstring base = sg + L"\\" + Utf8ToWide(charName);
	static constexpr const wchar_t* kExts[] = { L".map", L".ma0", L".ma1", L".ma2", L".ma3" };
	for (const wchar_t* ext : kExts) {
		DeleteFileW((base + ext).c_str());
	}
}

inline std::vector<CharacterInfo> ScanOfflineCharacters() {
	std::vector<CharacterInfo> list;
	std::wstring sg = GetSavedGamesDir();
	if (sg.empty()) return list;

	WIN32_FIND_DATAW fd {};
	std::wstring pattern = sg + L"\\*.d2s";
	HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE) return list;

	do {
		if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) continue;
		std::wstring fname = fd.cFileName;
		if (fname.size() <= 4) continue;
		std::wstring full = sg + L"\\" + fname;
		uint32_t seed = 0;
		std::string diff;
		if (!ReadD2sSeedAndDifficulty(full, seed, diff)) continue;

		CharacterInfo info;
		info.name       = WideToUtf8(fname.substr(0, fname.size() - 4));
		info.d2sPath    = full;
		info.seed       = seed;
		info.difficulty = diff;
		info.lastWrite  = (static_cast<uint64_t>(fd.ftLastWriteTime.dwHighDateTime) << 32) | fd.ftLastWriteTime.dwLowDateTime;
		list.push_back(std::move(info));
	} while (FindNextFileW(h, &fd));
	FindClose(h);

	std::sort(list.begin(), list.end(), [](const CharacterInfo& a, const CharacterInfo& b) {
		return a.lastWrite > b.lastWrite;
	});
	return list;
}

inline uint32_t GenerateRandomSeed() {
	static std::mt19937 rng { static_cast<uint32_t>(GetTickCount64() ^ (GetCurrentProcessId() * 2654435761U)) };
	uint32_t s = 0;
	while (s == 0) {
		s = rng();
	}
	return s;
}

class SeedLibrary {
public:
	size_t                    maxRecent = kMaxRecentSeeds;
	std::vector<FavoriteSeed> favorites;
	std::vector<RecentSeed>   recent;

	static std::string EscapeJson(const std::string& s) {
		std::string out;
		out.reserve(s.size() + 4);
		for (char c : s) {
			if (c == '"') out += "\\\"";
			else if (c == '\\') out += "\\\\";
			else if (c == '\n') out += "\\n";
			else if (c == '\r') continue;
			else if (static_cast<unsigned char>(c) >= 0x20) out.push_back(c);
		}
		return out;
	}

	void Save() const {
		std::ostringstream os;
		os << "{\n  \"favorites\": [\n";
		for (size_t i = 0; i < favorites.size(); ++i) {
			os << "    {\"seed\": " << favorites[i].seed
			   << ", \"title\": \"" << EscapeJson(favorites[i].title) << "\""
			   << ", \"difficulty\": \"" << EscapeJson(favorites[i].difficulty) << "\"}"
			   << (i + 1 < favorites.size() ? "," : "") << "\n";
		}
		os << "  ],\n  \"recent\": [\n";
		for (size_t i = 0; i < recent.size(); ++i) {
			os << "    {\"seed\": " << recent[i].seed
			   << ", \"lastChar\": \"" << EscapeJson(recent[i].lastChar) << "\""
			   << ", \"difficulty\": \"" << EscapeJson(recent[i].difficulty) << "\""
			   << ", \"timestamp\": " << recent[i].timestamp << "}"
			   << (i + 1 < recent.size() ? "," : "") << "\n";
		}
		os << "  ]\n}\n";
		std::string text = os.str();
		std::vector<uint8_t> bytes(text.begin(), text.end());
		WriteFileBytesAtomic(GetLibraryJsonPath(), bytes);
	}

	void Load() {
		favorites.clear();
		recent.clear();
		std::vector<uint8_t> bytes;
		if (!ReadFileBytes(GetLibraryJsonPath(), bytes)) return;
		std::string text(bytes.begin(), bytes.end());

		auto parseStringField = [](const std::string& obj, const char* key) -> std::string {
			std::string pat = std::string("\"") + key + "\"";
			auto k = obj.find(pat);
			if (k == std::string::npos) return {};
			auto q1 = obj.find('"', k + pat.size());
			if (q1 == std::string::npos) return {};
			std::string res;
			for (size_t i = q1 + 1; i < obj.size(); ++i) {
				if (obj[i] == '\\' && i + 1 < obj.size()) {
					res.push_back(obj[++i]);
				} else if (obj[i] == '"') {
					break;
				} else {
					res.push_back(obj[i]);
				}
			}
			return res;
		};

		auto parseU32Field = [](const std::string& obj, const char* key, uint32_t& val) -> bool {
			std::string pat = std::string("\"") + key + "\"";
			auto k = obj.find(pat);
			if (k == std::string::npos) return false;
			auto colon = obj.find(':', k + pat.size());
			if (colon == std::string::npos) return false;
			char* endPtr = nullptr;
			unsigned long v = std::strtoul(obj.c_str() + colon + 1, &endPtr, 10);
			if (endPtr == obj.c_str() + colon + 1) return false;
			val = static_cast<uint32_t>(v);
			return true;
		};

		auto parseI64Field = [](const std::string& obj, const char* key, int64_t& val) -> bool {
			std::string pat = std::string("\"") + key + "\"";
			auto k = obj.find(pat);
			if (k == std::string::npos) return false;
			auto colon = obj.find(':', k + pat.size());
			if (colon == std::string::npos) return false;
			char* endPtr = nullptr;
			long long v = std::strtoll(obj.c_str() + colon + 1, &endPtr, 10);
			if (endPtr == obj.c_str() + colon + 1) return false;
			val = static_cast<int64_t>(v);
			return true;
		};

		auto parseArray = [&](const char* arrKey, bool isFav) {
			std::string pat = std::string("\"") + arrKey + "\"";
			auto k = text.find(pat);
			if (k == std::string::npos) return;
			auto lb = text.find('[', k);
			auto rb = text.find(']', lb);
			if (lb == std::string::npos || rb == std::string::npos) return;
			size_t pos = lb + 1;
			while (pos < rb) {
				auto ob = text.find('{', pos);
				if (ob == std::string::npos || ob >= rb) break;
				auto cb = text.find('}', ob);
				if (cb == std::string::npos || cb > rb) break;
				std::string obj = text.substr(ob, cb - ob + 1);
				uint32_t s = 0;
				if (parseU32Field(obj, "seed", s) && s != 0) {
					std::string diff = parseStringField(obj, "difficulty");
					if (isFav) {
						favorites.push_back({ s, parseStringField(obj, "title"), diff });
					} else {
						int64_t ts = 0;
						parseI64Field(obj, "timestamp", ts);
						recent.push_back({ s, parseStringField(obj, "lastChar"), diff, ts });
					}
				}
				pos = cb + 1;
			}
		};

		parseArray("favorites", true);
		parseArray("recent", false);
		if (recent.size() > maxRecent) {
			recent.resize(maxRecent);
		}
	}

	const FavoriteSeed* FindFavorite(uint32_t seed) const {
		for (const auto& f : favorites) {
			if (f.seed == seed) return &f;
		}
		return nullptr;
	}

	void UpsertFavorite(uint32_t seed, const std::string& title, const std::string& difficulty) {
		if (seed == 0) return;
		std::string clean = title.empty() ? ("Seed " + FormatSeedHex(seed)) : title;
		for (auto& f : favorites) {
			if (f.seed == seed) {
				f.title = clean;
				if (!difficulty.empty()) f.difficulty = difficulty;
				Save();
				return;
			}
		}
		favorites.insert(favorites.begin(), { seed, clean, difficulty });
		Save();
	}

	void RemoveFavorite(uint32_t seed) {
		favorites.erase(
			std::remove_if(favorites.begin(), favorites.end(), [seed](const FavoriteSeed& f) { return f.seed == seed; }),
			favorites.end());
		Save();
	}

	void RecordRecent(uint32_t seed, const std::string& charName, const std::string& difficulty) {
		if (seed == 0) return;
		recent.erase(
			std::remove_if(recent.begin(), recent.end(), [seed](const RecentSeed& r) { return r.seed == seed; }),
			recent.end());
		recent.insert(recent.begin(), { seed, charName, difficulty, static_cast<int64_t>(std::time(nullptr)) });
		if (recent.size() > maxRecent) {
			recent.resize(maxRecent);
		}
		Save();
	}
};

} // namespace SeedMgr
