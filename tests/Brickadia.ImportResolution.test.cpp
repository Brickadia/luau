// Tests for load-time import resolution skipping callable __index; see BRICKADIA_CHANGES.md.
#include "Brickadia.Helpers.h"

static int sGetterCalls = 0;

static int dynamicIndex(lua_State* L)
{
    ++sGetterCalls;
    const char* key = luaL_checkstring(L, 2);
    if (strcmp(key, "counter") == 0)
    {
        lua_pushinteger(L, sGetterCalls);
        return 1;
    }
    lua_pushnil(L);
    return 1;
}

static void registerDynamicLibrary(lua_State* L)
{
    // Library table with a static field, a nested static table, and a callable __index getter.
    lua_newtable(L);

    lua_pushinteger(L, 123);
    lua_setfield(L, -2, "staticVal");

    lua_newtable(L);
    lua_pushinteger(L, 456);
    lua_setfield(L, -2, "deep");
    lua_setfield(L, -2, "nested");

    lua_newtable(L);
    lua_pushcfunction(L, dynamicIndex, "dynamicIndex");
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -2);

    lua_setglobal(L, "DynLib");

    // Table backed by a table-valued __index chain (should still resolve statically).
    lua_newtable(L);
    lua_newtable(L);
    lua_newtable(L);
    lua_pushinteger(L, 789);
    lua_setfield(L, -2, "inherited");
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -2);
    lua_setglobal(L, "TableChain");

    // Cyclic table-valued __index chain (must terminate at load time).
    lua_newtable(L);
    lua_newtable(L);
    lua_pushvalue(L, -2);
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -2);
    lua_setglobal(L, "CyclicLib");
}

TEST_SUITE_BEGIN("Brickadia");

TEST_CASE("ImportResolutionSkipsCallableIndex")
{
    for (int level = 0; level < kOptimizationLevels; ++level)
    {
        StateRef state = newState();
        lua_State* L = state.get();

        sGetterCalls = 0;
        registerDynamicLibrary(L);
        luaL_sandbox(L);

        lua_State* T = lua_newthread(L);
        luaL_sandboxthread(T);

        const char* source = R"(
            local function readDynamic()
                return DynLib.counter
            end

            local function readStatic()
                return DynLib.staticVal, DynLib.nested.deep, TableChain.inherited
            end

            local function readCyclic()
                return CyclicLib.missing
            end

            return readDynamic, readStatic, readCyclic
        )";

        // Loading must not invoke the callable __index getter and must terminate on cyclic __index.
        loadChunk(T, source, level);
        CHECK_MESSAGE(sGetterCalls == 0, "O" << level << ": __index invoked during luau_load");

        REQUIRE_MESSAGE(lua_pcall(T, 0, 3, 0) == LUA_OK, "O" << level << ": " << topMessage(T));
        CHECK_MESSAGE(sGetterCalls == 0, "O" << level << ": __index invoked before readDynamic");

        // Each call to readDynamic must evaluate __index freshly rather than returning a cached import.
        lua_pushvalue(T, -3);
        REQUIRE_MESSAGE(lua_pcall(T, 0, 1, 0) == LUA_OK, "O" << level << ": " << topMessage(T));
        CHECK(lua_tointeger(T, -1) == 1);
        lua_pop(T, 1);

        lua_pushvalue(T, -3);
        REQUIRE_MESSAGE(lua_pcall(T, 0, 1, 0) == LUA_OK, "O" << level << ": " << topMessage(T));
        CHECK(lua_tointeger(T, -1) == 2);
        lua_pop(T, 1);

        // Static fields and table-valued __index chains still resolve normally.
        lua_pushvalue(T, -2);
        REQUIRE_MESSAGE(lua_pcall(T, 0, 3, 0) == LUA_OK, "O" << level << ": " << topMessage(T));
        CHECK(lua_tointeger(T, -3) == 123);
        CHECK(lua_tointeger(T, -2) == 456);
        CHECK(lua_tointeger(T, -1) == 789);
        lua_pop(T, 3);

        // Cyclic __index was not cached and still errors at runtime as usual.
        lua_pushvalue(T, -1);
        CHECK(lua_pcall(T, 0, 1, 0) != LUA_OK);
        lua_pop(T, 4);
        lua_pop(L, 1);
    }
}

TEST_SUITE_END();
