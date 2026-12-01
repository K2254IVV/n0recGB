# N0Rec — N. Old Recomp

N0Rec is a static recompilation project for classic console software. The current
working target is Game Boy / Game Boy Color (SM83). The experimental NES runtime
is included as a library, but NES native C generation is not yet integrated into
the unified build command.

## Build the compiler

Requirements: CMake 3.16+, a C11 compiler, and a C++17 compiler.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

The build produces:

- `build/n0rec-build` — unified compiler command (GB/GBC backend at present).
- `build/n0rec-gb` — compatibility name for the GB compiler.
- `build/n0rec-romtool` — ROM inspection, text scanning, byte replacement, and IPS patching.
- `build/n0rec-romtool-gui` — Qt6 GUI, when Qt6 Widgets is installed.
- `build/libn0rec-ir.a` — architecture-neutral C11 intermediate representation.
- `build/libn0rec-nes-runtime.a` — experimental NROM-focused NES runtime library.

The ROMTool GUI can be disabled with `-DN0REC_BUILD_ROMTOOL_GUI=OFF`. The
compiler and CLI tools do not require Qt6.

## Compile a Game Boy ROM

Both argument orders are accepted:

```sh
build/n0rec-build --target gb -o out game.gb
# or
build/n0rec-build game.gb -o out --target gb
cmake -S out -B out/build -DN0REC_FRONTEND=headless
cmake --build out/build --parallel
out/build/game game.gb
```

Targets:

- `gb`: DMG / monochrome build.
- `gbc`: Game Boy Color build. Color is used when supported by the ROM; regular
  Game Boy software uses the configured DMG palettes.

The target must be explicit. The compiler does not silently infer it from the
ROM header. `--target nes` currently returns an explicit not-implemented error.

## Output styles

- `--style functions` (default): legacy function-oriented C output. ROM code is
  grouped into functions around discovered call targets. Functions return the
  address at which execution should continue; intra-function control flow may
  use `goto` labels.
- `--style flat`: legacy single-dispatch `gb_run()` output using labels and
  `goto`.
- `--style macroC`: compatibility alias for `flat`. It is not yet a separate
  low-level code-generation backend.

`--style humanized` (aliases: `dragon`, `master`) is an experimental IR-backed
C emitter. It uses a `for (;;)` dispatch loop and `switch/case`, emits
conditional branches as `if/else`, and converts simple self-loops into `while`
loops. Multi-block loop reconstruction, inferred `for` loops, and switch
recovery from jump tables are not implemented yet.

## Analysis and autotracing

The GB decoder populates a shared C11 IR containing decoded instructions, basic
blocks, typed control-flow edges, and function entry points. The IR is validated
before code generation. Its analysis library computes dominators and
post-dominators, detects natural loops, and identifies simple if/else regions.

Use `--dump-cfg` to export the analysis graph as JSON. Add `--autotrace` to
build a temporary interpreter-only headless project, run nine fixed controller
input patterns, and merge observed instruction addresses and control-flow edges
into static discovery. `--trace-frames` controls the number of frames per run
(default: 60):

```sh
build/n0rec-build --target gb -o out --autotrace --trace-frames 120 \\
  --dump-cfg analysis.json game.gb
```

Autotracing improves path coverage but is not exhaustive; input patterns and
frame count limit the paths that can be observed.

The IR API is in `include/n0rec/ir.h`; its implementation is in `src/ir.c` and
`src/analysis.c`. The GB emitters now take their instruction inventory and ordering from the
shared IR. Opcode-specific operation bodies and some control-flow details still
come from the legacy SM83 decoder records; moving those semantics fully into IR
is a remaining task.

## Generated project frontends

Select the generated project's frontend with
`-DN0REC_FRONTEND=<name>`:

- `sdl3` (default): SDL3 window, input, and audio.
- `qt6`: Qt6 Widgets and QtMultimedia. On first launch, the user selects a ROM;
  the selected file is copied beside the executable as `game.gb`. Save data and
  configuration are stored beside the executable when possible.
- `headless`: no window; intended for automated tests. Supports options such as
  `--frames`, `--ppm`, `--wav`, and `--press`.

SDL3 or Qt6 is only required when building the corresponding generated game
frontend. The compiler itself does not require either GUI framework.

## ROMTool

The C++17 command-line tool supports:

```sh
build/n0rec-romtool inspect game.gb
build/n0rec-romtool strings game.gb --min-length 5
build/n0rec-romtool replace game.gb 0x134 OLD NEW -o edited.gb
build/n0rec-romtool ips-create original.gb edited.gb -o change.ips
build/n0rec-romtool ips-apply original.gb change.ips -o patched.gb
```

When Qt6 Widgets is installed, CMake also builds `n0rec-romtool-gui`. The GUI
provides ROM header inspection/editing, printable-string scanning, a paged hex
editor, and GB/GBC/CGB or NES 2bpp tile-pattern preview from ROM data or external
`.bin`/`.vram` dumps, with selectable preview palettes and PNG export. CGB bank
dumps can be opened separately. The Tiles tab is not connected to live emulator
VRAM and does not decompress game-specific assets; resource decoding remains
future work.

## ROM handling

The ROM is supplied by the user and is not included in this repository.
`--embed-rom` embeds the supplied ROM into the generated executable. Do not
redistribute such an executable unless you have the rights to redistribute the
embedded ROM.

## Current status and limitations

- GB/GBC: the existing SM83 decoder, interpreter fallback, and generated C
  runtime are retained from the baseline implementation.
- Shared IR: C11 data model, graph validation, GB population, JSON CFG export,
  dominator/post-dominator analysis, natural-loop detection, and simple if/else
  region detection are implemented.
- GB autotracing: nine interpreter-only runs collect executed addresses and
  observed edges; this is a fixed-pattern approximation, not exhaustive search.
- NES: an experimental NROM-focused C runtime library and synthetic runtime
  test exist. Native C project generation through `n0rec-build` is not
  implemented; mapper coverage and CPU/PPU accuracy are limited.
- Humanized C: experimental structured dispatcher is implemented and tested; multi-block loop reconstruction, inferred `for` loops, and jump-table `switch` recovery remain unfinished.
- ROMTool: CLI inspector/IPS tools and optional Qt6 GUI are implemented; live
  VRAM inspection and game-specific resource decoding are not.
- Real-game compatibility has not been established by the current CI workflow.
  CI builds the compiler and Qt6 ROMTool, tests the IR and ROMTool CLI, creates
  synthetic GB/NES fixtures, tests the NES runtime, generates GB/GBC headless
  projects, runs GB autotracing, and launches the generated GB smoke project.

## Tests

```sh
ctest --test-dir build --output-on-failure
```

The optional Blargg CPU instruction test script is
`tests/run_blargg.sh /path/to/cpu_instrs/individual`. The external ROM test
suite must be provided separately and must not be committed to this repository.
