# N0Rec — Native Console Recompiler

N0Rec is a static recompilation project for classic console software. It analyzes ROM code and emits native C source that is built with the platform C compiler. The current supported analysis targets are Game Boy (SM83) and NES (6502); the generated runtime is a separate C project.

> ROM images are user-supplied inputs. Do not commit commercial ROMs, personal dumps, save files, or patched ROM images to this repository.

## Build the tools

Requirements:
- CMake 3.16+
- A C11 compiler
- A C++17 compiler for the analysis and editing tools
- Qt 6 Widgets for the ROMTool GUI
- zlib for the optional generated GB launcher
- SDL3 for the interactive runtime frontend

Build the current toolset:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

The current executables are:
- `build/n0rec-build` — unified build CLI (currently GB/GBC C generation).
- `build/n0rec-gb` — legacy GB/GBC analyzer and C source generator alias.
- `build/n0rec-nes` — NES 6502 analyzer, basic-block CFG exporter, and runtime-guided path tracer.
- `build/n0rec-nes-runtime` — the reusable NES runtime C library.
- `build/n0rec-nes-smoke` — test-only headless runner for synthetic smoke tests.
- `build/n0rec-romtool` — command-line ROM inspection and patch utility.
- `build/n0rec-romtool-gui` — Qt 6 ROM editor and inspection frontend.
- `build/n0rec-test-fixtures` — creates synthetic GB and NES images for tests.

The unified `n0rec-build` command is available for GB/GBC. The NES target is intentionally rejected until MASTER844 can emit native C; use `n0rec-nes` for current NES analysis and CFG export.

## Current GB build

```sh
build/n0rec-build --target gb -o out --style humanized --cfg out/cfg.dot game.gb
cmake -S out -B out/build
cmake --build out/build --parallel
```

Use `--target gb` for DMG mode or `--target gbc` for Game Boy Color mode. The ROM must be supplied by the user.

The current GB generator supports:
- `--style humanized`: alias for DRAGON1633 function-oriented output.
- `--style macroc`: alias for the low-level flat C output, which keeps the instruction-oriented control flow.
- `--style functions`: routine-oriented C output with function boundaries and labels.
- `--style flat`: the legacy flat C state-machine representation.
- `--humanizer dragon1633`: conservative hardware-aware naming for SM83 routines.
- `--humanizer none`: disable inferred routine names.
- `--names names.txt`: user-provided symbols; user names take precedence over inferred names.
- `--seeds seeds.txt`: add known code entry points.
- `--autotrace`: build an interpreter-only headless project, run multiple button-input patterns, and merge executed PCs into the static seed set.
- `--trace-frames N`: frames per auto-trace run (default: 30).
- `--disasm output.asm` and `--cfg output.dot`: export analysis artifacts.
- `--embed-rom`: embed the supplied ROM into the generated C project.
- `--no-interpreter`: omit the generated interpreter and fail at unresolved runtime PCs. This is a strict static mode, not a guarantee that every ROM is fully covered.

The default generated game runtime is C. The Qt 6 first-launch ROM picker is a separate optional C++ frontend; SDL3 is used by the interactive game runtime. The Qt frontend is not part of the emulator loop.

## Analysis pipeline goals

GB and NES use different CPU architectures and memory maps, but should follow the same high-level pipeline:

1. Parse and validate the ROM and its cartridge metadata.
2. Initialize the architecture-specific CPU decoder and memory map.
3. Discover entry points, vectors, calls, branches, and indirect control flow.
4. Execute the ROM in the matching interpreter/runtime for multiple controlled runs, collecting newly observed PCs and branch outcomes.
5. Merge observed execution paths with static control-flow analysis.
6. Build basic blocks, routines, call relationships, and CFG exports.
7. Classify hardware I/O and apply architecture-specific humanizers.
8. Emit C source in the selected output style and copy/link the matching C runtime.

Dynamic execution is evidence for discovery, not proof of complete coverage. CFG output must distinguish statically known edges, runtime-observed edges, and unresolved indirect targets.

The full target syntax is planned to remain consistent:

```sh
n0rec-build --target gb  -o game --style humanized --embed-rom game.gb
n0rec-build --target gbc -o game --style humanized --embed-rom game.gbc
n0rec-build --target nes -o game --style humanized --embed-rom game.nes
```

The GB/GBC commands work now. The NES command is a design target only and is rejected until the NES static C backend exists. The target selects the CPU backend; shared stages and option names should remain consistent, while CPU decoding, bank mapping, vectors, hardware-register semantics, and runtime integration remain target-specific.

## Output styles and humanizers

The intended output styles are:

- **MacroC** — a C representation close to the source instruction stream, with explicit register and memory operations. It should preserve instruction-level control flow and be suitable for debugging and validation.
- **Humanized C** — structured, readable C using `if`, `else`, `while`, `for`, `switch`, and `case` when the recovered control flow supports those structures. It should use meaningful function and variable names where the analysis has sufficient evidence.

