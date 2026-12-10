#pragma once
// Small helpers used by src/main.cpp: bono::Trim/Lower, bono::Log + bono::Logf, bono::Ini (key=value, ';' comments,
// repeated keys allowed for GetAll).
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <format>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace bono
{
	inline std::string Trim(std::string_view s)
	{
		std::size_t b = 0, e = s.size();
		while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
		while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
		return std::string(s.substr(b, e - b));
	}

	inline std::string Lower(std::string_view s)
	{
		std::string o(s);
		std::transform(o.begin(), o.end(), o.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return o;
	}

	class Log
	{
	public:
		static Log& Get()
		{
			static Log l;
			return l;
		}
		void Init(const std::string& a_path, bool a_enabled, int a_maxLines)
		{
			std::lock_guard g(_m);
			_enabled  = a_enabled;
			_max      = a_maxLines > 0 ? a_maxLines : 2000;
			_lines    = 0;
			if (_enabled) {
				_f.open(a_path, std::ios::out | std::ios::trunc);
				if (!_f.is_open()) _enabled = false;
			}
		}
		void Write(const std::string& a_line)
		{
			std::lock_guard g(_m);
			if (!_enabled || _lines >= _max) return;
			_f << a_line << '\n';
			_f.flush();
			++_lines;
		}

	private:
		std::mutex    _m;
		std::ofstream _f;
		bool          _enabled{ false };
		int           _max{ 2000 };
		int           _lines{ 0 };
	};

	template <class... Args>
	void Logf(std::format_string<Args...> a_fmt, Args&&... a_args)
	{
		Log::Get().Write(std::format(a_fmt, std::forward<Args>(a_args)...));
	}

	class Ini
	{
	public:
		bool Load(const std::string& a_path)
		{
			std::ifstream f(a_path);
			if (!f.is_open()) return false;
			std::string line;
			bool        first = true;
			while (std::getline(f, line)) {
				if (first && line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF) line.erase(0, 3);  // UTF-8 BOM
				first = false;
				auto sc = line.find(';');
				if (sc != std::string::npos) line.erase(sc);
				auto eq = line.find('=');
				if (eq == std::string::npos) continue;
				auto key = Lower(Trim(std::string_view(line).substr(0, eq)));
				auto val = Trim(std::string_view(line).substr(eq + 1));
				if (key.empty()) continue;
				_v[key].push_back(val);
			}
			return true;
		}
		std::string GetString(const std::string& k, const std::string& def) const
		{
			auto it = _v.find(Lower(k));
			return it == _v.end() || it->second.empty() ? def : it->second.back();
		}
		int GetInt(const std::string& k, int def) const
		{
			auto s = GetString(k, "");
			if (s.empty()) return def;
			return static_cast<int>(std::strtol(s.c_str(), nullptr, 0));
		}
		bool GetBool(const std::string& k, bool def) const
		{
			auto s = Lower(GetString(k, ""));
			if (s.empty()) return def;
			return s == "1" || s == "true" || s == "yes" || s == "on";
		}
		std::vector<std::string> GetAll(const std::string& k) const
		{
			auto it = _v.find(Lower(k));
			return it == _v.end() ? std::vector<std::string>{} : it->second;
		}

	private:
		std::unordered_map<std::string, std::vector<std::string>> _v;
	};
}
