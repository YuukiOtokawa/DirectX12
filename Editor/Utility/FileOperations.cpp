#include "Editor/Utility/FileOperations.h"

#include <Windows.h>
#include <shellapi.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <sstream>
#include <string_view>

#include <yaml-cpp/yaml.h>

#include "Engine/Source/Utility/ResourcePath.h"

namespace Editor::FileOperations {

    namespace {
        void SetError(std::string* outError, const std::string& message) {
            if (outError) {
                *outError = message;
            }
        }

        std::string ToUpperAscii(std::string_view value) {
            std::string result(value);
            std::transform(result.begin(), result.end(), result.begin(),
                [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
            return result;
        }

        bool IsReservedWindowsDeviceName(std::string_view stem) {
            static constexpr std::array<std::string_view, 22> kReservedNames = {
                "CON", "PRN", "AUX", "NUL",
                "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
                "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"
            };
            const std::string upper = ToUpperAscii(stem);
            return std::find(kReservedNames.begin(), kReservedNames.end(), upper) != kReservedNames.end();
        }

        bool IsLuaKeyword(std::string_view ident) {
            static constexpr std::array<std::string_view, 22> kKeywords = {
                "and", "break", "do", "else", "elseif", "end", "false", "for",
                "function", "goto", "if", "in", "local", "nil", "not", "or",
                "repeat", "return", "then", "true", "until", "while"
            };
            return std::find(kKeywords.begin(), kKeywords.end(), ident) != kKeywords.end();
        }
    } // namespace

    std::filesystem::path PathFromUtf8(const std::string& utf8) {
        return std::filesystem::path(reinterpret_cast<const char8_t*>(utf8.c_str()));
    }

    std::string PathToUtf8(const std::filesystem::path& path) {
        const auto u8 = path.generic_u8string();
        return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
    }

    std::wstring Utf8ToWide(const std::string& utf8) {
        if (utf8.empty()) {
            return {};
        }
        const int len = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
        if (len <= 0) {
            return {};
        }
        std::wstring wide(static_cast<size_t>(len), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), len);
        return wide;
    }

