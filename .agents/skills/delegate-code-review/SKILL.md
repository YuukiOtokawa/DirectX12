---
name: delegate-code-review
description: ターミナルで claude -p "/review-code" --model sonnet を実行し、LGTMが出るまで修正・再検証する。
---

# コードレビュー委譲（delegate-code-review）手順

実装した変更（`git diff`）を品質ゲートキーパー（Claude Code）に監査させ、LGTM が得られるまで修正と再検証を繰り返す手順です。

## 1. 事前確認

- `docs/02_spec.md` が確定していること。
- `git status` / `git diff` で意図しないファイルが含まれていないことを確認する。

## 2. Claude Code によるコードレビューの実行

ターミナルで以下のコマンドを実行する。

```powershell
claude -p "/review-code" --model sonnet
```

## 3. 判定結果への対応

- **LGTM の場合**:
  - ユーザーにレビュー通過（LGTM）と検証結果を報告して完了とする。
- **修正が必要な場合（NG / 指摘あり）**:
  1. 出力された指摘および修正プロンプトを確認し、内容をユーザーに簡潔に共有する。
  2. 指摘された箇所（ファイル名・行番号）を既存コードおよび `docs/02_spec.md` と照合する。
  3. 必要な修正を実施し、ビルドや関連テスト・検証を再実行する。
  4. 再度 `claude -p "/review-code" --model sonnet` を実行し、LGTM が出るまでループする。

> [!IMPORTANT]
> 仕様書（`docs/02_spec.md`）自体に不備や変更が必要だと判明した場合は、独断で仕様を変えずユーザーに報告して合意を取ること。
