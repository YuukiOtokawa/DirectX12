#include "ShaderMetadata.h"
#include "ShaderIncludeHandler.h"
#include "Engine/Source/Utility/ResourcePath.h"
#include "Engine/Source/Utility/BinaryStream.h"
#include "Engine/Source/Utility/Log.h"
#include <Windows.h>
#include <fstream>
#include <sstream>
#include <regex>
#include <iostream>
#include <filesystem>
#include <set>

namespace EngineCore::Render {

    // "#include "..."" を再帰的に展開したテキストを返す。読めなければ opened = false。
    // 探し方は D3D_COMPILE_STANDARD_FILE_INCLUDE と同じく「include を書いたファイルのフォルダから見たパス」。
    // 同じファイルは1回だけ展開する（include guard の代わり）。読めない include はそのまま残す
    static std::string ExpandIncludes(const std::filesystem::path& file, std::set<std::string>& visited, bool& opened) {
        opened = false;
        std::error_code ec;
        std::filesystem::path normalized = std::filesystem::weakly_canonical(file, ec);
        if (ec) normalized = file.lexically_normal();
        if (!visited.insert(normalized.string()).second) {
            opened = true;
            return "";
        }

        std::ifstream in(file);
        if (!in.is_open()) return "";
        opened = true;

        std::string result;
        std::string line;
        while (std::getline(in, line)) {
            // 行頭の空白、'#'、空白、"include"、空白、'"' の順に読む。// コメント内の #include は対象外
            size_t p = line.find_first_not_of(" \t");
            std::string includeName;
            if (p != std::string::npos && line[p] == '#') {
                p = line.find_first_not_of(" \t", p + 1);
                if (p != std::string::npos && line.compare(p, 7, "include") == 0) {
                    p = line.find_first_not_of(" \t", p + 7);
                    if (p != std::string::npos && line[p] == '"') {
                        size_t end = line.find('"', p + 1);
                        if (end != std::string::npos) includeName = line.substr(p + 1, end - p - 1);
                    }
                }
            }

            if (!includeName.empty()) {
                const std::filesystem::path resolvedChild = ResolveShaderIncludePath(file.parent_path(), includeName);
                if (!resolvedChild.empty()) {
                    bool childOpened = false;
                    std::string child = ExpandIncludes(resolvedChild, visited, childOpened);
                    if (childOpened) {
                        result += child;
                        result += "\n";
                        continue;
                    }
                }
            }
            result += line;
            result += "\n";
        }
        return result;
    }

    static size_t GetTypeSize(const std::string& type) {
        if (type == "float") return 4;
        if (type == "float2") return 8;
        if (type == "float3") return 12;
        if (type == "float4") return 16;
        return 0;
    }

    static Vector4 ParseDefaultValue(const std::string& type, std::string valStr); // 前方宣言

    // "1.0f" や " 0.5 " のような文字列を float に変換（f サフィックス・空白を許容）
    static float ParseFloatToken(std::string s) {
        s.erase(0, s.find_first_not_of(" \t\r\n"));
        s.erase(s.find_last_not_of(" \t\r\n") + 1);
        if (!s.empty() && (s.back() == 'f' || s.back() == 'F')) s.pop_back();
        try { return std::stof(s); } catch (...) { return 0.0f; }
    }

