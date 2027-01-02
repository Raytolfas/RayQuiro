<p align="center">
  <img src="https://raw.githubusercontent.com/Raytolfas/Assets/refs/heads/main/RayQuiro/banner.svg" alt="RayQuiro" width="500" />
</p>

<p align="center">
  <a href="https://github.com/raytolfas/rayquiro/releases"><img src="https://badgen.net/badge/version/v1.7/yellow" alt="Version v1.7" /></a>
  <img src="https://badgen.net/badge/platform/Windows%20%7C%20Linux%20%7C%20macOS/blue" alt="Platforms" />
  <img src="https://badgen.net/badge/runtime/C%2B%2B%20VM/purple" alt="Runtime" />
  <a href="https://github.com/raytolfas/rayquiro/blob/main/LICENSE"><img src="https://badgen.net/badge/license/Apache-2.0/green" alt="Apache-2.0 License" /></a>
</p>

RayQuiro is a cross-platform language that executes on a bytecode virtual machine written in C++ with RAII memory management, with optional native compilation via `TinyCC` and `LLVM`. It runs on Windows, Linux, and macOS and ships in full (`rqio`) and modular (`rqio-lite`) builds with `async`/`await`, channels, mutexes, C FFI, and a built-in standard library (`http`, `fs`, `json`, `crypto`, `db`, `net`, `url`, `os`, `regex`, `arena`, `wasm`, `io`), along with an LSP server and VS Code extension.

## Installation

### Windows (PowerShell)

```powershell
irm rq.raytolfas.cc | iex
```

### Linux (Bash)

```bash
curl -fsSL rq.raytolfas.cc/linux | bash
```

Prebuilt binaries (`rqio`, `rqio-lite`, `rqio_core`, and standalone modules `web`, `app`, `ui`, `engine`) are available in [Releases](https://github.com/raytolfas/rayquiro/releases).

## Quick Start

```js
fn main() {
    var name = input("Name: ");
    println("Hello, " + name + "!");
}

main();
```

Run via Bytecode VM:

```bash
rqio run hello.rq
```

Compile to a native binary:

```bash
rqio build hello.rq -o hello --release
```

## CLI

| Command | Description |
|---------|-------------|
| `rqio run <file.rq> [--watch]` | Execute script via Bytecode VM (`--watch` reloads on file change) |
| `rqio build <file.rq> [-o out]` | Compile to standalone binary (`--tcc`, `--llvm`, `--emit-llvm`, `--release`, `--debug`, `--target`) |
| `rqio pack <file.rq> [-o out.rqb]` | Compile script into a `.rqb` bytecode package |
| `rqio check <file.rq>` | Validate syntax and types |
| `rqio test [path] [--filter s] [--json] [--native]` | Run test suites (VM by default, `--native` for compiled binaries) |
| `rqio fmt [--check] <file.rq>` | Format source file (`--check` exits 1 if changes are needed) |
| `rqio repl` | Start interactive REPL |
| `rqio init [folder]` | Initialize project with `rqio.json` |
| `rqio add / install / remove / list` | Manage packages in `rqio.json` |
| `rqio module install / list / remove` | Manage standalone native modules for `rqio-lite` |
| `rqio ffi-gen <header.h>` | Generate C FFI bindings |
| `rqio cc <files.c> [-o out]` | Compile C files with bundled TinyCC |
| `rqio lsp` | Start Language Server Protocol |
| `rqio debug <file.rq>` | Start DAP debug adapter |
| `rqio self-update [check]` | Check or install toolchain update |

## Build from Source

- **Windows:** `powershell -ExecutionPolicy Bypass -File build.ps1`
- **Linux / macOS:** `bash build.sh`
- **Tests (VM):** `rqio test`
- **Tests (Lite):** `rqio-lite test`
- **Tests (Native):** `rqio test --native`

## License

Licensed under [Apache 2.0](LICENSE).

<p align="left">
  <a href="https://rayquiro.raytolfas.com"><img height="40" src="https://cdn.jsdelivr.net/npm/@intergrav/devins-badges@3/assets/compact-minimal/documentation/generic_vector.svg" alt="Documentation" /></a>
  <a href="https://discord.gg/tfCGSGEan4"><img height="40" src="https://cdn.jsdelivr.net/npm/@intergrav/devins-badges@3/assets/compact-minimal/social/discord-singular_vector.svg" alt="Discord" /></a>
</p>
