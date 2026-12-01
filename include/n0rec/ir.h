#ifndef N0REC_IR_H
#define N0REC_IR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define N0REC_IR_NAME_CAP 32
#define N0REC_IR_MNEMONIC_CAP 16

typedef enum {
    N0REC_ARCH_GB = 1,
    N0REC_ARCH_GBC = 2,
    N0REC_ARCH_NES = 3
} N0RecArch;

typedef enum {
    N0REC_OPERAND_NONE = 0,
    N0REC_OPERAND_REGISTER,
    N0REC_OPERAND_IMMEDIATE,
    N0REC_OPERAND_MEMORY,
    N0REC_OPERAND_BLOCK,
    N0REC_OPERAND_SYMBOL
} N0RecOperandKind;

typedef struct {
    N0RecOperandKind kind;
    int64_t value;
} N0RecOperand;

enum {
    N0REC_INSN_VALID       = 1u << 0,
    N0REC_INSN_TERMINATOR  = 1u << 1,
    N0REC_INSN_CONDITIONAL = 1u << 2,
    N0REC_INSN_RUNTIME     = 1u << 3,
    N0REC_INSN_DATA        = 1u << 4
};

typedef struct {
    uint32_t address;
    uint32_t bank;
    uint32_t flags;
    uint16_t opcode;
    uint8_t size;
    uint8_t operand_count;
    uint8_t cycles_min;
    uint8_t cycles_max;
    char mnemonic[N0REC_IR_MNEMONIC_CAP];
    N0RecOperand operands[3];
} N0RecInstruction;

typedef enum {
    N0REC_CONDITION_ALWAYS = 0,
    N0REC_CONDITION_NOT_ZERO,
    N0REC_CONDITION_ZERO,
    N0REC_CONDITION_NOT_CARRY,
    N0REC_CONDITION_CARRY
} N0RecCondition;

typedef enum {
    N0REC_EDGE_FALLTHROUGH = 1,
    N0REC_EDGE_BRANCH,
    N0REC_EDGE_CALL,
    N0REC_EDGE_RETURN,
    N0REC_EDGE_INDIRECT,
    N0REC_EDGE_RUNTIME_OBSERVED
} N0RecEdgeKind;

enum {
    N0REC_BLOCK_ENTRY = 1u << 0,
    N0REC_BLOCK_EXIT = 1u << 1,
    N0REC_BLOCK_RUNTIME_DISCOVERED = 1u << 2,
    N0REC_BLOCK_DATA = 1u << 3
};

typedef struct {
    uint32_t address;
    uint32_t bank;
    uint32_t first_instruction;
    uint32_t instruction_count;
    uint32_t flags;
} N0RecBlock;

typedef struct {
    uint32_t from_block;
    uint32_t to_block;
    N0RecEdgeKind kind;
    uint8_t condition;
} N0RecEdge;

typedef struct {
    uint32_t entry_block;
    char name[N0REC_IR_NAME_CAP];
} N0RecFunction;

typedef struct {
    N0RecArch arch;
    N0RecInstruction *instructions;
    size_t instruction_count;
    size_t instruction_capacity;
    N0RecBlock *blocks;
    size_t block_count;
    size_t block_capacity;
    N0RecEdge *edges;
    size_t edge_count;
    size_t edge_capacity;
    N0RecFunction *functions;
    size_t function_count;
    size_t function_capacity;
} N0RecProgram;

void n0rec_ir_init(N0RecProgram *program, N0RecArch arch);
void n0rec_ir_free(N0RecProgram *program);

bool n0rec_ir_add_instruction(N0RecProgram *program,
                              const N0RecInstruction *instruction,
                              uint32_t *index_out);
bool n0rec_ir_add_block(N0RecProgram *program,
                        const N0RecBlock *block,
                        uint32_t *index_out);
bool n0rec_ir_add_edge(N0RecProgram *program,
                       const N0RecEdge *edge);
bool n0rec_ir_add_function(N0RecProgram *program,
                           const N0RecFunction *function);

bool n0rec_ir_validate(const N0RecProgram *program,
                       char *error,
                       size_t error_capacity);

#ifdef __cplusplus
}
#endif

#endif
