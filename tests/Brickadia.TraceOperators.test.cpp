// Tests for operator tracing compile option (traceOperators); see BRICKADIA_CHANGES.md.
#include "Brickadia.Helpers.h"

namespace
{

const char* kSymMeta = "SymVal";

struct SymVal
{
    double value;
};

static const SymVal* toSym(lua_State* L, int idx)
{
    const SymVal* v = static_cast<const SymVal*>(lua_touserdata(L, idx));
    if (!v || !lua_getmetatable(L, idx))
        return nullptr;

    luaL_getmetatable(L, kSymMeta);
    bool match = lua_rawequal(L, -1, -2) != 0;
    lua_pop(L, 2);
    return match ? v : nullptr;
}

static void pushSym(lua_State* L, double value)
{
    SymVal* v = static_cast<SymVal*>(lua_newuserdata(L, sizeof(SymVal)));
    v->value = value;
    luaL_getmetatable(L, kSymMeta);
    lua_setmetatable(L, -2);
}

static double readNumOrSym(lua_State* L, int idx)
{
    if (const SymVal* v = toSym(L, idx))
        return v->value;
    if (lua_type(L, idx) == LUA_TBOOLEAN)
        return lua_toboolean(L, idx) ? 1.0 : 0.0;
    return luaL_checknumber(L, idx);
}

enum class CmpKind
{
    Lt,
    Le,
    Gt,
    Ge,
    Eq,
    Ne,
};

template<CmpKind Kind>
static int hookCompare(lua_State* L)
{
    const SymVal* a = toSym(L, 1);
    const SymVal* b = toSym(L, 2);
    if (!a && !b)
    {
        bool res = false;
        if (lua_type(L, 1) == LUA_TNUMBER && lua_type(L, 2) == LUA_TNUMBER)
        {
            double lv = lua_tonumber(L, 1);
            double rv = lua_tonumber(L, 2);
            if constexpr (Kind == CmpKind::Lt)
                res = lv < rv;
            else if constexpr (Kind == CmpKind::Le)
                res = lv <= rv;
            else if constexpr (Kind == CmpKind::Gt)
                res = lv > rv;
            else if constexpr (Kind == CmpKind::Ge)
                res = lv >= rv;
            else if constexpr (Kind == CmpKind::Eq)
                res = lv == rv;
            else
                res = lv != rv;
        }
        else if constexpr (Kind == CmpKind::Eq)
            res = lua_equal(L, 1, 2) != 0;
        else if constexpr (Kind == CmpKind::Ne)
            res = lua_equal(L, 1, 2) == 0;
        else if constexpr (Kind == CmpKind::Lt)
            res = lua_lessthan(L, 1, 2) != 0;
        else if constexpr (Kind == CmpKind::Gt)
            res = lua_lessthan(L, 2, 1) != 0;
        else if constexpr (Kind == CmpKind::Le)
            res = lua_lessthan(L, 2, 1) == 0;
        else
            res = lua_lessthan(L, 1, 2) == 0;
        lua_pushboolean(L, res);
        return 1;
    }

    double lv = readNumOrSym(L, 1);
    double rv = readNumOrSym(L, 2);
    bool res = false;
    if constexpr (Kind == CmpKind::Lt)
        res = lv < rv;
    else if constexpr (Kind == CmpKind::Le)
        res = lv <= rv;
    else if constexpr (Kind == CmpKind::Gt)
        res = lv > rv;
    else if constexpr (Kind == CmpKind::Ge)
        res = lv >= rv;
    else if constexpr (Kind == CmpKind::Eq)
        res = lv == rv;
    else
        res = lv != rv;

    pushSym(L, res ? 1.0 : 0.0);
    return 1;
}

static int hookNot(lua_State* L)
{
    if (const SymVal* v = toSym(L, 1))
    {
        pushSym(L, v->value == 0.0 ? 1.0 : 0.0);
        return 1;
    }

    lua_pushboolean(L, !lua_toboolean(L, 1));
    return 1;
}

static int hookBranch(lua_State* L)
{
    if (toSym(L, 1))
    {
        lua_pushnumber(L, 2.0);
        return 1;
    }

    lua_pushnumber(L, lua_toboolean(L, 1) ? 1.0 : 0.0);
    return 1;
}

static int hookStatic(lua_State* L)
{
    if (toSym(L, 1))
        luaL_error(L, "dynamic condition in statement");

    lua_pushvalue(L, 1);
    return 1;
}

static int hookAnd(lua_State* L)
{
    double lv = readNumOrSym(L, 1);
    double rv = readNumOrSym(L, 2);
    pushSym(L, lv != 0.0 ? rv : 0.0);
    return 1;
}

static int hookOr(lua_State* L)
{
    double lv = readNumOrSym(L, 1);
    double rv = readNumOrSym(L, 2);
    pushSym(L, lv != 0.0 ? 1.0 : rv);
    return 1;
}

static int hookSelect(lua_State* L)
{
    double cv = readNumOrSym(L, 1);
    double tv = readNumOrSym(L, 2);
    double fv = readNumOrSym(L, 3);
    pushSym(L, cv != 0.0 ? tv : fv);
    return 1;
}

static int hookIndex(lua_State* L)
{
    if (const SymVal* idx = toSym(L, 2))
    {
        luaL_checktype(L, 1, LUA_TTABLE);
        lua_rawgeti(L, 1, static_cast<int>(idx->value));
        pushSym(L, readNumOrSym(L, -1));
        return 1;
    }

    lua_pushvalue(L, 2);
    lua_gettable(L, 1);
    return 1;
}

static int makeSym(lua_State* L)
{
    pushSym(L, luaL_checknumber(L, 1));
    return 1;
}

static int readSym(lua_State* L)
{
    lua_pushnumber(L, readNumOrSym(L, 1));
    return 1;
}

static int wrappedAbs(lua_State* L)
{
    if (const SymVal* v = toSym(L, 1))
    {
        pushSym(L, v->value < 0.0 ? -v->value : v->value);
        return 1;
    }

    double x = luaL_checknumber(L, 1);
    lua_pushnumber(L, x < 0.0 ? -x : x);
    return 1;
}

static void registerHooks(lua_State* L)
{
    luaL_newmetatable(L, kSymMeta);
    lua_pop(L, 1);

    auto setGlobal = [L](const char* name, lua_CFunction fn)
    {
        lua_pushcfunction(L, fn, name);
        lua_setglobal(L, name);
    };

    setGlobal("__br_lt", &hookCompare<CmpKind::Lt>);
    setGlobal("__br_le", &hookCompare<CmpKind::Le>);
    setGlobal("__br_gt", &hookCompare<CmpKind::Gt>);
    setGlobal("__br_ge", &hookCompare<CmpKind::Ge>);
    setGlobal("__br_eq", &hookCompare<CmpKind::Eq>);
    setGlobal("__br_ne", &hookCompare<CmpKind::Ne>);
    setGlobal("__br_not", &hookNot);
    setGlobal("__br_branch", &hookBranch);
    setGlobal("__br_static", &hookStatic);
    setGlobal("__br_and", &hookAnd);
    setGlobal("__br_or", &hookOr);
    setGlobal("__br_select", &hookSelect);
    setGlobal("__br_index", &hookIndex);
    setGlobal("sym", &makeSym);
    setGlobal("val", &readSym);

    lua_getglobal(L, "math");
    lua_pushcfunction(L, &wrappedAbs, "abs");
    lua_setfield(L, -2, "abs");
    lua_pop(L, 1);
}

static int runTraced(lua_State* L, const char* source, int level, int traceOperators = 1)
{
    lua_CompileOptions options = {};
    options.optimizationLevel = level;
    options.debugLevel = 1;
    options.traceOperators = traceOperators;

    size_t bytecodeSize = 0;
    char* bytecode = luau_compile(source, strlen(source), &options, &bytecodeSize);
    const int loadStatus = luau_load(L, "=trace", bytecode, bytecodeSize, 0);
    free(bytecode);
    REQUIRE_MESSAGE(loadStatus == 0, "O" << level << ": " << topMessage(L));
    return lua_pcall(L, 0, 0, 0);
}

} // namespace

