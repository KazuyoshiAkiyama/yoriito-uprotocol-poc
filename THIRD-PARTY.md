# Third-party components

This repository's own source code is licensed under Apache-2.0 (see
`LICENSE`). The components below are fetched at build time or provided by
the system; none of them is redistributed in this repository, except the
Inter font noted as bundled.

## Fetched at build time

| Component | Version | License | How it is obtained |
|---|---|---|---|
| zenoh-pico | 1.10.2 | EPL-2.0 OR Apache-2.0 | `scripts/fetch-deps.sh` clones the `1.10.2` tag into `.deps/` |
| raylib | 5.5 | zlib/libpng style (Copyright Ramon Santamaria) | `scripts/fetch-deps.sh` downloads the release tarball into `.deps/` |
| Slint | 1.19.1 | Royalty-free OR GPL-3.0-only OR commercial (triple license) | Prebuilt tarball via `scripts/fetch-deps.sh`, or FetchContent in `signal-gui/CMakeLists.txt` |

`scripts/patches/zenoh-pico-stream-size-split.patch` is a patch against
zenoh-pico and is offered under the same terms as zenoh-pico itself
(EPL-2.0 OR Apache-2.0).

### Slint license note

This repository distributes source code only, under Apache-2.0; it does
not distribute binaries. Anyone who builds and distributes binaries that
include Slint must pick one of Slint's license paths:

- Royalty-free: requires disclosing the use of Slint (e.g. an AboutSlint
  widget or equivalent attribution) and does not cover embedded systems.
- GPL-3.0-only: the combined binary is subject to the GPL.
- Commercial: under a separate agreement with SixtyFPS GmbH.

## Bundled in this repository

| Component | License | Location |
|---|---|---|
| Inter font (unmodified) | SIL Open Font License 1.1 | `signal-gui/ui/fonts/`, with `LICENSE-Inter.txt` |

## Generated assets

`assets/body.glb` and `assets/wheel.glb` were generated with Forma
(a GPL-3.0 tool) from the `assets/*.forma` scripts in this repository.
Forma was used as a tool only; the generated files are part of this
repository and licensed under Apache-2.0 like the rest.

## System libraries (not bundled)

These are expected to be installed on the build system and are not
redistributed here:

| Component | License |
|---|---|
| Protocol Buffers | BSD-3-Clause |
| msgpack-cxx | Boost Software License 1.0 |
| nlohmann/json | MIT |
| libmosquitto (optional; enables the MQTT L1 transport) | EPL-2.0 OR EDL-1.0 |
