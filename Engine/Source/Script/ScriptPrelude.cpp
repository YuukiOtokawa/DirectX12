#include "ScriptPrelude.h"

// Lua 側のクラスの仕組み。ScriptSystem が VM を作った直後に1回だけ実行する（チャンク名 "[AsteroidPrelude]"）
// スクリプトに見える API（Script / Type / Time / Input / ComponentBase）を変えたら、型定義 Engine/ScriptTypes/Asteroid.lua も直す
// 引数: C++ が用意した関数の表（native）。戻り値: C++ から呼ぶ関数の表（Asteroid）
//
// グローバルに公開するもの: Script, Type, Time, Input（GameObject / Transform / Vector3 / Log / print は C++ が登録する）
// 製品にも入るので、.lua ファイルではなく文字列として exe に埋め込む

namespace EngineCore::Script {

	const char* const ScriptPrelude = R"lua(
local native = ...

local Asteroid = {}
local classes = {}          -- クラス名 -> クラスの表
local instances = {}        -- インスタンスのハンドル（C++ の整数） -> インスタンスの表
local loading = false       -- スクリプトファイルのトップレベルを実行している間だけ true
Asteroid.classes = classes
Asteroid.instances = instances

-- プロパティ名に使えない名前（インスタンスのフィールドやコールバックとぶつかるため）
local reserved = {
    gameObject = true, transform = true, Property = true,
    Awake = true, Start = true, Update = true, LateUpdate = true, OnDestroy = true, OnReload = true,
}

local function readOnly(name, fields, getters)
    return setmetatable(fields, {
        __index = function(_, key)
            local getter = getters and getters[key]
            if getter then return getter() end
            error(name .. " has no field '" .. tostring(key) .. "'", 2)
        end,
        __newindex = function() error(name .. " is read-only", 2) end,
    })
end

-- 型 -------------------------------------------------------------------------

Type = readOnly("Type", {
    Number = "Number", Integer = "Integer", Boolean = "Boolean",
    String = "String", Vector3 = "Vector3", GameObject = "GameObject",
})

local typeCheck = {
    Number = function(v) return type(v) == "number" end,
    Integer = function(v) return math.type(v) == "integer" end,
    Boolean = function(v) return type(v) == "boolean" end,
    String = function(v) return type(v) == "string" end,
    Vector3 = function(v) return native.isVector3(v) end,
    GameObject = function(v) return v == nil or native.isGameObject(v) end,
}

local defaultOf = {
    Number = function() return 0.0 end,
    Integer = function() return 0 end,
    Boolean = function() return false end,
    String = function() return "" end,
    Vector3 = function() return Vector3.new(0, 0, 0) end,
    GameObject = function() return nil end,
}

-- Vector3 は userdata なので、インスタンスごとに別の値を持たせるために複製する
local function copyValue(value, typeName)
    if typeName == "Vector3" then
        return Vector3.new(value.x, value.y, value.z)
    end
    return value
end

-- コンポーネントのクラス -------------------------------------------------------

local ComponentBase = {}

-- Rotator:Property("speed", Type.Number, { default = 90, min = 0, max = 720, tooltip = "..." })
function ComponentBase:Property(name, typeName, options)
    if not loading then
        error("Property can only be called at the top level of a script file", 2)
    end
    if rawget(self, "__isComponentClass") ~= true then
        error("Property must be called on a class created by Script.Component()", 2)
    end
    if type(name) ~= "string" or name == "" then
        error("property name must be a non-empty string", 2)
    end
    if reserved[name] or name:sub(1, 2) == "__" then
        error("property name '" .. name .. "' is reserved", 2)
    end
    if self.__properties[name] then
        error("property '" .. name .. "' is already defined", 2)
    end
    local check = typeCheck[typeName]
    if not check then
        error("unknown property type '" .. tostring(typeName) .. "' for '" .. name .. "' (use Type.Number etc.)", 2)
    end
    if options == nil then
        options = {}
    elseif type(options) ~= "table" then
        error("options of '" .. name .. "' must be a table", 2)
    end

    local default = options.default
    if default == nil then
        default = defaultOf[typeName]()
    elseif typeName == "GameObject" then
        error("a GameObject property ('" .. name .. "') cannot have a default value", 2)
    elseif not check(default) then
        error("default value of '" .. name .. "' is not a " .. typeName, 2)
    end

    for _, key in ipairs({ "min", "max" }) do
        local limit = options[key]
        if limit ~= nil then
            if typeName ~= "Number" and typeName ~= "Integer" then
                error("'" .. key .. "' of '" .. name .. "' is only for Number / Integer", 2)
            end
            if type(limit) ~= "number" then
                error("'" .. key .. "' of '" .. name .. "' must be a number", 2)
            end
        end
    end
    if options.tooltip ~= nil and type(options.tooltip) ~= "string" then
        error("tooltip of '" .. name .. "' must be a string", 2)
    end

