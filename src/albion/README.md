# アルビオン 日本語化 ソース

GOG 版 Albion 用の `winmm.dll`（ゲームのフォルダの `DOSBOX` に置くと、文を日本語に差し替えて描く）と、訳からデータを作る道具です。

- `dll/` … winmm.dll の本体。`tools/build.py` で作った `dll/albjp.bin`（字の形と訳のデータ）を埋め込み、`build.bat`（Visual Studio の x86 の cl）で組み立てます。`build.bat test` は試験用の仕組み（`ALJP_TEST`）を入れた版を作ります（配布しません）
- `tools/cdextract.py` … ゲームの CD 像（`game.gog`）からファイルを取り出す
- `tools/extract.py` … 英文を `translation/en/` に抜き出す
- `tools/check_ja.py` … 訳を検査する
- `tools/build.py` / `tools/mkblob.py` / `tools/jpenc.py` / `tools/xld.py` … 訳から `dll/albjp.bin` を作る
- `tools/make_dist.py` … 配布用の zip を作る

必要なもの: Python 3、Visual Studio。
ゲーム本体（GOG 版）、訳のファイル、美咲フォント・東雲フォント（BDF、`font/` に置く）は各自で用意してください。
