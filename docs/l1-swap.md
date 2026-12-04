# L1 の差し替え（zenoh-pico / 素の TCP / MQTT 5）

uProtocol は「L2 の意味論（アドレス、RPC、Pub/Sub）は固定し、その下の L1 は
差し替えられる」ことを売りにしている。本 PoC の uP-L2 の下に L1 を 3 種類実装し、
**同じバイナリ・同じノード設定・同じシナリオ**が L1 だけ替えて全 PASS することを
示す。切り替えは環境変数 1 つ（`POC_L1`）。

```sh
scripts/run-l1-matrix.sh        # zenoh / tcp / mqtt / mixed を順に実行して表を出す
POC_L1=tcp  scripts/run-demo.sh --check
POC_L1=mqtt scripts/run-demo.sh --check
```

## 1. 結果（2026-12-04、クリーン環境）

`scripts/run-l1-matrix.sh` の出力。シナリオは `scripts/run-demo.sh --check`
そのもの（プラント＋Router 4＋Zone ECU 5 を新規に起動、hpc-app の 17 チェック、
続けてプラント停止後に Vehicle.Speed が Unavailable になることの確認）。

| L1 | シナリオ | チェック | プラント停止後 | 所要 |
|---|---|---|---|---:|
| zenoh（全リンク zenoh-pico） | ALL PASS | 17 / 17 | Unavailable | 約 20 s |
| tcp（全リンク素の TCP） | ALL PASS | 17 / 17 | Unavailable | 約 19 s |
| mqtt（全リンク MQTT 5、ブローカー経由） | ALL PASS | 17 / 17 | Unavailable | 約 19 s |
| mixed（リンクごとに混在） | ALL PASS | 17 / 17 | Unavailable | 約 19 s |

mixed は `POC_L1=zenoh,9511=tcp,9512=mqtt,9503=tcp,9531=mqtt,9505=tcp`：
バックボーンの一部は zenoh、front-ecu は TCP、chassis-ecu は MQTT、
Powertrain 系は TCP＋MQTT、hpc-app は TCP。Front Router は上流 zenoh・
下流 TCP と MQTT の 3 種を同時に持ち、uP-L2 メッセージを L1 をまたいで中継する。
各ノードは起動時に `front-router: link chassis-ecu l1=mqtt listen ...` の形で
使っている L1 を stderr に出すので、ログで裏取りできる。MQTT はブローカーの
ログでプロトコル v5 接続（`p5`）を確認した。

ctest には `integration-demo`（zenoh）に加えて `integration-demo-l1-tcp` /
`-mqtt` / `-mixed` を追加した（計 7 テスト。MQTT 系は mosquitto がある場合のみ）。

## 2. 継ぎ目の位置

Transport Port（`transport-port`）には継ぎ目が 2 つある。

```
Application ── Signal API
signal-api
   │ transport_port::ITransport   … Signal API 層 ⇔ uProtocol 層（従来からある継ぎ目）
transport-uprotocol（uP-L2: アドレス、RPC 相関、ルーティング、Publish ファンアウト）
   │ transport_port::ILink        … uP-L2 ⇔ L1（今回追加した継ぎ目）
transport-l1（zenoh / tcp / mqtt の実体。FramedLink が共通のハンドシェイク）
```

- `transport_port::ILink`（`transport-port/include/transport_port/link.hpp`）は
  「隣接ノードとの 1 対 1・メッセージ単位のバイトパイプ」。`Open / Close /
  SendRaw / PeerSeen / SetRawHandler` だけを持つ。
- uP-L2（`NodeTransport` と `Router`）は `ILink` しか見ない。以前は
  `ZenohLink` を直接 new していた 2 か所を、名前で L1 を引くファクトリ
  （`transport_l1::MakeLink(l1 名, endpoint)`）に替えただけで、ルーティングや
  購読学習のコードは無変更。
- **Signal API、zone-ecu、router、hpc-app、signal-gui の各 main と Provider は
  1 行も変えていない**（`git diff 5f917d3 -- signal-api zone-ecu router pal` は空。
  hpc-app と signal-gui の差分は `--set`／`--view` とシグナル処理で、L1 とは無関係）。
  これらは L1 のヘッダを include せず、L1 のライブラリ名も知らない。
- HELLO / HELLO_ACK ハンドシェイクと起動順序吸収のキューは、もともと
  ZenohLink の中にあったものを `FramedLink` に引き上げて 3 つの L1 で共有した。
  あわせて BYE フレーム（相手が去ったことの通知）を足した。

## 3. 各 L1 の実装

| | zenoh | tcp | mqtt |
|---|---|---|---|
| 実体 | リンクごとの zenoh-pico ピアセッション、キー式 1 つ | リンクごとの TCP 接続 1 本、長さ接頭辞（u32 BE）フレーム | リンクごとのトピック対、libmosquitto、プロトコル v5 |
| 中継物 | なし（ピア直結） | なし | ブローカー（mosquitto）。ホップごとに必ず経由 |
| リンクの識別 | endpoint の host:port | endpoint の host:port | endpoint のポート番号から `yoriito/up/link/<port>/{c2l,l2c}` |
| 相手断の検出 | BYE のみ（強制終了は検出できない） | 接続断（即時）＋BYE | Will に BYE を登録（ブローカーが代送）＋BYE |
| 到達保証 | セッション上は信頼配送。過負荷時は送信側がブロック（背圧、送信キュー 1024 件） | TCP。過負荷時は送信側がブロック（背圧） | QoS 0（既定）または QoS 1（`POC_MQTT_QOS=1`） |
| 最大メッセージ | 65,536 B（zenoh-pico の既定 4,096 B から引き上げ。下記） | 16 MiB（自前の上限） | ブローカー設定依存（既定で 256 MiB） |
| 追加の依存 | zenoh-pico（ソース同梱ビルド） | なし | libmosquitto-dev、ブローカー |

