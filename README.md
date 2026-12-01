# N0Rec — N. Old Recomp

N0Rec is a static recompilation project for classic console software. The current
working target is Game Boy / Game Boy Color (SM83). NES analysis and native C
code generation are not yet integrated into the unified build command.

## Build the compiler

Requirements: CMake 3.16+, a C11 compiler, and a C++17 compiler.

\`\`\`sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
\`\`\`

The build produces:

- \`build/n0rec-build\` — unified compiler command (GB/GBC backend at present).
- \`build/n0rec-gb\` — compatibility name for the GB compiler.
- \`build/libn0rec-ir.a\` — architecture-neutral C11 intermediate representation.

## Compile a Game Boy ROM

Both argument orders are accepted:

\`\`\`sh
build/n0rec-build --target gb -o out game.gb
# or
build/n0rec-build game.gb -o out --target gb
cmake -S out -B out/build -DN0REC_FRONTEND=headless
cmake --build out/build --parallel
out/build/game game.gb
\`\`\`

Targets:

- \`gb\`: DMG / monochrome build.
- \`gbc\`: Game Boy Color build. Color is used when supported by the ROM; regular
  Game Boy software uses the configured DMG palettes.

The target must be explicit. The compiler does not silently infer it from the
ROM header.

## Output styles

- \`--style functions\` (default): legacy function-oriented C output. ROM code is
  grouped into functions around discovered call targets. Functions return the
  address at which execution should continue; intra-function control flow may
  use \`goto\` labels.
- \`--style flat\`: legacy single-dispatch \`gb_run()\` output using labels and
  \`goto\`.
- \`--style macroC\`: compatibility alias for \`flat\`. It is not yet a separate
  low-level code-generation backend.
  
Structured Humanized C with reconstructed \`if\`, \`while\`, \`for\`, and
\`switch/case\` is planned but is not implemented yet.

## Analysis output

The GB decoder builds a shared C11 IR containing decoded instructions, basic
blocks, typed control-flow edges, and function entry points. The IR is validated
before code generation.

Use \`--dump-cfg\` to export the current analysis graph as JSON:

\`\`\`sh
build/n0rec-build --target gb -o out --dump-cfg analysis.json game.gb
\`\`\`

The IR API is in \`include/n0rec/ir.h\`; its implementation is in \`src/ir.c\`.
The current GB code emitters still consume the legacy decoder records directly.
Migrating those emitters to consume the shared IR is a remaining task.

## Generated project frontends

Select the generated project's frontend with
\`-DN0REC_FRONTEND=<name>\`:

- \`sdl3\` (default): SDL3 window, input, and audio.
- \`qt6\`: Qt6 Widgets and QtMultimedia. On first launch, the user selects a ROM;
  the selected file is copied beside the executable as \`game.gb\`. Save data and
  configuration are stored beside the executable when possible.
- \`headless\`: no window; intended for automated tests. Supports options such as
  \`--frames\`, \`--ppm\`, \`--wav\`, and \`--press\`.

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
editor, and raw GB/GBC or NES 2bpp tile-pattern preview with PNG export. The
Tiles tab is a static ROM-data viewer, not a live emulator VRAM debugger; game-
specific compressed graphics and palette/resource decoding remain future work.

## ROM handling

The ROM is supplied by the user and is not included in this repository.
\`--embed-rom\` embeds the supplied ROM into the generated executable. Do not
redistribute such an executable unless you have the rights to redistribute the
embedded ROM.

## Current status and limitations

- GB/GBC: the existing SM83 decoder, interpreter fallback, and generated C
  runtime are retained from the baseline implementation.
- Shared IR: C11 data model, allocation helpers, graph validation, GB population,
  and JSON CFG export are implemented.
- NES: no native C project generation through \`n0rec-build\` yet.
- Humanized C: structured control-flow reconstruction is not implemented.
- Runtime-guided multi-run discovery: interpreter-only runs collect executed addresses and observed edges; the current implementation uses nine fixed controller patterns and is not exhaustive.
- ROMTool: the CLI inspector/IPS tool and optional Qt6 GUI are implemented; live VRAM and game-specific resource decoding are not.
- Real-game compatibility has not been established by the current CI workflow.
  CI builds the compiler and optional Qt6 ROMTool, tests the IR and ROMTool CLI,
  creates synthetic GB/NES fixtures, tests the NES runtime, generates GB and GBC
  headless projects, builds them, and launches the GB smoke project.

## Tests

\`\`\`sh
ctest --test-dir build --output-on-failure
\`\`\`

The optional Blargg CPU instruction test script is
\`tests/run_blargg.sh /path/to/cpu_instrs/individual\`. The external ROM test
suite must be provided separately and must not be committed to this repository.
