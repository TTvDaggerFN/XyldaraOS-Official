# Xyldara AI Third-Party Inventory and Notices

Xyldara AI original code and documentation are proprietary under
[LICENSE](LICENSE) (`LicenseRef-XyldaraAI-Proprietary`). This file lists
third-party components used with Xyldara AI, their origin and license, and
whether they are in the repository, downloaded into a local cache, or only used
on the development host. It is an engineering inventory, not legal advice.

## Not in the repository: downloaded by `scripts/setup-local-ai.sh`

Xyldara AI 0.2.0 does **not** bundle an inference engine or model in git. The
setup script downloads the exact upstream files below into `.cache/` (or
`XYLDARA_AI_CACHE_DIR`) after SHA-256 verification, and records their sizes and
hashes. They remain separate third-party works, not YeeYeeDevelopment property.
The files are not claimed under the Xyldara AI license.

| Component | Version / file | Origin | License | Role | SHA-256 of pinned file |
| --- | --- | --- | --- | --- | --- |
| llama.cpp prebuilt runtime | build `b13729`; `llama-b13729-bin-ubuntu-x64.tar.gz` (24,831,894 bytes) | [ggml-org/llama.cpp release b13729](https://github.com/ggml-org/llama.cpp/releases/download/b13729/llama-b13729-bin-ubuntu-x64.tar.gz) | MIT License, Copyright (c) 2023-2026 The ggml authors | Local inference server and libraries (`llama-server`, `libllama*`, `libggml*`, CPU backends) | `13beb4f4e63e957da0488131eaf19358097f2870ecb690e42eac845575c65d9e` |
| Qwen2.5-0.5B-Instruct GGUF | `qwen2.5-0.5b-instruct-q4_k_m.gguf` (491,400,032 bytes; Q4_K_M) | [Qwen/Qwen2.5-0.5B-Instruct-GGUF](https://huggingface.co/Qwen/Qwen2.5-0.5B-Instruct-GGUF) at `/resolve/main/qwen2.5-0.5b-instruct-q4_k_m.gguf` | Apache License 2.0, Copyright 2024 Alibaba Cloud (upstream `LICENSE` in that repository) | Starter local instruction model | `74a4da8c9fdbcd15bd1f6d01d621410d31c6fc00986f5eb687824e7b93d7a9db` |

Upstream references checked for this inventory on 2026-12-27:

- llama.cpp repository/license: <https://github.com/ggml-org/llama.cpp> and
  <https://github.com/ggml-org/llama.cpp/blob/master/LICENSE> (MIT; the archive
  also contains the project's own `LICENSE` file and libraries/components with
  their own notices — review the archive's license files before redistribution).
- Qwen2.5-0.5B-Instruct model card and license:
  <https://huggingface.co/Qwen/Qwen2.5-0.5B-Instruct> and
  <https://huggingface.co/Qwen/Qwen2.5-0.5B-Instruct-GGUF/blob/main/LICENSE>
  (Apache-2.0). The setup script downloads only the GGUF weights, not the
  upstream license file; redistribute only with the upstream license/notices as
  required.

The runtime version observed from the downloaded binary was
`version: 1.2.0-dev (build 13729, commit a7309679f)`. The model file is an
upstream GGUF quantized by Qwen; no modifications were made by this project.

## Optional external provider

| Component | In repository / downloaded? | Origin / license | Notes |
| --- | --- | --- | --- |
| Ollama | No | User-installed from <https://ollama.com>; its own license applies | Optional provider adapter in `xyldara_ai/providers/ollama.py`. Not bundled, not downloaded by the setup script, and not live-tested in this environment. |
| OpenAI-compatible cloud API | No | Operator's chosen external provider; its own terms and licenses apply | Optional HTTP client in `xyldara_ai/providers/cloud.py` (stdlib only, no SDK). Disabled by default; requires explicit enablement and an environment API key. Unit-tested against a local stub only; no external provider was contacted during verification. |

## Included runtime/test tools (not third-party code inside Xyldara AI)

Xyldara AI's Python package has **zero third-party Python dependencies** and the
web UI has **zero JavaScript/CSS libraries, web fonts, or external assets**. The
UI's `favicon.svg` and sidebar X emblem are original project artwork based on
the XYLDARA OS geometric emblem in `branding/`. The earlier raster logo image
from the 0.1.0 design request was not available as a file in this workspace and
is not embedded.

| Tool / component | Version tested | License | Role |
| --- | --- | --- | --- |
| Python standard library | 3.12.3 (requires 3.10+) | PSF-2.0 | Runtime and unit test framework (`unittest`); includes `sqlite3`, not used in 0.2.0 |
| Bash, `curl`, `tar`, `sha256sum` | Ubuntu 24.04 host packages | Their upstream OS licenses (GPL-style for Bash/tar, curl license, GPL for coreutils) | Used by `scripts/setup-local-ai.sh` on the host; not part of Xyldara AI code |
| Node.js `node --check` | host version | Not a runtime dependency | Used only during development to syntax-check `web/static/app.js`; not shipped or required to run Xyldara AI |
| Browser preview tooling | development service | Not part of the product | Used to capture the real UI screenshots and run a live tool turn during verification |

Host tools are not linked into or distributed with Xyldara AI.

## Planned dependency policy

- New Python, Rust, JavaScript, or native dependencies must be recorded here with
  version, origin, license, and whether they are bundled, downloaded, or
  host-only.
- Prefer the project's current zero-dependency stdlib approach for core logic
  until a clear capability need justifies a dependency.
- Never implement custom cryptography. Use established, reviewed implementations
  for credential storage, signatures, and transport security.
- Inference engines and models stay replaceable and keep their own licenses and
  notices.
- Setup/download scripts must pin versions and verify cryptographic digests
  (SHA-256 currently) before use.
- Before any redistribution, review upstream license texts and include required
  notices for every bundled or downloaded component.

See the repository root [THIRD_PARTY.md](../THIRD_PARTY.md) for XYLDARA OS
third-party inventory and notices.
