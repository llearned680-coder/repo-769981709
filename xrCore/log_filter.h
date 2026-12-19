#pragma once
// ============================================================================
//  xrCore/log_filter.h  -  console / log spam filter (header-only)
//
//  Hooked into xrLogger::SimpleMessage, so it covers EVERYTHING that reaches
//  the in-game console and the .log file: engine Msg()/Log() and Lua printf/log.
//
//  Modes:
//    drop  - message is never shown (counted, summarised at shutdown)
//    once  - the exact same message text is shown only the first time
//    keep  - message is always shown (whitelist, overrides later rules)
//
//  User rules (optional) are read from  log_filter.txt  placed next to the exe
//  (bin\log_filter.txt) or one folder above (game root). Format, one per line:
//        drop:Fallback to default bump map
//        once:Can't find texture
//        keep:Can't find sound          # lines starting with # are comments
//  User rules are evaluated BEFORE the built-in ones.
//
//  Kill switch: start the game with  -nologfilter  to get the raw log back.
//  The filter never touches the message text, it only decides show / hide.
// ============================================================================

#include <string>
#include <vector>
#include <unordered_set>
#include <mutex>
#include <cstdio>
#include <cstring>
#include <cstdlib>

namespace xr_log_filter
{
	enum class Mode { Drop, Once, Keep };

	struct Rule
	{
		std::string pattern;               // lower-case, matched as substring
		Mode mode;
		unsigned long long suppressed;     // how many lines this rule hid
		std::unordered_set<std::string> seen;  // used by Mode::Once
	};

	class Filter
	{
	public:
		static Filter& Get()
		{
			// Intentionally leaked: the logger is used until the very last
			// moment of shutdown, a destroyed mutex there would crash.
			static Filter* instance = new Filter();   // thread-safe since C++11
			return *instance;
		}

		// true  -> message must be printed
		// false -> message must be swallowed
		bool Allow(const char* msg)
		{
			if (!msg || !*msg || !enabled)
				return true;

			// our own summary line must never be filtered
			if (std::strncmp(msg, "[LogFilter]", 11) == 0)
				return true;

			std::string low = ToLower(msg);

			std::lock_guard<std::mutex> lock(guard);
			for (Rule& r : rules)
			{
				if (low.find(r.pattern) == std::string::npos)
					continue;

				switch (r.mode)
				{
				case Mode::Keep:
					return true;

				case Mode::Drop:
					++r.suppressed;
					return false;

				case Mode::Once:
					if (r.seen.find(low) != r.seen.end())
					{
						++r.suppressed;
						return false;
					}
					if (r.seen.size() >= kMaxUniquePerRule)
					{
						// memory safety cap: stop remembering, hide the rest
						++r.suppressed;
						return false;
					}
					r.seen.insert(low);
					return true;
				}
			}
			return true;
		}

		// Fills `out` with a short multi-line report. false if nothing was hidden.
		bool BuildSummary(std::string& out)
		{
			std::lock_guard<std::mutex> lock(guard);
			if (summaryPrinted)
				return false;
			unsigned long long total = 0;
			for (const Rule& r : rules)
				total += r.suppressed;
			if (!total)
				return false;
			summaryPrinted = true;

			char buf[512];
			std::snprintf(buf, sizeof(buf),
				"[LogFilter] %llu repeated/useless lines were hidden (start with -nologfilter to see them):",
				total);
			out = buf;
			for (const Rule& r : rules)
			{
				if (!r.suppressed)
					continue;
				std::snprintf(buf, sizeof(buf), "\n[LogFilter]   %-6s x%-8llu '%s'",
					r.mode == Mode::Drop ? "drop" : "once", r.suppressed, r.pattern.c_str());
				out += buf;
			}
			return true;
		}

	private:
		static constexpr size_t kMaxUniquePerRule = 4096;

		std::mutex guard;
		std::vector<Rule> rules;
		bool enabled;
		bool summaryPrinted = false;

		static std::string ToLower(const char* s)
		{
			std::string r(s);
			for (char& c : r)
				if (c >= 'A' && c <= 'Z')
					c = char(c - 'A' + 'a');
			return r;
		}

		static std::string Trim(const std::string& s)
		{
			size_t b = 0, e = s.size();
			while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
			while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
			return s.substr(b, e - b);
		}

		void Add(const std::string& pattern, Mode mode)
		{
			if (pattern.empty())
				return;
			Rule r;
			r.pattern = ToLower(pattern.c_str());
			r.mode = mode;
			r.suppressed = 0;
			rules.push_back(std::move(r));
		}

		void LoadUserFile(const std::string& path)
		{
			FILE* f = std::fopen(path.c_str(), "rb");
			if (!f)
				return;

			char line[1024];
			while (std::fgets(line, sizeof(line), f))
			{
				std::string s = Trim(line);
				if (s.empty() || s[0] == '#' || s[0] == ';')
					continue;
				size_t colon = s.find(':');
				if (colon == std::string::npos)
					continue;
				std::string key = ToLower(Trim(s.substr(0, colon)).c_str());
				std::string pat = Trim(s.substr(colon + 1));
				if (key == "drop")      Add(pat, Mode::Drop);
				else if (key == "once") Add(pat, Mode::Once);
				else if (key == "keep") Add(pat, Mode::Keep);
			}
			std::fclose(f);
		}

		static bool HasSwitch(const char* sw)
		{
#ifdef _WIN32
			const char* cmd = GetCommandLineA();
#else
			const char* cmd = std::getenv("XR_CMDLINE");
#endif
			return cmd && ToLower(cmd).find(sw) != std::string::npos;
		}

		Filter() : enabled(true)
		{
			if (HasSwitch("-nologfilter"))
			{
				enabled = false;
				return;
			}

			// 1) user rules (highest priority)
#ifdef _WIN32
			char exe[MAX_PATH] = {};
			if (GetModuleFileNameA(nullptr, exe, MAX_PATH))
			{
				std::string dir = exe;
				size_t slash = dir.find_last_of("\\/");
				if (slash != std::string::npos)
				{
					dir.resize(slash + 1);
					LoadUserFile(dir + "log_filter.txt");
					LoadUserFile(dir + "..\\log_filter.txt");
				}
			}
#else
			LoadUserFile("log_filter.txt");
#endif

			// 2) built-in rules
			// --- hidden completely: harmless, produced per-texture / per-file
			Add("Fallback to default bump map", Mode::Drop);
			Add("Invalid ogg-comment version", Mode::Drop);
			Add("Missing ogg-comment", Mode::Drop);
			// missing sounds fall back to $no_sound.ogg, every name is unique so "once" never helped
			Add("Can't find sound", Mode::Drop);
			Add("Cant find sound", Mode::Drop);
			// matches both "Register UI:" and "Unregister UI:" (lua debug spam)
			Add("register ui:", Mode::Drop);

			// --- shown once per unique text: real problems, but not 500 times
			Add("Can't find texture", Mode::Once);
			Add("Cant find texture", Mode::Once);
			Add("Can't find model file", Mode::Once);
		}
	};
}
