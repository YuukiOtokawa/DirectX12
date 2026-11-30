#include "SceneSerializer.h"

#include <cstdint>
#include <filesystem>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <yaml-cpp/yaml.h>

#include "Engine/Source/Manager/ObjectManager.h"
#include "Engine/Source/Manager/ComponentFactory.h"
#include "Engine/Source/GameObject/GameObject.h"
#include "Engine/Source/Component/Component.h"
#include "Engine/Source/Component/Transform/Transform.h"
#include "Engine/Source/Component/Camera/Camera.h"
#include "Engine/Source/Component/Polygon/Light.h"
#include "Engine/Source/Component/Polygon/MeshFilter.h"
#include "Engine/Source/Component/Polygon/MeshField.h"
#include "Engine/Source/Component/Polygon/MeshRenderer.h"
#include "Engine/Source/Component/Polygon/FractalTreeRenderer.h"
#include "Engine/Source/Component/Polygon/SpriteRenderer.h"
#include "Engine/Source/Component/PostProcessComponent.h"
#include "Engine/Source/Render/Material.h"
#include "Engine/Source/Render/RenderManager.h"
#include "Engine/Source/Render/ShaderMetadata.h"
#include "Engine/Source/Script/ScriptComponent.h"
#include "Engine/Source/Script/ScriptSystem.h"
#include "Engine/Source/Utility/Log.h"
#include "Engine/Source/Utility/ResourcePath.h"
#include "Engine/Source/Utility/VectorClass.h"

namespace EngineCore::Scene {

	namespace {
		constexpr int kSceneFormatVersion = 1;

		void LogWarning(const std::string& message) {
			Log::Write(Log::Level::Warning, "[Scene] " + message);
		}

		// --- Vector / Enum 変換ヘルパー ---

		void EmitVector2(YAML::Emitter& out, const Vector2& v) {
			out << YAML::Flow << YAML::BeginSeq << v.x << v.y << YAML::EndSeq;
		}

		void EmitVector3(YAML::Emitter& out, const Vector3& v) {
			out << YAML::Flow << YAML::BeginSeq << v.x << v.y << v.z << YAML::EndSeq;
		}

		void EmitVector4(YAML::Emitter& out, const Vector4& v) {
			out << YAML::Flow << YAML::BeginSeq << v.x << v.y << v.z << v.w << YAML::EndSeq;
		}

		bool ReadVector3(const YAML::Node& node, Vector3& out) {
			if (!node || !node.IsSequence() || node.size() < 3) return false;
			out.x = node[0].as<float>();
			out.y = node[1].as<float>();
			out.z = node[2].as<float>();
			return true;
		}

		bool ReadVector4(const YAML::Node& node, Vector4& out) {
			if (!node || !node.IsSequence() || node.size() < 2) return false;
			out.x = node[0].as<float>();
			out.y = node[1].as<float>();
			out.z = (node.size() >= 3) ? node[2].as<float>() : 0.0f;
			out.w = (node.size() >= 4) ? node[3].as<float>() : 0.0f;
			return true;
		}

		const char* LightTypeToString(General::Light::LightType type) {
			switch (type) {
			case General::Light::LightType::Directional: return "Directional";
			case General::Light::LightType::Point:       return "Point";
			case General::Light::LightType::Spot:        return "Spot";
			}
			return "Directional";
		}

		General::Light::LightType StringToLightType(const std::string& s) {
			if (s == "Point") return General::Light::LightType::Point;
			if (s == "Spot")  return General::Light::LightType::Spot;
			return General::Light::LightType::Directional;
		}

		const char* TopologyToString(Render::PrimitiveTopology topology) {
			switch (topology) {
			case Render::PrimitiveTopology::PointList:     return "PointList";
			case Render::PrimitiveTopology::LineList:      return "LineList";
			case Render::PrimitiveTopology::LineStrip:     return "LineStrip";
			case Render::PrimitiveTopology::TriangleList:  return "TriangleList";
			case Render::PrimitiveTopology::TriangleStrip: return "TriangleStrip";
			}
			return "TriangleList";
		}

		Render::PrimitiveTopology StringToTopology(const std::string& s) {
			if (s == "PointList")     return Render::PrimitiveTopology::PointList;
			if (s == "LineList")      return Render::PrimitiveTopology::LineList;
			if (s == "LineStrip")     return Render::PrimitiveTopology::LineStrip;
			if (s == "TriangleStrip") return Render::PrimitiveTopology::TriangleStrip;
			return Render::PrimitiveTopology::TriangleList;
		}

