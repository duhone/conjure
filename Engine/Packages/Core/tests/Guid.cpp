#include <doctest/doctest.h>

import CR.Engine.Core.Guid;

import std;

using namespace CR::Engine::Core;

// doctest has problems with c++23 modules and can't see the guid ostream << overload, so guid comparisons are
// wrapped in extra parentheses to keep doctest from trying to stringify them.

TEST_CASE("guid") {
	auto nullGuid = Guid::Null();
	REQUIRE((nullGuid == Guid(0, 0, 0, 0)));
	REQUIRE(nullGuid.IsNull());

	auto charGuid = Guid("{70C74876-2ABC-4B9A-A2D4-A8794F055A35}");
	REQUIRE(charGuid.Data1() == 0x70c74876);
	REQUIRE(charGuid.Data2() == 0x2abc4b9a);
	REQUIRE(charGuid.Data3() == 0xa2d4a879);
	REQUIRE(charGuid.Data4() == 0x4f055a35);
	REQUIRE((charGuid == Guid(0x70c74876, 0x2abc4b9a, 0xa2d4a879, 0x4f055a35)));
	REQUIRE((charGuid != Guid(0x70c74875, 0x2abc4b9a, 0xa2d4a879, 0x4f055a35)));
	REQUIRE(!charGuid.IsNull());

	auto wcharGuid = Guid(L"{70C74876-2ABC-4B9A-A2D4-A8794F055A35}");
	REQUIRE((wcharGuid == charGuid));

	auto stringGuid = Guid(std::string("{70C74876-2ABC-4B9A-A2D4-A8794F055A35}"));
	REQUIRE((stringGuid == charGuid));

	std::set<Guid> guidsSet = {nullGuid, charGuid};
	auto foundSet           = guidsSet.find(charGuid) != end(guidsSet);
	REQUIRE(foundSet == true);

	std::unordered_set<Guid> guidsUnorderedSet = {nullGuid, charGuid};
	auto foundUSet = guidsUnorderedSet.find(charGuid) != end(guidsUnorderedSet);
	REQUIRE(foundUSet == true);

	std::stringstream stream;
	stream << charGuid;
	REQUIRE(stream.str() == std::string("{70C74876-2ABC-4B9A-A2D4-A8794F055A35}"));

	std::wstringstream wstream;
	wstream << charGuid;
	REQUIRE(wstream.str() == std::wstring(L"{70C74876-2ABC-4B9A-A2D4-A8794F055A35}"));
}

TEST_CASE("guid parsing") {
	SUBCASE("lower and upper case hex digits parse the same") {
		auto upper = Guid("{70C74876-2ABC-4B9A-A2D4-A8794F055A35}");
		auto lower = Guid("{70c74876-2abc-4b9a-a2d4-a8794f055a35}");
		REQUIRE((upper == lower));
	}

	SUBCASE("braces and dashes are optional") {
		auto braced = Guid("{70C74876-2ABC-4B9A-A2D4-A8794F055A35}");
		auto clean  = Guid("70C748762ABC4B9AA2D4A8794F055A35");
		REQUIRE((braced == clean));
	}

	SUBCASE("non hex characters, including G, are ignored and never treated as a digit") {
		auto expected = Guid("70C748762ABC4B9AA2D4A8794F055A35");
		auto noisy    = Guid("G70C74876gZ2ABC4B9AA2D4A8794F055A35G");
		REQUIRE((noisy == expected));
	}

	SUBCASE("char arrays, wchar_t arrays, strings, and wstrings are all supported") {
		const char narrow[]  = "70C748762ABC4B9AA2D4A8794F055A35";
		const wchar_t wide[] = L"70C748762ABC4B9AA2D4A8794F055A35";
		auto expected        = Guid(0x70c74876, 0x2abc4b9a, 0xa2d4a879, 0x4f055a35);
		REQUIRE((Guid(narrow) == expected));
		REQUIRE((Guid(wide) == expected));
		REQUIRE((Guid(std::string(narrow)) == expected));
		REQUIRE((Guid(std::wstring(wide)) == expected));
	}

	SUBCASE("Set replaces any previous value") {
		auto guid = Guid("70C748762ABC4B9AA2D4A8794F055A35");
		guid.Set("00000000000000000000000000000001");
		REQUIRE((guid == Guid(0, 0, 0, 1)));
	}
}

TEST_CASE("guid copy") {
	// a non const lvalue used to be hijacked by the templated string constructor
	auto source = Guid(1, 2, 3, 4);
	auto copy   = Guid(source);
	REQUIRE((copy == source));

	Guid assigned;
	assigned = source;
	REQUIRE((assigned == source));

	Guid moved(std::move(copy));
	REQUIRE((moved == source));

	static_assert(!std::is_convertible_v<const char*, Guid>, "string construction must be explicit");
	static_assert(!std::is_convertible_v<int, Guid>, "construction from arbitrary types must be explicit");
}

TEST_CASE("guid string round trip") {
	auto original = Guid(0x70c74876, 0x2abc4b9a, 0xa2d4a879, 0x4f055a35);

	SUBCASE("braced string") {
		std::string str = original;
		REQUIRE(str == "{70C74876-2ABC-4B9A-A2D4-A8794F055A35}");
		REQUIRE((Guid(str) == original));
	}

	SUBCASE("braced wstring") {
		std::wstring str = original;
		REQUIRE(str == L"{70C74876-2ABC-4B9A-A2D4-A8794F055A35}");
		REQUIRE((Guid(str) == original));
	}

	SUBCASE("clean string") {
		auto str = original.ToStringClean();
		REQUIRE(str == "70C748762ABC4B9AA2D4A8794F055A35");
		REQUIRE((Guid(str) == original));
	}

	SUBCASE("every nibble value survives") {
		auto all = Guid(0x01234567, 0x89abcdef, 0xfedcba98, 0x76543210);
		REQUIRE(all.ToStringClean() == "0123456789ABCDEFFEDCBA9876543210");
		REQUIRE((Guid(all.ToStringClean()) == all));
	}
}

TEST_CASE("guid index operator") {
	auto guid = Guid(1, 2, 3, 4);
	REQUIRE(guid[0] == 1);
	REQUIRE(guid[1] == 2);
	REQUIRE(guid[2] == 3);
	REQUIRE(guid[3] == 4);
}

TEST_CASE("guid hash") {
	std::hash<Guid> hasher;

	auto guid = Guid(1, 2, 3, 4);
	REQUIRE(hasher(guid) == hasher(Guid(1, 2, 3, 4)));

	SUBCASE("permuted words produce different hashes") {
		REQUIRE(hasher(guid) != hasher(Guid(4, 3, 2, 1)));
		REQUIRE(hasher(guid) != hasher(Guid(2, 1, 3, 4)));
		REQUIRE(hasher(guid) != hasher(Guid(1, 2, 4, 3)));
	}

	SUBCASE("equal words do not cancel out") {
		REQUIRE(hasher(Guid(5, 5, 7, 7)) != hasher(Guid::Null()));
		REQUIRE(hasher(Guid(5, 5, 7, 7)) != hasher(Guid(6, 6, 8, 8)));
	}

	SUBCASE("usable as an unordered_set key") {
		std::unordered_set<Guid> guids = {Guid::Null(), guid};
		REQUIRE(guids.size() == 2);
		REQUIRE(guids.contains(guid));
		REQUIRE(!guids.contains(Guid(4, 3, 2, 1)));
	}
}
