# Yoriito × uProtocol 分散型車載 Signal PoC

Yoriito の VSS／Signal API 契約を維持したまま、中央 Data Broker（Kura）を
Zone ECU 単位の Signal Owner と Distributed Router Network に置き換える
アーキテクチャ提案の実働 PoC（C++）。設計の詳細は [docs/design.md](docs/design.md)。

## 構成

```
 signal-gui (Slint) ──┐                        ┌── vehicle-plant (raylib, 物理)
 hpc-app (CLI) ───────┤  Signal API            │        ▲ デバイスチャネル
                      ▼                        │        │ (PAL)
              Central Router ── Front Router ──┴─ front-ecu / chassis-ecu
                      ├────── Powertrain Router ── powertrain-ecu
                      └────── Rear Router ──────── rear-ecu
```

- アプリケーションは Signal API（GetCurrent / SetTarget / GetTarget /
  SubscribeCurrent / Unsubscribe）だけを使う。
- 通信は uProtocol（uP-L2 自前実装）。その下の L1 は **zenoh-pico／素の TCP／
  MQTT 5 の 3 実装**があり、リンク単位で差し替えられる（`POC_L1`、既定は zenoh）。
  同じシナリオが L1 を替えても全 PASS する（[docs/l1-swap.md](docs/l1-swap.md)）。
  SOME/IP / gRPC は未実装（同じ継ぎ目に差し込める構造）。
- Payload の Codec Port は Protocol Buffers が既定、MessagePack / JSON に切替可能
  （`codec-bench` でサイズと変換コストを比較できる）。
- Router は配送だけを行い、Signal 値の正本は各 Zone の Owner（Signal Provider /
  Local Signal Store）が持つ。
- vehicle-plant は ECU の先の実センサー／アクチュエータの代わり（物理プラント）。
  ECU の Current はプラントの実測報告からだけ更新される。3D 表示はプラントの
  物理状態で駆動される。
- signal-gui は Signal API 利用者側の代表アプリ（Slint 製 GUI）。プラントとは無関係。

Signal は 21 件（central 3 / front 6 / chassis 5 / powertrain 4 / rear 3）。
Owner 割当は VSS ブランチ × 物理配置（燃料残量はタンク位置により Rear 等）。
一覧は docs/design.md §4.1。

## ビルド

依存：CMake 3.28+、C++17 コンパイラ、protobuf、msgpack、nlohmann-json
（Ubuntu では `protobuf-compiler libprotobuf-dev libmsgpack-cxx-dev nlohmann-json3-dev`、
描画系に `libgl1-mesa-dev libglu1-mesa-dev libx11-dev libxrandr-dev libxinerama-dev
libxcursor-dev libxi-dev libxkbcommon-dev libfontconfig1-dev`、MQTT の L1 を使うなら
`libmosquitto-dev mosquitto`）。
zenoh-pico と raylib はソース取得して一緒にビルドする。Slint は signal-gui の
CMake が FetchContent で取得する（内部で Rust ツールチェーンを使用）。

```sh
scripts/fetch-deps.sh
cmake -B build
cmake --build build -j4
```

## 実行

一括デモ（プラント＋Router×4＋ECU×5 を起動し、hpc-app のシナリオを実行）：

```sh
scripts/run-demo.sh          # デモ
scripts/run-demo.sh --check  # 検証モード（ctest の integration-demo と同じ）
POC_L1=tcp scripts/run-demo.sh --check    # L1 を素の TCP に（mqtt も同様）
scripts/run-l1-matrix.sh     # zenoh / tcp / mqtt / 混在 を順に検証して表を出す
scripts/run-net-bench.sh     # 通信経路を通した性能計測（約 15 分）
```

個別起動（リポジトリ直下で。起動順は任意、リンクは自動で再接続する）：

```sh
build/vehicle-plant/vehicle-plant --port 9600            # 物理プラント（3D）
# ヘッドレスで物理だけ回す場合: --dump-state 3600
build/router/router --config configs/central-router.conf
build/router/router --config configs/front-router.conf
build/router/router --config configs/rear-router.conf
build/router/router --config configs/powertrain-router.conf
build/zone-ecu/zone-ecu --config configs/front-ecu.conf --zone front
build/zone-ecu/zone-ecu --config configs/chassis-ecu.conf --zone chassis
build/zone-ecu/zone-ecu --config configs/powertrain-ecu.conf --zone powertrain
build/zone-ecu/zone-ecu --config configs/rear-ecu.conf --zone rear
build/zone-ecu/zone-ecu --config configs/central-ecu.conf --zone central
build/hpc-app/hpc-app --config configs/hpc-app.conf      # CLI シナリオ
build/signal-gui/signal-gui --config configs/signal-gui.conf  # GUI
build/signal-gui/signal-gui --view side                  # 起動時の視点（top|side|rear|front、UI のボタンでも切替）
build/signal-gui/signal-gui --dump-state 10              # GUI のヘッドレス確認
build/hpc-app/hpc-app --set Vehicle.Body.Trunk.IsOpen=true   # 任意の SetTarget（複数指定可）
```

## テスト

```sh
ctest --test-dir build --output-on-failure
```

- codec-roundtrip：3 Codec の往復一致
- provider-accept-reject：FakePal＋loopback での受理／拒否コード（OUT_OF_RANGE、
  NOT_SETTABLE、EPB_ENGAGED、UNSAFE_STATE、プラント停止時 UNAVAILABLE 等）
- codec-bench-runs：ベンチが完走すること
- integration-demo：全プロセスを実起動し、hpc-app シナリオ全 PASS と、
  プラント停止後に Vehicle.Speed が Unavailable になることを確認
- integration-demo-l1-tcp / -mqtt / -mixed：同じ検証を L1 を替えて実行
  （MQTT 系は mosquitto がある場合のみ登録される）

## ドキュメント

- [docs/design.md](docs/design.md) — レイヤ構成、トポロジーと Owner 表、
  SetTarget の受理／到達分離、ECU↔プラント閉ループ、障害ドメイン、
  AUTOSAR CP 移植メモ、プラントの GLB 車体、GUI の視点切り替え
- [docs/l1-swap.md](docs/l1-swap.md) — L1 の差し替え（zenoh-pico／TCP／MQTT 5）：
  継ぎ目の位置、各 L1 の実装、切り替え方、作業中に見つかった問題
- [docs/performance.md](docs/performance.md) — 通信経路を通した性能評価
  （前提条件、測定設計、L1 別の結果表、読み取り）
