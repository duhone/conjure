module;

#include <spdlog/spdlog.h>

export module CR.Engine.Core.Log;

import std;
import std.compat;

// max size of user format string plus anything we add to the output.
// Final output can be larger once the users arguments are added in.
constexpr uint32_t c_maxFmtStringSize = 1024;

namespace CR::Engine::Core::Log {
	export void Initialize();
	export void Shutdown();

	spdlog::logger* GetLogger();

	inline void PreFormat(char* output, const char* fmt, const std::source_location& a_location) {
		static constexpr size_t c_rootLength =
		    std::string_view(CR_PROJECT_ROOT_DIR).size() + 1;    // +1 to skip trailing separator
		auto result = std::format_to_n(output, c_maxFmtStringSize - 1, "[{}:{}] - {}",
		                               a_location.file_name() + c_rootLength, a_location.line(), fmt);
		// fmt doesnt append a null terminator for some reason.
		*result.out = '\0';
	}

	export template<typename... ArgTs>
	inline void Info(const std::source_location& a_location, const char* a_fmt, ArgTs&&... a_args) {
		char buffer[c_maxFmtStringSize];
		PreFormat(buffer, a_fmt, a_location);
		auto result = std::vformat(buffer, std::make_format_args(a_args...));
		GetLogger()->info("{}", result);
	}

	export template<typename... ArgTs>
	inline void Warn(const std::source_location& a_location, const char* a_fmt, ArgTs&&... a_args) {
		char buffer[c_maxFmtStringSize];
		PreFormat(buffer, a_fmt, a_location);
		auto result = std::vformat(buffer, std::make_format_args(a_args...));
		GetLogger()->warn("{}", result);
	}

	export template<typename... ArgTs>
	inline void Error(const std::source_location& a_location, const char* a_fmt, ArgTs&&... a_args) {
		char buffer[c_maxFmtStringSize];
		PreFormat(buffer, a_fmt, a_location);
		auto result = std::vformat(buffer, std::make_format_args(a_args...));
		GetLogger()->error("{}", result);
		Shutdown();
		__debugbreak();
		std::terminate();
	}
}    // namespace CR::Engine::Core::Log
