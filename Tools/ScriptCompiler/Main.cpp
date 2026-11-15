// ScriptCompiler.exe <スクリプトのフォルダ> <出力するパック> [--strip]
// フォルダ以下の .lua をすべて Lua のバイトコードにして、1つのパックにまとめる（仕様書「スクリプト機能」Phase 5）
// Player.vcxproj がリソースのコンパイルの前に実行し、パックを AsteroidPlayer.exe のリソースとして埋め込む
//
// パックの形式（リトルエンディアン）:
//   "ASCR"、形式の版 uint32、項目数 uint32
//   各項目: パスの長さ uint32、パス（UTF-8、'/' 区切りの相対パス）、バイトコードの長さ uint32、バイトコード
// 読む側は Engine/Source/Script/ScriptSystem.cpp の LoadScriptsFromPack。形式を変えたら両方を直す
//
// 構文エラー・クラス名（ファイル名）の重複があれば、出力せずに終了コード 1 で終わる（Player のビルドを失敗させる）

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include "lua.hpp"

namespace fs = std::filesystem;

namespace {

	constexpr char PackMagic[4] = { 'A', 'S', 'C', 'R' };
	constexpr std::uint32_t PackVersion = 1;

	std::string ToUtf8(const fs::path& path) {
		const std::u8string text = path.generic_u8string();
		return std::string(reinterpret_cast<const char*>(text.data()), text.size());
	}

