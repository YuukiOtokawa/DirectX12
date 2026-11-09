-- スクリプト機能 Phase 1 の動作確認用。起動時に1回だけ実行され、ログウィンドウに出力が出る
-- Phase 2 でファイルの書き方（コンポーネントのクラスを返す形）が変わるので、そのときに書き直すか消す

print("Hello from Lua", _VERSION, 1 + 2)
-- ログに出す文字列は ASCII にする（エディタの ImGui は日本語のフォントを読み込んでいないため）
Log.Info("Log.Info:", 42, true)
Log.Warning("Log.Warning:")

-- 無限ループの見張り（命令数フック）の負荷を見るための計算。
-- ログの "Loaded HelloLua.lua (… ms)" の時間を、見張りあり（エディタの既定）となしで比べる
local sum = 0
for i = 1, 2000000 do
    sum = sum + i % 7
end
print("benchmark sum", sum)
