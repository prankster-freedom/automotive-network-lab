# 素材台帳（`AST`）

親文書: [`doc/DTP/README.md`](../README.md)  
本番昇格先: `ui/src/assets/`（製品コードは本番昇格先のみを参照し、`doc/DTP/` 配下を直接参照しない）

| ID        | 名称 | 種別・仕様 | 状態       | 元データ | 本番配置先 | 権利・備考 |
| :-------- | :--- | :--------- | :--------- | :------- | :--------- | :--------- |
| `AST-001` | ANL ワークベンチ ブランドマーク | ベクター SVG (`32x32` viewBox、currentColor / 2 色対応) | **使用中** | [`sources/anl-mark.svg`](sources/anl-mark.svg) | [`ui/src/assets/anl-mark.svg`](../../../ui/src/assets/anl-mark.svg) | リポジトリオリジナル（MIT 相当、外部転載なし）。車載ゾーン E/E の 3 ドメイン接続と信号波形を抽象化 |
| `AST-002` | ワークベンチ機能アイコン群（実行・停止・テーマ・DL・比較） | インライン SVG コンポーネント（`16x16` / `20x20`、`stroke-width: 1.75`、角丸線端） | **使用中** | [`sources/ui-icons-spec.svg`](sources/ui-icons-spec.svg) | `ui/src/components/Icons.ts`（最適化ベクター出力） | リポジトリオリジナル。外部アイコンフォント CDN 依存を排しオフライン・再現性を確保 |