    // 行末コメント（例: " [Header(Surface)] [Range(0,1)] \"Base Color\" "）から
    // Unity風アノテーションを解析して prop に反映する
    static void ParsePropertyAttributes(const std::string& comment, ShaderProperty& prop) {
        if (comment.empty()) return;

        // 表示名: ダブルクォートで囲まれた文字列
        std::smatch m;
        std::regex nameRegex("\"([^\"]*)\"");
        if (std::regex_search(comment, m, nameRegex)) {
            prop.displayName = m[1].str();
        }

        // [Range(min,max)]
        std::regex rangeRegex(R"(\[\s*[Rr]ange\s*\(\s*([^,\)]+)\s*,\s*([^\)]+)\s*\)\s*\])");
        if (std::regex_search(comment, m, rangeRegex)) {
            prop.hasRange = true;
            prop.rangeMin = ParseFloatToken(m[1].str());
            prop.rangeMax = ParseFloatToken(m[2].str());
        }

        // [Header(Foo)]
        std::regex headerRegex(R"(\[\s*[Hh]eader\s*\(\s*([^\)]*?)\s*\)\s*\])");
        if (std::regex_search(comment, m, headerRegex)) {
            prop.header = m[1].str();
        }

        // [Default(...)]: HLSLのcbufferメンバは初期化子を書けないため、
        // コメントでデフォルト値を指定できるようにする
        std::regex defaultRegex(R"(\[\s*[Dd]efault\s*\(([^\)]*)\)\s*\])");
        if (std::regex_search(comment, m, defaultRegex)) {
            prop.defaultValue = ParseDefaultValue(prop.type, m[1].str());
        }

        // [Color] / [Vector]（明示指定はデフォルトを上書き）
        if (std::regex_search(comment, std::regex(R"(\[\s*[Cc]olor\s*\])"))) {
            prop.isColor = true;
        }
        if (std::regex_search(comment, std::regex(R"(\[\s*[Vv]ector\s*\])"))) {
            prop.isColor = false;
        }

        // [HDR]: カラーピッカーのまま 0..1 のクランプを外す（Unity の [HDR] 属性と同じ）。
        // 自己発光のように 1.0 を超える放射輝度を入れたいプロパティに付ける。
        if (std::regex_search(comment, std::regex(R"(\[\s*[Hh][Dd][Rr]\s*\])"))) {
            prop.isHDR = true;
            prop.isColor = true;   // HDR はカラー前提
        }
    }

    static Vector4 ParseDefaultValue(const std::string& type, std::string valStr) {
        // Trim
        valStr.erase(0, valStr.find_first_not_of(" \t\r\n"));
        valStr.erase(valStr.find_last_not_of(" \t\r\n") + 1);
        if (valStr.empty()) {
            if (type == "float4") return Vector4(1, 1, 1, 1); // Default white/opaque for vector
            return Vector4(0, 0, 0, 0);
        }

        if (type == "float") {
            if (!valStr.empty() && valStr.back() == 'f') valStr.pop_back();
            try {
                float v = std::stof(valStr);
                return Vector4(v, 0, 0, 0);
            } catch (...) {
                return Vector4(0, 0, 0, 0);
            }
        }
        else if (type == "float2" || type == "float3" || type == "float4") {
            std::regex numRegex(R"(-?\d*\.?\d+f?)");
            auto words_begin = std::sregex_iterator(valStr.begin(), valStr.end(), numRegex);
            auto words_end = std::sregex_iterator();

            float values[4] = { 0, 0, 0, 0 };
            int idx = 0;
            for (std::sregex_iterator i = words_begin; i != words_end && idx < 4; ++i) {
                std::string n = i->str();
                if (!n.empty() && n.back() == 'f') n.pop_back();
                try {
                    values[idx++] = std::stof(n);
                } catch (...) {}
            }
            if (type == "float4" && idx < 4) {
                if (idx == 3) values[3] = 1.0f; // Default alpha to 1
            }
            return Vector4(values[0], values[1], values[2], values[3]);
        }
        return Vector4(0, 0, 0, 0);
    }

