# Vendored Wayland protocol XML

Client protocol definitions used by `qt_generate_wayland_protocol_client_sources()`
(`wlr-data-control`/`ext-data-control` capture, `wlr-foreign-toplevel-management`
active-window tracking). They are vendored because wlroots protocols are not
part of `wayland-protocols`, and builds must not depend on the host's
`wayland-protocols` version.

## Provenance (verified at configure time)

CMake pins the SHA-256 of every vendored file and fails `configure` when a
file does not match (see the `egoboard_protocol_xml()` block in the top-level
`CMakeLists.txt`). Any content change — including a legitimate re-vendor — is
therefore explicit: update the hash in `CMakeLists.txt` together with the
file, and record the upstream revision here.

| file | upstream | pinned SHA-256 |
| --- | --- | --- |
| `ext-data-control-v1.xml` | https://gitlab.freedesktop.org/wayland/wayland-protocols — `unstable/ext-data-control/ext-data-control-v1.xml` | `293deba5dfdb974fbcf8dcf891a30a51a36a8bba0047dc6bdf6a03194089b7fb` |
| `wlr-data-control-unstable-v1.xml` | https://gitlab.freedesktop.org/wlroots/wlr-protocols — `unstable/wlr-data-control-unstable-v1.xml` | `5ac39552975b28d0ea42f636a79b7fc8e2d1fcfa31cbe173f549bd4b044ae2de` |
| `wlr-foreign-toplevel-management-unstable-v1.xml` | https://gitlab.freedesktop.org/wlroots/wlr-protocols — `unstable/wlr-foreign-toplevel-management-unstable-v1.xml` | `f508c021f37f7d6cc452d4713dd4577c01079be661db5467a7cb865fedc45643` |

`ext-data-control-v1.xml` is the standardized successor of the wlr protocol
and ships in `wayland-protocols` (≥ 1.33). When the host's `wayland-protocols`
provides it, CMake prefers the system copy over the vendored one.

Upstream commit ids were not recorded at first import; the SHA-256 pins above
are the authoritative identity of the vendored bytes (they equal the upstream
files at import time). Record the upstream commit + date here on every
re-vendor, e.g.:

```
Re-vendored 2026-…-… from wayland-protocols@<commit> (…):
  ext-data-control-v1.xml -> sha256 …
```

All three files carry MIT/X11-style license headers from their upstreams
(copyright Simon Ser, the wlroots authors, et al.).
