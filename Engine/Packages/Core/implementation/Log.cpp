module;

#include <spdlog/async.h>
#include <spdlog/async_logger.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/msvc_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

module CR.Engine.Core.Log;

import std;

namespace {
	std::shared_ptr<spdlog::async_logger> m_logger;
}    // namespace

void CR::Engine::Core::Log::Initialize() {
	assert(!m_logger.get());

	spdlog::init_thread_pool(8192, 1);
	auto msvcSink = std::make_shared<spdlog::sinks::msvc_sink_mt>();
	// can't use platform in core to get the process path. so just write to current working directory.
	auto fileSink = std::make_shared<spdlog::sinks::basic_file_sink_mt>("log.txt", true);
#if !CR_FINAL
	auto stdSink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
	std::vector<spdlog::sink_ptr> sinks{stdSink, msvcSink, fileSink};
#else
	std::vector<spdlog::sink_ptr> sinks{msvcSink, fileSink};
#endif

	m_logger =
	    std::make_shared<spdlog::async_logger>("default_logger", sinks.begin(), sinks.end(),
	                                           spdlog::thread_pool(), spdlog::async_overflow_policy::block);

	m_logger->set_pattern("[%H:%M:%S:%f] [thread %t] [%^%l%$] %v ");
	m_logger->flush_on(spdlog::level::warn);
	spdlog::register_logger(m_logger);
}

void CR::Engine::Core::Log::Shutdown() {
	assert(m_logger.get());

	m_logger.reset();
	spdlog::drop_all();
	spdlog::shutdown();
}

spdlog::logger* CR::Engine::Core::Log::GetLogger() {
	if(m_logger.get() == nullptr) {
		std::println("tried to use logger, but core was never initialized");
		__debugbreak();
		std::terminate();
	}
	return m_logger.get();
}