    ShaderMetadata ParseShaderMetadata(const std::string& filePath) {
        ShaderMetadata metadata;

        if (EngineCore::ResourcePath::GetLayout() == EngineCore::ResourcePath::Layout::Distribution) {
            if (!LoadShaderMetadata(EngineCore::ResourcePath::ShaderMetadataFile(filePath), metadata)) {
                Log::Write(Log::Level::Warning, "Failed to load shader metadata: " + filePath);
            }
            metadata.shaderFilePath = filePath;
            return metadata;
        }

        metadata.shaderFilePath = filePath;

        // Extract shader name from file path
        size_t lastSlash = filePath.find_last_of("\\/");
        if (lastSlash != std::string::npos) {
            metadata.shaderName = filePath.substr(lastSlash + 1);
        } else {
            metadata.shaderName = filePath;
        }
        size_t lastDot = metadata.shaderName.find_last_of(".");
        if (lastDot != std::string::npos) {
            metadata.shaderName = metadata.shaderName.substr(0, lastDot);
        }

        // include 先（StandardMaterial.hlsli など）の cbuffer・テクスチャも対象にするため、展開してから解析する
        std::set<std::string> visited;
        bool opened = false;
        const std::filesystem::path fsShaderPath(reinterpret_cast<const char8_t*>(filePath.c_str()));
        std::string content = ExpandIncludes(fsShaderPath, visited, opened);
        if (!opened) {
            // プロパティ無し・大きさ0。PSO の作成も失敗するので、このシェーダーの物体は描かれない
            Log::Write(Log::Level::Warning, "Failed to open shader for metadata: " + filePath);
            return metadata;
        }

        // 1. Search for cbuffer
        // Target: cbuffer register(b3) OR with name containing "Material"/"Subset"
        // 見つからなければマテリアルの値なし（プロパティ0個・大きさ0）。テクスチャの解析は続ける
        std::regex cbufferRegex(R"(cbuffer\s+(\w+)\s*(?::\s*register\s*\(\s*b3\s*\))?\s*\{([^}]+)\})");
        std::smatch match;
        
        std::string cbufferContent = "";
        std::string searchString = content;
        
        while (std::regex_search(searchString, match, cbufferRegex)) {
            std::string name = match[1].str();
            std::string body = match[2].str();
            
            if (name.find("Material") != std::string::npos || 
                name.find("Subset") != std::string::npos || 
                match[0].str().find("register(b3)") != std::string::npos ||
                match[0].str().find("register( b3 )") != std::string::npos) {
                cbufferContent = body;
                break;
            }
            searchString = match.suffix().str();
        }

        // 2. Extract variables from cbuffer content（cbuffer が無ければ空のまま）
        //    末尾の行末コメント（// ...）も取り込み、アノテーション解析に使う
        std::regex propRegex(R"((float4|float3|float2|float)\s+(\w+)\s*(?:=\s*([^;]+?))?\s*;[ \t]*(//[^\r\n]*)?)");
        auto words_begin = std::sregex_iterator(cbufferContent.begin(), cbufferContent.end(), propRegex);
        auto words_end = std::sregex_iterator();

        for (std::sregex_iterator i = words_begin; i != words_end; ++i) {
            std::smatch m = *i;
            ShaderProperty prop;
            prop.type = m[1].str();
            prop.name = m[2].str();

            std::string defValStr = m[3].str();
            prop.size = GetTypeSize(prop.type);
            prop.defaultValue = ParseDefaultValue(prop.type, defValStr);
            prop.offset = 0;

            // アノテーション無し時のデフォルト色判定:
            // float4 は従来通りカラー、float2/float3 はベクトル
            prop.isColor = (prop.type == "float4");

            // 行末コメントから Unity風アノテーションを反映
            ParsePropertyAttributes(m[4].str(), prop);

            metadata.properties.push_back(prop);
        }

        // 3. Align variables according to HLSL Cbuffer packing rules
        size_t curr_offset = 0;
        for (auto& prop : metadata.properties) {
            size_t size = prop.size;
            // Check if variable crosses a 16-byte boundary
            if (curr_offset / 16 != (curr_offset + size - 1) / 16) {
                // Align to next 16-byte boundary
                curr_offset = ((curr_offset + 15) / 16) * 16;
            }
            prop.offset = curr_offset;
            curr_offset += size;
        }
        metadata.totalSize = ((curr_offset + 15) / 16) * 16;

        // 4. テクスチャプロパティ（register space1 のみ。space0はエンジン予約なので対象外）
        {
            std::regex texRegex(R"(Texture2D(?:<[^>]*>)?\s+(\w+)\s*:\s*register\s*\(\s*t(\d+)\s*,\s*space(\d+)\s*\)\s*;[ \t]*(//[^\r\n]*)?)");
            auto tb = std::sregex_iterator(content.begin(), content.end(), texRegex);
            auto te = std::sregex_iterator();
            for (std::sregex_iterator i = tb; i != te; ++i) {
                std::smatch tm = *i;
                unsigned int space = (unsigned int)std::stoul(tm[3].str());
                if (space == 0) continue; // エンジン予約(space0)は除外

                ShaderTextureProperty tp;
                tp.name = tm[1].str();
                tp.registerIndex = (unsigned int)std::stoul(tm[2].str());

                std::string comment = tm[4].str();
                std::smatch cm;
                if (std::regex_search(comment, cm, std::regex("\"([^\"]*)\"")))
                    tp.displayName = cm[1].str();
                if (std::regex_search(comment, cm, std::regex(R"(\[\s*[Hh]eader\s*\(\s*([^\)]*?)\s*\)\s*\])")))
                    tp.header = cm[1].str();

                metadata.textures.push_back(tp);
            }
        }

        return metadata;
    }