Current implementation note: GB `--style humanized` is presently DRAGON1633's function-oriented output with labels and explicit control transfers. Full recovery of structured `if`/`while`/`for`/`switch` constructs is still a development goal; it must not be inferred from routine names alone. MASTER844 currently provides conservative NES routine labels and CFG data, not a high-level C decompilation.

The humanizers are architecture-specific:
- **DRAGON1633** — SM83 / GB / GBC.
- **MASTER844** — 6502 / NES.

Both should consume the shared analysis representation. A humanizer must not invent semantics that the decoder, data-flow analysis, or observed execution cannot justify. Unstructured or ambiguous regions must remain explicit rather than being presented as confidently recovered high-level logic.

## NES status

`n0rec-nes` currently performs an initial NROM mapper 0 analysis pass. It decodes a subset of official 6502 instructions, discovers reachable code from the reset/NMI/IRQ vectors, and can export assembly and a conservative CFG. MASTER844 currently adds heuristic names for PPU, APU, controller, and DMA routines.

MASTER844 can run the NES runtime against a set of controller-input patterns and merge observed program counters and edges into its static discovery/CFG pass:

```sh
build/n0rec-nes game.nes --autotrace --trace-frames 30 --asm game.asm --cfg game.dot --trace game.trace
build/n0rec-nes game.nes --seeds extra-seeds.txt --cfg seeded.dot
```

Auto-tracing currently uses the experimental NROM runtime, runs several input patterns, and records the observed PC/edge set. Incomplete runs are counted and reported because the runtime still supports only a limited opcode subset. Observed edges are marked separately in the CFG; they do not prove that unobserved branches are unreachable.

MASTER844 exports basic-block CFGs with branch/call/return edges and separately marked runtime-observed edges. The NES runtime is a reusable C library under `runtime/nes`, linked into MASTER844 for auto-tracing and into the optional SDL3 frontend. The headless executable is a test-only smoke runner, not a separate runtime product. It is currently an experimental NROM mapper 0 implementation with a limited official-opcode subset, basic CPU bus and PPU register handling, background tile rendering, and a headless framebuffer export. An optional SDL3 frontend can be built with:

```sh
cmake -S . -B build -DN0REC_BUILD_NES_SDL=ON
cmake --build build --target n0rec-nes-sdl
build/n0rec-nes-sdl game.nes
```

This is not yet a general-purpose NES emulator or a complete NES static recompiler. Other mappers, broad CPU opcode coverage, accurate CPU/PPU timing, sprites, APU/audio, and interrupt edge cases remain incomplete. Real-game compatibility must not be assumed from synthetic smoke tests.

## ROMTool

The current ROMTool work has two frontends:
- `n0rec-romtool` — command-line inspection, strings, fixed-width replacement, IPS patching, and self-tests.
- `n0rec-romtool-gui` — Qt 6 editor with header inspection, printable-string listing, a paged hex editor, GB title editing with checksum recalculation, and a basic 2bpp tile-pattern preview for GB/GBC/CGB and NES layouts.

The tile preview reads pattern bytes from the ROM file. It is not a live VRAM debugger. The GUI is an initial editor foundation; advanced mapper-aware graphics extraction, compression decoding, richer palette controls, and patch workflows are still in progress.

The command-line utility supports:

```sh
build/n0rec-romtool inspect game.gb
build/n0rec-romtool inspect game.nes
build/n0rec-romtool strings game.gb --min-length 5
build/n0rec-romtool replace game.gb 0x12345 OLD NEW -o edited.gb
build/n0rec-romtool ips-create original.gb edited.gb -o changes.ips
build/n0rec-romtool ips-apply original.gb changes.ips -o restored.gb
build/n0rec-romtool selftest
```

A ROM file does not necessarily contain the live VRAM contents. The tile viewer must distinguish graphics data found in the ROM from actual runtime VRAM; live VRAM inspection requires a runtime capture, emulator integration, or a supported save-state format. Game-specific compression and pointer tables also require game-specific decoding.

## Tests

CI uses synthetic ROMs generated by the C program `tests/make_fixtures.c`. It does not need commercial ROMs or Python.

The smoke tests cover tool compilation, ROMTool self-tests, string extraction, header inspection, generated GB project builds, strict no-interpreter builds, embedded-ROM builds, and a synthetic NES NROM runtime/CFG pass.

A successful smoke test proves only the tested paths. It does not establish broad compatibility with commercial games.

## Project rules

- The recompiler emits C source only. C++ is permitted in host-side analysis, editor, launcher, and development tools where useful.
- The generated game runtime is C unless a separately justified host frontend is needed.
- GB and NES share pipeline concepts and CLI conventions, not CPU-specific decoding or hardware semantics.
- Do not bundle or commit user ROMs.
- Keep documentation, source comments, diagnostics, and CI messages in English.
- Prefer reproducible synthetic tests over claims based on unverified ROMs.
