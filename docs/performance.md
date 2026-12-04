# 通信経路を通した性能評価

`codec-bench`（コーデック単体：protobuf 82 B 等）とは別に、**uP-L2＋コーデック＋
L1＋Router を実際に通した**数値を、L1 ごとに取った。計測ツールは `net-bench`、
実行は `scripts/run-net-bench.sh`、表の生成は `scripts/perf-report.py`
（生データは `docs/perf-results.jsonl`）。

## 1. 前提条件（必ず先に読むこと）

- **同一マシン内のプロセス間通信**。全プロセスが 1 台の VM 上で、リンクは
  すべて loopback（127.0.0.1）。実ネットワークの遅延・損失・帯域は含まない。
  車載 Ethernet／CAN FD 上の数値ではない。
- マシン：2 vCPU の VM（Intel Xeon 2.1 GHz、メモリ 8 GB、Linux 6.18、
  コンテナ内）。クライアント・サーバー・Router（・ブローカー）が 2 コアを
  取り合うので、**プロセス数の多い経路ほどスケジューリング待ちが乗る**。
  とくに p99 以上と max は L1 の性質というより CPU の取り合いを見ている。
- ビルド：GCC 13.3、Release（`-O3`）。zenoh-pico 1.10（2026-11-09 時点の main）、
  mosquitto / libmosquitto 2.0.18、ブローカーは `set_tcp_nodelay true`。
- 各ケースは 1 回の実行。測定の繰り返しによる信頼区間は取っていない。
  数 % の差は誤差として読むこと。
- 時刻は CLOCK_MONOTONIC（ns）。送受が同一マシンなので片道遅延に時計合わせは
  不要。

## 2. 何を測ったか

| 観点 | 方法 |
|---|---|
| RPC 往復レイテンシ | クライアントが RpcRequest を送り、エコーサーバーの RpcResponse を受けるまで。逐次 5,000 回（ウォームアップ 500 回を除く）。要求と応答は同サイズ |
| 経路の長さ | 直結（Router 0・リンク 1 本）／Router 1 段（リンク 2 本）／Router 2 段（リンク 3 本）。2 段は hpc-app → Central Router → Front Router → chassis-ecu と同じ形 |
| Router 中継のコスト | 上の 3 経路の p50 の差分 |
| メッセージサイズ | `reason` フィールドにパディングを入れ、要求 77 B／約 1.1 KB／約 16 KB |
| コーデック | protobuf／msgpack／json を経路全体で切り替え（`POC_CODEC`）、Router 2 段で RPC |
| Pub/Sub 遅延分布 | サーバーが 1,000 msg/s で 5,000 件 Publish（送出時刻入り）、クライアントが受信時刻との差を記録。Router は購読 RPC の通過で学習した逆経路に中継 |
| Pub/Sub スループット | 同じ経路で 100,000 件を無制限に送出し、受信側の到着レートと欠落を見る |
| 起動時間 | 起動済み Router にクライアントが接続してから、リンク確立（WaitReady）と最初の RPC 成功まで。10 回 |
| 実スタック照合 | デモと同じ全プロセス構成で、SignalClient の GetCurrent／SetTarget を実 Zone ECU に対して 2,000 回 |

L1 の変種は 5 つ：zenoh-pico（既定＝専用送信スレッド）、zenoh-pico inline 送信
（`POC_ZENOH_INLINE_SEND=1`。送信スレッドへの受け渡しを省いた従来方式で、
受け渡しのコストを見るための比較対象。`docs/l1-swap.md` §5 の理由で既定には
していない）、素の TCP、MQTT 5 QoS 0、MQTT 5 QoS 1。

4.1〜4.7 は `net-bench` のエコーサーバー相手で、Transport Port（`ITransport`）の
高さで測っている（Provider の検証処理や PAL は含まない）。Signal API と実 Provider
を含めた数値は 4.8。

## 3. 測っていないもの

