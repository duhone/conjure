// not intended to be used directly. use defer macro instead in Defer.h
export module CR.Engine.Core.Defer;

import std;

export namespace CR::Engine::Core {
	template<std::invocable<> callable_t>
	[[nodiscard]] struct Defer {
		explicit Defer(callable_t&& f) noexcept : m_onExit(std::move(f)) {}
		~Defer() { m_onExit(); }

		Defer(Defer const&)            = delete;
		Defer& operator=(Defer const&) = delete;
		Defer& operator=(Defer&&)      = delete;
		Defer(Defer&&)                 = delete;

	  private:
		callable_t m_onExit;
	};
}    // namespace CR::Engine::Core