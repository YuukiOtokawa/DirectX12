---
name: delegate-spec-review
description: ターミナルで claude -p "/review-spec" --model sonnet を実行し、指摘を要約・反映して docs/02_spec.md を修正する。
---

# 仕様レビュー委譲（delegate-spec-review）手順

作成した `docs/02_spec.md` を、品質ゲートキーパー（Claude Code）にレビューさせ、指摘事項を反映する手順です。

## 1. 事前確認

- `docs/02_spec.md` が保存されていることを確認する。
- `.claude/skills/review-spec/SKILL.md` が存在することを確認する。

## 2. Claude Code による仕様レビューの実行

ターミナルで以下のコマンドを実行する。

```powershell
claude -p "/review-spec" --model sonnet
```

※ コマンドが終了するまで待機し、出力されたレビュー結果（【重大】【推奨】【確認事項】）をすべて確認する。

## 3. 指摘の要約と反映

1. Claude Code からの指摘内容を、ユーザー向けに分かりやすく要約して報告する。
2. **【重大】** および妥当な **【推奨】** の指摘について、既存コードと照合した上で `docs/02_spec.md` を修正する。
3. **【確認事項】** や設計方針の判断が必要な項目がある場合は、勝手に決めずユーザーに確認する。

## 4. 再レビュー（必要時）

重大な修正を行った場合は、再度 `claude -p "/review-spec" --model sonnet` を実行し、致命的な指摘がなくなるまで繰り返す。