- 実ネットワーク越し、別マシン間、実 ECU（MCU）上の数値
- 複数クライアント同時・並行 RPC（すべて逐次、未完了 1 件）
- 長時間安定性、メモリ使用量、CPU 使用率
- SOME/IP、gRPC（未実装）
- 損失・遅延を注入した条件での挙動

## 4. 結果

<!-- BEGIN GENERATED -->
### 4.1 RPC 往復レイテンシ（小メッセージ、protobuf、µs）

要求 77 B・応答ほぼ同サイズ。逐次実行（同時に未完了の要求は 1 件）。

| L1 | 経路 | p50 | p90 | p99 | p99.9 | max | 平均 | 往復/s | 失敗 |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| zenoh-pico | 直結（Router 0） | 121 | 154 | 215 | 1,204 | 2,179 | 128 | 7,772 | 0 |
| zenoh-pico | Router 1 段 | 252 | 340 | 612 | 2,591 | 3,294 | 275 | 3,637 | 0 |
| zenoh-pico | Router 2 段 | 412 | 563 | 1,068 | 2,996 | 4,588 | 442 | 2,262 | 0 |
| zenoh-pico（inline 送信） | 直結（Router 0） | 87.8 | 113 | 220 | 1,237 | 3,329 | 95.1 | 10,501 | 0 |
| zenoh-pico（inline 送信） | Router 1 段 | 172 | 219 | 448 | 777 | 2,326 | 183 | 5,457 | 0 |
| zenoh-pico（inline 送信） | Router 2 段 | 263 | 362 | 586 | 1,440 | 2,828 | 281 | 3,556 | 0 |
| 素の TCP | 直結（Router 0） | 89.1 | 117 | 264 | 2,070 | 2,985 | 99.3 | 10,049 | 0 |
| 素の TCP | Router 1 段 | 157 | 192 | 331 | 777 | 2,256 | 162 | 6,167 | 0 |
| 素の TCP | Router 2 段 | 218 | 271 | 563 | 1,447 | 3,291 | 233 | 4,293 | 0 |
| MQTT 5 QoS 0 | 直結（Router 0） | 166 | 217 | 379 | 1,329 | 3,274 | 179 | 5,577 | 0 |
| MQTT 5 QoS 0 | Router 1 段 | 330 | 436 | 772 | 3,067 | 5,255 | 359 | 2,784 | 0 |
| MQTT 5 QoS 0 | Router 2 段 | 564 | 723 | 1,716 | 4,229 | 7,486 | 612 | 1,633 | 0 |
| MQTT 5 QoS 1 | 直結（Router 0） | 169 | 205 | 361 | 1,783 | 3,017 | 180 | 5,550 | 0 |
| MQTT 5 QoS 1 | Router 1 段 | 370 | 477 | 895 | 2,523 | 3,682 | 393 | 2,547 | 0 |
| MQTT 5 QoS 1 | Router 2 段 | 518 | 698 | 1,213 | 4,066 | 20,945 | 566 | 1,765 | 0 |

### 4.2 Router 中継のコスト（RPC p50 の差分、µs）

1 段あたり = 往復で Router を 2 回通過（要求と応答）＋リンク 1 本ぶんの L1 往復。

| L1 | 直結 | 1 段 | 2 段 | 1 段目の増分 | 2 段目の増分 | 1 段あたり平均 |
|---|---:|---:|---:|---:|---:|---:|
| zenoh-pico | 121 | 252 | 412 | 131 | 160 | 146 |
| zenoh-pico（inline 送信） | 87.8 | 172 | 263 | 84.5 | 90.8 | 87.7 |
| 素の TCP | 89.1 | 157 | 218 | 67.8 | 61.2 | 64.5 |
| MQTT 5 QoS 0 | 166 | 330 | 564 | 165 | 233 | 199 |
| MQTT 5 QoS 1 | 169 | 370 | 518 | 201 | 148 | 174 |

### 4.3 メッセージサイズの影響（RPC p50 / p99、µs、protobuf、Router 1 段）

