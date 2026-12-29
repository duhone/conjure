export module CR.Engine.Core.Literals;

import std;
import std.compat;

export namespace CR::Engine::Core::Literals {
	constexpr unsigned long long operator""_KB(unsigned long long a_bytes) {
		return a_bytes * (1ull << 10);
	}
	constexpr unsigned long long operator""_MB(unsigned long long a_bytes) {
		return a_bytes * (1ull << 20);
	}
	constexpr unsigned long long operator""_GB(unsigned long long a_bytes) {
		return a_bytes * (1ull << 30);
	}
	constexpr unsigned long long operator""_TB(unsigned long long a_bytes) {
		return a_bytes * (1ull << 40);
	}
}    // namespace CR::Engine::Core::Literals