		const char* RenderPassToString(Render::RenderPassType pass) {
			switch (pass) {
			case Render::RenderPassType::DeferredOpaque:     return "DeferredOpaque";
			case Render::RenderPassType::ForwardOpaque:      return "ForwardOpaque";
			case Render::RenderPassType::ForwardTransparent: return "ForwardTransparent";
			case Render::RenderPassType::PostProcess:        return "PostProcess";
			}
			return "DeferredOpaque";
		}

		Render::RenderPassType StringToRenderPass(const std::string& s) {
			if (s == "ForwardOpaque")      return Render::RenderPassType::ForwardOpaque;
			if (s == "ForwardTransparent") return Render::RenderPassType::ForwardTransparent;
			if (s == "PostProcess")        return Render::RenderPassType::PostProcess;
			return Render::RenderPassType::DeferredOpaque;
		}

		const char* CullModeToString(Render::CullMode mode) {
			switch (mode) {
			case Render::CullMode::None:  return "None";
			case Render::CullMode::Front: return "Front";
			case Render::CullMode::Back:  return "Back";
			}
			return "Back";
		}

		Render::CullMode StringToCullMode(const std::string& s) {
			if (s == "None")  return Render::CullMode::None;
			if (s == "Front") return Render::CullMode::Front;
			return Render::CullMode::Back;
		}

		// --- パス解決ヘルパー ---

		std::filesystem::path PathFromUtf8(const std::string& utf8) {
			return std::filesystem::path(reinterpret_cast<const char8_t*>(utf8.c_str()));
		}

		std::string ResolveAssetForLoad(const std::string& storedPath) {
			if (storedPath.empty()) return "";
			if (PathFromUtf8(storedPath).is_absolute()) {
				return storedPath;
			}
			return ResourcePath::Asset(storedPath);
		}

		std::string ResolveShaderForLoad(const std::string& storedPath) {
			if (storedPath.empty()) return "";
			if (PathFromUtf8(storedPath).is_absolute()) {
				return storedPath;
			}
			return ResourcePath::Shader(storedPath);
		}

		// --- Material のシリアライズ / デシリアライズ ---

		void EmitMaterialPropertiesAndTextures(YAML::Emitter& out, const Render::Material& mat) {
			auto* renderManager = Render::RenderManager::GetInstance();
			const Render::ShaderMetadata* meta = (renderManager && !mat.GetShaderName().empty())
				? renderManager->GetShaderMetadata(mat.GetShaderName())
				: nullptr;

			if (meta) {
				if (!meta->properties.empty()) {
					out << YAML::Key << "properties" << YAML::Value << YAML::BeginMap;
					for (const auto& prop : meta->properties) {
						out << YAML::Key << prop.name << YAML::Value;
						if (prop.type == "float") {
							out << mat.GetFloat(prop.name);
						} else if (prop.type == "float2") {
							const Vector4 v = mat.GetVector(prop.name);
							EmitVector2(out, Vector2(v.x, v.y));
						} else if (prop.type == "float3") {
							const Vector4 v = mat.GetVector(prop.name);
							EmitVector3(out, Vector3(v.x, v.y, v.z));
						} else {
							EmitVector4(out, mat.GetVector(prop.name));
						}
					}
					out << YAML::EndMap;
				}

				if (!meta->textures.empty()) {
					bool hasAnyTexture = false;
					for (const auto& tex : meta->textures) {
						const auto* t = mat.GetTexture(tex.name);
						if (t && !t->FilePath.empty()) {
							hasAnyTexture = true;
							break;
						}
					}
					if (hasAnyTexture) {
						out << YAML::Key << "textures" << YAML::Value << YAML::BeginMap;
						for (const auto& tex : meta->textures) {
							const auto* t = mat.GetTexture(tex.name);
							if (t && !t->FilePath.empty()) {
								out << YAML::Key << tex.name << YAML::Value << ResourcePath::ToRelativeAssetPath(t->FilePath);
							}
						}
						out << YAML::EndMap;
					}
				}
			} else {
				// レガシープロパティ
				out << YAML::Key << "baseColor" << YAML::Value; EmitVector4(out, mat.GetBaseColor());
				out << YAML::Key << "emissionColor" << YAML::Value; EmitVector4(out, mat.GetEmissionColor());
				out << YAML::Key << "metallic" << YAML::Value << mat.GetMetallic();
				out << YAML::Key << "specular" << YAML::Value << mat.GetSpecular();
				out << YAML::Key << "roughness" << YAML::Value << mat.GetRoughness();
				out << YAML::Key << "normalWeight" << YAML::Value << mat.GetNormalWeight();
			}
		}