| L1 | 77 B | 1,104 B | 16,465 B |
|---|---:|---:|---:|
| zenoh-pico | 252 / 612 | 258 / 611 | 440 / 1,077 |
| zenoh-pico（inline 送信） | 172 / 448 | 175 / 415 | 334 / 728 |
| 素の TCP | 157 / 331 | 145 / 388 | 193 / 465 |
| MQTT 5 QoS 0 | 330 / 772 | 323 / 867 | 407 / 1,023 |
| MQTT 5 QoS 1 | 370 / 895 | 368 / 797 | 408 / 833 |

### 4.4 コーデックの影響（経路込み、Router 2 段、RPC、µs）

| L1 | codec | 小: 要求サイズ | 小: p50 | 小: p99 | 大: 要求サイズ | 大: p50 | 大: p99 |
|---|---|---:|---:|---:|---:|---:|---:|
| zenoh-pico | protobuf | 77 B | 412 | 1,068 | 1,104 B | 401 | 896 |
| zenoh-pico | msgpack | 94 B | 364 | 989 | 1,120 B | 367 | 885 |
| zenoh-pico | json | 386 B | 560 | 1,122 | 1,410 B | 611 | 1,416 |
| 素の TCP | protobuf | 77 B | 218 | 563 | 1,104 B | 229 | 478 |
| 素の TCP | msgpack | 94 B | 175 | 368 | 1,120 B | 195 | 526 |
| 素の TCP | json | 386 B | 356 | 842 | 1,410 B | 430 | 994 |
| MQTT 5 QoS 0 | protobuf | 77 B | 564 | 1,716 | 1,104 B | 560 | 1,276 |
| MQTT 5 QoS 0 | msgpack | 94 B | 557 | 1,534 | 1,120 B | 626 | 1,456 |
| MQTT 5 QoS 0 | json | 386 B | 828 | 1,921 | 1,410 B | 821 | 1,885 |

### 4.5 Pub/Sub の片道遅延分布（1,000 msg/s で送出、66 B、µs）

| L1 | 経路 | p50 | p90 | p99 | p99.9 | max | 受信 / 送信 | 順序逆転 |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| zenoh-pico | 直結（Router 0） | 160 | 227 | 338 | 1,818 | 3,031 | 5,000 / 5,000 | 0 |
| zenoh-pico | Router 1 段 | 251 | 380 | 556 | 2,619 | 5,435 | 5,000 / 5,000 | 0 |
| zenoh-pico | Router 2 段 | 320 | 449 | 702 | 5,744 | 7,643 | 5,000 / 5,000 | 0 |
| zenoh-pico（inline 送信） | 直結（Router 0） | 105 | 165 | 263 | 612 | 708 | 5,000 / 5,000 | 0 |
| zenoh-pico（inline 送信） | Router 1 段 | 203 | 303 | 466 | 2,597 | 5,169 | 5,000 / 5,000 | 0 |
| zenoh-pico（inline 送信） | Router 2 段 | 260 | 372 | 555 | 2,618 | 4,701 | 5,000 / 5,000 | 0 |
| 素の TCP | 直結（Router 0） | 86.8 | 141 | 267 | 2,693 | 16,422 | 5,000 / 5,000 | 0 |
| 素の TCP | Router 1 段 | 173 | 264 | 381 | 2,305 | 3,085 | 5,000 / 5,000 | 0 |
| 素の TCP | Router 2 段 | 200 | 306 | 1,063 | 3,828 | 6,236 | 5,000 / 5,000 | 0 |
| MQTT 5 QoS 0 | 直結（Router 0） | 198 | 320 | 1,015 | 3,181 | 4,067 | 5,000 / 5,000 | 0 |
| MQTT 5 QoS 0 | Router 1 段 | 303 | 446 | 756 | 2,926 | 5,083 | 5,000 / 5,000 | 0 |
| MQTT 5 QoS 0 | Router 2 段 | 444 | 592 | 994 | 4,923 | 5,542 | 5,000 / 5,000 | 0 |
| MQTT 5 QoS 1 | 直結（Router 0） | 195 | 281 | 428 | 1,961 | 3,158 | 5,000 / 5,000 | 0 |
| MQTT 5 QoS 1 | Router 1 段 | 324 | 467 | 688 | 3,269 | 4,595 | 5,000 / 5,000 | 0 |
| MQTT 5 QoS 1 | Router 2 段 | 436 | 582 | 1,490 | 6,914 | 10,041 | 5,000 / 5,000 | 0 |

