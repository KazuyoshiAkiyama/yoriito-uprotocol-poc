# Notes for submitting the zenoh-pico fix upstream

The bug is in the peer-mode stream reader, `_z_unicast_peer_read` in `src/transport/unicast/read.c`. A TCP read splits in the middle of the 2 byte message length, and the rest arrives on the next read. `flow_state` stays `_Z_FLOW_STATE_PENDING_SIZE`. The reader then takes the first byte of the next message as the length. The link goes silent.

The local fix is `scripts/patches/zenoh-pico-stream-size-split.patch`. It adds 2 lines in the PENDING_SIZE case. Once the whole message is present, those lines set `flow_state = _Z_FLOW_STATE_INACTIVE`.

The investigation date is 2026-12-05. Sources are at the end.

## Where the bug is, and which branch to target

- The bug is on main (60306bc, as of 2026-11-09). The local .deps checkout is this revision, and it is where the patch applies.
- The same code is in release 1.10.2 (tag `1.10.2`). This was checked on the real tree. The bug is in the current release.
- The target is main. Release branches such as `release/1.10.2` are cut from main and merged back by the maintainers. For an outside contributor, a PR against main is the standard. Whether to backport is the maintainer's call. Say in the PR body that it also reproduces on 1.10.2. That gives them the fact they need.

## Checklist for the submission

1. Create an Eclipse Foundation account and sign the ECA. Details are below. Only you can do this.
2. Make the GitHub commit email match the email of the Eclipse account that signed the ECA. The ECA check runs on its own when you open the PR. A mismatch blocks the PR.
3. Open an Issue first. CONTRIBUTING.md does not say this is required. The repo has a bug report template. The title prefix is `[Bug]`, and the label is `bug`. The PR template has a Related Issues field in the form `Fixes #123`. For a bug fix, opening the Issue first is the practice people follow.
   - Put this in the Issue. Describe the bug, give reproduction steps (a required field), and fill System info (a required field). System info is the platform, the CPU, and the zenoh version or commit.
   - State the reproduction conditions. Use peer mode and TCP, and split the length prefix (2 bytes) on a read boundary at the receiver. Also say that high load makes it easier to hit and normal load makes it harder to hit.
4. Fork `eclipse-zenoh/zenoh-pico` and cut a work branch from main.
5. Implement the fix. Keep comments short. See the style notes below. The local patch has 1 comment line. The upstream tree has few comments. A state-transition note is more likely to be accepted in the PR body than in the code.
6. Add a regression test. See the test requirements below.
7. Run clang-format. CI has a dry-run check, and a violation fails the job.
8. Run the tests locally with `Z_FEATURE_LINK_TLS=1 Z_FEATURE_LOCAL_QUERYABLE=1 Z_FEATURE_LOCAL_SUBSCRIBER=1 Z_FEATURE_UNSTABLE_API=1 CMAKE_GENERATOR=Ninja ASAN=ON make BUILD_TYPE=Debug test`. This matches the CI unit test job. ASan is on.
9. Commit with `git commit -s` so the commit has Signed-off-by. This is required. Details are below.
10. Push to the fork and open a PR against main. Fill the 3 sections of the PR template. They are "What does this PR do?", "Why is this change needed?", and "Related Issues".
11. Check CI. The main jobs are unit tests (ASan), clang-format, the c99 compile check, a valgrind leak check, and builds on the various platforms. There is also a generated-file sync check. It checks that `include/zenoh-pico.h` and `library.json` match version.txt. This change does not touch that check.

## Style and format

### Code style

- There is a `.clang-format`. It is based on Google, with indent 4, ColumnLimit 120, and pointers aligned right, as in `int *p`. The CI job `clang-format` runs `clang-format -n -Werror` on every `.h/.c` file under `include/ src/ tests/ examples/`. If 1 file is off, the job fails.
- CI also checks that the code compiles as C99. Do not use C11 syntax or anything later.
- Follow the names already in the tree. Internal functions use the `_z_` prefix. State constants use `_Z_FLOW_STATE_*`. This fix only adds an assignment of the existing kind. No new name is needed.
- The license header at the top of a file is EPL-2.0 OR Apache-2.0, with an SPDX line. Do not change it on an existing file. On a new file, use the same header.

