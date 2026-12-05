# zenoh-pico upstream 提出ノート

対象バグ: peer-mode stream reader（`src/transport/unicast/read.c` の `_z_unicast_peer_read`）で、TCP read がメッセージ長2バイトの途中で分割され、残りが次の read で揃った場合に `flow_state` が `_Z_FLOW_STATE_PENDING_SIZE` のまま残り、次のメッセージの先頭バイトを長さとして誤読してリンクが無言になる。

ローカル修正: `scripts/patches/zenoh-pico-stream-size-split.patch`（PENDING_SIZE ケースでメッセージ全体が揃った時点で `flow_state = _Z_FLOW_STATE_INACTIVE` に戻す2行追加）。

調査日: 2026-12-05。出典は末尾。

## バグの存在範囲と提出先ブランチ

- **main（60306bc、2026-11-09 時点）に存在**。ローカルの .deps チェックアウトがこの版で、パッチの適用先。
- **リリース 1.10.2（タグ `1.10.2`）にも同一コードが存在**することを実物で確認した。つまり現行リリースに実在するバグ。
- 提出先は **main**。リリースブランチ（`release/1.10.2` 等）はメンテナが main から切って戻す運用で、外部コントリビュータの修正は main 向け PR が標準。バックポート要否はメンテナ判断に委ねる（PR 本文で「1.10.2 でも再現する」と書いておくと判断材料になる）。

## 提出に必要な手順チェックリスト

1. Eclipse Foundation アカウントを作成し、ECA に電子署名する（後述。本人のみ可）。
2. GitHub のコミット用メールアドレスを、ECA を署名した Eclipse アカウントのメールアドレスと一致させる。ECA チェックは PR 時に自動で走り、不一致だとブロックされる。
3. Issue を先に立てる。CONTRIBUTING.md に必須とは書かれていないが、リポジトリには bug report テンプレート（タイトル接頭辞 `[Bug]`、ラベル `bug`）があり、PR テンプレートにも Related Issues 欄（`Fixes #123` 形式）がある。バグ修正は Issue 先行が実質の作法。
   - Issue に書く内容: バグの説明、再現手順（必須欄）、System info（プラットフォーム、CPU、zenoh のバージョン/コミット。必須欄）。
   - 再現条件の要点: peer モード + TCP、受信側で長さプレフィックス（2バイト）が read 境界で分割されること。高負荷時に発生しやすく、通常負荷では踏みにくい点も明記する。
4. `eclipse-zenoh/zenoh-pico` を fork し、main から作業ブランチを切る。
5. 修正を実装する。コメントは最小限に（後述のスタイル参照）。ローカルのパッチはコメント1行を含むが、upstream のコードベースはコメントが少なく、状態遷移の説明は PR 本文に書く方が通りやすい。
6. 回帰テストを添える（後述のテスト要件参照）。
7. clang-format をかける（CI で dry-run チェックがあり、違反は落とされる）。
8. ローカルでテストを実行する: `Z_FEATURE_LINK_TLS=1 Z_FEATURE_LOCAL_QUERYABLE=1 Z_FEATURE_LOCAL_SUBSCRIBER=1 Z_FEATURE_UNSTABLE_API=1 CMAKE_GENERATOR=Ninja ASAN=ON make BUILD_TYPE=Debug test`（CI の unit test ジョブと同一条件。ASan 有効）。
9. コミットは `git commit -s` で Signed-off-by を付ける（必須。後述）。
10. fork へ push し、main 向けに PR を作る。PR テンプレートの3節（What does this PR do? / Why is this change needed? / Related Issues）を埋める。
11. CI を確認する。主なジョブ: unit tests（ASan）、clang-format、c99 コンパイルチェック、valgrind メモリリーク、各種プラットフォームビルド。生成ファイル同期チェック（`include/zenoh-pico.h` と `library.json` が version.txt と同期しているか）もあるが、今回の変更範囲では無関係。

## スタイル・形式の要点

### コードスタイル

- `.clang-format` あり: Google ベース、インデント4、ColumnLimit 120、ポインタは右寄せ（`int *p` 形式）。CI ジョブ `clang-format` が `include/ src/ tests/ examples/` の全 `.h/.c` に `clang-format -n -Werror` をかけ、1件でも崩れると落ちる。
- C99 でもコンパイルできることが CI で別途チェックされる。C11 以降の記法は使わない。
- 命名は既存踏襲: 内部関数は `_z_` 接頭辞、状態定数は `_Z_FLOW_STATE_*`。今回の修正は既存の代入文の追加のみで新規命名は不要。
- ファイル冒頭のライセンスヘッダ（EPL-2.0 OR Apache-2.0、SPDX 行付き）は既存ファイルでは変更不要。新規ファイルを作る場合は同じヘッダを付ける。