	bool IsLuaFile(const fs::path& path) {
		std::wstring extension = path.extension().wstring();
		std::transform(extension.begin(), extension.end(), extension.begin(),
			[](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
		return extension == L".lua";
	}

	bool ReadFile(const fs::path& path, std::string& out) {
		std::ifstream stream(path, std::ios::binary);
		if (!stream) {
			return false;
		}
		out.assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
		// エディタが付ける UTF-8 の BOM は Lua の構文エラーになるので外す（エンジンの読み込みと同じ）
		if (out.size() >= 3 && out.compare(0, 3, "\xEF\xBB\xBF") == 0) {
			out.erase(0, 3);
		}
		return true;
	}

	void AppendUInt32(std::string& out, std::uint32_t value) {
		for (int i = 0; i < 4; ++i) {
			out.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
		}
	}

	int AppendChunk(lua_State*, const void* data, size_t size, void* userData) {
		static_cast<std::string*>(userData)->append(static_cast<const char*>(data), size);
		return 0;
	}

	// エラーを Visual Studio のエラー一覧に出る形（"<ファイル>(<行>): error LUA: <内容>"）で出す
	// Lua のエラー文は "<チャンク名>:<行>: <内容>"。チャンク名は相対パスなので、フルパスに置き換える
	void ReportError(const fs::path& path, const std::string& chunkName, const std::string& message) {
		std::string location = ToUtf8(path);
		std::string text = message;
		const std::string prefix = chunkName + ":";
		if (message.compare(0, prefix.size(), prefix) == 0) {
			const size_t lineEnd = message.find(':', prefix.size());
			if (lineEnd != std::string::npos && lineEnd > prefix.size()) {
				const std::string line = message.substr(prefix.size(), lineEnd - prefix.size());
				if (std::all_of(line.begin(), line.end(), [](char c) { return c >= '0' && c <= '9'; })) {
					location += "(" + line + ")";
					text = message.substr(lineEnd + 1);
					if (!text.empty() && text[0] == ' ') text.erase(0, 1);
				}
			}
		}
		std::cerr << location << ": error LUA: " << text << std::endl;
	}

	// 内容が同じなら書き換えない（リソースの再コンパイルと exe の再リンクを避ける）
	bool WriteIfChanged(const fs::path& path, const std::string& data, bool& written) {
		written = false;
		std::string current;
		std::error_code ec;
		if (fs::exists(path, ec) && ReadFile(path, current) && current == data) {
			return true;
		}
		if (path.has_parent_path()) {
			fs::create_directories(path.parent_path(), ec);
		}
		std::ofstream stream(path, std::ios::binary | std::ios::trunc);
		if (!stream) {
			return false;
		}
		stream.write(data.data(), static_cast<std::streamsize>(data.size()));
		written = static_cast<bool>(stream);
		return written;
	}
}

int wmain(int argc, wchar_t** argv) {
	if (argc < 3) {
		std::cerr << "usage: ScriptCompiler <script folder> <output pack> [--strip]" << std::endl;
		return 1;
	}
	const fs::path sourceDir = argv[1];
	const fs::path outputPath = argv[2];
	bool strip = false;
	for (int i = 3; i < argc; ++i) {
		if (std::wcscmp(argv[i], L"--strip") == 0) {
			strip = true;
		}
		else {
			std::wcerr << L"ScriptCompiler: error: unknown option " << argv[i] << std::endl;
			return 1;
		}
	}

	// .lua をパス順に集める（エンジンの読み込みと同じ順。クラス名が重複したときにどちらを報告するかを決めるため）
	std::vector<fs::path> files;
	std::error_code ec;
	if (fs::is_directory(sourceDir, ec)) {
		for (fs::recursive_directory_iterator it(sourceDir, ec), end; !ec && it != end; it.increment(ec)) {
			std::error_code fileError;
			if (it->is_regular_file(fileError) && IsLuaFile(it->path())) {
				files.push_back(it->path());
			}
		}
		if (ec) {
			std::cerr << ToUtf8(sourceDir) << ": error LUA: failed to list scripts: " << ec.message() << std::endl;
			return 1;
		}
	}
	else {
		// スクリプトが無くても Player は作れるよう、空のパックを出す
		std::cout << "ScriptCompiler: warning: script folder not found: " << ToUtf8(sourceDir) << std::endl;
	}
	std::sort(files.begin(), files.end());

	lua_State* L = luaL_newstate();
	if (!L) {
		std::cerr << "ScriptCompiler: error: failed to create a Lua state" << std::endl;
		return 1;
	}

	std::string pack(PackMagic, sizeof(PackMagic));
	AppendUInt32(pack, PackVersion);
	AppendUInt32(pack, static_cast<std::uint32_t>(files.size()));

	std::map<std::string, fs::path> classOwners;
	bool failed = false;
	for (const fs::path& path : files) {
		std::error_code relativeError;
		const fs::path relative = fs::relative(path, sourceDir, relativeError);
		const std::string chunkName = ToUtf8(relativeError ? path.filename() : relative);
		const std::string className = ToUtf8(path.stem());

		const auto owner = classOwners.find(className);
		if (owner != classOwners.end()) {
			std::cerr << ToUtf8(path) << ": error LUA: class '" << className << "' is already defined by "
				<< ToUtf8(owner->second) << std::endl;
			failed = true;
			continue;
		}
		classOwners[className] = path;

		std::string source;
		if (!ReadFile(path, source)) {
			std::cerr << ToUtf8(path) << ": error LUA: failed to read the file" << std::endl;
			failed = true;
			continue;
		}

		// エンジンと同じチャンク名（"@Rotator.lua"）。strip しなければ、実行時のエラー文が "Rotator.lua:12: ..." になる
		const std::string name = "@" + chunkName;
		if (luaL_loadbufferx(L, source.data(), source.size(), name.c_str(), "t") != LUA_OK) {
			const char* message = lua_tostring(L, -1);
			ReportError(path, chunkName, message ? message : "(unknown error)");
			lua_settop(L, 0);
			failed = true;
			continue;
		}

		std::string bytecode;
		const int dumpStatus = lua_dump(L, AppendChunk, &bytecode, strip ? 1 : 0);
		lua_settop(L, 0);
		if (dumpStatus != 0 || bytecode.empty()) {
			std::cerr << ToUtf8(path) << ": error LUA: failed to dump the bytecode" << std::endl;
			failed = true;
			continue;
		}

		AppendUInt32(pack, static_cast<std::uint32_t>(chunkName.size()));
		pack += chunkName;
		AppendUInt32(pack, static_cast<std::uint32_t>(bytecode.size()));
		pack += bytecode;
	}
	lua_close(L);

	if (failed) {
		return 1;
	}

	bool written = false;
	if (!WriteIfChanged(outputPath, pack, written)) {
		std::cerr << ToUtf8(outputPath) << ": error LUA: failed to write the pack" << std::endl;
		return 1;
	}
	std::cout << "ScriptCompiler: " << files.size() << " script(s)" << (strip ? " (stripped)" : "")
		<< (written ? " -> " : ", unchanged: ") << ToUtf8(outputPath) << std::endl;
	return 0;
}