		void EmitMaterial(YAML::Emitter& out, const Render::Material& mat) {
			out << YAML::BeginMap;
			if (!mat.GetShaderFilePath().empty()) {
				out << YAML::Key << "shader" << YAML::Value << ResourcePath::ToRelativeShaderPath(mat.GetShaderFilePath());
			}
			out << YAML::Key << "renderPass" << YAML::Value << RenderPassToString(mat.GetRenderPassType());
			out << YAML::Key << "cullMode" << YAML::Value << CullModeToString(mat.GetCullMode());
			if (const auto* baseTex = mat.GetTextureBaseColor(); baseTex && !baseTex->FilePath.empty()) {
				out << YAML::Key << "baseColorTexture" << YAML::Value << ResourcePath::ToRelativeAssetPath(baseTex->FilePath);
			}
			EmitMaterialPropertiesAndTextures(out, mat);
			out << YAML::EndMap;
		}

		void ReadMaterialPropertiesAndTextures(const YAML::Node& node, Render::Material& mat) {
			auto* renderManager = Render::RenderManager::GetInstance();
			const Render::ShaderMetadata* meta = (renderManager && !mat.GetShaderName().empty())
				? renderManager->GetShaderMetadata(mat.GetShaderName())
				: nullptr;

			if (meta) {
				if (const YAML::Node propsNode = node["properties"]; propsNode && propsNode.IsMap()) {
					for (const auto& prop : meta->properties) {
						const YAML::Node valNode = propsNode[prop.name];
						if (!valNode) continue;
						try {
							if (prop.type == "float") {
								mat.SetFloat(prop.name, valNode.as<float>());
							} else {
								Vector4 v;
								if (ReadVector4(valNode, v)) {
									mat.SetVector(prop.name, v);
								}
							}
						} catch (const YAML::Exception&) {
							LogWarning("Invalid material property value for '" + prop.name + "'");
						}
					}
				}
				if (const YAML::Node texsNode = node["textures"]; texsNode && texsNode.IsMap() && renderManager) {
					for (const auto& tex : meta->textures) {
						const YAML::Node pathNode = texsNode[tex.name];
						if (!pathNode || !pathNode.IsScalar()) continue;
						const std::string resolved = ResolveAssetForLoad(pathNode.as<std::string>());
						if (auto loaded = renderManager->LoadTexture(resolved.c_str())) {
							mat.SetTexture(tex.name, std::move(loaded));
						}
					}
				}
			} else {
				Vector4 v;
				if (ReadVector4(node["baseColor"], v)) mat.SetBaseColor(v);
				if (ReadVector4(node["emissionColor"], v)) mat.SetEmissionColor(v);
				if (node["metallic"]) mat.SetMetallic(node["metallic"].as<float>());
				if (node["specular"]) mat.SetSpecular(node["specular"].as<float>());
				if (node["roughness"]) mat.SetRoughness(node["roughness"].as<float>());
				if (node["normalWeight"]) mat.SetNormalWeight(node["normalWeight"].as<float>());
			}
		}

		void ReadMaterial(const YAML::Node& node, Render::Material& mat) {
			if (!node || !node.IsMap()) return;

			if (node["renderPass"]) {
				mat.SetRenderPassType(StringToRenderPass(node["renderPass"].as<std::string>()));
			}
			if (node["cullMode"]) {
				mat.SetCullMode(StringToCullMode(node["cullMode"].as<std::string>()));
			}
			if (node["shader"]) {
				const std::string shaderRel = node["shader"].as<std::string>();
				if (!shaderRel.empty()) {
					mat.SetShaderFile(ResolveShaderForLoad(shaderRel));
				}
			}
			if (node["baseColorTexture"]) {
				const std::string texRel = node["baseColorTexture"].as<std::string>();
				if (auto* renderManager = Render::RenderManager::GetInstance(); renderManager && !texRel.empty()) {
					if (auto loaded = renderManager->LoadTexture(ResolveAssetForLoad(texRel).c_str())) {
						mat.SetTextureBaseColor(std::move(loaded));
					}
				}
			}
			ReadMaterialPropertiesAndTextures(node, mat);
		}

