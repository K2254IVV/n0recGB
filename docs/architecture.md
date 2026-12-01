# N0Rec architecture

## Pipeline boundary

N0Rec is a static recompilation pipeline. Target-specific frontends decode console
instructions, the shared intermediate representation stores the discovered
program and control-flow graph, and target-independent analysis passes operate
on that representation. Code generators then emit portable C.

The first shared component is the C11 IR in \`include/n0rec/ir.h\` and
\`src/ir.c\`. It deliberately contains no Qt, SDL, host operating-system, or
emulator-runtime dependency.

## IR model

- **Program**: identifies the source architecture (GB, GBC, or NES).
- **Instruction**: source address and bank, opcode bytes, size, cycle range,
  mnemonic, operands, and analysis flags.
- **Basic block**: source address and a contiguous range in the instruction
  array.
- **Edge**: typed control-flow relationship (fallthrough, branch, call,
  return, indirect, or runtime-observed).
- **Function**: a named entry block. Function boundaries are analysis metadata,
  not a requirement imposed by the source CPU.
- **Dominators and natural loops**: graph analyses used as the foundation for
  loop recognition and later structured control-flow recovery.

Indices are stable for the lifetime of a program. Arrays may move when they
grow, so consumers must retain indices rather than pointers across additions.

## Intended compilation stages

1. Load and validate the ROM and target metadata.
2. Decode statically reachable code into target-specific instruction records.
3. Build basic blocks and a conservative control-flow graph.
4. Optionally execute the interpreter/runtime with input traces and merge
   observed addresses and edges into the graph.
5. Run architecture-neutral analysis and structure recovery.
6. Emit either low-level macro-C or structured Humanized C.
7. Generate a standalone C project and link the selected platform runtime.

The GB decoder now populates and validates this IR, and the compiler can export
its CFG as JSON. The shared IR library also computes dominator sets and detects
natural loops from back-edges, and simple if/else regions from branch edges and
post-dominators. These region descriptors are analysis output; the current GB
C emitters do not yet consume them. The existing GB code emitters still consume legacy decoder
records directly. NES native C code generation is not yet implemented. Those
are follow-up integration stages; this document describes the intended
boundary, not a claim that every stage is complete.
