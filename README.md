<p align="center">
  <img src="https://raw.githubusercontent.com/Raytolfas/Assets/refs/heads/main/RayQuiro/banner.svg" alt="RayQuiro" width="500" />
</p>

<p align="center">
  <a href="https://github.com/raytolfas/rayquiro/releases"><img src="https://badgen.net/badge/version/v1.5/yellow" alt="Version v1.5" /></a>
  <img src="https://badgen.net/badge/platform/Windows%20%7C%20Linux/blue" alt="Platforms" />
  <img src="https://badgen.net/badge/runtime/C%2B%2B%20VM/purple" alt="Runtime" />
  <a href="https://github.com/raytolfas/rayquiro/blob/main/LICENSE"><img src="https://badgen.net/badge/license/Apache-2.0/green" alt="Apache-2.0 License" /></a>
</p>

RayQuiro is a cross-platform language that executes on a bytecode virtual machine written in C++ with RAII memory management, with optional native compilation via `TinyCC` and `LLVM`. It runs on Windows and Linux and ships with `async`/`await`, channels, mutexes, C FFI, and a built-in standard library (`http`, `fs`, `json`, `crypto`, `db`, `net`, `os`, `regex`, `arena`, `wasm`, `io`), along with an LSP server and VS Code extension.

## Installation

### Windows (PowerShell)

```powershell
irm rq.raytolfas.cc | iex
```

### Linux (Bash)

```bash
curl -fsSL rq.raytolfas.cc/linux | bash
```

Prebuilt binaries are available in [Releases](https://github.com/raytolfas/rayquiro/releases).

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
| `rqio check <file.rq>` | Validate syntax and AST |
| `rqio test [path] [--native]` | Run test suites (VM by default, `--native` for compiled binaries) |
| `rqio fmt <file.rq>` | Format source file |
| `rqio repl` | Start interactive REPL |
| `rqio init [folder]` | Initialize project with `rqio.json` |
| `rqio add / install / remove / list` | Manage packages in `rqio.json` |
| `rqio ffi-gen <header.h>` | Generate C FFI bindings |
| `rqio cc <files.c> [-o out]` | Compile C files with bundled TinyCC |
| `rqio lsp` | Start Language Server Protocol |
| `rqio debug <file.rq>` | Start DAP debug adapter |
| `rqio self-update [check]` | Check or install toolchain update |

## Build from Source

- **Windows:** `powershell -ExecutionPolicy Bypass -File build.ps1`
- **Linux:** `bash build.sh`
- **Tests (VM):** `rqio test`
- **Tests (Native):** `rqio test --native`

## License

Licensed under [Apache 2.0](LICENSE).

<p align="left">
  <a href="https://rayquiro.raytolfas.com"><img height="40" src="https://cdn.jsdelivr.net/npm/@intergrav/devins-badges@3/assets/compact-minimal/documentation/generic_vector.svg" alt="Documentation" /></a>
  <a href="https://discord.gg/tfCGSGEan4"><img height="40" src="https://cdn.jsdelivr.net/npm/@intergrav/devins-badges@3/assets/compact-minimal/social/discord-singular_vector.svg" alt="Discord" /></a>
</p>
