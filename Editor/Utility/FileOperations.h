#pragma once

#include <filesystem>
#include <string>

namespace Editor::FileOperations {

    // UTF-8 / UTF-16 / path 変換ユーティリティ
    std::filesystem::path PathFromUtf8(const std::string& utf8);
    std::string PathToUtf8(const std::filesystem::path& path);
    std::wstring Utf8ToWide(const std::string& utf8);
    std::string WideToUtf8(const std::wstring& wide);

    // Windows のゴミ箱へ移動する（SHFileOperationW + FO_DELETE + FOF_ALLOWUNDO）
    bool MoveToRecycleBin(const std::filesystem::path& path, std::string* outError = nullptr);

    // UTF-8 テキストを一時ファイル経由でアトミックに書き出す
    bool WriteTextFileUtf8(const std::filesystem::path& filePath, const std::string& content, std::string* outError = nullptr);

    // ファイル名・フォルダ名の妥当性検証
    // 空文字、"."/".."、末尾スペース/ドット、禁止文字 \/:*?"<>|、制御文字、予約デバイス名（CON 等）を拒否
    bool ValidateFileName(const std::string& name, std::string* outError = nullptr);

    // target が baseDir 配下にあるか検証する（weakly_canonical によるトラバーサル防止）
    bool IsPathUnderDirectory(const std::filesystem::path& target, const std::filesystem::path& baseDir);

    // Lua 識別子サニタイズ＆各種アセットテンプレート生成
    std::string SanitizeLuaIdentifier(const std::string& name);
    std::string BuildDefaultSceneYaml(const std::string& sceneName = "Main");
    std::string BuildLuaScriptTemplate(const std::string& classNameOrFileStem);
    std::string BuildHlslShaderTemplate();

} // namespace Editor::FileOperations