    self.__properties[name] = {
        name = name, type = typeName, default = default,
        min = options.min, max = options.max, tooltip = options.tooltip,
    }
    table.insert(self.__propertyOrder, name)
end

Script = readOnly("Script", {
    -- local Rotator = Script.Component()
    Component = function()
        if not loading then
            error("Script.Component() can only be called at the top level of a script file", 2)
        end
        local cls = { __isComponentClass = true, __properties = {}, __propertyOrder = {} }
        -- インスタンスはこの表をメタテーブルにする。クラスの表の中身を入れ替えても（ホットリロード）同じ表のまま使える
        cls.__instanceMeta = {
            __index = function(instance, key)
                if key == "transform" then
                    local gameObject = rawget(instance, "gameObject")
                    return gameObject and gameObject:GetComponent("Transform")
                end
                return cls[key]
            end,
            __tostring = function()
                return tostring(rawget(cls, "__className")) .. " (script component)"
            end,
        }
        return setmetatable(cls, { __index = ComponentBase })
    end,
})

-- 時間・入力 --------------------------------------------------------------------

Time = readOnly("Time", {}, {
    deltaTime = native.getDeltaTime,
    time = native.getTime,
    frameCount = native.getFrameCount,
})

Input = readOnly("Input", {
    GetKey = native.getKey,
    GetKeyDown = native.getKeyDown,
    GetKeyUp = native.getKeyUp,
    GetMouseButton = native.getMouseButton,
    GetMouseButtonDown = native.getMouseButtonDown,
    GetMouseButtonUp = native.getMouseButtonUp,
}, {
    mousePosition = native.getMousePosition,
    mouseDelta = native.getMouseDelta,
})

Scene = readOnly("Scene", {
    Load = native.loadScene,
    GetCurrentName = native.getCurrentSceneName,
})

-- C++ から呼ぶ関数 ---------------------------------------------------------------

function Asteroid.setLoading(value)
    loading = value
end

local function checkClass(name, cls)
    if type(cls) ~= "table" or rawget(cls, "__isComponentClass") ~= true then
        error(name .. ".lua must return the class created by Script.Component() (add 'return " .. name .. "' at the end)", 0)
    end
end

-- ファイルを実行した戻り値を、クラスとして登録する
function Asteroid.registerClass(name, cls)
    checkClass(name, cls)
    rawset(cls, "__className", name)
    classes[name] = cls
end

-- ホットリロード。登録済みのクラスの表の中身を、新しく実行したファイルの戻り値（newCls）で入れ替える
-- クラスの表そのものと __instanceMeta は使い続けるので、インスタンスはそのまま新しい関数を使う。インスタンスのフィールドは残る
-- プロパティ: 増えたもの・型が変わったものは既定値を入れる。消えたものはフィールドを残す。既定値だけ変わったものは今の値のまま
-- 戻り値: 型が変わったプロパティの名前の配列（C++ が Warning を出す）
function Asteroid.reloadClass(name, newCls)
    checkClass(name, newCls)
    local cls = classes[name]
    if not cls then
        Asteroid.registerClass(name, newCls)
        return {}
    end

    local oldProperties = rawget(cls, "__properties")
    local meta = rawget(cls, "__instanceMeta")

    -- 走査中に既存のキーへ nil を入れるのは Lua で許されている
    for key in pairs(cls) do
        rawset(cls, key, nil)
    end
    for key, value in pairs(newCls) do
        rawset(cls, key, value)
    end
    -- newCls が作った __instanceMeta（newCls を指している）は使わず、元のものを戻す（元のものは cls を指している）
    rawset(cls, "__instanceMeta", meta)
    rawset(cls, "__className", name)

    local newProperties = rawget(cls, "__properties")
    local typeChanged = {}
    for _, propertyName in ipairs(rawget(cls, "__propertyOrder")) do
        local old = oldProperties[propertyName]
        if old and old.type ~= newProperties[propertyName].type then
            table.insert(typeChanged, propertyName)
        end
    end

    for _, instance in pairs(instances) do
        if getmetatable(instance) == meta then
            for _, propertyName in ipairs(rawget(cls, "__propertyOrder")) do
                local property = newProperties[propertyName]
                local old = oldProperties[propertyName]
                if old == nil or old.type ~= property.type then
                    rawset(instance, propertyName, copyValue(property.default, property.type))
                end
            end
        end
    end
    return typeChanged
end

function Asteroid.createInstance(handle, name, gameObject)
    local cls = classes[name]
    if not cls then
        error("script class '" .. tostring(name) .. "' is not loaded", 0)
    end
    local instance = {}
    for _, propertyName in ipairs(cls.__propertyOrder) do
        local property = cls.__properties[propertyName]
        instance[propertyName] = copyValue(property.default, property.type)
    end
    instance.gameObject = gameObject
    setmetatable(instance, cls.__instanceMeta)
    instances[handle] = instance
end

function Asteroid.destroyInstance(handle)
    instances[handle] = nil
end

-- インスタンスのメソッド（Awake / Start / Update など）を呼ぶ。定義されていなければ何もしない
function Asteroid.call(handle, method, ...)
    local instance = instances[handle]
    if not instance then return end
    local f = instance[method]
    if type(f) ~= "function" then return end
    f(instance, ...)
end

return Asteroid
)lua";

}