		// --- コンポーネント単位のシリアライズ ---

		void EmitComponent(
			YAML::Emitter& out,
			const General::Component* component,
			const std::unordered_map<std::uint64_t, std::uint64_t>& runtimeToSceneId)
		{
			if (!component) return;

			out << YAML::BeginMap;
			out << YAML::Key << "type" << YAML::Value << component->GetTypeName();

			if (const auto* transform = dynamic_cast<const General::Transform*>(component)) {
				out << YAML::Key << "position" << YAML::Value; EmitVector3(out, transform->GetPosition());
				out << YAML::Key << "rotation" << YAML::Value; EmitVector3(out, transform->GetRotation());
				out << YAML::Key << "scale" << YAML::Value; EmitVector3(out, transform->GetScale());
			}
			else if (const auto* camera = dynamic_cast<const General::Camera*>(component)) {
				out << YAML::Key << "fov" << YAML::Value << camera->GetFov();
				out << YAML::Key << "near" << YAML::Value << camera->GetNear();
				out << YAML::Key << "far" << YAML::Value << camera->GetFar();
				out << YAML::Key << "targetPosition" << YAML::Value; EmitVector3(out, camera->GetTargetPosition());
			}
			else if (const auto* light = dynamic_cast<const General::Light*>(component)) {
				out << YAML::Key << "lightType" << YAML::Value << LightTypeToString(light->GetLightType());
				out << YAML::Key << "color" << YAML::Value; EmitVector4(out, light->GetColor());
				out << YAML::Key << "exposure" << YAML::Value << light->GetExposure();
				out << YAML::Key << "shadowOrthoSize" << YAML::Value << light->GetShadowOrthoSize();
				out << YAML::Key << "shadowFov" << YAML::Value << light->GetShadowFov();
				out << YAML::Key << "shadowNear" << YAML::Value << light->GetShadowNear();
				out << YAML::Key << "shadowFar" << YAML::Value << light->GetShadowFar();
			}
			else if (const auto* meshField = dynamic_cast<const General::MeshField*>(component)) {
				out << YAML::Key << "numVertexX" << YAML::Value << meshField->GetNumVertexX();
				out << YAML::Key << "numVertexY" << YAML::Value << meshField->GetNumVertexY();
			}
			else if (const auto* meshFilter = dynamic_cast<const General::MeshFilter*>(component)) {
				if (const VertexData* vd = meshFilter->GetVertexData()) {
					const std::string& filePath = vd->GetFilePath();
					if (filePath == "builtin:Plane" || filePath == "Plane") {
						out << YAML::Key << "mesh" << YAML::Value << "builtin:Plane";
						if (!vd->GetTextures().empty()) {
							out << YAML::Key << "textures" << YAML::Value << YAML::BeginSeq;
							for (const auto& tex : vd->GetTextures()) {
								if (tex && !tex->FilePath.empty()) {
									out << ResourcePath::ToRelativeAssetPath(tex->FilePath);
								}
							}
							out << YAML::EndSeq;
						}
					} else if (!filePath.empty()) {
						out << YAML::Key << "mesh" << YAML::Value << ResourcePath::ToRelativeAssetPath(filePath);
					}
				}
				out << YAML::Key << "primitiveTopology" << YAML::Value << TopologyToString(meshFilter->GetPrimitiveTopology());
			}
			else if (const auto* fractal = dynamic_cast<const General::FractalTreeRenderer*>(component)) {
				out << YAML::Key << "castShadows" << YAML::Value << fractal->GetCastShadows();
				out << YAML::Key << "branchDepth" << YAML::Value << fractal->GetBranchDepth();
				out << YAML::Key << "branchAngle" << YAML::Value << fractal->GetBranchAngle();
				out << YAML::Key << "branchLength" << YAML::Value << fractal->GetBranchLength();
				out << YAML::Key << "childScale" << YAML::Value << fractal->GetChildScale();
				out << YAML::Key << "material" << YAML::Value;
				EmitMaterial(out, fractal->GetMaterial());
			}
			else if (const auto* meshRenderer = dynamic_cast<const General::MeshRenderer*>(component)) {
				out << YAML::Key << "castShadows" << YAML::Value << meshRenderer->GetCastShadows();
				out << YAML::Key << "material" << YAML::Value;
				EmitMaterial(out, meshRenderer->GetMaterial());
			}
			else if (const auto* postProcess = dynamic_cast<const General::PostProcessComponent*>(component)) {
				out << YAML::Key << "passes" << YAML::Value << YAML::BeginSeq;
				for (const auto& pass : postProcess->GetPasses()) {
					out << YAML::BeginMap;
					out << YAML::Key << "name" << YAML::Value << pass.name;
					out << YAML::Key << "shader" << YAML::Value << ResourcePath::ToRelativeShaderPath(pass.shaderPath);
					EmitMaterialPropertiesAndTextures(out, pass.material);
					out << YAML::EndMap;
				}
				out << YAML::EndSeq;
			}
			else if (const auto* script = dynamic_cast<const Script::ScriptComponent*>(component)) {
				auto* scriptSystem = Script::ScriptSystem::GetInstance();
				if (scriptSystem && script->GetInstanceHandle() != 0) {
					const auto properties = scriptSystem->GetProperties(script->GetScriptClassName());
					if (!properties.empty()) {
						out << YAML::Key << "properties" << YAML::Value << YAML::BeginMap;
						for (const auto& prop : properties) {
							Script::PropertyValue value;
							if (!scriptSystem->GetProperty(script->GetInstanceHandle(), prop, value)) {
								continue;
							}
							out << YAML::Key << prop.name << YAML::Value;
							switch (prop.type) {
							case Script::PropertyType::Number:
								out << std::get<double>(value);
								break;
							case Script::PropertyType::Integer:
								out << std::get<std::int64_t>(value);
								break;
							case Script::PropertyType::Boolean:
								out << std::get<bool>(value);
								break;
							case Script::PropertyType::String:
								out << std::get<std::string>(value);
								break;
							case Script::PropertyType::Vector3:
								EmitVector3(out, std::get<Vector3>(value));
								break;
							case Script::PropertyType::GameObject: {
								const auto runtimeId = std::get<Script::GameObjectValue>(value).id;
								const auto it = runtimeToSceneId.find(runtimeId);
								if (it != runtimeToSceneId.end()) {
									out << it->second;
								} else {
									if (runtimeId != 0) {
										LogWarning("GameObject property '" + prop.name + "' on '" + script->GetScriptClassName() + "' references an unsaved or persistent object; saved as null");
									}
									out << YAML::Null;
								}
								break;
							}
							}
						}
						out << YAML::EndMap;
					}
				}
			}

			out << YAML::EndMap;
		}

