---@meta
-- エンジンが Lua に公開している API の型定義（lua-language-server 用。仕様書「スクリプト機能」Phase 6）
-- VS Code の拡張機能「Lua」（sumneko.lua）が、リポジトリ直下の .luarc.json の workspace.library 経由で読む
-- 実行には使わない（エディタ・ScriptCompiler はこのファイルを読まない）
--
-- 手で書いているので、次のファイルを変えたらここも直すこと:
--   Engine/Source/Script/ScriptBindings.cpp（Vector3 / GameObject / Transform / キー名）
--   Engine/Source/Script/ScriptPrelude.cpp（Script / Type / Time / Input / ComponentBase）
--   Engine/Source/Script/ScriptSystem.cpp（Log / print、使えない標準ライブラリ）

-- ============================================================================
-- Vector3
-- ============================================================================

---3 要素のベクトル（C++ の Vector3。各要素は float なので、Lua の数（double）より精度が低い）
---@class Vector3
---@field x number
---@field y number
---@field z number
---@operator add(Vector3): Vector3
---@operator sub(Vector3): Vector3
---@operator mul(number): Vector3
---@operator div(number): Vector3
---@operator unm: Vector3
Vector3 = {}

---ベクトルを作る。引数を省くと (0, 0, 0)
---@param x number
---@param y number
---@param z number
---@return Vector3
---@overload fun(): Vector3
function Vector3.new(x, y, z) end

---長さ
---@return number
function Vector3:Length() end

---同じ向きで長さ 1 のベクトル（新しい値を返す。自分は変わらない）
---@return Vector3
function Vector3:Normalize() end

---内積
---@param other Vector3
---@return number
function Vector3:Dot(other) end

---外積
---@param other Vector3
---@return Vector3
function Vector3:Cross(other) end

---線形補間。t = 0 で自分、t = 1 で other
---@param other Vector3
---@param t number
---@return Vector3
function Vector3:Lerp(other, t) end

-- ============================================================================
-- GameObject / Transform
-- ============================================================================

---GameObject への参照。破棄された後に使うとエラーになる（IsValid で確かめられる）
---@class GameObject
---@field name string
---@field active boolean
---@field id integer 読み取りだけ
GameObject = {}

---まだ破棄されていないか
---@return boolean
function GameObject:IsValid() end

---型名でコンポーネントを探す。"Transform" なら Transform、Lua のクラス名ならそのインスタンス（self と同じ表）。
---見つからないとき・Lua に公開していない C++ のコンポーネントは nil
---@param typeName string
---@return any
---@overload fun(self: GameObject, typeName: "Transform"): Transform?
function GameObject:GetComponent(typeName) end

---型名でコンポーネントを追加する。Lua のクラスなら、追加した時点で Awake が呼ばれる。返り値は GetComponent と同じ
---知らない型名ならエラー
---@param typeName string
---@return any
function GameObject:AddComponent(typeName) end

---破棄を予約する。実際の破棄は次のフレームの最初で、その直前に OnDestroy が呼ばれる
function GameObject:Destroy() end

---名前が一致する最初の GameObject。無ければ nil
---@param name string
---@return GameObject?
function GameObject.Find(name) end

---Transform を付けた GameObject を作る。name を省くと "GameObject"
---@param name? string
---@return GameObject
function GameObject.Create(name) end

---位置・回転・拡大縮小
---@class Transform
---@field position Vector3
---@field rotation Vector3 オイラー角（ラジアン）
---@field scale Vector3
---@field forward Vector3 読み取りだけ
---@field right Vector3 読み取りだけ
---@field up Vector3 読み取りだけ
---@field gameObject GameObject 読み取りだけ

-- ============================================================================
-- スクリプトのクラス
-- ============================================================================

---Class:Property の型
---@alias PropertyType "Number"|"Integer"|"Boolean"|"String"|"Vector3"|"GameObject"

---プロパティの型の名前（Rotator:Property("speed", Type.Number) のように使う）
---@class TypeNames
---@field Number "Number" 小数（Lua の number）
---@field Integer "Integer" 整数
---@field Boolean "Boolean"
---@field String "String"
---@field Vector3 "Vector3"
---@field GameObject "GameObject" 初期値は持てない（常に nil から始まる）
---@type TypeNames
Type = {}

---Class:Property の options
---@class PropertyOptions
---@field default? any 初期値。型に合わない値はエラー。省くと型ごとの既定値（0、false、""、(0, 0, 0)、nil）
---@field min? number Number / Integer だけ
---@field max? number Number / Integer だけ
---@field tooltip? string Inspector でマウスを乗せたときの説明

---Script.Component() で作るクラスの元。クラスには次の関数を定義できる（どれも省略可）:
---  Awake()         付けられたとき（スクリプト実行が OFF でも呼ばれる）
---  Start()         スクリプト実行が ON のときの、最初の Update の直前に1回
---  Update(dt)      毎フレーム。dt は前のフレームからの秒数
---  LateUpdate(dt)  毎フレーム、全オブジェクトの Update の後
---  OnDestroy()     GameObject が破棄される直前
---  OnReload()      ホットリロードでクラスが入れ替わった後（エディタだけ）
---
---クラスの型を補完に使うには、宣言の前に `---@class Rotator : ComponentBase` と書く。
---Property で宣言したプロパティは自動では補完に出ないので、`---@field speed number` のように書く。
---@class ComponentBase
---@field gameObject GameObject 付いている GameObject
---@field transform Transform 付いている GameObject の Transform
local ComponentBase = {}

