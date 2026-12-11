# Yoriito × uProtocol 分散型車載 Signal アーキテクチャ PoC — 設計資料

本書は PoC 実装（本リポジトリ）の設計を記述する。元提案は
`Yoriito × uProtocol 分散型車載Signalアーキテクチャ提案`（2026-12-03）であり、
本実装はその最小 PoC 構成（HPC 1台＋Zone ECU 相当ノード＋Router 群＋Signal 約21件）を
実働コードにしたもの。

## 1. レイヤ構成

```
Application (hpc-app / signal-gui)
    │  Signal API（契約は不変）: GetCurrent / SetTarget / GetTarget /
    │  SubscribeCurrent / Unsubscribe
signal-api ─────────────── アプリケーション境界
    │  transport_port::ITransport（Send / SetHandler / WaitReady）
transport-port ─────────── Transport Port（抽象境界）
    │  uP-L2: UUri 的アドレス、RPC相関、Publish/Subscribe
transport-uprotocol ────── uProtocol 実装（uP-L2。L1 には依存しない）
    │  transport_port::ILink（L1 リンクの抽象。Open / SendRaw / ハンドラ）
transport-l1 ───────────── L1 の実体：zenoh-pico／素の TCP／MQTT 5（リンク単位で選択）
router / zone-ecu ──────── Distributed Router 群 / Zone Signal Provider
    │  PAL（IPal）: アクチュエータ駆動と物理状態の報告
pal ────────────────────── ECU ローカル境界
    │  デバイスチャネル: TCP + 長さ接頭辞付き protobuf (PlantFrame)
vehicle-plant ──────────── 物理プラント（センサー／アクチュエータの代わり）
```

横断する関心事として **Codec Port**（signal-codec）がある。Transport 上の
すべての WireMessage は Codec で直列化される。既定は Protocol Buffers
（Yoriito VISS の protobuf 再利用という元提案の方針）、比較用に MessagePack と
JSON を同一インターフェースで差し替え可能にした（`codec` 設定キー／
`signal_codec::MakeCodec`）。実測比較は `codec-bench` を参照
（代表メッセージで protobuf 82 B/msg、msgpack 93 B/msg、json 383 B/msg —
2026-12-03、本 VM 実測）。

## 2. Signal API と uProtocol の対応

| Signal API | uProtocol パターン | 本実装 |
|---|---|---|
| GetCurrent | RPC Request/Response | 相関ID付き WireMessage、Owner Provider が応答 |
| GetTarget | RPC Request/Response | 同上 |
| SetTarget | RPC Request/Response | 受理／拒否を結果コード＋理由で応答（§5） |
| SubscribeCurrent | Pub/Sub＋購読管理 | 購読 RPC が Router を通過する際に逆経路を学習し、Owner は Publish で配信 |
| Unsubscribe | 購読管理 | 冪等。経路上の学習も解除 |

アドレス設計：uEntity は ECU／ノード単位（例 `front-ecu`）とし、Resource は
VSS パスとする。Signal ごとに uEntity は作らない（元提案 §6.1 の方針）。
WireMessage の `source`/`sink` が権威（authority）、`signal_path` が Resource。

## 3. Transport と uProtocol 実装方針

- 本実装は **uP-L2 を自前実装し、L1 に zenoh-pico を使った**（経路 (2)）。
  優先経路 (1) の公式 up-cpp＋Zenoh Transport は、依存（conan 経由の
  up-transport-zenoh-cpp と zenoh-c の Rust ビルド）の構築コストと本 PoC の
  検証目的（L2 の意味論・ルーティング・障害挙動）に対して過大と判断した。
  up-cpp は L2 意味論のリファレンスとして参照した。
- zenoh-pico は「リンク毎のバイトパイプ」としてのみ使う。ノード間の各リンクが
  専用の Zenoh ピアセッション（単一キー式 `up/link`）であり、アドレス解決・
  RPC 相関・Publish のファンアウトはすべて uP-L2 側（本実装）が行う。
  これは「Distributed Router が uProtocol メッセージを中継する」という
  元提案の Router 設計に一致する（Transport 任せの配送にしない）。
