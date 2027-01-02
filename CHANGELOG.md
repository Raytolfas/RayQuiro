# Changelog

## [1.7] - 2027.01.01
- Added centralized version and ABI header `include/rayquiro/Version.h` (`1.7`, `1.7.0`, `RQIO_MODULE_ABI_VERSION = 1`).
- Added `rqm_abi_version()` export to standalone modules (`web`, `app`, `ui`, `engine`) and ABI version validation on load in `VM` and `Interpreter`.
- Added shared `include/rayquiro/Hash.h` (SHA-256, hex encode/decode, constant-time compare) used by both `VM` and `CliServices`.
- Fixed `net.tcp_send`, `net.tcp_recv`, and `net.tcp_close` handle lookup via mutex-guarded socket registry and added `net.tcp_listen` and `net.tcp_accept`.
- Upgraded `http.*` client with DNS resolution (`getaddrinfo`), timeouts, redirects, response headers, chunked decoding, `http.put`, `http.patch`, `http.delete`, `http.request`, and explicit errors for unsupported `https://` URLs.
- Fixed `process.exe_dir` to return the executable directory and added shell-free `process.exec(cmd, args)`.
- Fixed `random.seed` by unifying all `random.*` builtins onto a single `thread_local` engine.
- Switched `crypto.random_bytes` and `crypto.uuid` to OS CSPRNG (`BCryptGenRandom`, `getrandom`/`/dev/urandom`, `arc4random_buf`), fixed `crypto.hmac_sha256` for keys over 64 bytes, and added `crypto.hex_encode`, `crypto.hex_decode`, and `crypto.constant_time_eq`.
- Added `fs.walk`, `fs.glob`, `fs.temp_file`, `fs.chmod`, `url.encode`, `url.decode`, and `url.parse` to the VM stdlib.
- Added bytecode line tables and function-frame stack traces on uncaught VM errors; bumped `BytecodePackage` to `v2` (with `v1` read compatibility), serialized `localCount`/`isVariadic`/`lines`, and enforced payload/element size limits.
- Hardened `CliServices`: POSIX single-quote escaping, `curl -fSL`, optional SHA-256 verification on `self-update` and module installs, strict module filename validation, and `RQIO_LITE`-aware update manifest keys (`windows_lite_url` / `linux_lite_url` / `macos_lite_url`).
- Added `rqio module install|list|remove`, `rqio fmt --check`, `rqio test --filter` / `--json`, and removed duplicate CLI parsing branches; updated `rqio help`.
- Rewrote `Formatter` to be idempotent and aware of comments and multiline strings; fixed `Lexer` unterminated block comments/templates/escapes, `f"..."` escapes and nested quotes, and added hex/bin/oct/scientific/`_` numeric literals.
- Fixed `Parser` C-style `for` `continue` behavior via `WhileStmt::increment` (plus `ForInStmt` `continue` in `BytecodeCompiler`), preserved `const`/`let` on destructuring, disallowed uninitialized `const`, allowed trailing commas in calls/arrays, and fixed `parseTemplateLiteral` and `handleEmbed` diagnostics.
- Expanded `TypeChecker` to check `ExportStmt`, destructuring, `const` immutability, call arity, bitwise ops, lambdas, ternaries, arrays/objects/indices, and real column positions.
- Fixed `Arena` thread safety and power-of-two alignment check; hardened `WasmSandbox` bounds/LEB128/opcode checks and removed the silent argument-sum fallback.
- Fixed `FFIGenerator` to emit valid RayQuiro syntax (`export fn`, `ffi.call`), handle comments/directives/multiline signatures, and map unsigned/pointer C types.
- Bound `DAPServer` to `127.0.0.1` and normalized breakpoint paths; added Unix `termios` editing, persistent history, and `.help`/`.clear`/`.load` commands to `Repl`; added `textDocument/formatting`, `textDocument/documentSymbol`, and `textDocument/definition` to `LSPServer`.
- Cached Raylib object files across builds in `build.ps1` and `build.sh`, updated `.gitignore`, and enabled `push`/`pull_request` triggers plus `rqio-lite test` in `ci.yml`.
- Added `tests/07_rayquiro_1_7.rq`.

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
