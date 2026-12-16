# Brickadia Luau Changes

This document describes Brickadia's modifications to Luau. The first commit on top of upstream
restores the integer type that upstream removed in 0.747 (luau-lang/rfcs#269), adapted to each
later release and nothing else. Every section below is one further commit, which carries the
change together with its tests and its section here.

## Tagged light userdata

Brickadia exposes objects, handles and components as tagged light userdata. Three VM changes
make them behave like typed objects.

### Per-tag metatables

Light userdata tags had no per-tag metatable support. Two new API functions
allow registering a metatable for a light userdata tag:

```c
void lua_setlightuserdatametatable(lua_State* L, int tag);
void lua_getlightuserdatametatable(lua_State* L, int tag);
```

These mirror `lua_setuserdatametatable` / `lua_getuserdatametatable`.
Reassignment is not supported. `tag` must be in range `[0, LUA_LUTAG_LIMIT)`.

Metamethod dispatch, generic `for` iteration, `getmetatable` (including its
fastcall), `typeof`'s `__type`, `lua_getmetatable`, and JIT fallback paths all
resolve the per-tag metatable for light userdata. Tags without a registered
metatable fall back to the type-wide light userdata metatable set through
`lua_setmetatable`, as upstream does for all light userdata. The heap validator
and heap enumeration treat the per-tag metatables as roots.

The interpreter's C `__index`/`__newindex` fast paths consult only userdata and
light userdata metatables, so a type metatable on vectors or strings never
shadows their built-in field access.

The VM's internal for-loop iterator values are light userdata tagged
`LU_TAG_ITERATOR`, which upstream defines as `LUA_UTAG_LIMIT`. That only lies
above the registerable light tags while both limits are equal (128 by default),
so it is `LUA_LUTAG_LIMIT` here; `IrLowering`'s `ForInManualAnnotation` expects
that value in its IR.

Note that `lua_pushlightuserdata(L, p)` assigns tag 0, so setting a metatable
for tag 0 affects all untagged light userdata.

### Liveness checks

A per-tag liveness callback makes dead handles falsy everywhere Luau tests
truthiness: `if`, `while`, `repeat`, `and`/`or`, `not`, `assert`,
`lua_toboolean`, and the results of `__eq`/`__lt`/`__le`, `table.sort`
comparators and `gsub` replacement functions. So `if handle then` tests
liveness directly. Everything else is unchanged: `x == nil` stays false,
`type()`, equality, and table keys behave as before, and generic `for`
termination remains nil-based.

```c
typedef int (*lua_LightUserdataLiveness)(void* p);
void lua_setlightuserdatalivenesscheck(lua_State* L, int tag, lua_LightUserdataLiveness check);
```

The callback runs inside the interpreter loop: it must not call into the VM,
error, yield, or allocate, and should be O(1). Reassignment is not supported.
Values of other types pay at most one extra predicted branch; every light
userdata truthiness test makes one out-of-line call, even for tags without a
check.

The type checker doesn't know about liveness: in `if h then ... else ... end`
it narrows `h` to `never` in the else branch.

Native codegen must not be enabled while liveness checks are registered; its
inlined truthiness operations still treat all light userdata as truthy.

### Direct access

Upstream's `lua_registeruserdatadirectaccess` lets the `GETUDATAKS`, `SETUDATAKS` and
`NAMECALLUDATA` instructions call a userdata tag's callbacks directly, with the key's atom,
instead of resolving `__index`/`__newindex`/`__namecall` through the metatable and calling
them. The same is registered per light tag:

```c
int lua_registerlightuserdatadirectaccess(lua_State* L, int tag, lua_UserdataDirectAccess get,
    lua_UserdataDirectAccess set, lua_UserdataDirectNamecall namecall);
```

The tag's metatable must be set first; as upstream, only metamethods it has are called
directly. Callbacks receive the light userdata's pointer as `data` and its tag as `utag`, and
run in the frame the metamethod would, so the receiver is at stack index 1. The per-instruction
`cachedslot` is shared with full userdata callbacks. Direct field getters remain full userdata
only, since they cannot raise errors for dead handles.

The per-tag tables for all three features live in `global_State` like upstream's per-tag
userdata tables, so the instructions' lookup is a bounds check and an index. With a raised
`LUA_LUTAG_LIMIT` (1024 in the longjmp test configuration) they make the main state allocation
larger than 32 KB, so `HugeFunctionLoadFailure` only fails allocations made by `luau_load`.

## Pre-throw cleanup callback

Luau errors `longjmp` (`LUA_USE_LONGJMP=1`) so modules hosting bindings don't
need C++ exceptions. Generated bindings stage C++ temporaries (TArray, TMap,
...) that must be destroyed when an error jumps out of them, so a per-thread
callback runs just before the jump:

```c
void lua_setprethrow(lua_State* L, void (*fn)(void*), void* data);
void lua_getprethrow(lua_State* L, void (**outfn)(void*), void** outdata);
void lua_clearprethrow(lua_State* L);
```

`luaD_throw` clears the handler and then calls `fn(data)`, so it runs at most
once. `lua_getprethrow` reads the current handler and userdata pointer (either
out pointer may be NULL) so a nested C++ helper can save and restore an outer
guard. `luaD_rawrunprotected` hides it for the duration of a protected region and
restores it afterwards, since an error caught inside the region never unwinds
the frame that installed it. `lua_resetthread` clears it, and new threads start
without one.

Contract for callers:

- Clear it before returning, and never keep it installed across calls that can
  run Luau code, because a nested binding would replace it. Besides the call
  functions, that includes `lua_gettable`/`lua_settable`, `lua_getfield`/
  `lua_setfield`, `luaL_tolstring`, `lua_equal`, `lua_lessthan` and
  `lua_concat` on values with metatables.
- `fn` runs at the throw site, possibly during an out-of-memory error in the
  middle of a table resize or stack reallocation, so it must not call into the
  VM (for example `lua_unref`).
- The object `fn` destroys must have no automatic destructor in any frame the
  jump crosses: `longjmp` runs those itself in code compiled with `/EH`
  (Unreal's editor builds) and skips them otherwise. Construct it in raw
  storage, and destroy it explicitly on the success path after clearing the
  handler.

## Native operators for 64-bit integers

Upstream's `integer` type only implements equality and exposes arithmetic through
`integer.*` functions. Brickadia adds native wrapping `+`, `-`, `*`, `^`, signed `/`,
floored `//` and `%`, unary negation, and signed ordering operators. Mixed
integer/number operations remain type errors. `^` uses wrapping exponentiation by
squaring and errors on negative exponents.

`/` truncates toward zero; `//` and `%` floor, so `(a // b) * b + a % b == a`.
Division and modulo by zero raise "division by zero". `INT64_MIN / -1` and
`INT64_MIN // -1` raise "integer overflow" (matching `integer.div` and
`integer.idiv`), while `INT64_MIN % -1` is 0 and `-INT64_MIN` wraps to `INT64_MIN`.

The new type solver types them too, only with `LuauIntegerType2`: arithmetic on
two integers gives `integer`, integer comparisons give `boolean`, and unary
minus accepts `number | integer` (TypeChecker2 and the builtin type functions).
The old solver still rejects every integer operator. Upstream's tests that
expected these operators to be errors (`integers.luau`,
`negating_a_non_literal_integer_gives_an_integer`, `typecheck_unary_minus`,
`unary_op_type_function_errors`) expect the operators instead.

## XXH3 string hash

`luaS_hash` and `BytecodeBuilder::getStringHash` use the low 32 bits of
`XXH3_64bits` instead of the Lua 5.1 shift-add-xor hash (with a lookup3-style
prefix mix for strings of 32 bytes or more). XXH3 is faster at every length and
mixes the low bits used for string table and table slot selection far better.
Both include `xxhash.h` with `XXH_INLINE_ALL` from `extern/xxhash` (v0.8.3,
unmodified); hosts building Luau themselves add that include path.
String table walks compare the stored hash before length and bytes.

Bytecode compiled with the old hash still runs correctly: the compiler's hash
only seeds the predicted slot of `GETTABLEKS`/`SETTABLEKS`/`NAMECALL`/
`GETGLOBAL`/`SETGLOBAL`, which the VM re-patches on the first miss.

Table traversal order follows the hash, so it differs from upstream's. Upstream's
bytecode, IR and constant-table dumps that print hashes or slots are updated to XXH3's
output, and the `pairs` assertions in `basic.luau` and `tables.luau` check what
scripts may rely on (array part first and in order; identical tables traverse
identically) instead of upstream's exact order.

Hosts that cache a string's hash (Brickadia's wire strings cache exactly
Luau's) can pass it in both directions instead of hashing twice:

```c
void lua_pushlstringhashed(lua_State* L, const char* s, size_t l, unsigned int hash);
const char* lua_tolstringhashed(lua_State* L, int idx, size_t* len, unsigned int* hash);
```

`hash` must equal `luaS_hash(s, l)`; assert builds check it, and a wrong hash
silently breaks interning in other builds. `lua_tolstringhashed` behaves as
`lua_tolstring` and also returns the string's stored hash; either out pointer
may be NULL. Upstream's salted interning table (`LuauSaltedInterningTable`,
`lua_setpointerencodekey`) salts only the bucket index, so the stored and exchanged
hash stays the unsalted `luaS_hash`.

## Type checking of content scripts

### Definition-file tables reject unknown fields in literals

Brickadia's content scripts fill in tables whose types come from definition files
(`Content.Projectile.define("X", { movement = { ... } })`). Width subtyping lets a misspelled
field through silently, so table types declared in a definition file (`Mode::Definition`) carry
`TableType::rejectsExtraProperties`. In strict mode, the new solver's TypeChecker2 reports a key a
table literal adds to such a table, unless the table has an indexer:

```
Unknown field 'movemeent' in ProjectileDef; did you mean 'movement'?
```

The suggestion is the closest declared field within `max(2, length / 3)` edits. Literals are
walked even when they already pass subtyping, nested tables included. Only this literal check
changes; subtyping and normalization keep width subtyping. `Substitution` copies the flag so
instantiated aliases (`ContentKind<ProjectileDef>`) keep it. Not covered: literals wrapped in
parentheses or `if`/`or` when passed to a call, definition tables inside intersections, and
non-strict files.

### Requiring a module that returns nothing gives nil

A module required only for its side effects (`require("./weapons/pistol")`) returns nothing.
Upstream reports "Module does not return exactly 1 value"; the new solver types such a require as
`nil` instead, matching Brickadia's runtime require, and `require_module_that_does_not_export`
expects that. The old solver is unchanged.

## Language server display

What `toString` and autocomplete show for Brickadia's definitions in the language server. None of
it changes what type checks, except the string library's signatures below.

### Alias names on non-table types

Upstream keeps an alias's name only on table types, so `AssetId<Thing>` (`type AssetId<T> = string`)
prints as `string` in hover and autocomplete. With the flag `DebugLuauAliasOrigins` set, a `Type`
carries a `TypeAliasOrigin`, the alias's name and the arguments it was instantiated with, and
`toString` prints that in place of the expansion wherever it would print a table alias's name.
The flag is off by default and nothing enables it but its owner: the `Debug` prefix keeps it out
of `--fflags=true` and of the hosts' "every `Luau*` flag" rule. The language server sets it at
startup, before it loads definitions. `ToStringOptions::aliasNames` defaults to the flag and turns
the printing off for one call.

The name goes on a copy of the aliased type, made for the alias (`ConstraintGenerator`) or for one
instantiation of it (`ConstraintSolver`'s alias expansion), never on the aliased type itself, which
other code shares. Only kinds that are compared by structure are copied (`canCarryAliasOrigin`):
primitives other than `nil`, singletons, functions, unions, intersections and negations. An alias
of an extern type or of a generic stays that type, and aliases of `any`, `unknown`, `never` and
`nil` stay the builtin types, which the solver compares by pointer. Those print as their expansion,
as do aliases of `typeof` and of type functions, which resolve after the alias is made. `Clone` and
`Substitution` carry the origin and treat its arguments as children.

With the flag set, an aliased primitive is not the builtin type's node
(`follow(ty) == builtinTypes->numberType` is false for `type N = number`), and a definition file's
alias of a builtin gets a documentation symbol of its own. Without it the type graph is upstream's.

### Layout of unions, intersections and tables

With `useLineBreaks`, the alternatives of a union or the parts of an intersection that exceed
`compositeTypesSingleLineLimit` still share a line while it stays within 80 characters. Otherwise
each takes a line, indented under what it belongs to, and the parentheses around an optional's
alternatives stand on lines of their own. Overloaded functions always take a line each.
`complex_unions_printed_on_multiple_lines`, `complex_intersections_printed_on_multiple_lines` and
`overloaded_functions_always_printed_on_multiple_lines` expect that.

`ToStringOptions::declarationOrder` prints a table's properties in the order they were declared
in, when every property records where it was declared. With `hideTableAliasExpansions`, named
tables are not searched for cycles even when `exhaustive` is set.

### Builtin parameter names and the string library

The builtin functions that `BuiltinDefinitions.cpp` builds by hand name their parameters
(`next(t, i)`, `setmetatable(t, mt)`, `assert(value, errorMessage)`, `string.find(s, pattern, ...)`),
so signature help shows them.

The string library's functions that upstream types with a self type (`len`, `rep`, `sub`, `split`,
`gsub`, `gmatch`, `packsize`) take a named first parameter instead, as `byte` and `find` already
did. This one changes checking: the expected type of each argument now lines up with its
parameter (a `gsub` replacement function is checked against the `repl` parameter), and
autocomplete marks `string:sub` as the wrong way to index, like `string:byte`;
`library_self_calls_are_invalid` expects that.

### Documentation symbols of definition files

`generateDocumentationSymbols` gave symbols to a global's own properties only. It now follows the
type and recurses into the tables and intersections its properties hold. A named table gets
`<package>/globaltype/<Name>` unless it already has a symbol, an unnamed one continues its
property's path, and a visited set stops at cycles.

### Implicit self

`ToStringOptions::hideFunctionSelfArgument` drops the first parameter of any function, not only
one with `hasSelf`, which is what a method call or `__call` passes implicitly. Autocomplete treats
a function whose first parameter is named `self` as a method, which covers methods declared in
table types, and when it suggests replacing `.` with `:` its parentheses recommendation counts the
implicit self.

## Userdata blocks without padding

Upstream extends every userdata larger than 16 bytes to a multiple of 16, so that the data of any
userdata of 16 bytes or more is 16-byte aligned. A 24-byte struct (`FVector`, `FRotator`: three
doubles) then takes a 48-byte block. Here a block is its 16-byte header and the data as it is, so
that struct takes 40 bytes and a 40-byte one takes 56 instead of 64. Larger sizes land in the size
classes they did before.

Data whose size is a multiple of 16 is still 16-byte aligned. That covers every C++ type that
needs it, since a type's size is a multiple of its alignment. Other sizes are 8-byte aligned, so a
host that keeps raw SIMD data in a userdata must size it in multiples of 16. Userdata with an
inline destructor (`lua_newuserdatadtor`) keeps upstream's padding, because the destructor stored
after the data makes its length no multiple of 16. `UserdataAlignment` expects both.

## Pages for userdata without destructors

A script doing struct math makes a temporary userdata for every result. Upstream frees each one
on its own: the sweep reads its type, looks up its tag's destructor and returns its block to its
page. 0.749 gave heap-allocated vectors pages of their own, swept in one pass over the page, and
the same is done here for userdata that needs nothing done to free it:

```c
void* lua_newuserdatataggedpod(lua_State* L, size_t sz, int tag);
```

It behaves as `lua_newuserdatataggedwithmetatable`, and the userdata it makes is an ordinary one
to everything but the allocator: metatable, marking, mark callbacks and direct access are
unchanged. Its block comes from a page set of its own (the `LUA_TUSERDATA` slot of
`taggedpageset`, with `lua_Page::flags` 2), which `luaM_sweepudatapage` sweeps with upstream's
vector page sweep, made to take the block size from the page.

- The tag must never be given a destructor. The collector does not call it for these userdata;
  only closing the state would.
- They are accounted to memory category 0 by the size of their block, and the `onallocate` and
  `onfree` callbacks are not called for them, as for vectors.
- Data over 1008 bytes has no size class and comes from the ordinary pages.

Brickadia's bindings allocate every bound struct without a C++ destructor this way.

## Skip callable `__index` during load-time import resolution

With a sandboxed environment (`safeenv`), `luau_load` pre-resolves `GETIMPORT`
chains (`A.B.C`) into the prototype's constant table. Upstream runs
`luaV_getimport` inside a `luaD_pcall`, which invokes callable `__index`
metamethods during load and permanently caches whatever value they returned at
load time. Brickadia exposes dynamic properties on global libraries through
callable `__index` getters (such as `Game.uptime`), which must be evaluated on
each access.

`resolveImportSafe` now walks tables and table-valued `__index` chains directly
(up to 100 steps to stop cycles) and leaves any import that reaches a non-table
or callable `__index` unresolved (`nil` in the import slot), so `GETIMPORT`
falls back to normal runtime lookup without calling `__index` at load time.
Upstream's `gc.luau` and `LazyLoadReleasesOwner` (`ReentrantBuildOfLastStub`),
which relied on load-time import resolution invoking `__index`, expect runtime
evaluation instead.

## Operator tracing hooks

Brickadia traces terrain scripts by running them on symbolic userdata values inside the Luau VM.
Luau metamethods cover arithmetic (`+`, `-`, `*`, `/`, `//`, `%`, `^`, unary `-`) but cannot
intercept comparisons returning non-booleans, `not`, `and`/`or`, `if ... then ... else ...`
expressions, dynamic table indexing by a userdata key, or builtin `LOP_FASTCALL` math calls.

A new compile option enables operator tracing per chunk without changing the VM or bytecode format:

```c
// In lua_CompileOptions and Luau::CompileOptions:
int traceOperators; // 0 by default
```

When `traceOperators` is non-zero, `Compiler` emits `LOP_GETIMPORT` calls (falling back to
`LOP_GETGLOBAL` past import limits) to host-provided global hooks instead of the native comparison,
branch, and dynamic-index instructions:

- `<`, `<=`, `>`, `>=`, `==`, `~=` call `__br_lt`, `__br_le`, `__br_gt`, `__br_ge`, `__br_eq`,
  `__br_ne` with `(lhs, rhs)`, and `not x` calls `__br_not(x)`.
- `and`/`or` and `if cond then a else b` expressions (including `if local`) call `__br_branch(cond)`,
  which returns `0` (static falsy), `1` (static truthy), or `2` (traced, must be truthy). Static
  values short-circuit as normal; traced values evaluate both sides and merge through
  `__br_and(l, r)`, `__br_or(l, r)`, or `__br_select(cond, a, b)`.
- Non-constant `t[i]` reads (including compound assignment LHS) call `__br_index(t, i)` in place of
  `LOP_GETTABLE`.
- Non-constant statement conditions (`if`, `while`, `repeat`, including `if local`/`while local`)
  pass through `__br_static(cond)` before jumping (and `if cond and false` does not elide `cond`),
  allowing the host to reject traced conditions in imperative control flow.
- `analyzeBuiltins` is skipped (both top-level and inlined) so calls like `math.sin` or `math.min`
  go through the global `math` table rather than `LOP_FASTCALL`.

When `traceOperators` is `0`, compiled bytecode is identical to upstream.

## Testing

Each change's own tests live in `tests/Brickadia.<Change>.test.cpp` (Luau.Conformance) or
`tests/Brickadia.<Change>.TypeInfer.test.cpp` (Luau.UnitTest), sharing `tests/Brickadia.Helpers.h`.
A glob at the end of `Sources.cmake` adds them to the test targets, so upstream's lists stay
untouched. Upstream tests whose expectations a change alters are updated in that change's commit.

`tools/brickadia-test.ps1` builds the suites and the CLIs with `LUAU_ENABLE_ASSERT`, in
upstream's configuration and in Brickadia's (`LUA_USE_LONGJMP=1`, raised light userdata tag
limit). It runs the unit, conformance and property tests with default flags and with
`--fflags=true`, and the golden suite, and fails on any failure or crash. The two upstream tests that rely on the VM
turning C++ exceptions thrown by callbacks into Lua errors are compiled out under
`LUA_USE_LONGJMP=1`, which doesn't do that. Pass `-FlagsSince <previous tag>` when syncing to list the flags added
and removed upstream: Brickadia enables every non-experimental `Luau*` flag, so new ones go
live without review otherwise.