    namespace {
        constexpr uint32_t kShaderMetaMagic = 0x4D485341; // ファイル先頭のバイト列が "ASHM" になる
        constexpr uint32_t kShaderMetaVersion = 1;
    }

    bool SaveShaderMetadata(const std::string& filePath, const ShaderMetadata& metadata) {
        using namespace EngineCore::BinaryStream;
        std::ofstream out(filePath, std::ios::binary);
        if (!out) return false;

        WriteHeader(out, kShaderMetaMagic, kShaderMetaVersion);
        Write(out, metadata.shaderName);
        Write(out, static_cast<uint64_t>(metadata.totalSize));

        Write(out, static_cast<uint32_t>(metadata.properties.size()));
        for (const auto& prop : metadata.properties) {
            Write(out, prop.name);
            Write(out, prop.type);
            Write(out, static_cast<uint64_t>(prop.offset));
            Write(out, static_cast<uint64_t>(prop.size));
            Write(out, prop.defaultValue);
            Write(out, prop.displayName);
            Write(out, prop.header);
            Write(out, prop.isColor);
            Write(out, prop.isHDR);
            Write(out, prop.hasRange);
            Write(out, prop.rangeMin);
            Write(out, prop.rangeMax);
        }

        Write(out, static_cast<uint32_t>(metadata.textures.size()));
        for (const auto& tex : metadata.textures) {
            Write(out, tex.name);
            Write(out, tex.registerIndex);
            Write(out, tex.displayName);
            Write(out, tex.header);
        }

        return static_cast<bool>(out);
    }

    bool LoadShaderMetadata(const std::string& filePath, ShaderMetadata& metadata) {
        using namespace EngineCore::BinaryStream;
        std::ifstream in(filePath, std::ios::binary);
        if (!in || !ReadHeader(in, kShaderMetaMagic, kShaderMetaVersion)) return false;

        uint64_t totalSize = 0;
        uint32_t count = 0;
        if (!Read(in, metadata.shaderName) || !Read(in, totalSize) || !Read(in, count)) return false;
        metadata.totalSize = static_cast<size_t>(totalSize);

        metadata.properties.resize(count);
        for (auto& prop : metadata.properties) {
            uint64_t offset = 0, size = 0;
            bool ok = Read(in, prop.name) && Read(in, prop.type) && Read(in, offset) && Read(in, size)
                && Read(in, prop.defaultValue) && Read(in, prop.displayName) && Read(in, prop.header)
                && Read(in, prop.isColor) && Read(in, prop.isHDR) && Read(in, prop.hasRange)
                && Read(in, prop.rangeMin) && Read(in, prop.rangeMax);
            if (!ok) return false;
            prop.offset = static_cast<size_t>(offset);
            prop.size = static_cast<size_t>(size);
        }

        if (!Read(in, count)) return false;
        metadata.textures.resize(count);
        for (auto& tex : metadata.textures) {
            if (!Read(in, tex.name) || !Read(in, tex.registerIndex) || !Read(in, tex.displayName) || !Read(in, tex.header))
                return false;
        }
        return true;
    }
}