		// 2パス目で解決する GameObject 参照の保留項目
		struct PendingGameObjectRef {
			Script::ScriptSystem::InstanceHandle instanceHandle = 0;
			Script::PropertyInfo property;
			std::uint64_t targetSceneId = 0;
		};

		void ApplyComponentProperties(
			General::Component* component,
			const YAML::Node& compNode,
			std::vector<PendingGameObjectRef>& pendingRefs)
		{
			if (!component) return;

			if (auto* transform = dynamic_cast<General::Transform*>(component)) {
				Vector3 v;
				if (ReadVector3(compNode["position"], v)) transform->SetPosition(v);
				if (ReadVector3(compNode["rotation"], v)) transform->SetRotation(v);
				if (ReadVector3(compNode["scale"], v)) transform->SetScale(v);
			}
			else if (auto* camera = dynamic_cast<General::Camera*>(component)) {
				if (compNode["fov"]) camera->SetFov(compNode["fov"].as<float>());
				if (compNode["near"]) camera->SetNear(compNode["near"].as<float>());
				if (compNode["far"]) camera->SetFar(compNode["far"].as<float>());
				Vector3 target;
				if (ReadVector3(compNode["targetPosition"], target)) camera->SetTargetPosition(target);
			}
			else if (auto* light = dynamic_cast<General::Light*>(component)) {
				if (compNode["lightType"]) light->SetLightType(StringToLightType(compNode["lightType"].as<std::string>()));
				Vector4 color;
				if (ReadVector4(compNode["color"], color)) light->SetColor(color);
				if (compNode["exposure"]) light->SetExposure(compNode["exposure"].as<float>());
				if (compNode["shadowOrthoSize"]) light->SetShadowOrthoSize(compNode["shadowOrthoSize"].as<float>());
				if (compNode["shadowFov"]) light->SetShadowFov(compNode["shadowFov"].as<float>());
				if (compNode["shadowNear"]) light->SetShadowNear(compNode["shadowNear"].as<float>());
				if (compNode["shadowFar"]) light->SetShadowFar(compNode["shadowFar"].as<float>());
			}
			else if (auto* meshField = dynamic_cast<General::MeshField*>(component)) {
				const int nx = compNode["numVertexX"] ? compNode["numVertexX"].as<int>() : meshField->GetNumVertexX();
				const int ny = compNode["numVertexY"] ? compNode["numVertexY"].as<int>() : meshField->GetNumVertexY();
				meshField->CreateMesh(nx, ny);
			}
			else if (auto* meshFilter = dynamic_cast<General::MeshFilter*>(component)) {
				if (compNode["mesh"]) {
					const std::string meshPath = compNode["mesh"].as<std::string>();
					if (meshPath == "builtin:Plane" || meshPath == "Plane") {
						std::vector<std::string> texPaths;
						if (const YAML::Node texsNode = compNode["textures"]; texsNode && texsNode.IsSequence()) {
							for (const auto& item : texsNode) {
								if (item.IsScalar()) {
									texPaths.push_back(ResolveAssetForLoad(item.as<std::string>()));
								}
							}
						}
						meshFilter->LoadBuiltinPlane(texPaths);
					} else if (!meshPath.empty()) {
						meshFilter->LoadModel(ResolveAssetForLoad(meshPath));
					}
				}
				if (compNode["primitiveTopology"]) {
					meshFilter->SetPrimitiveTopology(StringToTopology(compNode["primitiveTopology"].as<std::string>()));
				}
			}
			else if (auto* fractal = dynamic_cast<General::FractalTreeRenderer*>(component)) {
				if (compNode["castShadows"]) fractal->SetCastShadows(compNode["castShadows"].as<bool>());
				if (compNode["branchDepth"]) fractal->SetBranchDepth(compNode["branchDepth"].as<int>());
				if (compNode["branchAngle"]) fractal->SetBranchAngle(compNode["branchAngle"].as<float>());
				if (compNode["branchLength"]) fractal->SetBranchLength(compNode["branchLength"].as<float>());
				if (compNode["childScale"]) fractal->SetChildScale(compNode["childScale"].as<float>());
				ReadMaterial(compNode["material"], fractal->GetMaterial());
			}
			else if (auto* meshRenderer = dynamic_cast<General::MeshRenderer*>(component)) {
				if (compNode["castShadows"]) meshRenderer->SetCastShadows(compNode["castShadows"].as<bool>());
				ReadMaterial(compNode["material"], meshRenderer->GetMaterial());
			}
			else if (auto* postProcess = dynamic_cast<General::PostProcessComponent*>(component)) {
				if (const YAML::Node passesNode = compNode["passes"]; passesNode && passesNode.IsSequence()) {
					for (const auto& passNode : passesNode) {
						if (!passNode.IsMap() || !passNode["name"] || !passNode["shader"]) continue;
						const std::string name = passNode["name"].as<std::string>();
						const std::string shaderResolved = ResolveShaderForLoad(passNode["shader"].as<std::string>());
						if (postProcess->AddPass(name, shaderResolved)) {
							auto& passes = postProcess->GetPasses();
							if (!passes.empty()) {
								ReadMaterialPropertiesAndTextures(passNode, passes.back().material);
							}
						}
					}
					postProcess->ApplyPassesToRenderManager();
				}
			}
			else if (auto* script = dynamic_cast<Script::ScriptComponent*>(component)) {
				auto* scriptSystem = Script::ScriptSystem::GetInstance();
				if (!scriptSystem || script->GetInstanceHandle() == 0) return;

				const YAML::Node propsNode = compNode["properties"];
				if (!propsNode || !propsNode.IsMap()) return;

				const auto properties = scriptSystem->GetProperties(script->GetScriptClassName());
				for (const auto& prop : properties) {
					const YAML::Node valNode = propsNode[prop.name];
					if (!valNode) continue;
					try {
						switch (prop.type) {
						case Script::PropertyType::Number:
							scriptSystem->SetProperty(script->GetInstanceHandle(), prop, valNode.as<double>());
							break;
						case Script::PropertyType::Integer:
							scriptSystem->SetProperty(script->GetInstanceHandle(), prop, valNode.as<std::int64_t>());
							break;
						case Script::PropertyType::Boolean:
							scriptSystem->SetProperty(script->GetInstanceHandle(), prop, valNode.as<bool>());
							break;
						case Script::PropertyType::String:
							scriptSystem->SetProperty(script->GetInstanceHandle(), prop, valNode.as<std::string>());
							break;
						case Script::PropertyType::Vector3: {
							Vector3 v;
							if (ReadVector3(valNode, v)) {
								scriptSystem->SetProperty(script->GetInstanceHandle(), prop, v);
							}
							break;
						}
						case Script::PropertyType::GameObject:
							if (!valNode.IsNull()) {
								pendingRefs.push_back(PendingGameObjectRef{
									script->GetInstanceHandle(),
									prop,
									valNode.as<std::uint64_t>()
								});
							}
							break;
						}
					} catch (const YAML::Exception&) {
						LogWarning("Invalid script property '" + prop.name + "' on '" + script->GetScriptClassName() + "'");
					}
				}
			}
		}
	}

