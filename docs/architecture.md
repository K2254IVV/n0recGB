# N0Rec architecture

## Pipeline boundary

N0Rec is a static recompilation pipeline. Target-specific frontends decode console
instructions, the shared intermediate representation stores the discovered
program and control-flow graph, and target-independent analysis passes operate
on that representation. Code generators then emit portable C.

The first shared component is the C11 IR in `include/n0rec/ir.h` and
`src/ir.c`. It deliberately contains no Qt, SDL, host operating-system, or
emulator-runtime dependency.

## IR model

- **Program**: identifies the source architecture (GB, GBC, or NES).
- **Instruction**: source address and bank, opcode bytes, size, cycle range,
  mnemonic, operands, and analysis flags.
- **Basic block**: source address and a contiguous range in the instruction
  array.
- **Edge**: typed control-flow relationship (fallthrough, branch, call,
  return, indirect, or runtime-observed), with an optional branch condition.
- **Function**: a named entry block. Function boundaries are analysis metadata,
  not a requirement imposed by the source CPU.
- **Dominators and natural loops**: graph analyses used as the foundation for
  loop recognition and later structured control-flow recovery.
- **Post-dominators and if-regions**: identify simple conditional branches whose
  paths converge at a common join block.

Indices are stable for the lifetime of a program. Arrays may move when they
grow, so consumers must retain indices rather than pointers across additions.

## Intended compilation stages

1. Load and validate the ROM and target metadata.
2. Decode statically reachable code into target-specific instruction records.
3. Build basic blocks and a conservative control-flow graph.
4. Optionally execute the interpreter/runtime with multiple input traces and
   merge observed addresses and edges into the graph.
5. Run architecture-neutral analysis and structure recovery.
6. Emit either low-level macro-C or structured Humanized C.
7. Generate a standalone C project and link the selected platform runtime.

The GB decoder populates and validates this IR, and the compiler can export its
CFG and analysis results as JSON. The GB emitters use the IR for instruction
inventory and ordering, while opcode-specific C bodies and some control-flow
details still come from legacy SM83 decoder records. NES native C code generation is not yet implemented. An experimental
Humanized C emitter now emits a structured dispatch loop, conditional if/else
branches, and simple self-loop while-loops. General multi-block loop recovery,
inferred for-loops, and jump-table switch reconstruction remain unfinished. The experimental NES runtime is
currently a reusable library, not a separate user-facing emulator product.
