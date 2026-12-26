# Changelog

## [1.6] - 2026.12.24
- Added `rqio-lite` build variant (`-DRQIO_LITE`) without bundled modules or `raylib` (3.63 MB vs 6.04 MB on Windows).
- Added standalone dynamic native modules (`web`, `app`, `ui`, `engine`) built as `.dll` / `.so` / `.dylib` with C ABI exports (`rqm_invoke`, `rqm_free`).
- Added dynamic module loading in `VM` and `Interpreter` via `LoadLibraryA` / `dlopen`.
- Fixed symbol visibility for `RQM_EXPORT` on Linux and macOS (`__attribute__((visibility("default")))`).
- Fixed `rte::backendState` declaration order in `rte_api.h` for builds without `raylib`.
- Updated `build.ps1`, `build.sh`, and GitHub Actions release workflow to build and publish `rqio`, `rqio-lite`, `rqio_core`, and standalone modules for Windows, Linux, and macOS.
- Updated version strings to `1.6` / `1.6.0` across CLI, `rqio_core`, REPL, and LSP.

## [1.5] - 2026.12.13
- Added terminal I/O builtins: `input`, `write`, `eprint`, `eprintln`, `stdin_read`, and fixed `println` parity across VM, Interpreter, and Native Generator.
- Added ternary operator (`? :`) and full bitwise operators (`&`, `|`, `^`, `~`, `<<`, `>>`, `&=`, `|=`, `^=`, `<<=`, `>>=`).
- Added object iteration (`for (var k, v in obj)`) in the Native Generator.
- Added collection, functional, string parsing, math, binary `fs`, and `mutex.*` builtins (`keys`, `values`, `entries`, `has_key`, `delete_key`, `merge`, `sort`, `reverse`, `index_of`, `shift`, `unshift`, `unique`, `flat`, `zip`, `enumerate`, `sum`, `chars`, `map`, `filter`, `reduce`, `find`, `every`, `some`, `parse_int`, `parse_float`, `pad_start`, `pad_end`, `trim_start`, `trim_end`, `last_index_of`, `to_fixed`, `sign`, `trunc`, `cbrt`, `is_nan`, `is_inf`, `math.e`, `math.inf`, `math.nan`, `fs.read_bytes`, `fs.write_bytes`, `fs.append`, `fs.rename`, `fs.stat`, `fs.is_file`, `fs.is_dir`).
- Added `tests/06_rayquiro_1_5.rq` and updated `LSPServer` completions and `README.md`.

## [1.4] - 2026.11.20
- Added `arena.*` memory allocator (`create`, `alloc`, `used`, `capacity`, `reset`, `destroy`).
- Added `wasm.*` WebAssembly sandbox (`load`, `call`, `memory_size`, `set_memory_limit`, `set_instruction_quota`, `exports`).
- Added compile-time embedding directives: `@embed_file`, `@embed_bytes`, `@embed_str`, `@embed_string`, `@embed_json`.
- Added native parity for `regex.*`, `fs.readdir`, `process.args`, `datetime.*`, `crypto.*`, `path.*`, and `process.*`.
- Unified version reporting across CLI, REPL, LSP, and `rqio_core`, streamlined `rqio help` and `rqio init`, and enabled `rqio self-update` on Linux/macOS.

## [1.3] - 2026.10.28
- Declarative Slint desktop applications in pure RayQuiro (`app.row`, `app.column`, `app.card`, `app.slider`, `app.button`) without external `.slint` files.
- 100% test parity between Bytecode VM and Native Compiler (all 5 test suites pass under both `rqio test` and `rqio test --native`).
- Added 3D model loading (.glb, .gltf, .obj) and 2D textures (.png, .jpg) to rayquiro.engine.
- Fixed C/LLVM transpiler string literal memory leak reported on Reddit.
- Deprecated legacy Vulkan renderer in favor of high-performance Raylib OpenGL pipeline.
- Implemented static TypeChecker pass for rqio check and LSP real-time diagnostics.
- Unified rayquiro.app desktop module with CSS stylesheets, themes, and color pipelines.
- Added rayquiro.ffi standard module import bindings.

## [1.2] - 2026.10.26
- Dropped legacy AST interpreter; Bytecode VM is default.
- 1:1 parity between Bytecode VM and LLVM (clock.ms, arrays, push/pop, len, math).
- Fixed framebuffer and depth buffer clearing in rayquiro.engine.

## [1.1] - 2026.10.25
- Added struct, enum, interface, and match.
- Added ?., ??, and multiple return values.
- Migrated rayquiro.engine to Raylib backend (3D lights, mouse_delta, meshes).
- Rewrote rayquiro.web and rayquiro.app runtime modules.

## [1.0] - 2026.10.20
- Initial stable release of language runtime and rqio CLI.
- Core syntax, Bytecode VM, async/await, closures, try/catch.
- Built-in standard library (fs, json, math, time, http).
