#include <doctest/doctest.h>

import CR.Engine.Core.Embedded;

import std;

using namespace std;
using namespace CR::Engine::Core;

namespace {
	struct Tracked {
		Tracked(int a_value, int& a_aliveCount) : value(a_value), aliveCount(a_aliveCount) { ++aliveCount; }
		~Tracked() { --aliveCount; }

		int value;
		int& aliveCount;
	};
}    // namespace

TEST_CASE("Embedded construction and destruction are manual") {
	int alive = 0;
	{
		Embedded<Tracked> e;
		REQUIRE(alive == 0);

		Tracked& ref = e.emplace(5, alive);
		REQUIRE(alive == 1);
		REQUIRE(&ref == &*e);
		REQUIRE(e->value == 5);
		REQUIRE((*e).value == 5);

		e.reset();
		REQUIRE(alive == 0);
	}
	REQUIRE(alive == 0);
}

TEST_CASE("Embedded const access") {
	int alive = 0;
	Embedded<Tracked> e;
	e.emplace(7, alive);

	const auto& ce = e;
	REQUIRE(ce->value == 7);
	REQUIRE((*ce).value == 7);

	e.reset();
}

TEST_CASE("Embedded is not copyable or movable") {
	static_assert(!is_copy_constructible_v<Embedded<int>>);
	static_assert(!is_move_constructible_v<Embedded<int>>);
	static_assert(!is_copy_assignable_v<Embedded<int>>);
	static_assert(!is_move_assignable_v<Embedded<int>>);
}
