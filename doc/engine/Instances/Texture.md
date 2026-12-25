# Texture

`app/include/Instances/Texture.hpp`

面ごとのテクスチャ設定を表す `Instance`（`Decal` に似た構造だが、タイル繰り返し設定 `StudsPerTileU/V` を追加で持つ）。単体の `Instance` 直下の子であり `Spatial` 系の継承は持たない。

## 継承

`Instance` → `Texture`

## メンバ変数

| 変数 | 型 | 説明 |
|---|---|---|
| `face` | `Face` | 対象面（Front/Back/Top/Bottom/Right/Left） |
| `texturePath` | `std::string` | テクスチャファイルパス |
| `Color` | `Color4` | テクスチャに乗算する色 |
| `StudsPerTileU` | `float` | U方向のタイル繰り返し間隔（studs、既定 1） |
| `StudsPerTileV` | `float` | V方向のタイル繰り返し間隔（studs、既定 1） |

## サンプリング

ファイル画像は 1x1 までの mip を持つ。縮小は mip 間も含めた線形補間、拡大は線形補間、繰り返しは REPEAT とする。
`StudsPerTileU/V` が正なら、対象面の stud 寸法をその値で割った回数だけ繰り返す。0 以下は繰り返しなしとする。
詳細は [仕様書](../../spec.md) の「シーン用テクスチャ」節に従う。

読込済み `MeshCube` の子 `Texture` では、`Face` は Cube の平面ではなくローカル AABB の箱投影である。
繰り返しの stud 寸法は `Size` とローカル AABB 辺長の積を使う。同じ面の Face モード `Decal` は Texture より優先し、
UV モード `Decal` は Texture の上に合成する。フォールバック中の `MeshCube` は Cube と同じ 6 面 Texture 経路を使う。
Material の子 `Texture` は MeshCube へ投影しない。

## メソッド

| メソッド | 説明 |
|---|---|
| `Texture(texturePath, targetFace)` | 名前を `"Texture_<Face名>"` として初期化 |
| `getClassName()` | `"Texture"` を返す |
| `IsA(className)` | `"Texture"`, `"Instance"` に対して true |
| `setProperty(name, value)` | `Texture`（パス）, `Face`, `Color`, `StudsPerTileU`, `StudsPerTileV` を設定 |
| `clone()` | 全メンバをコピー |
| `setFace(f)` | `face` を変更し `Name` を `"Texture_<Face名>"` に更新 |
| `setTexturePath(path)` | `texturePath` を更新する。画像の読込とサンプリングは描画側が行う |

## フロー

```
setProperty("Texture", path)
  → setTexturePath(path)
    → texturePath = path
    → 描画時にシーン画像として解決する
```

## 依存関係

- `Decal.hpp`（`Face` enum を共有）, `Color4`

## 継承クラス

なし