### コミットメッセージ

- Conventional Commits 形式が主流: `fix(transport): ...`、`fix(codec): ...` のように `type(scope): 要約`。main の最新コミットも `fix(codec): bound HELLO locator count by remaining bytes (#1237)`。
- ただし接頭辞なしのタイトルもマージされている（例: "Check for ZID bounds when deserializing timestamps"）。必須ではないが、今回の変更は `fix(transport):` が自然。
- squash マージ時に PR 番号 `(#NNNN)` が末尾に付く運用。コミット側で付ける必要はない。
- **全コミットに `Signed-off-by: Name <email>` フッタが必須**（`git commit -s`）。CONTRIBUTING.md 明記。

### PR の作法

- テンプレート必須節: What / Why / Related Issues。
- 外部コントリビュータの小規模な `fix(...)` PR は日常的にマージされている（直近でも transport の1件修正など）。2行の修正 + 回帰テストという形は実績のある粒度。

## テスト要件

- テストは `tests/` 直下に C ファイルを置き、ルート `CMakeLists.txt` に `add_executable(...)` と `add_test(...)` の2行を対で登録する方式（tests 専用の CMakeLists はない）。実行は `make test`（内部で ctest）。
- 既存の peer unicast テストは `tests/z_test_peer_unicast.c`（公開 API で2ノードを立てる統合寄りのテスト）。
- このバグの回帰テストの置き場の候補:
  1. **新規 unit test ファイル**（例: `tests/z_transport_unicast_read_test.c`）を CMakeLists に登録する。ただし対象関数は static で、ソケットを介する経路なので、単体で直接叩くにはリンク層の差し替えが必要になる場合がある。
  2. **`z_test_peer_unicast` の拡張**: 実ソケット越しに「長さプレフィックスが分割される」状況を意図的に作る（送信側で2バイトを分けて送る中継を挟む等）。再現性は高いがテストが重くなる。
  3. Python 統合テスト（`tests/*.py`、`integration.yaml` で実行）: toxiproxy を使う接続回復テストの前例（`ci: use toxiproxy to test connection restore`）があり、分割送信の再現にはこの層が一番素直。
- どの形が好まれるかはメンテナ次第。Issue の段階で「回帰テストはどの形がよいか」を一言添えておくと PR での手戻りが減る。
- CI の unit test は ASan 有効 + 別ジョブで valgrind。メモリ関連の退行があると落ちる（今回の変更は確保・解放に触らない）。

## ユーザー本人でないとできない手続き

- **Eclipse Foundation アカウント作成**（accounts.eclipse.org）と **ECA（Eclipse Contributor Agreement）への電子署名**（eclipse.org/legal/ECA.php）。代理不可。
  - ECA は3年ごとに再確認が必要（署名時に案内される）。
  - 署名に使うメールアドレス = GitHub コミットの author メール = Eclipse アカウントのメール、の3点を一致させること。不一致だと ECA チェックで PR が止まる。
- **GitHub で fork する操作と PR の作成**は本人の GitHub アカウント（KazuyoshiAkiyama）で行う。push 用の認証も本人のものが必要。
- Signed-off-by は DCO（Developer Certificate of Origin）への同意表明を兼ねる。本人が内容を理解して `git commit -s` するのが前提の仕組みなので、コミット作成自体も本人の手で行うのが筋。

## 出典

- zenoh-pico リポジトリ（main @ 60306bc、ローカル .deps チェックアウトで実物確認）: `CONTRIBUTING.md`、`.clang-format`、`.github/pull_request_template.md`、`.github/ISSUE_TEMPLATE/bug_report.yml`、`.github/workflows/ci.yml`、`CMakeLists.txt`（テスト登録部）、`version.txt`（1.10.2）
- タグ `1.10.2` の `src/transport/unicast/read.c`（一時クローンで実物確認、確認後削除）
- マージ済み PR 一覧: https://github.com/eclipse-zenoh/zenoh-pico/pulls?q=is%3Apr+is%3Amerged
- Eclipse Contributor Agreement: https://www.eclipse.org/legal/eca/eca.html
- Eclipse の Git 経由コントリビューション手順: https://wiki.eclipse.org/Development_Resources/Contributing_via_Git
