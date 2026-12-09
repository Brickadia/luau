// Tests for the size of userdata blocks; see BRICKADIA_CHANGES.md.
#include "Brickadia.Helpers.h"

#include <stdint.h>

TEST_SUITE_BEGIN("Brickadia");

// Returns the bytes the heap accounts for one userdata of the given size.
static size_t userdataBytes(lua_State* L, size_t size, bool inlineDtor)
{
    const size_t before = lua_totalbytes(L, 0);

    if (inlineDtor)
        lua_newuserdatadtor(L, size, [](lua_State*, void*) {});
    else
        lua_newuserdata(L, size);

    const size_t after = lua_totalbytes(L, 0);
    lua_pop(L, 1);
    return after - before;
}

TEST_CASE("userdata_blocks_are_not_padded_to_16_bytes")
{
    StateRef state = newState();
    lua_State* L = state.get();
    lua_gc(L, LUA_GCSTOP, 0);

    // A 16 byte header, then the data as it is: three doubles take 40 bytes where upstream takes 48.
    CHECK_EQ(userdataBytes(L, 24, false), 40);
    CHECK_EQ(userdataBytes(L, 40, false), 56);
    CHECK_EQ(userdataBytes(L, 16, false), 32);
    CHECK_EQ(userdataBytes(L, 32, false), 48);

    // An inline dtor is stored after the data, so that block keeps upstream's padding.
    CHECK_EQ(userdataBytes(L, 16, true), 48);
}

TEST_CASE("userdata_sized_in_multiples_of_16_is_aligned_to_16")
{
    StateRef state = newState();
    lua_State* L = state.get();
    lua_gc(L, LUA_GCSTOP, 0);

    for (int size = 16; size <= 2048; size += 16)
    {
        for (int i = 0; i < 8; ++i)
        {
            void* data = lua_newuserdatatagged(L, size, 1);
            CHECK(uintptr_t(data) % 16 == 0);
        }

        lua_settop(L, 0);
    }
}

TEST_SUITE_END();