### 4.6 Pub/Sub スループット（無制限送出、66 B）

受信側で観測した到着レートと欠落。遅延 p50 は送出が受信より速いぶんの滞留（キュー待ち）を含む。

| L1 | 経路 | 受信 msg/s | 受信 / 送出 | 欠落 | 遅延 p50 |
|---|---|---:|---:|---:|---:|
| zenoh-pico | 直結（Router 0） | 385,033 | 100,000 / 100,000 | 0.0 % | 0.7 ms |
| zenoh-pico | Router 1 段 | 349,785 | 100,000 / 100,000 | 0.0 % | 39.8 ms |
| zenoh-pico | Router 2 段 | 256,604 | 100,000 / 100,000 | 0.0 % | 62.6 ms |
| zenoh-pico（inline 送信） | 直結（Router 0） | 974,183 | 100,000 / 100,000 | 0.0 % | 7.7 ms |
| zenoh-pico（inline 送信） | Router 1 段 | 207,801 | 100,000 / 100,000 | 0.0 % | 205.9 ms |
| zenoh-pico（inline 送信） | Router 2 段 | 180,232 | 100,000 / 100,000 | 0.0 % | 166.6 ms |
| 素の TCP | 直結（Router 0） | 906,080 | 100,000 / 100,000 | 0.0 % | 29.0 ms |
| 素の TCP | Router 1 段 | 538,692 | 100,000 / 100,000 | 0.0 % | 30.7 ms |
| 素の TCP | Router 2 段 | 217,605 | 100,000 / 100,000 | 0.0 % | 132.0 ms |
| MQTT 5 QoS 0 | 直結（Router 0） | 211,488 | 100,000 / 100,000 | 0.0 % | 184.8 ms |
| MQTT 5 QoS 0 | Router 1 段 | 79,050 | 100,000 / 100,000 | 0.0 % | 513.7 ms |
| MQTT 5 QoS 0 | Router 2 段 | 46,835 | 100,000 / 100,000 | 0.0 % | 1,104.9 ms |
| MQTT 5 QoS 1 | 直結（Router 0） | 35,284 | 85,543 / 100,000 | 14.5 % | 1,015.2 ms |
| MQTT 5 QoS 1 | Router 1 段 | 23,192 | 83,316 / 100,000 | 16.7 % | 1,791.3 ms |
| MQTT 5 QoS 1 | Router 2 段 | 13,999 | 91,389 / 100,000 | 8.6 % | 3,165.2 ms |

### 4.7 起動時間（リンク確立まで、ms）

起動済みの Router にクライアントが接続し、ハンドシェイク完了（WaitReady）までと、最初の RPC 成功まで。

| L1 | 試行 | リンク確立 中央値 | 最小 | 最大 | 初回 RPC 成功 中央値 |
|---|---:|---:|---:|---:|---:|
| zenoh-pico | 10 | 621 | 541 | 714 | 622 |
| 素の TCP | 10 | 75 | 50 | 151 | 76 |
| MQTT 5 QoS 0 | 10 | 50 | 50 | 51 | 51 |

### 4.8 実スタックでの照合（Signal API 経由、µs）

プラント＋Router 4＋Zone ECU 5 を起動し、hpc-app と同じ立場のノードから SignalClient で実 ECU を呼ぶ。