MQTT の使い方について：ブローカーは「そのホップのバイト運び」にしか使っていない。
Signal の配信先を決めるのは従来どおり uP-L2 の Router（購読 RPC の通過で逆経路を
学習）であり、ブローカーのトピック・ファンアウトには乗せていない。MQTT を
「L1」として差し替えるという今回の主旨に合わせた選択で、Signal ごとにトピックを
切ってブローカーに配信させる構成（＝ Router の役割の一部を MQTT に寄せる）は
別の設計になる。

## 4. 切り替え方と優先順位

L1 はリンク単位の属性で、両端が一致している必要がある。優先順位（高い順）：

1. 環境変数 `POC_L1="<既定>[,<ポート>=<l1>]..."`（例 `tcp`、
   `zenoh,9512=mqtt`）。ポートはリンクの endpoint ポート＝両端が共有する唯一の値
2. 設定ファイルのリンク行 `link <name> connect <ep> l1 <name>`
3. 設定ファイルのノード既定 `l1 <name>`
4. `zenoh`

MQTT のブローカーは `POC_MQTT_BROKER=host:port`（既定 127.0.0.1:1883）。
`run-demo.sh` は `POC_L1` に mqtt が含まれ、かつ `POC_MQTT_BROKER` が未設定なら、
専用の mosquitto を 127.0.0.1:18830 に起動する。

### 実行時切り替えにしなかった理由

**起動時設定での切り替え**とした。理由：

- リンクは 2 ノード間の対であり、L1 を替えるには両端が同時に乗り換える必要が
  ある。実行中にやるには L2 の上に「切替予告→送信停止→未完了 RPC の扱い→
  新 L1 でハンドシェイク→再開」という乗り換え手順（とその失敗時の巻き戻し）を
  新設することになり、検証対象が「L1 の独立性」から「無停止切替プロトコル」に
  変わってしまう。
- 今回示したいのは「L2 より上が L1 を知らない」ことで、それは同一バイナリ・
  同一設定が環境変数だけで 3 種の L1 と混在構成の上で動くことで足りる。
- 実車でも L1 は車両構成で決まる静的な属性で、走行中に付け替えるものではない。

なお混在構成（mixed）は「1 台の中で L1 が同時に複数動いている」状態なので、
ノード単位の再起動で段階的に L1 を移行することは今の実装でできる（両端を
同じ L1 設定で再起動すれば、他のリンクは動いたまま）。

## 5. 作業中に見つかったこと

- **zenoh-pico の送信が相手断で固まる事象**：相手プロセスが終了した直後の
  セッションに `z_put()` すると、セッション内部のピアミューテックス待ちで
  戻らなくなる場合があった（1.10、ピアモード。スタックは `z_put → _z_write →
  _z_send_n_msg → _z_mutex_rec_lock` で、保持スレッドが見当たらない）。
  従来実装は受信スレッド上で直接 `z_put` していたため、中継先が死ぬと
  その Router の受信スレッドごと止まり、終了時にもハングした（GUI を強制終了した
  直後に 1 回観測。その後 33 回の強制終了試行では再現せず、頻度は低い）。
  原因は zenoh-pico 側と見ているが未特定（`_zp_unicast_process_peer_event` に
  ミューテックス保持のまま return する経路があるのは確認したが、それが原因だと
  いう裏付けは取れていない）。対策として zenoh L1 の送信をリンクごとの専用
  スレッドに移し、2 秒戻らなければそのリンクだけを断として扱い、終了時は
  固まったセッションを放棄するようにした。
- **zenoh-pico のメッセージサイズ上限**：既定のフラグメント上限が 4,096 B で、
  それを超える uP-L2 メッセージは黙って落ちていた。`FRAG_MAX_SIZE=65536` に
  引き上げた（トップレベル CMakeLists）。Signal の更新は 100 B 前後なので
  従来のシナリオには影響しない。
- **MQTT ブローカーの Nagle**：mosquitto は既定でクライアント向けソケットに
  TCP_NODELAY を付けない。QoS 1 だと RPC が約 11 往復/s まで落ちた
  （Router 2 段。PUBACK と遅延 ACK の噛み合わせとみられる）。
  `set_tcp_nodelay true` を入れると同じ経路で約 1,800 往復/s。
  スクリプトが起動するブローカーにはこの設定を入れてある。
- 相手が去った後のリンクに溜めたメッセージを、次に接続してきた別プロセスへ
  流してしまわないよう、「一度つながった後の断」では送信をキューせず捨てる
  ようにした（起動順序吸収のキューは初回ハンドシェイク前だけ）。