- リンク確立には HELLO/HELLO_ACK ハンドシェイクを載せ、起動順序に依存せず
  ノードが相互に再試行できるようにした。ハンドシェイク前の送信は短時間キューする。
- **L1 は差し替え可能**（2026-12-04 追加）：uP-L2 と L1 の間に
  `transport_port::ILink` を置き、zenoh-pico に加えて素の TCP と MQTT 5 の L1 を
  実装した。同じシナリオが 3 種と混在構成で全 PASS する。上の「zenoh-pico は
  バイトパイプ」という位置づけはそのままで、他の L1 も同じ使い方をしている。
  詳細は [l1-swap.md](l1-swap.md)、性能比較は [performance.md](performance.md)。
- **Transport Port の先**：SOME/IP / gRPC は未実装。L1 として差し込むなら
  ILink、L2 ごと替えるなら ITransport を実装する。実車適用では **uP over SOME/IP を本命**（AUTOSAR の
  ara::com／SOME/IP 資産と親和）とし、Zenoh は HPC・開発環境用と位置づける。

## 4. トポロジーと Signal Owner

実車のゾーナル E/E アーキテクチャに倣った階層型：

```
                 ┌─────────────┐
   hpc-app ──────│   Central   │────── signal-gui
   central-ecu ──│   Router    │   (Ethernet バックボーン集約点)
                 └──┬───┬───┬──┘
        ┌───────────┘   │   └───────────┐
   Front Router    Powertrain Router   Rear Router
    │        │          │                │
 front-ecu  chassis-ecu  powertrain-ecu   rear-ecu
            (エンジンルーム配置のため Front 経由の2ホップ)
```