TEST_SUITE_BEGIN("Brickadia");

TEST_CASE("TraceOperatorsDefaultDisabled")
{
    // Without traceOperators, no __br_* globals are needed and normal code runs unchanged.
    for (int level = 0; level < kOptimizationLevels; ++level)
    {
        StateRef state = newState();
        const char* source = R"(
            local t = { 10, 20, 30 }
            local i = 2
            local a = if i < 3 and not (i == 1) then t[i] else 0
            assert(a == 20)
            if i == 2 then
                assert(math.abs(-5) == 5)
            end
        )";
        REQUIRE_MESSAGE(runTraced(state.get(), source, level, 0) == LUA_OK, "O" << level << ": " << topMessage(state.get()));
    }
}

TEST_CASE("TraceOperatorsComparisonsAndBranches")
{
    const char* source = R"(
        local x = sym(5)
        local y = sym(10)

        assert(val(x < y) == 1 and val(y < x) == 0)
        assert(val(x <= 5) == 1 and val(x <= 4) == 0)
        assert(val(y > x) == 1 and val(x > y) == 0)
        assert(val(x >= 5) == 1 and val(x >= 6) == 0)
        assert(val(x == 5) == 1 and val(x == 6) == 0)
        assert(val(x ~= 6) == 1 and val(x ~= 5) == 0)
        assert(val(not (x < y)) == 0 and val(not (y < x)) == 1)

        -- Static comparisons still return native booleans (including NaN).
        local nan = 0 / 0
        assert((1 < 2) == true and (2 <= 1) == false and (not false) == true)
        assert((nan <= 1) == false and (nan >= 1) == false and (nan == nan) == false and (nan ~= nan) == true)

        -- Traced and/or evaluate both sides and merge through hooks.
        local side = 0
        local function bump(n)
            side += 1
            return n
        end

        assert(val((x > 10) and bump(1)) == 0)
        assert(side == 1)
        assert(val((x < 10) or bump(0)) == 1)
        assert(side == 2)

        -- Static and/or still short-circuit without running the skipped side.
        local s1 = false and bump(1)
        local s2 = true or bump(1)
        assert(s1 == false and s2 == true and side == 2)

        -- Traced if/elseif/else evaluates arms and selects via __br_select.
        local r1 = if x < 0 then bump(10) elseif x < 8 then bump(20) else bump(30)
        assert(val(r1) == 20)
        assert(side == 5)

        -- Static if-expression short-circuits.
        local cond = 1 < 2
        local r2 = if cond then bump(40) else bump(50)
        assert(r2 == 40 and side == 6)

        -- Dynamic table indexing routes through __br_index, constant indexing stays native.
        local list = { 100, 200, 300 }
        local idx = sym(2)
        assert(val(list[idx]) == 200)
        assert(list[3] == 300)

        -- Builtin fastcalls are disabled so wrapped math.abs runs (including across inlined calls).
        local function absOf(v)
            return math.abs(v)
        end
        assert(val(absOf(sym(-7))) == 7)
        assert(absOf(-9) == 9)

        -- Sandboxed scripts cannot hijack hooks via cl->env (GETIMPORT resolves from global env).
        local sandboxed = true
        if sandboxed then
            assert(val(sym(3) < sym(4)) == 1)
        end
    )";

    for (int level = 0; level < kOptimizationLevels; ++level)
    {
        StateRef state = newState();
        registerHooks(state.get());
        REQUIRE_MESSAGE(runTraced(state.get(), source, level, 1) == LUA_OK, "O" << level << ": " << topMessage(state.get()));
    }

    // Verify sandboxed thread cannot override __br_static via its writable env proxy.
    for (int level = 0; level < kOptimizationLevels; ++level)
    {
        StateRef state = newState();
        registerHooks(state.get());
        luaL_sandbox(state.get());
        lua_State* T = lua_newthread(state.get());
        luaL_sandboxthread(T);
        const char* hijack = R"(
            __br_static = function() return false end
            local x = sym(1)
            if x > 0 then end
        )";
        const int status = runTraced(T, hijack, level, 1);
        REQUIRE_MESSAGE(status != LUA_OK, "O" << level << ": sandboxed script hijacked __br_static");
        CHECK_MESSAGE(topMessage(T).find("dynamic condition in statement") != std::string::npos,
            "O" << level << ": unexpected error: " << topMessage(T));
        lua_pop(state.get(), 1);
    }
}

TEST_CASE("TraceOperatorsRejectsDynamicStatements")
{
    const char* cases[] = {
        "local x = sym(1); if x > 0 then end",
        "local x = sym(1); if (x > 0) and false then end",
        "local x = sym(1); while x > 0 do break end",
        "local x = sym(1); repeat until x > 0",
    };

    for (int level = 0; level < kOptimizationLevels; ++level)
    {
        for (const char* source : cases)
        {
            StateRef state = newState();
            registerHooks(state.get());
            const int status = runTraced(state.get(), source, level, 1);
            REQUIRE_MESSAGE(status != LUA_OK, "O" << level << ": expected error for: " << source);
            CHECK_MESSAGE(topMessage(state.get()).find("dynamic condition in statement") != std::string::npos,
                "O" << level << ": unexpected error: " << topMessage(state.get()));
        }
    }
}

TEST_SUITE_END();