    std::string WideToUtf8(const std::wstring& wide) {
        if (wide.empty()) {
            return {};
        }
        const int len = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
        if (len <= 0) {
            return {};
        }
        std::string utf8(static_cast<size_t>(len), '\0');
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), utf8.data(), len, nullptr, nullptr);
        return utf8;
    }

    bool MoveToRecycleBin(const std::filesystem::path& path, std::string* outError) {
        std::error_code ec;
        if (!std::filesystem::exists(path, ec)) {
            SetError(outError, "Target path does not exist: " + PathToUtf8(path));
            return false;
        }

        std::filesystem::path absPath = std::filesystem::absolute(path, ec);
        if (ec) {
            absPath = path;
        }
        absPath.make_preferred();

        // SHFileOperationW はダブル NUL 終端の文字列を要求する
        std::wstring doubleNullPath = absPath.wstring();
        doubleNullPath.push_back(L'\0');

        SHFILEOPSTRUCTW fileOp{};
        fileOp.wFunc = FO_DELETE;
        fileOp.pFrom = doubleNullPath.c_str();
        fileOp.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;

        const int opResult = SHFileOperationW(&fileOp);
        if (opResult != 0 || fileOp.fAnyOperationsAborted) {
            SetError(outError, "Failed to move target to Recycle Bin (code: " + std::to_string(opResult) + ").");
            return false;
        }
        return true;
    }

    bool WriteTextFileUtf8(const std::filesystem::path& filePath, const std::string& content, std::string* outError) {
        if (!filePath.parent_path().empty()) {
            std::error_code dirEc;
            std::filesystem::create_directories(filePath.parent_path(), dirEc);
            if (dirEc) {
                SetError(outError, "Failed to create parent directory: " + PathToUtf8(filePath.parent_path()));
                return false;
            }
        }

        std::filesystem::path tmpPath = filePath;
        tmpPath += L".tmp";

        {
            std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
            if (!ofs.is_open()) {
                SetError(outError, "Failed to open temporary file for writing: " + PathToUtf8(tmpPath));
                return false;
            }
            ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
            ofs.flush();
            if (!ofs.good()) {
                ofs.close();
                std::error_code rmEc;
                std::filesystem::remove(tmpPath, rmEc);
                SetError(outError, "Failed to write file: " + PathToUtf8(filePath));
                return false;
            }
        }

        std::error_code ec;
        std::filesystem::rename(tmpPath, filePath, ec);
        if (ec) {
            std::error_code rmEc;
            std::filesystem::remove(tmpPath, rmEc);
            SetError(outError, "Failed to replace target file: " + PathToUtf8(filePath));
            return false;
        }
        return true;
    }

    bool ValidateFileName(const std::string& name, std::string* outError) {
        if (name.empty()) {
            SetError(outError, "Name cannot be empty.");
            return false;
        }
        if (name == "." || name == "..") {
            SetError(outError, "Name cannot be '.' or '..'.");
            return false;
        }
        if (name.back() == ' ' || name.back() == '.') {
            SetError(outError, "Name cannot end with a space or period.");
            return false;
        }

        static constexpr std::string_view kForbiddenChars = "\\/:*?\"<>|";
        for (const unsigned char ch : name) {
            if (ch < 0x20 || kForbiddenChars.find(static_cast<char>(ch)) != std::string_view::npos) {
                SetError(outError, "Name contains invalid characters (\\ / : * ? \" < > |).");
                return false;
            }
        }

        const size_t firstDot = name.find('.');
        const std::string_view stem = (firstDot == std::string::npos)
            ? std::string_view(name)
            : std::string_view(name).substr(0, firstDot);
        if (IsReservedWindowsDeviceName(stem)) {
            SetError(outError, "Name uses a reserved Windows device name.");
            return false;
        }

        return true;
    }

    bool IsPathUnderDirectory(const std::filesystem::path& target, const std::filesystem::path& baseDir) {
        return EngineCore::ResourcePath::IsPathUnderDirectory(target, baseDir);
    }

    std::string SanitizeLuaIdentifier(const std::string& name) {
        std::string result;
        result.reserve(name.size());

        for (const unsigned char ch : name) {
            if (std::isalnum(ch) || ch == '_') {
                result.push_back(static_cast<char>(ch));
            } else if (ch == ' ' || ch == '-') {
                if (result.empty() || result.back() != '_') {
                    result.push_back('_');
                }
            }
        }

        if (result.empty()) {
            return "NewScript";
        }
        if (std::isdigit(static_cast<unsigned char>(result.front()))) {
            result.insert(result.begin(), '_');
        }
        if (IsLuaKeyword(result)) {
            result.push_back('_');
        }
        return result;
    }

    std::string BuildDefaultSceneYaml(const std::string& sceneName) {
        YAML::Emitter out;
        out << YAML::BeginMap;
        out << YAML::Key << "version" << YAML::Value << 1;
        out << YAML::Key << "name" << YAML::Value << (sceneName.empty() ? std::string("Main") : sceneName);
        out << YAML::Key << "objects" << YAML::Value << YAML::BeginSeq;

        // 1. PostProcessManager
        out << YAML::BeginMap;
        out << YAML::Key << "id" << YAML::Value << 1;
        out << YAML::Key << "name" << YAML::Value << "PostProcessManager";
        out << YAML::Key << "active" << YAML::Value << true;
        out << YAML::Key << "components" << YAML::Value << YAML::BeginSeq;
        out << YAML::BeginMap;
        out << YAML::Key << "type" << YAML::Value << "Transform";
        out << YAML::Key << "position" << YAML::Value << YAML::Flow << YAML::BeginSeq << 0 << 0 << 0 << YAML::EndSeq;
        out << YAML::Key << "rotation" << YAML::Value << YAML::Flow << YAML::BeginSeq << 0 << 0 << 0 << YAML::EndSeq;
        out << YAML::Key << "scale" << YAML::Value << YAML::Flow << YAML::BeginSeq << 1 << 1 << 1 << YAML::EndSeq;
        out << YAML::EndMap;
        out << YAML::BeginMap;
        out << YAML::Key << "type" << YAML::Value << "PostProcessComponent";
        out << YAML::Key << "passes" << YAML::Value << YAML::Flow << YAML::BeginSeq << YAML::EndSeq;
        out << YAML::EndMap;
        out << YAML::EndSeq;
        out << YAML::EndMap;

        // 2. GameCamera
        out << YAML::BeginMap;
        out << YAML::Key << "id" << YAML::Value << 2;
        out << YAML::Key << "name" << YAML::Value << "GameCamera";
        out << YAML::Key << "active" << YAML::Value << true;
        out << YAML::Key << "components" << YAML::Value << YAML::BeginSeq;
        out << YAML::BeginMap;
        out << YAML::Key << "type" << YAML::Value << "Transform";
        out << YAML::Key << "position" << YAML::Value << YAML::Flow << YAML::BeginSeq << 0 << 4 << -10 << YAML::EndSeq;
        out << YAML::Key << "rotation" << YAML::Value << YAML::Flow << YAML::BeginSeq << -0.3 << 0 << 0 << YAML::EndSeq;
        out << YAML::Key << "scale" << YAML::Value << YAML::Flow << YAML::BeginSeq << 1 << 1 << 1 << YAML::EndSeq;
        out << YAML::EndMap;
        out << YAML::BeginMap;
        out << YAML::Key << "type" << YAML::Value << "Camera";
        out << YAML::Key << "fov" << YAML::Value << 60;
        out << YAML::Key << "near" << YAML::Value << 0.1;
        out << YAML::Key << "far" << YAML::Value << 1000;
        out << YAML::EndMap;
        out << YAML::EndSeq;
        out << YAML::EndMap;

        // 3. DirectionalLight
        out << YAML::BeginMap;
        out << YAML::Key << "id" << YAML::Value << 3;
        out << YAML::Key << "name" << YAML::Value << "DirectionalLight";
        out << YAML::Key << "active" << YAML::Value << true;
        out << YAML::Key << "components" << YAML::Value << YAML::BeginSeq;
        out << YAML::BeginMap;
        out << YAML::Key << "type" << YAML::Value << "Transform";
        out << YAML::Key << "position" << YAML::Value << YAML::Flow << YAML::BeginSeq << 0 << 5 << 0 << YAML::EndSeq;
        out << YAML::Key << "rotation" << YAML::Value << YAML::Flow << YAML::BeginSeq << -0.5 << 0.5 << 0 << YAML::EndSeq;
        out << YAML::Key << "scale" << YAML::Value << YAML::Flow << YAML::BeginSeq << 1 << 1 << 1 << YAML::EndSeq;
        out << YAML::EndMap;
        out << YAML::BeginMap;
        out << YAML::Key << "type" << YAML::Value << "Light";
        out << YAML::Key << "lightType" << YAML::Value << "Directional";
        out << YAML::Key << "color" << YAML::Value << YAML::Flow << YAML::BeginSeq << 1 << 1 << 1 << 1 << YAML::EndSeq;
        out << YAML::Key << "exposure" << YAML::Value << 1;
        out << YAML::Key << "shadowOrthoSize" << YAML::Value << 1;
        out << YAML::Key << "shadowFov" << YAML::Value << 90;
        out << YAML::Key << "shadowNear" << YAML::Value << 0.5;
        out << YAML::Key << "shadowFar" << YAML::Value << 100;
        out << YAML::EndMap;
        out << YAML::EndSeq;
        out << YAML::EndMap;

        out << YAML::EndSeq;
        out << YAML::EndMap;

        std::string result = out.c_str();
        result.push_back('\n');
        return result;
    }

    std::string BuildLuaScriptTemplate(const std::string& classNameOrFileStem) {
        const std::string className = SanitizeLuaIdentifier(classNameOrFileStem);
        std::ostringstream oss;
        oss << "local " << className << " = Class:Create(\"" << className << "\")\n\n"
            << "function " << className << ":Start()\n"
            << "end\n\n"
            << "function " << className << ":Update(dt)\n"
            << "end\n\n"
            << "return " << className << "\n";
        return oss.str();
    }

    std::string BuildHlslShaderTemplate() {
        return
            "#include \"Common.hlsli\"\n"
            "#include \"StandardMaterial.hlsli\"\n\n"
            "PS_INPUT vtx(VS_INPUT input)\n"
            "{\n"
            "    PS_INPUT output;\n\n"
            "    float4 worldPosition = mul(float4(input.Position, 1.0f), World);\n"
            "    output.Position = mul(worldPosition, View);\n"
            "    output.Position = mul(output.Position, Projection);\n\n"
            "    output.WorldPosition = worldPosition;\n"
            "    output.Normal = mul(float4(input.Normal, 0.0f), World);\n"
            "    output.TexCoord = input.TexCoord;\n"
            "    output.Color = input.Color;\n\n"
            "    return output;\n"
            "}\n\n"
            "PS_OUTPUT_GEOMETRY pix(PS_INPUT input)\n"
            "{\n"
            "    PS_OUTPUT_GEOMETRY output;\n\n"
            "    float3 N = normalize(input.Normal.xyz);\n"
            "    output.Color = TextureBaseColor.Sample(Sampler, input.TexCoord) * BaseColor;\n"
            "    output.Normal = EncodeNormalOct(N);\n"
            "    output.Material = float4(1.0f, Roughness, Metallic, Specular);\n"
            "    output.Emission = EmissionColor;\n\n"
            "    return output;\n"
            "}\n";
    }

} // namespace Editor::FileOperations
