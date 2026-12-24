#pragma once

#define CR_ERROR(fmtString, ...)                                                                             \
	do {                                                                                                     \
		CR::Engine::Core::Log::Error(std::source_location::current(), fmtString __VA_OPT__(, ) __VA_ARGS__); \
	} while(false)

// We want to treat warnings as errors in debug and release, so they get fixed.
// Mostly use error, unless maybe the game can continue if it happens in production.
#if CR_DEBUG || CR_RELEASE
#define CR_WARN(fmtString, ...)                                                                              \
	do {                                                                                                     \
		CR::Engine::Core::Log::Error(std::source_location::current(), fmtString __VA_OPT__(, ) __VA_ARGS__); \
	} while(false)
#else
#define CR_WARN(fmtString, ...)                                                                              \
	do {                                                                                                     \
		CR::Engine::Core::Log::Warn(std::source_location::current(), fmtString __VA_OPT__(, ) __VA_ARGS__);  \
	} while(false)
#endif

#if CR_DEBUG || CR_RELEASE
#define CR_LOG(fmtString, ...)                                                                               \
	do {                                                                                                     \
		CR::Engine::Core::Log::Info(std::source_location::current(), fmtString __VA_OPT__(, ) __VA_ARGS__);  \
	} while(false)
#else
#define CR_LOG(fmtString, ...) ((void)sizeof(...))
#endif

#if CR_DEBUG || CR_RELEASE

#define CR_USE_ASSERTS 1

#define CR_ASSERT(condition, fmtString, ...)                                                                 \
	do {                                                                                                     \
		if(!(condition)) { CR_ERROR(fmtString __VA_OPT__(, ) __VA_ARGS__); }                                 \
	} while(false)

#else

#define CR_USE_ASSERTS 0

#define CR_ASSERT(condition, fmtString, ...) __assume(condition);

#endif

#define CR_ASSERT_ALWAYS(condition, fmtString, ...)                                                          \
	do {                                                                                                     \
		if(!(condition)) { CR_ERROR(fmtString __VA_OPT__(, ) __VA_ARGS__); }                                 \
	} while(false)