### Commit messages

- Conventional Commits is the common form, as in `fix(transport): ...` and `fix(codec): ...`, that is `type(scope): ` followed by a summary. The latest commit on main is also `fix(codec): bound HELLO locator count by remaining bytes (#1237)`.
- Titles with no prefix have been merged too. One of them is "Check for ZID bounds when deserializing timestamps". A prefix is not required. For this change, `fix(transport):` is the natural choice.
- On a squash merge, the PR number `(#NNNN)` is added at the end. You do not add it on the commit.
- Every commit must have a `Signed-off-by: Name <email>` footer (`git commit -s`). CONTRIBUTING.md says so.

### How to shape the PR

- The required template sections are What, Why, and Related Issues.
- Small `fix(...)` PRs from outside contributors are merged as a normal matter. A recent example is 1 transport fix, among others. A 2 line fix plus a regression test is a size that has landed before.

## Test requirements

- Put a C file directly under `tests/`, and register a pair of lines in the root `CMakeLists.txt`, `add_executable(...)` and `add_test(...)`. That pair is 2 lines. There is no CMakeLists that belongs only to tests. Run them with `make test`, which calls ctest.
- The existing peer unicast test is `tests/z_test_peer_unicast.c`. It is closer to an integration test, and it brings up 2 nodes through the public API.
- Places a regression test for this bug could go:
  1. A new unit test file, for example `tests/z_transport_unicast_read_test.c`, registered in CMakeLists. The target function is static, and the path goes through a socket. Calling it directly on its own may require a stand-in for the link layer.
  2. Extend `z_test_peer_unicast`. Over a real socket, force the case where the length prefix is split. One way is a relay on the sender that sends the 2 bytes apart, and similar setups. Reproduction is reliable, but the test gets heavy.
  3. A Python integration test (`tests/*.py`, run by `integration.yaml`). There is already a connection-restore test that uses toxiproxy, `ci: use toxiproxy to test connection restore`. This layer is the most direct place to reproduce a split send.
- Which shape the maintainers want is up to them. At Issue time, add a short note that asks which regression-test shape they prefer. That cuts rework on the PR.
- CI unit tests run with ASan, and a separate job runs valgrind. A memory regression fails the job. This change does not allocate or free.

## Steps only you can do

- Create an Eclipse Foundation account (accounts.eclipse.org) and sign the ECA, the Eclipse Contributor Agreement (eclipse.org/legal/ECA.php). Nobody else can sign for you.
  - The ECA has to be confirmed again every 3 years. You are told that when you sign.
  - Make these 3 emails match. They are the email you use to sign, the GitHub commit author email, and the Eclipse account email. If they differ, the ECA check stops the PR.
- Create the fork and the PR with your own GitHub account (KazuyoshiAkiyama). The credentials used to push must be yours too.
- Signed-off-by also states that you agree to the DCO, the Developer Certificate of Origin. The mechanism assumes that you understand the text and that you run `git commit -s` yourself. You should create the commit yourself too.

## Sources

- The zenoh-pico repo, main at 60306bc, checked on the local .deps checkout. The files are `CONTRIBUTING.md`, `.clang-format`, `.github/pull_request_template.md`, `.github/ISSUE_TEMPLATE/bug_report.yml`, `.github/workflows/ci.yml`, `CMakeLists.txt` (the test registration part), and `version.txt` (1.10.2).
- `src/transport/unicast/read.c` at tag `1.10.2`. It was checked on a temporary clone, and the clone was deleted after that check.
- Merged PR list, https://github.com/eclipse-zenoh/zenoh-pico/pulls?q=is%3Apr+is%3Amerged
- Eclipse Contributor Agreement, https://www.eclipse.org/legal/eca/eca.html
- Eclipse steps for contributing through Git, https://wiki.eclipse.org/Development_Resources/Contributing_via_Git
