import CR.Engine.Core.Buffer;

#include <doctest/doctest.h>

import std;

using namespace std;
using namespace CR::Engine::Core;

namespace {
	void Fill(Buffer& a_buffer, uint32_t a_start, uint32_t a_end) {
		for(uint32_t i = a_start; i < a_end; ++i) {
			a_buffer.data()[i] = (std::byte)(i * 7 + 3);
		}
	}

	bool Verify(const Buffer& a_buffer, uint32_t a_end) {
		for(uint32_t i = 0; i < a_end; ++i) {
			if(a_buffer.data()[i] != (std::byte)(i * 7 + 3)) { return false; }
		}
		return true;
	}

	bool IsAligned(const Buffer& a_buffer) { return ((std::uintptr_t)a_buffer.data() % 64) == 0; }
}    // namespace

TEST_CASE("Buffer Empty") {
	Buffer buffer;
	CHECK(buffer.data() == nullptr);
	CHECK(buffer.size() == 0);

	// none of these should allocate or crash on an empty buffer
	buffer.resize(0);
	buffer.shrinkToFit();
	CHECK(buffer.data() == nullptr);
	CHECK(buffer.size() == 0);
}

TEST_CASE("Buffer Resize") {
	Buffer buffer;
	buffer.resize(100);
	CHECK(buffer.size() == 100);
	CHECK(buffer.data() != nullptr);
	CHECK(IsAligned(buffer));
	Fill(buffer, 0, 100);

	// growing preserves contents and keeps alignment
	buffer.resize(100000);
	CHECK(buffer.size() == 100000);
	CHECK(IsAligned(buffer));
	CHECK(Verify(buffer, 100));

	// shrinking is free, same allocation, contents preserved
	const std::byte* oldData = buffer.data();
	buffer.resize(50);
	CHECK(buffer.size() == 50);
	CHECK(buffer.data() == oldData);
	CHECK(Verify(buffer, 50));

	// growing back within existing capacity doesn't reallocate
	buffer.resize(100);
	CHECK(buffer.data() == oldData);
	CHECK(Verify(buffer, 50));
}

TEST_CASE("Buffer Typed") {
	Buffer buffer;
	buffer.resize<uint32_t>(10);
	CHECK(buffer.size() == 40);
	CHECK(buffer.size<uint32_t>() == 10);
	buffer.data<uint32_t>()[9] = 0xdeadbeef;

	buffer.grow<uint32_t>(1000);
	CHECK(buffer.size<uint32_t>() == 1000);
	CHECK(buffer.data<uint32_t>()[9] == 0xdeadbeef);
}

TEST_CASE("Buffer Grow") {
	// append pattern, contents must survive every reallocation and the buffer must stay aligned
	Buffer buffer;
	constexpr uint32_t c_total = 300000;
	for(uint32_t i = 0; i < c_total; ++i) {
		buffer.grow(i + 1);
		buffer.data()[i] = (std::byte)(i * 7 + 3);
		if(i % 4096 == 0) { REQUIRE(IsAligned(buffer)); }
	}
	CHECK(buffer.size() == c_total);
	CHECK(Verify(buffer, c_total));

	// growth is amortized, so a pointer only changes when we pass capacity. Appending one more byte after
	// a grow must not reallocate every time.
	int reallocations = 0;
	const std::byte* lastData = buffer.data();
	for(uint32_t i = c_total; i < c_total + 100000; ++i) {
		buffer.grow(i + 1);
		if(buffer.data() != lastData) {
			++reallocations;
			lastData = buffer.data();
		}
	}
	CHECK(reallocations < 20);
}

TEST_CASE("Buffer Reserve") {
	Buffer buffer;
	buffer.reserve(1000);
	CHECK(buffer.size() == 0);
	CHECK(buffer.data() != nullptr);
	CHECK(IsAligned(buffer));

	// reserve is exact enough that resizing up to it doesn't move the data
	const std::byte* data = buffer.data();
	buffer.resize(1000);
	CHECK(buffer.data() == data);
	Fill(buffer, 0, 1000);

	// reserving less than the current capacity is a no-op
	buffer.reserve(10);
	CHECK(buffer.data() == data);
	CHECK(Verify(buffer, 1000));

	// signed and 64 bit arguments are accepted
	buffer.reserve(2000);
	buffer.reserve(3000ull);
	CHECK(buffer.size() == 1000);
	CHECK(Verify(buffer, 1000));
}

TEST_CASE("Buffer ShrinkToFit") {
	Buffer buffer;
	buffer.resize(100000);
	Fill(buffer, 0, 100000);
	buffer.resize(1000);
	buffer.shrinkToFit();
	CHECK(buffer.size() == 1000);
	CHECK(buffer.data() != nullptr);
	CHECK(IsAligned(buffer));
	CHECK(Verify(buffer, 1000));

	// shrinking to nothing releases the memory
	buffer.resize(0);
	buffer.shrinkToFit();
	CHECK(buffer.data() == nullptr);
	CHECK(buffer.size() == 0);

	// and the buffer is still usable afterwards
	buffer.resize(10);
	Fill(buffer, 0, 10);
	CHECK(Verify(buffer, 10));
}

TEST_CASE("Buffer Move") {
	Buffer a;
	a.resize(5000);
	Fill(a, 0, 5000);
	const std::byte* data = a.data();

	// move construct
	Buffer b(std::move(a));
	CHECK(b.data() == data);
	CHECK(b.size() == 5000);
	CHECK(Verify(b, 5000));
	CHECK(a.data() == nullptr);
	CHECK(a.size() == 0);

	// moved from buffer is reusable, and must not think it still has capacity (would write to null)
	a.resize(10);
	CHECK(a.data() != nullptr);
	Fill(a, 0, 10);
	CHECK(Verify(a, 10));

	// move assign over a buffer that owns memory (shouldn't leak, checked by sanitizers/leak detection)
	b = std::move(a);
	CHECK(b.size() == 10);
	CHECK(Verify(b, 10));
	CHECK(a.data() == nullptr);

	// self move leaves the buffer intact
	Buffer& self = b;
	b            = std::move(self);
	CHECK(b.size() == 10);
	CHECK(Verify(b, 10));
}

TEST_CASE("Buffer From Span") {
	std::vector<std::byte> source(777);
	for(size_t i = 0; i < source.size(); ++i) {
		source[i] = (std::byte)(i * 7 + 3);
	}

	Buffer buffer{std::span<const std::byte>(source)};
	CHECK(buffer.size() == 777);
	CHECK(IsAligned(buffer));
	CHECK(Verify(buffer, 777));

	// assigning a smaller span reuses the buffer
	buffer = std::span<const std::byte>(source.data(), 10);
	CHECK(buffer.size() == 10);
	CHECK(Verify(buffer, 10));

	// empty span
	buffer = std::span<const std::byte>();
	CHECK(buffer.size() == 0);
}
