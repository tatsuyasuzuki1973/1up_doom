# 1up_doom

Arcade1Up の小型筐体（レバー 1 本・2 ボタン）で、自分で買った DOOM を遊ぶためのビルド一式です。
エンジンは [libretro-prboom](https://github.com/libretro/libretro-prboom) で、ここには**足した変更（パッチ）とビルド手順だけ**が入っています。

*Build kit for playing your own copy of DOOM on a small Arcade1Up cabinet with one stick and two buttons. It holds a patch for libretro-prboom and a cross-build script. No game data is included.*

## ゲームのデータは入っていません / No game data

DOOM の WAD（`DOOM.WAD`・`DOOM2.WAD` など）は販売中の製品で、ここでは配布しません。
Steam などで買ったものを使ってください。Steam 版「DOOM + DOOM II」では、インストール先の `base` フォルダにあります。

## 足したもの / What the patch adds

どちらもコアの設定で、既定は `disabled` です。

### 2 ボタン操作 / Two-button layout — `prboom-two_buttons`

| 操作 / Input | ゲーム中 / In game | メニュー / Menu |
|---|---|---|
| レバー上下 / Up, down | 前進・後退 / Move | 選ぶ / Select |
| レバー左右 / Left, right | 向きを変える / Turn | 値を変える / Change |
| ボタン 1 / Button 1 (B) | 撃つ / Fire | 決定 / Confirm |
| ボタン 2 / Button 2 (A) | ドア・スイッチ / Use | 戻る・閉じる / Back |
| ボタン 2 を押したまま左右 / Hold 2 + left, right | カニ歩き（ボタン 1 で撃てる） / Strafe, can fire | |
| SELECT を短く / Tap SELECT | 次の武器 / Next weapon | |
| SELECT を押したまま左右 / Hold SELECT + left, right | 前・次の武器 / Previous, next weapon | |
| SELECT を押したまま上下 / Hold SELECT + up, down | 地図の拡大・縮小 / Zoom the map | |
| START | メニュー / Menu | 閉じる / Close |

### 地図の同時表示 / Always-on map — `prboom-map_panel`

縦長の液晶の余りに、地図をずっと出します。自分が真ん中で、進む方向が上になるように回ります。
映るのは元の地図と同じく、見た場所だけです。絵の高さは 1.7 倍になります（320×200 なら 320×340）。

*Adds a map below the picture that is always on. You stay in the middle and ahead is up. It shows only what you have seen, like the original automap.*

## ビルド / Build

Linux か WSL で、`gcc-arm-linux-gnueabihf` と `git`、`make` を使います。
対象は Cortex-A7（hard float）・glibc 2.29 です。`ROOTFS` には、自分の筐体から取り出したルートファイルシステムの場所を渡します。

```sh
ROOTFS=/path/to/rootfs ./build.sh
```

できあがりは `build/prboom_libretro.so` です。libretro 対応のフロントエンドから、WAD を指定して起動します。

`tests/host.c` は、決めたコマでボタンを押して画面を保存する小さな試験プログラムです。`tests/buttons.txt` が全ボタンの台本です。

## ライセンス / License

GPL version 2 or later（[COPYING](COPYING)）。PrBoom と libretro-prboom の著作権は、それぞれの作者にあります。

DOOM は id Software / ZeniMax Media の商標です。このリポジトリは各社と関係のない、個人の非公式なものです。
Arcade1Up とも関係ありません。

*DOOM is a trademark of id Software / ZeniMax Media. This is an unofficial personal project, not affiliated with them or with Arcade1Up.*