| L1 | 操作 | Signal | Owner | Router 段数 | p50 | p90 | p99 | max | 失敗 |
|---|---|---|---|---:|---:|---:|---:|---:|---:|
| zenoh-pico | GetCurrent | TraveledDistance | central-ecu | 1 | 256 | 353 | 652 | 2,460 | 0 |
| zenoh-pico | GetCurrent | Speed | chassis-ecu | 2 | 408 | 562 | 884 | 3,431 | 0 |
| zenoh-pico | GetCurrent | Powertrain.FuelSystem.Level | rear-ecu | 2 | 404 | 589 | 1,316 | 3,505 | 0 |
| zenoh-pico | SetTarget | Cabin.HVAC.FanSpeed | central-ecu | 1 | 271 | 362 | 632 | 2,457 | 0 |
| zenoh-pico | SetTarget | Body.Lights.Taillights | rear-ecu | 2 | 377 | 480 | 761 | 1,514 | 0 |
| 素の TCP | GetCurrent | TraveledDistance | central-ecu | 1 | 148 | 187 | 334 | 1,496 | 0 |
| 素の TCP | GetCurrent | Speed | chassis-ecu | 2 | 180 | 254 | 484 | 11,140 | 0 |
| 素の TCP | GetCurrent | Powertrain.FuelSystem.Level | rear-ecu | 2 | 214 | 278 | 652 | 8,295 | 0 |
| 素の TCP | SetTarget | Cabin.HVAC.FanSpeed | central-ecu | 1 | 141 | 196 | 349 | 2,532 | 0 |
| 素の TCP | SetTarget | Body.Lights.Taillights | rear-ecu | 2 | 206 | 257 | 410 | 1,717 | 0 |
| MQTT 5 QoS 0 | GetCurrent | TraveledDistance | central-ecu | 1 | 344 | 452 | 771 | 2,409 | 0 |
| MQTT 5 QoS 0 | GetCurrent | Speed | chassis-ecu | 2 | 584 | 762 | 1,163 | 4,929 | 0 |
| MQTT 5 QoS 0 | GetCurrent | Powertrain.FuelSystem.Level | rear-ecu | 2 | 558 | 748 | 1,298 | 5,071 | 0 |
| MQTT 5 QoS 0 | SetTarget | Cabin.HVAC.FanSpeed | central-ecu | 1 | 363 | 586 | 1,084 | 5,523 | 0 |
| MQTT 5 QoS 0 | SetTarget | Body.Lights.Taillights | rear-ecu | 2 | 619 | 811 | 1,186 | 3,864 | 0 |
<!-- END GENERATED -->

## 5. 読み取り

以下は上の表からの読み取りで、§1 の前提（同一マシン、2 vCPU、各 1 回実行）の
範囲でのみ成り立つ。

**RPC（4.1、4.8）**
- どの L1 でも、Router 2 段を通す RPC の p50 は 1 ms 未満（素の TCP 218 µs、
  zenoh-pico 412 µs、MQTT 5 QoS 0 564 µs）。p99 は 0.6〜1.7 ms。
- 素の TCP が全経路で最も速い。MQTT は各ホップがブローカーを経由する
  （プロセス間の受け渡しが 1 回増える）ぶん、TCP の約 1.9〜2.6 倍。
- 実スタック（4.8）の値はエコーサーバー（4.1）と同じ水準で、Router 段数に対する
  傾向も一致する（例：TCP の 2 段は 4.1 で 218 µs、実 ECU の GetCurrent で
  180〜214 µs）。Provider の検証や PAL 呼び出しは、この粒度では経路コストに
  埋もれている。SetTarget と GetCurrent の差もほぼない（SetTarget の応答は
  受理の通知であり、物理到達を待たないため）。

**Router 中継（4.2）**
- Router 1 段あたりの増分（RPC 往復、p50）は、素の TCP で約 65 µs、
  zenoh-pico inline で約 88 µs、zenoh-pico（既定）で約 146 µs、MQTT で
  約 170〜200 µs。この増分には Router の処理（復号→経路表引き→再符号化）と、
  増えたリンク 1 本ぶんの L1 往復の両方が入っている。L1 によって増分が 3 倍
  違うので、支配的なのは Router のロジックではなく L1 とスレッド間の受け渡し。

