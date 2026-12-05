# 01. コンセプト定義（テンプレート）

> [!NOTE]
> このファイルはプロジェクト（または新機能）のコンセプト・前提条件を整理するためのテンプレートです。
> 実装フェーズに入る前に内容を具体化し、`make-spec` スキルで `docs/02_spec.md` を作成してください。

## 1. 解決したい課題

- （例: 現在のエンジン／エディタ／ゲーム機能における課題、ボトルネック、ユーザー体験上の問題点を記述）

## 2. ターゲットユーザー

- （例: ゲームエンジン利用者、レベルデザイナー、ツール開発者、プレイヤーなど）

## 3. コア機能（MVP）

- [ ] 機能1: （最小限必要な機能の概要）
- [ ] 機能2: （最小限必要な機能の概要）
- [ ] 機能3: （最小限必要な機能の概要）

## 4. 技術スタック・制約条件

### 検出された技術スタック
- **言語・ビルド**: C++20 (`stdcpp20`, `/utf-8`), Windows x64, Visual Studio / MSBuild (`DirectX12.slnx`, `Common.props`)
- **グラフィックス**: DirectX 12, HLSL (`Engine/Shader/`)
- **スクリプト**: Lua + sol2 (`ThirdParty/lua`, `ThirdParty/sol2`, `Engine/ScriptTypes/`, `Tools/ScriptCompiler/`)
- **UI・データ・アセット**: ImGui (`ThirdParty/ImGui`), yaml-cpp (`ThirdParty/yaml-cpp`), assimp (`ThirdParty/assimp`), DirectXTex (`ThirdParty/DirectXTex`)

### 構成・制約条件
- **主要モジュール**:
  - `Engine/` (`Core.vcxproj`): エンジン本体（Public / Source / Shader / ScriptTypes）
  - `Editor/` (`AsteroidEditor.vcxproj`, `Editor.vcxproj`): ImGuiベースのエディタ
  - `Player/` (`Player.vcxproj`): 実行用プレイヤー
  - `Tools/`: `AssetImporter`, `AssetPipeline`, `ShaderCompiler`, `ScriptCompiler`
- **制約**:
  - `Common.props` に従い、全プロジェクトで CRT (`/MD`・`/MDd`)・文字セット・C++20 言語標準を揃えること。
  - リポジトリの作業ルール（`AGENTS.md` および `.agent/AGENTS.md`）を遵守すること。
  - 既存の GPU リソース管理（所有者・解放時期・GPU完了待ち・ディスクリプタ整合性）を破壊しないこと。
