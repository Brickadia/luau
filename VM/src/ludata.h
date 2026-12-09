// This file is part of the Luau programming language and is licensed under MIT License; see LICENSE.txt for details
// This code is based on Lua 5.x implementation licensed under MIT License; see lua_LICENSE.txt for details
#pragma once

#include "lobject.h"

// special tag value is used for user data with inline dtors
#define UTAG_IDTOR LUA_UTAG_LIMIT

// special tag value is used for newproxy-created user data (all other user data objects are host-exposed)
#define UTAG_PROXY (LUA_UTAG_LIMIT + 1)

// must be updated if more internal tags are added
#define UTAG_INTERNAL_LIMIT (UTAG_PROXY + 1)

// [BR] Only userdata with an inline dtor is extended to 16 bytes. Other blocks are 16 byte aligned when len is a multiple of 16.
#define sizeudata(len, tag) (offsetof(Udata, data) + ((tag) == UTAG_IDTOR && (len) > 16 ? (((len) + 15) & ~15) : (len)))

LUAI_FUNC Udata* luaU_newudata(lua_State* L, size_t s, int tag);
// [BR] As luaU_newudata, from the pages of userdata without destructors. The tag must never be given one.
LUAI_FUNC Udata* luaU_newudatapod(lua_State* L, size_t s, int tag);
LUAI_FUNC void luaU_freeudata(lua_State* L, Udata* u, struct lua_Page* page);