トポロジーは図だけでなく**ノード設定ファイル（configs/*.conf）が強制する**。
各ノードは設定に書かれたリンクしか持たない。例えば chassis-ecu のリンクは
Front Router 宛の1本だけで、バックボーンへ直接は到達できない。
Router の転送表（宛先権威→次ホップ）も設定ファイルが与える静的構成であり、
車両構成情報から生成される前提（元提案 §9 の「静的な車両構成情報を起点」）。

Router は配送だけを行い、Signal 値の正本を持たず、値の意味を解釈しない。
Publish の転送は、SubscribeCurrent の通過時に学習した逆経路へのファンアウト。

### 4.1 Signal 一覧（21件）と Owner

割当規則：VSS ブランチ × デバイスの物理配置。前後ランプは物理位置で分割し、
燃料残量はタンク位置（車両後部）により Rear が Owner。

| # | VSS パス | Owner | 種別 | 型 | 備考 |
|---|---|---|---|---|---|
| 1 | Vehicle.Cabin.HVAC.Temperature | central | アクチュエータ | Double 16–32 °C | Current は室温（実測）、Target は設定温度 |
| 2 | Vehicle.Cabin.HVAC.FanSpeed | central | アクチュエータ | Int 0–8 | |
| 3 | Vehicle.TraveledDistance | central | センサー | Double km | 走行距離 |
| 4 | Vehicle.Body.Lights.Headlights | front | アクチュエータ | Text Off/LowBeam/HighBeam | 前照灯 |
| 5 | Vehicle.Body.Lights.Indicators.Left | front | アクチュエータ | Bool | |
| 6 | Vehicle.Body.Lights.Indicators.Right | front | アクチュエータ | Bool | |
| 7 | Vehicle.Body.Windshield.Wipers.Front | front | アクチュエータ | Text Off/Intermittent/Low/High | |
| 8 | Vehicle.Cabin.Door.Row1.Left.IsOpen | front | アクチュエータ | Bool | 前席左ドア |
| 9 | Vehicle.Exterior.AirTemperature | front | センサー | Double °C | 外気温（車両前部） |
| 10 | Vehicle.Chassis.SteeringWheel.Angle | chassis | アクチュエータ | Double −45–45 ° | |
| 11 | Vehicle.Chassis.Brake.ParkingBrake.IsEngaged | chassis | アクチュエータ | Bool | EPB |
| 12 | Vehicle.Chassis.Brake.PedalPosition | chassis | センサー | Double % | プラントの制動挙動から算出 |
| 13 | Vehicle.Speed | chassis | センサー | Double km/h | |
| 14 | Vehicle.Chassis.Wheel.FrontLeft.Speed | chassis | センサー | Double km/h | |
| 15 | Vehicle.Powertrain.Transmission.SelectedGear | powertrain | アクチュエータ | Text P/R/N/D | Current は実噛合ギア |
| 16 | Vehicle.Powertrain.Throttle.Request | powertrain | アクチュエータ | Double 0–100 % | 駆動トルク要求 |
| 17 | Vehicle.Powertrain.Engine.Speed | powertrain | センサー | Double rpm | |
| 18 | Vehicle.Powertrain.Engine.IsRunning | powertrain | センサー | Bool | |
| 19 | Vehicle.Powertrain.FuelSystem.Level | rear | センサー | Double % | タンク位置により Rear |
| 20 | Vehicle.Body.Lights.Taillights | rear | アクチュエータ | Bool | 尾灯 |
| 21 | Vehicle.Body.Trunk.IsOpen | rear | アクチュエータ | Bool | |

## 5. SetTarget：受理と到達の分離

```
App ──SetTarget RPC──▶ Router群 ──▶ Provider
Provider: 検証（存在→設定可否→型→値域/列挙→プラント接続→車両状態インターロック）
Provider ──PAL Drive──▶ Plant（物理が動き始める）
Provider ──応答: ACCEPTED / 拒否(結果コード+理由)──▶ App
Plant ──State報告──▶ PAL ──▶ Local Store の Current が追従
Provider ──Publish(NotifyCurrent)──▶ 購読者（App / GUI）
```

- RPC の ACCEPTED は「要求を受理した」ことだけを意味する。物理到達は
  Current の変化（購読通知）で確認する。
- 結果コード：`ACCEPTED` / `OUT_OF_RANGE` / `INVALID_TYPE` / `NOT_SETTABLE` /
  `NOT_FOUND` / `UNAVAILABLE` / `EPB_ENGAGED` / `UNSAFE_STATE` / `GEAR_PARK`（予約）/
  `TIMEOUT` / `INTERNAL_ERROR`。
- 状態依存検証の例（Provider がプラント報告の車両状態で判断）：
  - ステアリング 90° → OUT_OF_RANGE（定義域 ±45°）
  - ギア変更（走行中、速度 > 1 km/h）→ UNSAFE_STATE
  - ギア D/R かつ EPB 作動中にスロットル > 5% → EPB_ENGAGED
  - ギア P でのスロットル → 受理するが駆動力は出ない（理由文字列に明記。
    プラント側でも P では駆動しない）
  - 走行中（> 5 km/h）のドア／トランク開放 → UNSAFE_STATE
  - センサーへの SetTarget → NOT_SETTABLE、型不一致 → INVALID_TYPE

## 6. ECU ↔ プラントの閉ループ

vehicle-plant は「ECU の先に繋がる実センサー／アクチュエータの代わり」であり、
Signal API の利用者ではない。各 Zone ECU の PAL がデバイスチャネルのクライアントで、
プラントが物理の正本を持つ：

- PAL → プラント：アクチュエータ駆動値（デバイスキー単位）。
- プラント → PAL：物理状態の実測（デバイスキー単位）＋車両状態サマリ
  （噛合ギア、EPB、車速）を 20 Hz で報告。
- Local Signal Store の **Current はプラント報告からだけ更新される**。
  ECU が「受理した Target」を Current に化けさせることはない。
- プラント物理：ステアリングのサーボ追従（速度制限）、ギア噛合遅延（0.6 s）、
  スロットル→加速度積分（抗力・制動・EPB 拘束込み）、室温の一次遅れ、
  ドア／トランクの開閉 travel、燃料消費、走行距離積算などを 50 Hz で積分する。
- プラント停止時：PAL のリンクが落ち、Provider は担当 Signal の Availability を
  Unavailable に更新して Publish する。GetCurrent は古い値を現値として返さない
  （has_value=false、Quality=Stale）。

デバイスチャネルは ECU ローカル境界であり、実車では ECU 内バス／ハーネスに
相当する。PoC では localhost TCP＋長さ接頭辞付き protobuf（`pal/proto/plant.proto`）。

## 7. 障害ドメインと回復

| 障害 | 挙動 | 回復 |
|---|---|---|
| Router 停止 | その Router 配下への経路が切れる。対象 Signal は（購読者側で）応答不能／Unavailable 表示になる。配下の Zone 内ローカル処理は継続 | Router 再起動でリンク再確立（HELLO 再ハンドシェイク）。購読はアプリ側の再 Subscribe、または生存する購読 RPC の再送で再学習される |
| Owner (Zone ECU) 停止 | 担当 Signal への RPC がタイムアウト（アプリ側は TIMEOUT）。Publish が止まり購読者は鮮度切れを検出できる | ECU 再起動後、Availability はプラント状態取得後に再公開。アプリは再 Subscribe で最新値を再同期 |
| プラント停止 | 該当 ECU の全 Signal が Unavailable。SetTarget は UNAVAILABLE で拒否 | プラント再起動で PAL が自動再接続し、Current が実測で再開 |
| アプリ切断 | Router の購読学習はリンク断で陳腐化しうる（PoC では次回 Subscribe で再学習） | 再接続＋再 Subscribe＋スナップショット同期 |

Owner 単位の sequence と timestamp をすべての更新に付け、重複・順序逆転・
古い値の検出を購読側で行えるようにしている。

## 8. コンポーネント一覧

| コンポーネント | 内容 |
|---|---|
| signal-api | Signal API の型とクライアント実装（契約そのもの） |
| signal-codec | Codec Port：protobuf（既定）/ msgpack / json＋`codec-bench` |
| transport-port | Transport Port の抽象（WireMessage、ITransport、L1 リンクの ILink）とテスト用 loopback |
| transport-uprotocol | uP-L2 実装（アドレス、RPC 相関、ルーティング、購読学習）。L1 非依存 |
| transport-l1 | L1 リンクの実体（zenoh-pico／TCP／MQTT 5）と共通ハンドシェイク |
| net-bench | 通信経路を通した性能計測ツール |
| pal | PAL インターフェース、プラント・デバイスチャネルのクライアント、テスト用 FakePal |
| zone-ecu | Zone Provider＋Local Signal Store＋Local VSS Registry（ゾーン設定で起動） |
| router | Distributed Router（配送のみ、正本を持たない） |
| hpc-app | CLI シナリオランナー（回帰確認用） |
| vehicle-plant | 物理プラント＋3D 表示（raylib）。Signal API を使わない |
| signal-gui | アプリ側 GUI（Slint）。Signal API のみを使う代表アプリ |

## 9. AUTOSAR CP への移植メモ

- コア（signal-api、transport-port、transport-uprotocol、zone-ecu-core）は
  例外・RTTI を使わず（`-fno-exceptions -fno-rtti` でビルド）、AUTOSAR C++14
  ガイドラインを意識したサブセットで書いている。
- POSIX 依存は境界の内側に閉じ込めた：ソケットは PAL 実装と Zenoh リンク実装の
  内部だけにあり、Signal／Provider のロジックは OS 非依存。
- 動的確保はコア経路では初期化時とメッセージ生成時に限定（CP では静的確保／
  プールへの置換が前提。WireMessage の std::string／std::vector は置換対象として
  明示しておく）。
- Codec の protobuf は境界アダプタとして扱う（生成コードとライブラリは
  CP 側では nanopb 等への置換候補）。
- 実車の Transport 本命は uP over SOME/IP（§3）。Transport Port があるため、
  Signal API と Provider は無変更で Transport を差し替えられる。

## 10. ビルドと実行

```sh
scripts/fetch-deps.sh          # zenoh-pico / raylib / Slint 事前ビルド版を .deps/ に取得
cmake -B build                 # Slint は FetchContent で展開（signal-gui）
cmake --build build -j4
ctest --test-dir build         # 単体＋結合テスト
scripts/run-demo.sh            # プラント＋Router＋ECU＋hpc-app シナリオを一括起動
```

個別起動は README を参照。

Slint の事前ビルド版（tar.gz）は `scripts/fetch-deps.sh` が curl で `.deps/` に
取得し、`signal-gui/CMakeLists.txt` はそのファイルがあればそれを使う（SHA256 の
照合は CMake が行う。ファイルが無ければ従来どおり CMake が URL から取得する）。
こうした理由は、クリーン環境の検証で configure がこの取得の途中で止まり続けた
ことにある。切り分けの結果は次のとおり。

- 止まった cmake は、リダイレクト先 `release-assets.githubusercontent.com:443` への
  `CONNECT` をプロキシへ送ったあと、応答を待ち続けていた（strace で確認。tar.gz は
  0 バイトのまま）。`github.com` と `codeload.github.com` への `CONNECT` には応答が
  あるので、raylib の取得は cmake からでも成功する。
- 同じ `CONNECT`（バイト列も認証情報も同一）を `/usr/bin/curl` が送ると 0.2 秒ほどで
  `200` が返る。`/usr/bin/curl` を別のパスへコピーして実行すると、cmake と同じく
  応答が無い。Python の生ソケットからも応答が無い。交互に繰り返しても結果は
  変わらなかった。
- したがって原因は、この環境の egress プロキシがこのホストへの接続を
  `/usr/bin/curl` にしか通さないことである。一時的な通信断ではないので、
  タイムアウトや再試行では直らない。

## 11. プラントの車体モデル（GLB アセット）

vehicle-plant の 3D 車体は、Forma（AI エージェント向けの pure-Rust ヘッドレス
3D モデリングエンジン、GPL-3.0）で生成した GLB アセットを使う。Forma は
ツールとしてのみ使い、生成された GLB はその出力物である。アセットが
見つからない／読み込めない場合は、従来の raylib プリミティブ描画に
フォールバックする（物理・挙動はどちらでも同一）。

- `assets/body.forma` → `assets/body.glb`：セダン型ボディ（ベベル付き
  ロワーボディ、ガラスキャビン、ルーフ、バンパー、グリル、ヘッド／
  テールライト、ミラー、シャークフィン）。ホイールアーチは実ホイール
  位置に合わせて切り抜いてある
- `assets/wheel.forma` → `assets/wheel.glb`：回転中心にセンタリングした
  ホイール 1 本（タイヤ＋リム＋スポーク＋ハブ）。プラントが 4 本に
  インスタンス化し、速度で回転させ、前輪はステアリング角でヨーさせる
- 寸法はプラントの物理フットプリントに一致（全長 4.4 m、全幅 1.8 m、
  ホイール半径 0.35 m、ホイールベース ±1.35 m）
- GLB は前方 +X・上 +Y のため、プラント座標系（前方 −Z）へは描画時に
  Y 軸 +90° 回転で合わせている
- ホイールのトレッドは GLB 描画時 ±0.78 m（タイヤ幅 0.25 m の外側面が
  全幅 1.8 m のボディ側面と面一になる位置）。プリミティブ描画の ±0.85 m の
  ままだとタイヤがアーチから 7.5 cm はみ出すため、GLB 時だけ内側に寄せた
- GLB モデルは簡易ライティング（方向光のランバート＋環境光、GLSL 330 の
  自前シェーダ）で描画する。raylib の既定シェーダは無灯で、単色ボディが
  平板に潰れてホイールアーチの切り欠きが判別できないため。シェーダが
  コンパイルできない環境では既定シェーダに戻り、無灯のまま描画される
- ランプ・インジケーター・ドア・トランクリッド・ワイパーなど状態で動く部品は
  従来どおりプリミティブを GLB の上に重ねて描く（閉じたトランクリッドは
  リアデッキ上面 y=0.90 m に載る高さにしてある）

確認用のカメラ固定とスクリーンショット出力：

```sh
# 方位 0=真後ろ / 90=右側面 / 180=正面 / 270=左側面。30 フレーム描画して PNG を書いて終了
build/vehicle-plant/vehicle-plant --camera-azimuth 150 --camera-distance 9 \
    --camera-height 3.5 --screenshot docs/vehicle-glb-screenshot.png
```

![GLB 車体（右前方から）](vehicle-glb-screenshot.png)

![左側面・左後方・真上](vehicle-glb-views.png)

クリーン環境での検証（2026-12-04、Ubuntu 24.04、Xvfb＋llvmpipe）：車体・
キャビン・4 輪が描画されること、前照灯側（プラント座標 −Z）が進行方向で
あること、ホイールアーチと実ホイールが同心であることを上の画像で確認した。

再生成:

```sh
npx -y forma-3d eval --strict --scene --out assets/body.glb assets/body.forma
npx -y forma-3d eval --strict --scene --out assets/wheel.glb assets/wheel.forma
```

アセットの探索は `POC_ASSET_DIR` 環境変数で上書きでき、未指定時は
実行ファイル位置からの相対パスとカレントディレクトリの `assets/` を探す。

## 12. signal-gui の車両ビジュアライゼーションと視点切り替え

signal-gui の中央は「車両シルエット自体が状態表示」になっている
（`docs/signal-gui-vehicle-style.png`）。シルエットは 4 つの視点で見られ、
中央上部の **TOP / SIDE / REAR / FRONT** ボタンで切り替える
（起動時の視点は `--view top|side|rear|front`）。どの視点も同じ Current 値で
駆動され、変わるのは投影だけである。速度・ギア・EPB・スロットル／ブレーキ・
エンジン・燃料・室温の表示は視点に依らず常に出ている。

| 視点 | その視点で読める状態 | クリックで SetTarget できる部位 |
|---|---|---|
| TOP（従来） | 前照灯（ビーム長でロー／ハイ）、尾灯・制動灯、前後インジケーター、前輪の切れ角、前席左ドア、トランク、ワイパー | 前照灯、左右インジケーター、ドア、トランク、尾灯 |
| SIDE（左側面、前方が左） | 前席左ドアの開閉（開口部＋短縮して見えるドアパネル）、トランクリッドの開き、前照灯とビーム、尾灯・制動灯、左インジケーター（前・後・フェンダー）、車輪の回転（車速に比例）、スロットル／ブレーキによる車体のピッチ、後輪上の EPB マーク、地面線に対する車高 | 前照灯、左インジケーター、ドア、トランク、尾灯 |
| REAR（真後ろから） | 尾灯、制動灯（ハイマウント含む）、左右インジケーター、トランクリッドの開き（開口部が見える）、左に張り出す前席左ドア | 尾灯、左右インジケーター、トランク、ドア |
| FRONT（正面から。車両の左が画面右） | 前照灯（ロー／ハイで光芒の大きさが変わる）、左右インジケーター、ワイパーの動き、前輪の切れ角（切るとトレッドが見えて幅が広がる）、画面右に張り出す前席左ドア | 前照灯、左右インジケーター、ワイパー（フロントガラス）、ドア |

左右の取り違えを避けるため REAR／FRONT には L／R の表示を入れてある。
SIDE のピッチと車輪回転は Signal ではなく、Current（スロットル、ブレーキ、
ギア、車速）から GUI 側で導出した見た目だけの表現である。

![TOP](signal-gui-view-top.png)
![SIDE](signal-gui-view-side.png)
![REAR](signal-gui-view-rear.png)
![FRONT](signal-gui-view-front.png)

上の 4 枚は `scripts/screenshot-gui-views.sh` で再生成できる（スタックを
ヘッドレスで起動し、`hpc-app --set <VSS パス>=<値>` で前照灯ロー・尾灯・
左インジケーター・ドア開・トランク開・ワイパー Low・操舵 25° の姿勢を作ってから
各視点を撮る）。

書体は Inter に固定してある（`signal-gui/ui/fonts/` に同梱し、`app.slint` の
`default-font-family` で指定、`SLINT_EMBED_RESOURCES embed-files` で実行ファイルに
埋め込む）。固定する前は書体を指定しておらず、ホストの既定 sans-serif で描画して
いた。その結果、上の 4 枚を撮ったマシンと既定書体が違うホスト（`fc-match
sans-serif` が Noto Sans を返す環境）では、車両の描画は同じでも文字の幅と位置が
ずれ、docs の画像との RMSE が約 0.12 になった（既定書体だけを変更した比較:
Noto Sans 0.120、Liberation Sans 0.116、Inter 0.020）。
