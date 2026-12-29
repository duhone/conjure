#include <doctest/doctest.h>

import CR.Engine.Core.Hash;

import std;

using namespace CR::Engine::Core;
using namespace CR::Engine::Core::Literals;

// Reference values are the standard FNV-1a test vectors.

TEST_CASE("hash32 known values") {
	REQUIRE(Hash32(std::string_view("")) == 0x811c9dc5);
	REQUIRE(Hash32(std::string_view("a")) == 0xe40c292c);
	REQUIRE(Hash32(std::string_view("foobar")) == 0xbf9cf968);
}

TEST_CASE("hash64 known values") {
	REQUIRE(Hash64(std::string_view("")) == 0xcbf29ce484222325ull);
	REQUIRE(Hash64(std::string_view("a")) == 0xaf63dc4c8601ec8cull);
	REQUIRE(Hash64(std::string_view("foobar")) == 0x85944171f73967e8ull);
}

TEST_CASE("hash32 input types agree") {
	const uint32_t expected = 0xbf9cf968;

	const char* cstr = "foobar";
	REQUIRE(Hash32(cstr) == expected);
	REQUIRE(Hash32("foobar") == expected);    // must not include the null terminator
	REQUIRE(Hash32(std::string("foobar")) == expected);
	REQUIRE(Hash32(std::string_view("foobar")) == expected);
	REQUIRE(Hash32(std::vector<char>{'f', 'o', 'o', 'b', 'a', 'r'}) == expected);
	REQUIRE(Hash32(std::array<uint8_t, 6>{'f', 'o', 'o', 'b', 'a', 'r'}) == expected);
	REQUIRE("foobar"_hash32 == expected);
}

TEST_CASE("hash64 input types agree") {
	const uint64_t expected = 0x85944171f73967e8ull;

	const char* cstr = "foobar";
	REQUIRE(Hash64(cstr) == expected);
	REQUIRE(Hash64("foobar") == expected);    // must not include the null terminator
	REQUIRE(Hash64(std::string("foobar")) == expected);
	REQUIRE(Hash64(std::string_view("foobar")) == expected);
	REQUIRE(Hash64(std::vector<char>{'f', 'o', 'o', 'b', 'a', 'r'}) == expected);
	REQUIRE(Hash64(std::array<uint8_t, 6>{'f', 'o', 'o', 'b', 'a', 'r'}) == expected);
	REQUIRE("foobar"_hash64 == expected);
}

TEST_CASE("hash high bytes are not sign extended") {
	// Bytes >= 0x80 must be treated as unsigned, regardless of whether char is signed.
	SUBCASE("32 bit") {
		REQUIRE(Hash32("\xff") == 0x7a0b824e);
		REQUIRE(Hash32("\x80\x01") == 0x0f3961ba);
		REQUIRE(Hash32(std::vector<signed char>{-1}) == 0x7a0b824e);
		REQUIRE(Hash32(std::vector<uint8_t>{0xff}) == 0x7a0b824e);
		REQUIRE(Hash32(std::vector<std::byte>{std::byte{0xff}}) == 0x7a0b824e);
	}

	SUBCASE("64 bit") {
		REQUIRE(Hash64("\xff") == 0xaf64724c8602eb6eull);
		REQUIRE(Hash64("\x80\x01") == 0x09e58707b65d02baull);
		REQUIRE(Hash64(std::vector<signed char>{-1}) == 0xaf64724c8602eb6eull);
		REQUIRE(Hash64(std::vector<uint8_t>{0xff}) == 0xaf64724c8602eb6eull);
		REQUIRE(Hash64(std::vector<std::byte>{std::byte{0xff}}) == 0xaf64724c8602eb6eull);
	}
}

TEST_CASE("hash embedded nulls") {
	// ranges hash every byte, the const char* overloads stop at the first null
	const std::string_view withNull("a\0b", 3);
	REQUIRE(Hash32(withNull) != Hash32(std::string_view("a")));
	REQUIRE(Hash64(withNull) != Hash64(std::string_view("a")));
	REQUIRE(Hash32(withNull.data()) == Hash32(std::string_view("a")));
	REQUIRE(Hash64(withNull.data()) == Hash64(std::string_view("a")));
}

TEST_CASE("hash compile time matches runtime") {
	constexpr uint32_t c32 = C_Hash32(std::string_view("foobar"));
	constexpr uint64_t c64 = C_Hash64(std::string_view("foobar"));
	static_assert(c32 == 0xbf9cf968);
	static_assert(c64 == 0x85944171f73967e8ull);
	static_assert("foobar"_hash32 == 0xbf9cf968);
	static_assert("foobar"_hash64 == 0x85944171f73967e8ull);
	static_assert(""_hash32 == 0x811c9dc5);
	static_assert(""_hash64 == 0xcbf29ce484222325ull);

	std::string runtime = "foobar";
	REQUIRE(Hash32(runtime) == c32);
	REQUIRE(Hash64(runtime) == c64);
}

TEST_CASE("hash distinguishes different inputs") {
	REQUIRE(Hash32("abc") != Hash32("abd"));
	REQUIRE(Hash32("abc") != Hash32("cba"));
	REQUIRE(Hash64("abc") != Hash64("abd"));
	REQUIRE(Hash64("abc") != Hash64("cba"));
}
