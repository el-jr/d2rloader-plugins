#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

namespace StashTabStorage {

// Map: modeKey ("sc_exp", "hc_exp", "sc_classic", "hc_classic") -> (1-based pageNumber -> customName)
using ModeMap = std::map<std::string, std::map<int, std::string>>;

inline std::string trimUtf8(const std::string& in) {
	size_t start = 0;
	while (start < in.size() && std::isspace(static_cast<unsigned char>(in[start]))) ++start;
	size_t end = in.size();
	while (end > start && std::isspace(static_cast<unsigned char>(in[end - 1]))) --end;
	return in.substr(start, end - start);
}

inline std::string resolveConfigPath(HMODULE dllModule) {
	char pathBuf[MAX_PATH] = {};
	DWORD len = GetModuleFileNameA(dllModule, pathBuf, MAX_PATH);
	if (len == 0 || len >= MAX_PATH) {
		return "d2rloader\\config\\d2rl-stash-dropdown.json";
	}
	std::string p(pathBuf, len);
	// Expect ...\\d2rloader\\plugins\\d2rl-stash-dropdown.dll -> go up 2 levels to ...\\d2rloader
	size_t slash1 = p.find_last_of("\\/");
	if (slash1 == std::string::npos) return "d2rloader\\config\\d2rl-stash-dropdown.json";
	std::string pluginsDir = p.substr(0, slash1);
	size_t slash2 = pluginsDir.find_last_of("\\/");
	if (slash2 == std::string::npos) return pluginsDir + "\\d2rl-stash-dropdown.json";
	std::string d2rloaderDir = pluginsDir.substr(0, slash2);
	std::string configDir = d2rloaderDir + "\\config";
	CreateDirectoryA(configDir.c_str(), nullptr);
	return configDir + "\\d2rl-stash-dropdown.json";
}

inline std::string resolveD2RLoaderTomlPath(HMODULE dllModule) {
	char pathBuf[MAX_PATH] = {};
	DWORD len = GetModuleFileNameA(dllModule, pathBuf, MAX_PATH);
	if (len == 0 || len >= MAX_PATH) {
		return "d2rloader\\config\\d2rloader.toml";
	}
	std::string p(pathBuf, len);
	size_t slash1 = p.find_last_of("\\/");
	if (slash1 == std::string::npos) return "d2rloader\\config\\d2rloader.toml";
	std::string pluginsDir = p.substr(0, slash1);
	size_t slash2 = pluginsDir.find_last_of("\\/");
	if (slash2 == std::string::npos) return "d2rloader\\config\\d2rloader.toml";
	return pluginsDir.substr(0, slash2) + "\\config\\d2rloader.toml";
}

inline std::string escapeJson(const std::string& s) {
	std::string out;
	out.reserve(s.size() + 8);
	for (unsigned char c : s) {
		switch (c) {
		case '"':  out += "\\\""; break;
		case '\\': out += "\\\\"; break;
		case '\b': out += "\\b"; break;
		case '\f': out += "\\f"; break;
		case '\n': out += "\\n"; break;
		case '\r': out += "\\r"; break;
		case '\t': out += "\\t"; break;
		default:
			if (c < 0x20) {
				char buf[8];
				std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
				out += buf;
			} else {
				out.push_back(static_cast<char>(c));
			}
			break;
		}
	}
	return out;
}

namespace detail {

inline void skipWs(const std::string& s, size_t& i) {
	while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
}

inline bool parseString(const std::string& s, size_t& i, std::string& out) {
	skipWs(s, i);
	if (i >= s.size() || s[i] != '"') return false;
	++i;
	out.clear();
	while (i < s.size()) {
		char c = s[i++];
		if (c == '"') return true;
		if (c == '\\') {
			if (i >= s.size()) return false;
			char esc = s[i++];
			switch (esc) {
			case '"':  out.push_back('"'); break;
			case '\\': out.push_back('\\'); break;
			case '/':  out.push_back('/'); break;
			case 'b':  out.push_back('\b'); break;
			case 'f':  out.push_back('\f'); break;
			case 'n':  out.push_back('\n'); break;
			case 'r':  out.push_back('\r'); break;
			case 't':  out.push_back('\t'); break;
			case 'u':
				if (i + 4 <= s.size()) {
					unsigned code = 0;
					for (int k = 0; k < 4; ++k) {
						char h = s[i++];
						code <<= 4;
						if (h >= '0' && h <= '9') code |= static_cast<unsigned>(h - '0');
						else if (h >= 'a' && h <= 'f') code |= static_cast<unsigned>(h - 'a' + 10);
						else if (h >= 'A' && h <= 'F') code |= static_cast<unsigned>(h - 'A' + 10);
					}
					if (code < 0x80) {
						out.push_back(static_cast<char>(code));
					} else if (code < 0x800) {
						out.push_back(static_cast<char>(0xC0 | (code >> 6)));
						out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
					} else {
						out.push_back(static_cast<char>(0xE0 | (code >> 12)));
						out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
						out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
					}
				}
				break;
			default: out.push_back(esc); break;
			}
		} else {
			out.push_back(c);
		}
	}
	return false;
}

} // namespace detail

inline bool load(const std::string& filePath, ModeMap& out) {
	out.clear();
	std::ifstream f(filePath, std::ios::binary);
	if (!f.is_open()) return false;
	std::ostringstream ss;
	ss << f.rdbuf();
	const std::string s = ss.str();

	size_t i = 0;
	detail::skipWs(s, i);
	if (i >= s.size() || s[i] != '{') return false;
	++i;

	while (i < s.size()) {
		detail::skipWs(s, i);
		if (i < s.size() && s[i] == '}') break;
		std::string modeKey;
		if (!detail::parseString(s, i, modeKey)) break;
		detail::skipWs(s, i);
		if (i >= s.size() || s[i] != ':') break;
		++i;
		detail::skipWs(s, i);
		if (i >= s.size() || s[i] != '{') break;
		++i;

		auto& pageMap = out[modeKey];
		while (i < s.size()) {
			detail::skipWs(s, i);
			if (i < s.size() && s[i] == '}') {
				++i;
				break;
			}
			std::string pageKey;
			if (!detail::parseString(s, i, pageKey)) break;
			detail::skipWs(s, i);
			if (i >= s.size() || s[i] != ':') break;
			++i;
			std::string nameVal;
			if (!detail::parseString(s, i, nameVal)) break;
			int pageNum = std::atoi(pageKey.c_str());
			std::string trimmed = trimUtf8(nameVal);
			if (pageNum >= 1 && !trimmed.empty()) {
				pageMap[pageNum] = trimmed;
			}
			detail::skipWs(s, i);
			if (i < s.size() && s[i] == ',') ++i;
		}
		detail::skipWs(s, i);
		if (i < s.size() && s[i] == ',') ++i;
	}
	return true;
}

inline bool save(const std::string& filePath, const ModeMap& data) {
	std::ostringstream ss;
	ss << "{\n";
	bool firstMode = true;
	for (const auto& [modeKey, pages] : data) {
		if (pages.empty()) continue;
		if (!firstMode) ss << ",\n";
		firstMode = false;
		ss << "  \"" << escapeJson(modeKey) << "\": {\n";
		bool firstPage = true;
		for (const auto& [pageNum, name] : pages) {
			if (name.empty()) continue;
			if (!firstPage) ss << ",\n";
			firstPage = false;
			ss << "    \"" << pageNum << "\": \"" << escapeJson(name) << "\"";
		}
		ss << "\n  }";
	}
	ss << "\n}\n";

	std::string tmpPath = filePath + ".tmp";
	{
		std::ofstream f(tmpPath, std::ios::binary | std::ios::trunc);
		if (!f.is_open()) return false;
		std::string text = ss.str();
		f.write(text.data(), static_cast<std::streamsize>(text.size()));
		if (!f.good()) return false;
	}
	return MoveFileExA(tmpPath.c_str(), filePath.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

// Optional fallback: read [d2rcore.stash] add_shared_tabs from d2rloader.toml
inline int readAddSharedTabsFromToml(const std::string& tomlPath) {
	std::ifstream f(tomlPath);
	if (!f.is_open()) return -1;
	std::string line;
	bool inSection = false;
	while (std::getline(f, line)) {
		std::string t = trimUtf8(line);
		if (t.empty() || t[0] == '#') continue;
		if (t[0] == '[') {
			inSection = (t.find("[d2rcore.stash]") == 0);
			continue;
		}
		if (inSection && t.rfind("add_shared_tabs", 0) == 0) {
			size_t eq = t.find('=');
			if (eq != std::string::npos) {
				std::string val = trimUtf8(t.substr(eq + 1));
				int n = std::atoi(val.c_str());
				if (n >= 0) return n;
			}
		}
	}
	return -1;
}

} // namespace StashTabStorage
