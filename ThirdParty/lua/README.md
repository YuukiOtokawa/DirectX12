# Lua 5.4.8

- 取得元: https://www.lua.org/ftp/lua-5.4.8.tar.gz（2026-11-09 取得）
- SHA-256: `4f18ddae154e793e46eeab727c59ef1c0c0c2b744e7b94219710d76f530629ae`（lua.org/ftp の値と一致）
- ライセンス: MIT（`LICENSE.txt`。`src/lua.h` の末尾と同じ文面）

`src/` は配布物の `src/` から、`main` を持つ `lua.c`（対話インタプリタ）と `luac.c`（コンパイラ）、`Makefile` を除いたもの。中身は変更していない。
`Lua.vcxproj` で C として静的ライブラリにし、`EngineCore.dll` にリンクする（`.agent/specs/スクリプト機能.md`）。
