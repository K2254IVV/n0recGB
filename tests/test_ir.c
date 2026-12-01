#include "n0rec/ir.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    N0RecProgram program;
    N0RecInstruction instruction;
    N0RecBlock block;
    N0RecEdge edge;
    N0RecFunction function;
    uint32_t first = 99;
    char error[128];

    n0rec_ir_init(&program, N0REC_ARCH_GB);

    memset(&instruction, 0, sizeof(instruction));
    instruction.address = 0x0100;
    instruction.size = 1;
    instruction.cycles_min = 4;
    instruction.cycles_max = 4;
    instruction.flags = N0REC_INSN_VALID;
    strcpy(instruction.mnemonic, "nop");
    assert(n0rec_ir_add_instruction(&program, &instruction, &first));
    assert(first == 0);

    memset(&block, 0, sizeof(block));
    block.address = 0x0100;
    block.first_instruction = 0;
    block.instruction_count = 1;
    block.flags = N0REC_BLOCK_ENTRY;
    assert(n0rec_ir_add_block(&program, &block, &first));
    assert(first == 0);

    block.address = 0x0101;
    block.first_instruction = 1;
    block.instruction_count = 0;
    block.flags = N0REC_BLOCK_DATA;
    assert(n0rec_ir_add_block(&program, &block, NULL));

    memset(&edge, 0, sizeof(edge));
    edge.from_block = 0;
    edge.to_block = 1;
    edge.kind = N0REC_EDGE_FALLTHROUGH;
    assert(n0rec_ir_add_edge(&program, &edge));

    memset(&function, 0, sizeof(function));
    function.entry_block = 0;
    strcpy(function.name, "reset");
    assert(n0rec_ir_add_function(&program, &function));

    assert(n0rec_ir_validate(&program, error, sizeof(error)));
    edge.to_block = 7;
    assert(!n0rec_ir_add_edge(&program, &edge));
    assert(!n0rec_ir_validate(NULL, error, sizeof(error)));
    assert(strcmp(error, "program is null") == 0);

    n0rec_ir_free(&program);
    puts("n0rec IR tests passed");
    return 0;
}
