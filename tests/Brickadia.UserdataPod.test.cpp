// Tests for userdata without destructors, which has pages of its own; see BRICKADIA_CHANGES.md.
#include "Brickadia.Helpers.h"
#include "lgc.h"

#include <stdint.h>

static const int kPodTag = 1;
static const int kDtorTag = 2;

static int sDestroyed = 0;

static void registerTags(lua_State* L)
{
    lua_newtable(L);
    lua_setuserdatametatable(L, kPodTag);
    lua_newtable(L);
    lua_setuserdatametatable(L, kDtorTag);
    lua_setuserdatadtor(L, kDtorTag, [](lua_State*, void*) { ++sDestroyed; });
}

static bool holdsByte(const void* data, size_t size, uint8_t byte)
{
    const uint8_t* bytes = static_cast<const uint8_t*>(data);

    for (size_t i = 0; i < size; ++i)
    {
        if (bytes[i] != byte)
            return false;
    }

    return true;
}

TEST_SUITE_BEGIN("Brickadia");

TEST_CASE("pod_userdata_keeps_its_contents_and_is_collected")
{
    StateRef state = newState();
    lua_State* L = state.get();
    registerTags(L);

    // The last size has no size class, so it comes from the ordinary pages.
    const size_t sizes[] = {1, 8, 24, 40, 100, 1000, 4096};
    const int count = 30000;
    const int keepEvery = 7;

    lua_gc(L, LUA_GCCOLLECT, 0);
    const size_t baseline = lua_totalbytes(L, 0);

    lua_newtable(L);

    for (int i = 0; i < count; ++i)
    {
        const size_t size = sizes[i % (sizeof(sizes) / sizeof(sizes[0]))];
        void* data = lua_newuserdatataggedpod(L, size, kPodTag);
        memset(data, uint8_t(i), size);

        if (i % keepEvery == 0)
            lua_rawseti(L, 1, i / keepEvery + 1);
        else
            lua_pop(L, 1);

        // Sweeps part of the heap while more is allocated into it.
        if (i % 64 == 0)
            lua_gc(L, LUA_GCSTEP, 1);
    }

    lua_gc(L, LUA_GCCOLLECT, 0);
    luaC_validate(L);

    for (int i = 0; i < count; i += keepEvery)
    {
        const size_t size = sizes[i % (sizeof(sizes) / sizeof(sizes[0]))];
        lua_rawgeti(L, 1, i / keepEvery + 1);
        const void* data = lua_touserdatatagged(L, -1, kPodTag);
        REQUIRE(data);
        CHECK_EQ(size_t(lua_objlen(L, -1)), size);
        CHECK(holdsByte(data, size, uint8_t(i)));
        CHECK(lua_getmetatable(L, -1));
        lua_pop(L, 2);
    }

    lua_settop(L, 0);
    lua_gc(L, LUA_GCCOLLECT, 0);
    luaC_validate(L);
    CHECK_EQ(lua_totalbytes(L, 0), baseline);
}

TEST_CASE("pod_userdata_is_accounted_by_its_block")
{
    StateRef state = newState();
    lua_State* L = state.get();
    registerTags(L);
    lua_gc(L, LUA_GCSTOP, 0);

    const auto bytes = [L](size_t size) {
        const size_t before = lua_totalbytes(L, 0);
        lua_newuserdatataggedpod(L, size, kPodTag);
        const size_t after = lua_totalbytes(L, 0);
        lua_pop(L, 1);
        return after - before;
    };

    CHECK_EQ(bytes(24), 40);
    CHECK_EQ(bytes(25), 48);
    CHECK_EQ(bytes(4096), 16 + 4096);
}

TEST_CASE("pod_userdata_lives_beside_userdata_with_destructors")
{
    sDestroyed = 0;

    {
        StateRef state = newState();
        lua_State* L = state.get();
        registerTags(L);

        const int count = 5000;

        for (int i = 0; i < count; ++i)
        {
            lua_newuserdatataggedpod(L, 24, kPodTag);
            lua_newuserdatataggedwithmetatable(L, 24, kDtorTag);
            lua_pop(L, 2);
        }

        lua_gc(L, LUA_GCCOLLECT, 0);
        luaC_validate(L);
        CHECK_EQ(sDestroyed, count);

        // Left alive, so closing the state frees them.
        lua_newtable(L);

        for (int i = 0; i < count; ++i)
        {
            lua_newuserdatataggedpod(L, i % 2 ? 24 : 2000, kPodTag);
            lua_rawseti(L, 1, 2 * i + 1);
            lua_newuserdatataggedwithmetatable(L, 24, kDtorTag);
            lua_rawseti(L, 1, 2 * i + 2);
        }
    }

    CHECK_EQ(sDestroyed, 10000);
}

TEST_SUITE_END();