---プロパティ（Inspector に出て、編集できるフィールド）を宣言する。ファイルのトップレベルでだけ呼べる
---例: Rotator:Property("speed", Type.Number, { default = 90, min = 0, max = 720, tooltip = "degrees per second" })
---@param name string プロパティ名（gameObject / transform / コールバック名 / "__" で始まる名前は使えない）
---@param typeName PropertyType Type.Number など
---@param options? PropertyOptions
function ComponentBase:Property(name, typeName, options) end

---@class ScriptNamespace
Script = {}

---コンポーネントのクラスを作る。ファイルのトップレベルで1回呼び、ファイルの最後で return する。
---クラス名はファイル名（Rotator.lua なら Rotator）
---@return ComponentBase
function Script.Component() end

-- ============================================================================
-- 時間・入力・ログ
-- ============================================================================

---@class TimeNamespace
---@field deltaTime number 前のフレームからの秒数（読み取りだけ）
---@field time number 起動からの秒数（読み取りだけ）
---@field frameCount integer 起動からのフレーム数（読み取りだけ）
---@type TimeNamespace
Time = {}

---キー名。大文字小文字は区別しない（"space" でもよい。ここには代表の書き方だけを並べている）
---@alias KeyName
---| "A" | "B" | "C" | "D" | "E" | "F" | "G" | "H" | "I" | "J" | "K" | "L" | "M"
---| "N" | "O" | "P" | "Q" | "R" | "S" | "T" | "U" | "V" | "W" | "X" | "Y" | "Z"
---| "0" | "1" | "2" | "3" | "4" | "5" | "6" | "7" | "8" | "9"
---| "F1" | "F2" | "F3" | "F4" | "F5" | "F6" | "F7" | "F8" | "F9" | "F10" | "F11" | "F12"
---| "Space" | "Enter" | "Return" | "Escape" | "Esc" | "Tab" | "Backspace"
---| "Shift" | "LeftShift" | "RightShift"
---| "Ctrl" | "Control" | "LeftCtrl" | "RightCtrl"
---| "Alt" | "LeftAlt" | "RightAlt"
---| "Up" | "Down" | "Left" | "Right"
---| "Insert" | "Delete" | "Home" | "End" | "PageUp" | "PageDown"

---マウスのボタン。0 = 左、1 = 右、2 = 中
---@alias MouseButton 0|1|2

---入力。エディタでは Game View にフォーカスがあるときだけ届く（それ以外は何も押されていない扱い）
---@class InputNamespace
---@field mousePosition Vector3 マウスの位置（z は 0。読み取りだけ）
---@field mouseDelta Vector3 前のフレームからのマウスの移動量（z は 0。読み取りだけ）
Input = {}

---押されている間 true。知らないキー名はエラー
---@param key KeyName
---@return boolean
function Input.GetKey(key) end

---押されたフレームだけ true
---@param key KeyName
---@return boolean
function Input.GetKeyDown(key) end

---離されたフレームだけ true
---@param key KeyName
---@return boolean
function Input.GetKeyUp(key) end

---@param button MouseButton
---@return boolean
function Input.GetMouseButton(button) end

---@param button MouseButton
---@return boolean
function Input.GetMouseButtonDown(button) end

---@param button MouseButton
---@return boolean
function Input.GetMouseButtonUp(button) end

---エンジンのログ（エディタのログウィンドウ。Player は Visual Studio の出力ウィンドウ）に出す。
---引数は print と同じく文字列にしてタブでつなぐ。ImGui は日本語のフォントを読み込んでいないので、ASCII で書く
---@class LogNamespace
Log = {}

---@param ... any
function Log.Info(...) end

---@param ... any
function Log.Warning(...) end

---@param ... any
function Log.Error(...) end

-- ============================================================================
-- シーン
-- ============================================================================

---シーンの切り替え・情報取得
---@class SceneNamespace
Scene = {}

---次のフレーム境界で指定したシーンへ切り替える。
---Assets/Scenes/ 基準の名前（拡張子 .scene.yaml は省略可、サブフォルダ指定も可）。
---例: Scene.Load("Stage1")
---@param sceneName string
function Scene.Load(sceneName) end

---現在開いているシーンの名前（拡張子なし）。未保存シーンなら ""
---@return string
function Scene.GetCurrentName() end

-- 標準ライブラリについて:
--   開いているのは base / table / string / math / utf8 / coroutine だけ。io / os / package / debug は使えない（.luarc.json で補完からも外している）
--   base の load / loadfile / dofile は消してある（ファイルやバイトコードを読めないようにするため）
--   print はエンジンのログ（Info）に出る
