#include "n0rec/ir.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool grow_array(void **items, size_t *capacity,
                       size_t count, size_t item_size) {
    size_t next;
    void *memory;

    if (count < *capacity) return true;
    next = *capacity ? *capacity * 2u : 16u;
    if (next <= count) next = count + 1u;
    if (item_size && next > SIZE_MAX / item_size) return false;

    memory = realloc(*items, next * item_size);
    if (!memory) return false;
    *items = memory;
    *capacity = next;
    return true;
}

void n0rec_ir_init(N0RecProgram *program, N0RecArch arch) {
    if (!program) return;
    memset(program, 0, sizeof(*program));
    program->arch = arch;
}

void n0rec_ir_free(N0RecProgram *program) {
    if (!program) return;
    free(program->instructions);
    free(program->blocks);
    free(program->edges);
    free(program->functions);
    memset(program, 0, sizeof(*program));
}

bool n0rec_ir_add_instruction(N0RecProgram *program,
                              const N0RecInstruction *instruction,
                              uint32_t *index_out) {
    if (!program || !instruction || instruction->operand_count > 3 ||
        instruction->size == 0 ||
        instruction->cycles_max < instruction->cycles_min ||
        program->instruction_count >= UINT32_MAX) return false;
    if (!grow_array((void **)&program->instructions,
                    &program->instruction_capacity,
                    program->instruction_count,
                    sizeof(*program->instructions))) return false;
    if (index_out) *index_out = (uint32_t)program->instruction_count;
    program->instructions[program->instruction_count++] = *instruction;
    return true;
}

bool n0rec_ir_add_block(N0RecProgram *program,
                        const N0RecBlock *block,
                        uint32_t *index_out) {
    if (!program || !block || program->block_count >= UINT32_MAX ||
        block->first_instruction > program->instruction_count ||
        block->instruction_count > program->instruction_count -
                                      block->first_instruction) return false;
    if (!grow_array((void **)&program->blocks, &program->block_capacity,
                    program->block_count, sizeof(*program->blocks))) return false;
    if (index_out) *index_out = (uint32_t)program->block_count;
    program->blocks[program->block_count++] = *block;
    return true;
}

bool n0rec_ir_add_edge(N0RecProgram *program, const N0RecEdge *edge) {
    if (!program || !edge || edge->from_block >= program->block_count ||
        edge->to_block >= program->block_count ||
        edge->kind < N0REC_EDGE_FALLTHROUGH ||
        edge->kind > N0REC_EDGE_RUNTIME_OBSERVED ||
        edge->condition > N0REC_CONDITION_CARRY ||
        program->edge_count >= UINT32_MAX) return false;
    if (!grow_array((void **)&program->edges, &program->edge_capacity,
                    program->edge_count, sizeof(*program->edges))) return false;
    program->edges[program->edge_count++] = *edge;
    return true;
}

bool n0rec_ir_add_function(N0RecProgram *program,
                           const N0RecFunction *function) {
    if (!program || !function || function->entry_block >= program->block_count ||
        program->function_count >= UINT32_MAX) return false;
    if (!grow_array((void **)&program->functions, &program->function_capacity,
                    program->function_count, sizeof(*program->functions))) return false;
    program->functions[program->function_count++] = *function;
    program->functions[program->function_count - 1]
        .name[N0REC_IR_NAME_CAP - 1] = '\0';
    return true;
}

static bool fail(char *error, size_t capacity, const char *message) {
    if (error && capacity) (void)snprintf(error, capacity, "%s", message);
    return false;
}

bool n0rec_ir_validate(const N0RecProgram *program,
                       char *error,
                       size_t error_capacity) {
    size_t i;
    if (error && error_capacity) error[0] = '\0';
    if (!program) return fail(error, error_capacity, "program is null");
    if (program->arch < N0REC_ARCH_GB || program->arch > N0REC_ARCH_NES)
        return fail(error, error_capacity, "unknown target architecture");
    if ((program->instruction_count && !program->instructions) ||
        (program->block_count && !program->blocks) ||
        (program->edge_count && !program->edges) ||
        (program->function_count && !program->functions))
        return fail(error, error_capacity, "program array is missing");
    if (program->instruction_count > program->instruction_capacity ||
        program->block_count > program->block_capacity ||
        program->edge_count > program->edge_capacity ||
        program->function_count > program->function_capacity)
        return fail(error, error_capacity, "program count exceeds array capacity");

    for (i = 0; i < program->instruction_count; ++i) {
        const N0RecInstruction *insn = &program->instructions[i];
        if (!insn->size) return fail(error, error_capacity, "instruction has zero size");
        if (insn->operand_count > 3)
            return fail(error, error_capacity, "instruction has too many operands");
        for (size_t operand = 0; operand < insn->operand_count; ++operand) {
            if (insn->operands[operand].kind < N0REC_OPERAND_REGISTER ||
                insn->operands[operand].kind > N0REC_OPERAND_SYMBOL)
                return fail(error, error_capacity, "instruction operand kind is invalid");
        }
        if (insn->cycles_max < insn->cycles_min)
            return fail(error, error_capacity, "instruction cycle range is invalid");
        if (!memchr(insn->mnemonic, '\0', sizeof(insn->mnemonic)))
            return fail(error, error_capacity, "instruction mnemonic is not terminated");
    }

    for (i = 0; i < program->block_count; ++i) {
        const N0RecBlock *block = &program->blocks[i];
        if (block->first_instruction > program->instruction_count ||
            block->instruction_count > program->instruction_count -
                                           block->first_instruction)
            return fail(error, error_capacity, "block instruction range is invalid");
        if (block->instruction_count == 0 && !(block->flags & N0REC_BLOCK_DATA))
            return fail(error, error_capacity, "executable block is empty");
    }

    for (i = 0; i < program->edge_count; ++i) {
        const N0RecEdge *edge = &program->edges[i];
        if (edge->from_block >= program->block_count ||
            edge->to_block >= program->block_count)
            return fail(error, error_capacity, "control-flow edge references a missing block");
        if (edge->kind < N0REC_EDGE_FALLTHROUGH ||
            edge->kind > N0REC_EDGE_RUNTIME_OBSERVED ||
            edge->condition > N0REC_CONDITION_CARRY)
            return fail(error, error_capacity, "control-flow edge type or condition is invalid");
    }

    for (i = 0; i < program->function_count; ++i) {
        if (program->functions[i].entry_block >= program->block_count)
            return fail(error, error_capacity, "function entry references a missing block");
        if (!memchr(program->functions[i].name, '\0', N0REC_IR_NAME_CAP))
            return fail(error, error_capacity, "function name is not terminated");
    }
    return true;
}