**zenoh-pico の送信スレッド化のコスト（4.1 の zenoh-pico と inline の差）**
- 送信を専用スレッドに渡す既定方式は、inline に比べて p50 が直結で約 33 µs、
  2 段で約 150 µs 遅い（2 段で 1.6 倍）。受け渡しのたびにスレッドの起床が
  入るためで、コア数が少ない本環境では大きめに出ているとみられる。
  これは堅牢性（相手断で Router が止まらない）との引き換えで、判断の経緯は
  `docs/l1-swap.md` §5。性能を優先するなら `POC_ZENOH_INLINE_SEND=1` で
  従来方式に戻せる。

**メッセージサイズ（4.3）**
- 77 B と約 1.1 KB の差は誤差の範囲。約 16 KB では p50 が TCP で約 +40 µs、
  MQTT で約 +40〜80 µs、zenoh-pico で約 +160〜190 µs。zenoh-pico は
  2,048 B のバッチを超えるとフラグメント化するぶんが乗る。
- Signal の更新メッセージは 100 B 前後なので、現状のカタログではサイズは
  支配要因にならない。

**コーデック（4.4）**
- 経路を通すと、JSON は protobuf より p50 で約 36〜63 % 遅い（zenoh-pico
  412→560 µs、TCP 218→356 µs、MQTT 564→828 µs）。サイズが 5 倍（77→386 B）に
  なることと、符号化・復号が Router の段数ぶん繰り返されることの両方が効く。
- msgpack は protobuf と同等か、やや速く出た（zenoh-pico 364 対 412 µs、
  TCP 175 対 218 µs、MQTT は 557 対 564 µs で差なし）。各 1 回の実行であり、
  この差が再現するかは未確認。少なくとも「protobuf が明確に有利」という
  結果ではない。サイズは protobuf 77 B に対し msgpack 94 B。

**Pub/Sub（4.5、4.6）**
- 1,000 msg/s の定常負荷では全 L1・全経路で欠落・順序逆転なし。片道 p50 は
  2 段で 200〜450 µs。
- 無制限送出では、素の TCP と zenoh-pico は 100,000 件を欠落なく運んだ
  （送信側をブロックする背圧が効く）。MQTT QoS 0 も欠落はなかったが、
  到着レートは 2 段で約 4.7 万 msg/s まで下がり、滞留による遅延が 1 秒を超える。
- **MQTT QoS 1 は無制限送出で 8.6〜16.7 % を欠落した。** QoS 1 は「少なくとも
  1 回」の保証だが、ブローカー側の送信待ちキューが溢れると捨てられる
  （mosquitto の `max_queued_messages` 既定値 1000 に当たったとみられるが、
  設定を変えての確認はしていない）。過負荷時の挙動は QoS の名前から
  期待されるものと違うので、MQTT を使うならブローカー設定込みで評価が要る。
- 4.6 の「受信 msg/s」は 2 vCPU を送信・中継・受信が取り合う中での値で、
  ケース間のばらつきが大きい（zenoh-pico の既定と inline の逆転など）。
  桁の目安として読むこと。

**起動時間（4.7）**
- リンク確立は MQTT 約 50 ms、素の TCP 約 75 ms、zenoh-pico 約 620 ms。
  WaitReady が 50 ms 周期でポーリングしているので 50 ms が下限で、MQTT と
  TCP の値はほぼその量子化を見ている。zenoh-pico の約 0.6 秒はセッションの
  オープンにかかる時間。
- デモ全体の起動（`run-demo.sh` の固定 sleep 計 10 秒）は L1 に関係なく
  スクリプト側の待ちが支配的で、今回は詰めていない。

## 6. 再現方法

```sh
cmake --build build -j4
scripts/run-net-bench.sh                 # 約 15 分。docs/perf-results.jsonl を上書き
scripts/perf-report.py                   # §4 の表を再生成
VARIANTS=tcp scripts/run-net-bench.sh /tmp/tcp.jsonl   # 一部の L1 だけ
```

本書の §4 は 2026-12-04 の実行結果。zenoh-pico（既定）の行だけは、送信キューを
「溢れたら捨てる」から「背圧をかける」に直した後で取り直した別実行の値である
（直す前は無制限送出で 50〜87 % を欠落していた。他の L1 の行は最初の実行のまま）。