	std::string SceneSerializer::SerializeToYaml(const Manager::ObjectManager& objectManager, const std::string& sceneName) {
		const auto& entries = objectManager.GetObjects();

		// 永続オブジェクト（EditorCamera 等）を除いた一覧を作り、シーン内連番 ID を割り当てる
		std::vector<const General::GameObject*> sceneObjects;
		std::unordered_map<std::uint64_t, std::uint64_t> runtimeToSceneId;
		std::uint64_t nextSceneId = 1;
		for (const auto& entry : entries) {
			if (!entry.object || entry.object->IsPersistent()) {
				continue;
			}
			const General::GameObject* obj = entry.object.get();
			sceneObjects.push_back(obj);
			runtimeToSceneId[obj->GetID()] = nextSceneId++;
		}

		YAML::Emitter out;
		out << YAML::BeginMap;
		out << YAML::Key << "version" << YAML::Value << kSceneFormatVersion;
		out << YAML::Key << "name" << YAML::Value << sceneName;
		out << YAML::Key << "objects" << YAML::Value << YAML::BeginSeq;

		for (const General::GameObject* obj : sceneObjects) {
			out << YAML::BeginMap;
			out << YAML::Key << "id" << YAML::Value << runtimeToSceneId[obj->GetID()];
			out << YAML::Key << "name" << YAML::Value << obj->GetName();
			out << YAML::Key << "active" << YAML::Value << obj->IsActive();
			out << YAML::Key << "components" << YAML::Value << YAML::BeginSeq;
			for (const auto& comp : obj->GetComponents()) {
				EmitComponent(out, comp.get(), runtimeToSceneId);
			}
			out << YAML::EndSeq;
			out << YAML::EndMap;
		}

		out << YAML::EndSeq;
		out << YAML::EndMap;

		std::string result = out.c_str();
		if (!result.empty() && result.back() != '\n') {
			result.push_back('\n');
		}
		return result;
	}

