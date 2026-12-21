#pragma once

#include "world.h"
#include <stddef.h>

struct WorldData;

// Each script table slot is a packed handle and a Luau registry reference.
#pragma pack(push, 1)
struct ScriptSlot
{
    uint64_t entity;
    int32_t ref;
};
#pragma pack(pop)

struct ScriptContext
{
    WorldData* world;
    uint8_t padding[16];
    int8_t* control;
    ScriptSlot* slots;
    size_t count;
    size_t mask;
};

struct Lua
{
    uint8_t padding[0x78];
    ScriptContext* context;
};

using LuaCallback = int32_t (*)(Lua*);

// Use the game's VM, including its GC barriers, stack indices and four-float vector ABI.
// The VM entry points below move together by a checked per-version delta.
enum LuaIndex : int32_t
{
    luaRegistry = -10000,
    luaGlobals = -10002,
    luaFirstUpvalue = luaGlobals - 1,
    luaEntityTag = 1,
    luaStringType = 5,
    luaTableType = 6,
    luaFunctionType = 7,
};

enum LuaEntry : uint32_t
{
    luaRaiseErrorRva = 0x2C4C2E0,
    luaGetTopRva = 0x2C4D010,
    luaSetTopRva = 0x2C4D040,
    luaPushValueRva = 0x2C4D0B0,
    luaTypeRva = 0x2C4D8E0,
    luaToNumberRva = 0x2C4DC40,
    luaToUnsignedRva = 0x2C4DD80,
    luaToVectorRva = 0x2C4DE20,
    luaToBooleanRva = 0x2C4DEA0,
    luaToStringRva = 0x2C4DF20,
    luaToTaggedEntityRva = 0x2C4E410,
    luaPushNumberRva = 0x2C4E800,
    luaPushVectorRva = 0x2C4E880,
    luaPushStringRva = 0x2C4E8B0,
    luaPushClosureRva = 0x2C4EAD0,
    luaPushBooleanRva = 0x2C4EBD0,
    luaPushTaggedEntityRva = 0x2C4EC50,
    luaGetFieldRva = 0x2C4F030,
    luaGetArrayItemRva = 0x2C4F1D0,
    luaCreateTableRva = 0x2C4F290,
    luaSetReadonlyRva = 0x2C4F320,
    luaIsReadonlyRva = 0x2C4F3B0,
    luaSetFieldRva = 0x2C4F6E0,
    luaProtectedCallRva = 0x2C4FC90,
};

struct LuaApi
{
    using RaiseError = void (*)(Lua*, char*, ...);
    using GetTop = int32_t (*)(Lua*);
    using SetTop = void (*)(Lua*, int32_t);
    using PushValue = void (*)(Lua*, int32_t);
    using Type = int32_t (*)(Lua*, int32_t);
    using ToNumber = double (*)(Lua*, int32_t, int32_t*);
    using ToUnsigned = uint32_t (*)(Lua*, int32_t, int32_t*);
    using ToVector = float* (*)(Lua*, int32_t);
    using ToBoolean = int32_t (*)(Lua*, int32_t);
    using ToString = char* (*)(Lua*, int32_t, size_t*);
    using ToTaggedEntity = Entity (*)(Lua*, int32_t, int32_t);
    using PushNumber = void (*)(Lua*, double);
    using PushVector = void (*)(Lua*, float, float, float, float);
    using PushString = void (*)(Lua*, char*, size_t);
    using PushClosure = void (*)(Lua*, LuaCallback, char*, int32_t, void*);
    using PushBoolean = void (*)(Lua*, int32_t);
    using PushTaggedEntity = void (*)(Lua*, Entity, int32_t);
    using GetField = int32_t (*)(Lua*, int32_t, char*);
    using GetArrayItem = int32_t (*)(Lua*, int32_t, int32_t);
    using CreateTable = void (*)(Lua*, int32_t, int32_t);
    using SetReadonly = void (*)(Lua*, int32_t, int32_t);
    using IsReadonly = int32_t (*)(Lua*, int32_t);
    using SetField = void (*)(Lua*, int32_t, char*);
    using ProtectedCall = int32_t (*)(Lua*, int32_t, int32_t, int32_t);

    RaiseError raiseError;
    GetTop getTop;
    SetTop setTop;
    PushValue pushValue;
    Type type;
    ToNumber toNumber;
    ToUnsigned toUnsigned;
    ToVector toVector;
    ToBoolean toBoolean;
    ToString toString;
    ToTaggedEntity toTaggedEntity;
    PushNumber pushNumber;
    PushVector pushVector;
    PushString pushString;
    PushClosure pushClosure;
    PushBoolean pushBoolean;
    PushTaggedEntity pushTaggedEntity;
    GetField getField;
    GetArrayItem getArrayItem;
    CreateTable createTable;
    SetReadonly setReadonly;
    IsReadonly isReadonly;
    SetField setField;
    ProtectedCall protectedCall;

    void bind(uintptr_t base)
    {
        raiseError = (RaiseError)(base + luaRaiseErrorRva);
        getTop = (GetTop)(base + luaGetTopRva);
        setTop = (SetTop)(base + luaSetTopRva);
        pushValue = (PushValue)(base + luaPushValueRva);
        type = (Type)(base + luaTypeRva);
        toNumber = (ToNumber)(base + luaToNumberRva);
        toUnsigned = (ToUnsigned)(base + luaToUnsignedRva);
        toVector = (ToVector)(base + luaToVectorRva);
        toBoolean = (ToBoolean)(base + luaToBooleanRva);
        toString = (ToString)(base + luaToStringRva);
        toTaggedEntity = (ToTaggedEntity)(base + luaToTaggedEntityRva);
        pushNumber = (PushNumber)(base + luaPushNumberRva);
        pushVector = (PushVector)(base + luaPushVectorRva);
        pushString = (PushString)(base + luaPushStringRva);
        pushClosure = (PushClosure)(base + luaPushClosureRva);
        pushBoolean = (PushBoolean)(base + luaPushBooleanRva);
        pushTaggedEntity = (PushTaggedEntity)(base + luaPushTaggedEntityRva);
        getField = (GetField)(base + luaGetFieldRva);
        getArrayItem = (GetArrayItem)(base + luaGetArrayItemRva);
        createTable = (CreateTable)(base + luaCreateTableRva);
        setReadonly = (SetReadonly)(base + luaSetReadonlyRva);
        isReadonly = (IsReadonly)(base + luaIsReadonlyRva);
        setField = (SetField)(base + luaSetFieldRva);
        protectedCall = (ProtectedCall)(base + luaProtectedCallRva);
    }
};

inline LuaApi vm{};

inline int32_t luaPcall(Lua* lua, int32_t args, int32_t results)
{
    return vm.protectedCall(lua, args, results, 0);
}

inline bool luaFlag(Lua* lua, int32_t index, bool def = false)
{
    if (vm.type(lua, index) <= 0)
        return def;

    return vm.toBoolean(lua, index) != 0;
}

inline int32_t luaNumber(Lua* lua, double value)
{
    vm.pushNumber(lua, value);
    return 1;
}
