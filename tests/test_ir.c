#include "n0rec/ir.h"

#include <stdio.h>
#include <string.h>

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #expr); \
        return 1; \
    } \
} while (0)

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
    CHECK(n0rec_ir_add_instruction(&program, &instruction, &first));
    CHECK(first == 0);

    memset(&block, 0, sizeof(block));
    block.address = 0x0100;
    block.first_instruction = 0;
    block.instruction_count = 1;
    block.flags = N0REC_BLOCK_ENTRY;
    CHECK(n0rec_ir_add_block(&program, &block, &first));
    CHECK(first == 0);

    block.address = 0x0101;
    block.first_instruction = 1;
    block.instruction_count = 0;
    block.flags = N0REC_BLOCK_DATA;
    CHECK(n0rec_ir_add_block(&program, &block, NULL));

    memset(&edge, 0, sizeof(edge));
    edge.from_block = 0;
    edge.to_block = 1;
    edge.kind = N0REC_EDGE_FALLTHROUGH;
    CHECK(n0rec_ir_add_edge(&program, &edge));

    memset(&function, 0, sizeof(function));
    function.entry_block = 0;
    strcpy(function.name, "reset");
    CHECK(n0rec_ir_add_function(&program, &function));

    CHECK(n0rec_ir_validate(&program, error, sizeof(error)));
    edge.to_block = 7;
    CHECK(!n0rec_ir_add_edge(&program, &edge));
    CHECK(!n0rec_ir_validate(NULL, error, sizeof(error)));
    CHECK(strcmp(error, "program is null") == 0);


    {
        N0RecProgram graph;
        N0RecBlock data_block = {0, 0, 0, 0, N0REC_BLOCK_DATA};
        N0RecDominators dominators;
        N0RecLoopSet loops;
        N0RecEdge edges[] = {
            {0, 1, N0REC_EDGE_FALLTHROUGH, N0REC_CONDITION_ALWAYS},
            {1, 2, N0REC_EDGE_FALLTHROUGH, N0REC_CONDITION_ALWAYS},
            {2, 1, N0REC_EDGE_BRANCH, N0REC_CONDITION_NOT_ZERO},
            {2, 3, N0REC_EDGE_FALLTHROUGH, N0REC_CONDITION_ZERO}
        };
        n0rec_ir_init(&graph, N0REC_ARCH_GB);
        for (int i = 0; i < 4; ++i)
            CHECK(n0rec_ir_add_block(&graph, &data_block, NULL));
        for (size_t i = 0; i < sizeof(edges) / sizeof(edges[0]); ++i)
            CHECK(n0rec_ir_add_edge(&graph, &edges[i]));
        CHECK(n0rec_ir_compute_dominators(&graph, 0, &dominators));
        CHECK(n0rec_ir_dominates(&dominators, 0, 3));
        CHECK(n0rec_ir_dominates(&dominators, 1, 2));
        CHECK(!n0rec_ir_dominates(&dominators, 2, 1));
        CHECK(n0rec_ir_find_natural_loops(&graph, &dominators, &loops));
        CHECK(loops.count == 1);
        CHECK(loops.items[0].header == 1);
        CHECK(loops.items[0].latch == 2);
        CHECK(loops.items[0].block_count == 2);
        n0rec_ir_free_loops(&loops);
        n0rec_ir_free_dominators(&dominators);

        {
            N0RecDominators postdominators;
            N0RecEdge branch_edges[] = {
                {0, 1, N0REC_EDGE_BRANCH, N0REC_CONDITION_NOT_ZERO},
                {0, 2, N0REC_EDGE_FALLTHROUGH, N0REC_CONDITION_ZERO},
                {1, 3, N0REC_EDGE_FALLTHROUGH, N0REC_CONDITION_ALWAYS},
                {2, 3, N0REC_EDGE_FALLTHROUGH, N0REC_CONDITION_ALWAYS}
            };
            N0RecProgram branch_graph;
            n0rec_ir_init(&branch_graph, N0REC_ARCH_GB);
            for (int i = 0; i < 4; ++i)
                CHECK(n0rec_ir_add_block(&branch_graph, &data_block, NULL));
            for (size_t i = 0; i < sizeof(branch_edges) / sizeof(branch_edges[0]); ++i)
                CHECK(n0rec_ir_add_edge(&branch_graph, &branch_edges[i]));
            CHECK(n0rec_ir_compute_postdominators(&branch_graph, &postdominators));
            CHECK(n0rec_ir_postdominates(&postdominators, 3, 0));
            CHECK(!n0rec_ir_postdominates(&postdominators, 1, 0));
            CHECK(n0rec_ir_postdominates(&postdominators, 3, 1));
            {
                N0RecIfRegionSet regions;
                CHECK(n0rec_ir_find_if_regions(&branch_graph, &postdominators, &regions));
                CHECK(regions.count == 1);
                CHECK(regions.items[0].branch_block == 0);
                CHECK(regions.items[0].taken_block == 1);
                CHECK(regions.items[0].fallthrough_block == 2);
                CHECK(regions.items[0].join_block == 3);
                CHECK(regions.items[0].condition == N0REC_CONDITION_NOT_ZERO);
                n0rec_ir_free_if_regions(&regions);
            }
            n0rec_ir_free_dominators(&postdominators);
            n0rec_ir_free(&branch_graph);
        }
        {
            N0RecProgram closed_loop;
            N0RecDominators postdominators;
            N0RecBlock data = {0, 0, 0, 0, N0REC_BLOCK_DATA};
            N0RecEdge loop_edge = {0, 0, N0REC_EDGE_BRANCH, N0REC_CONDITION_ALWAYS};
            n0rec_ir_init(&closed_loop, N0REC_ARCH_GB);
            CHECK(n0rec_ir_add_block(&closed_loop, &data, NULL));
            CHECK(n0rec_ir_add_edge(&closed_loop, &loop_edge));
            CHECK(!n0rec_ir_compute_postdominators(&closed_loop, &postdominators));
            n0rec_ir_free(&closed_loop);
        }
        n0rec_ir_free(&graph);
    }

    n0rec_ir_free(&program);
    puts("n0rec IR tests passed");
    return 0;
}