	bool SceneSerializer::ValidateYaml(const std::string& yamlText, std::string* outError) {
		try {
			YAML::Node root = YAML::Load(yamlText);
			if (!root || !root.IsMap()) {
				if (outError) *outError = "Scene YAML root must be a map.";
				return false;
			}
			if (root["objects"] && !root["objects"].IsSequence()) {
				if (outError) *outError = "Scene YAML 'objects' must be a sequence.";
				return false;
			}
			return true;
		} catch (const YAML::Exception& e) {
			if (outError) *outError = std::string("YAML parse error: ") + e.what();
			return false;
		}
	}

	bool SceneSerializer::DeserializeFromYaml(
		const std::string& yamlText,
		Manager::ObjectManager& objectManager,
		std::string* outSceneName,
		std::string* outError)
	{
		YAML::Node root;
		try {
			root = YAML::Load(yamlText);
		} catch (const YAML::Exception& e) {
			if (outError) *outError = std::string("YAML parse error: ") + e.what();
			return false;
		}

		if (!root || !root.IsMap()) {
			if (outError) *outError = "Scene YAML root must be a map.";
			return false;
		}

		if (outSceneName && root["name"] && root["name"].IsScalar()) {
			*outSceneName = root["name"].as<std::string>();
		}

		const YAML::Node objectsNode = root["objects"];
		if (!objectsNode) {
			return true; // 空シーン
		}
		if (!objectsNode.IsSequence()) {
			if (outError) *outError = "Scene YAML 'objects' must be a sequence.";
			return false;
		}

		auto* factory = Manager::ComponentFactory::GetInstance();
		auto* scriptSystem = Script::ScriptSystem::GetInstance();

		// プロパティ復元・GameObject参照解決が終わってから Awake を呼ぶ
		struct DeferAwakeGuard {
			Script::ScriptSystem* system = nullptr;
			bool previous = false;
			explicit DeferAwakeGuard(Script::ScriptSystem* s) : system(s) {
				if (system) {
					previous = system->IsDeferAwake();
					system->SetDeferAwake(true);
				}
			}
			~DeferAwakeGuard() {
				if (system) {
					system->SetDeferAwake(previous);
				}
			}
		} deferGuard(scriptSystem);

		std::unordered_map<std::uint64_t, General::GameObject*> sceneIdToObject;
		std::vector<PendingGameObjectRef> pendingRefs;
		std::vector<Script::ScriptSystem::InstanceHandle> createdScripts;

		// パス 1: 全オブジェクトとコンポーネントを生成し、基本プロパティを復元する
		try {
			for (const auto& objNode : objectsNode) {
				if (!objNode.IsMap()) continue;

				try {
					General::GameObject* obj = objectManager.CreateObject();
					if (objNode["name"] && objNode["name"].IsScalar()) {
						obj->SetName(objNode["name"].as<std::string>());
					}
					if (objNode["active"] && objNode["active"].IsScalar()) {
						try {
							obj->SetActive(objNode["active"].as<bool>());
						} catch (const YAML::Exception&) {
							LogWarning("Invalid 'active' value in scene YAML on '" + obj->GetName() + "' (using default true)");
						}
					}
					if (objNode["id"] && objNode["id"].IsScalar()) {
						try {
							const auto sceneId = objNode["id"].as<std::uint64_t>();
							if (sceneIdToObject.count(sceneId) != 0) {
								LogWarning("Duplicate object id " + std::to_string(sceneId) + " in scene YAML on '" + obj->GetName() + "'");
							}
							sceneIdToObject[sceneId] = obj;
						} catch (const YAML::Exception&) {
							LogWarning("Invalid object id in scene YAML on '" + obj->GetName() + "'");
						}
					}

					const YAML::Node compsNode = objNode["components"];
					if (!compsNode || !compsNode.IsSequence()) continue;

					for (const auto& compNode : compsNode) {
						if (!compNode.IsMap() || !compNode["type"] || !compNode["type"].IsScalar()) {
							continue;
						}
						const std::string typeName = compNode["type"].as<std::string>();
						auto comp = factory->CreateComponent(typeName);
						if (!comp) {
							LogWarning("Unknown component type '" + typeName + "' on '" + obj->GetName() + "' (skipped)");
							continue;
						}

						General::Component* rawComp = obj->AddComponent(std::move(comp));
						if (!rawComp) continue;

						try {
							ApplyComponentProperties(rawComp, compNode, pendingRefs);
						} catch (const YAML::Exception& e) {
							LogWarning("Error while reading component '" + typeName + "' on '" + obj->GetName() + "': " + e.what());
						}

						if (auto* scriptComp = dynamic_cast<Script::ScriptComponent*>(rawComp)) {
							if (scriptComp->GetInstanceHandle() != 0) {
								createdScripts.push_back(scriptComp->GetInstanceHandle());
							}
						}
					}
				} catch (const YAML::Exception& e) {
					LogWarning(std::string("Error while reading object entry in scene YAML: ") + e.what());
				}
			}
		} catch (const YAML::Exception& e) {
			if (outError) *outError = std::string("YAML error while deserializing scene: ") + e.what();
			return false;
		}

		// パス 2: Lua スクリプトの GameObject 参照プロパティを解決する
		if (scriptSystem) {
			for (const auto& ref : pendingRefs) {
				const auto it = sceneIdToObject.find(ref.targetSceneId);
				if (it != sceneIdToObject.end() && it->second) {
					scriptSystem->SetProperty(ref.instanceHandle, ref.property, Script::GameObjectValue{ it->second->GetID() });
				} else {
					LogWarning("Unresolved GameObject reference (scene id " + std::to_string(ref.targetSceneId) + ") for property '" + ref.property.name + "'");
				}
			}

			// 全プロパティ・参照が揃った状態で Awake を呼ぶ
			scriptSystem->SetDeferAwake(false);
			for (const auto handle : createdScripts) {
				scriptSystem->CallAwake(handle);
			}
		}

		return true;
	}

}
