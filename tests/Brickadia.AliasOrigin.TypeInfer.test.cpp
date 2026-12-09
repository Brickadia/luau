// Type checking tests for the alias names kept on non-table types; see BRICKADIA_CHANGES.md.
#include "Fixture.h"
#include "ScopedFlags.h"

#include "doctest.h"

using namespace Luau;

LUAU_FASTFLAG(DebugLuauAliasOrigins)

TEST_SUITE_BEGIN("BrickadiaTypeInfer");

TEST_CASE_FIXTURE(BuiltinsFixture, "alias_origins_are_off_by_default")
{
    DOES_NOT_PASS_OLD_SOLVER_GUARD();

    CheckResult result = check(R"(
        --!strict
        type Thing = { size: number }
        type AssetId<T> = string
        type Count = number
        local id: AssetId<Thing> = "base:thing"
        local count: Count = 1
    )");

    LUAU_REQUIRE_NO_ERRORS(result);
    CHECK_EQ("string", toString(requireType("id")));
    CHECK(follow(requireType("count")) == getBuiltins()->numberType);
}

TEST_CASE_FIXTURE(BuiltinsFixture, "generic_alias_of_a_primitive_keeps_its_name")
{
    DOES_NOT_PASS_OLD_SOLVER_GUARD();
    ScopedFastFlag aliasOrigins{FFlag::DebugLuauAliasOrigins, true};

    CheckResult result = check(R"(
        --!strict
        type Thing = { size: number }
        type AssetId<T> = string
        type Name = string
        local id: AssetId<Thing> = "base:thing"
        local name: Name = id
        local plain: string = name
    )");

    LUAU_REQUIRE_NO_ERRORS(result);
    CHECK_EQ("AssetId<Thing>", toString(requireType("id")));
    CHECK_EQ("Name", toString(requireType("name")));
    CHECK_EQ("string", toString(requireType("plain")));
}

TEST_CASE_FIXTURE(BuiltinsFixture, "definition_file_alias_keeps_its_name_in_signatures")
{
    DOES_NOT_PASS_OLD_SOLVER_GUARD();
    ScopedFastFlag aliasOrigins{FFlag::DebugLuauAliasOrigins, true};
    loadDefinition(R"(
        export type Thing = { size: number }
        export type AssetId<T> = string
        declare function spawn(id: AssetId<Thing>): ()
    )");

    CheckResult result = check(R"(
        --!strict
        local f = spawn
        f("base:thing")
    )");

    LUAU_REQUIRE_NO_ERRORS(result);
    CHECK_EQ("(AssetId<Thing>) -> ()", toString(requireType("f")));
}

TEST_CASE_FIXTURE(BuiltinsFixture, "an_alias_does_not_rename_the_type_it_aliases")
{
    DOES_NOT_PASS_OLD_SOLVER_GUARD();
    ScopedFastFlag aliasOrigins{FFlag::DebugLuauAliasOrigins, true};

    CheckResult result = check(R"(
        --!strict
        type A = string | number
        type B = A
        local a: A = 1
        local b: B = a
    )");

    LUAU_REQUIRE_NO_ERRORS(result);
    CHECK_EQ("A", toString(requireType("a")));
    CHECK_EQ("B", toString(requireType("b")));
}

TEST_CASE_FIXTURE(BuiltinsFixture, "alias_of_an_extern_type_is_that_type")
{
    DOES_NOT_PASS_OLD_SOLVER_GUARD();
    ScopedFastFlag aliasOrigins{FFlag::DebugLuauAliasOrigins, true};

    CheckResult result = check(R"(
        --!strict
        type V = vector
        local function takesAlias(v: V) end
        local function takesVector(v: vector) end
        local a: vector = vector.create(1, 2, 3)
        local b: V = a
        takesAlias(a)
        takesVector(b)
    )");

    LUAU_REQUIRE_NO_ERRORS(result);
    CHECK_EQ("vector", toString(requireType("b")));
}

TEST_CASE_FIXTURE(BuiltinsFixture, "alias_of_any_stays_optional_in_overloads")
{
    DOES_NOT_PASS_OLD_SOLVER_GUARD();
    ScopedFastFlag aliasOrigins{FFlag::DebugLuauAliasOrigins, true};

    CheckResult result = check(R"(
        --!strict
        type Value = any
        local overloaded: ((a: number, b: Value) -> number) & ((a: string) -> string) = nil :: any
        local r = overloaded(1)
    )");

    LUAU_REQUIRE_NO_ERRORS(result);
    CHECK_EQ("number", toString(requireType("r")));
}

TEST_CASE_FIXTURE(BuiltinsFixture, "identity_aliases_leave_their_argument_alone")
{
    DOES_NOT_PASS_OLD_SOLVER_GUARD();
    ScopedFastFlag aliasOrigins{FFlag::DebugLuauAliasOrigins, true};

    CheckResult result = check(R"(
        --!strict
        type Id<T> = T
        type Other<T> = T
        local function generic<U>(x: Id<U>, y: Other<U>): U
            return x
        end
        local n: number = generic(1, 2)
        local callback: (number) -> () = function(_: number) end
        local wrapped: Id<(number) -> ()> = callback
    )");

    LUAU_REQUIRE_NO_ERRORS(result);
    CHECK_EQ("(number) -> ()", toString(requireType("callback")));
}

TEST_SUITE_END();
