#include "n0rec/ir.h"

#include <stdlib.h>
#include <string.h>

static int bit_get(const uint64_t *bits, size_t index) {
    return (int)((bits[index / 64u] >> (index % 64u)) & 1u);
}

static void bit_set(uint64_t *bits, size_t index) {
    bits[index / 64u] |= UINT64_C(1) << (index % 64u);
}

void n0rec_ir_free_dominators(N0RecDominators *dominators) {
    if (!dominators) return;
    free(dominators->bits);
    memset(dominators, 0, sizeof(*dominators));
}

bool n0rec_ir_compute_dominators(const N0RecProgram *program,
                                 uint32_t entry_block,
                                 N0RecDominators *result) {
    size_t n, words, i, w;
    uint64_t *bits;
    bool changed;

    if (!result) return false;
    memset(result, 0, sizeof(*result));
    if (!program || !program->block_count ||
        entry_block >= program->block_count ||
        !n0rec_ir_validate(program, NULL, 0)) return false;

    n = program->block_count;
    words = (n + 63u) / 64u;
    if (words && n > SIZE_MAX / words / sizeof(uint64_t)) return false;
    bits = (uint64_t *)calloc(n * words, sizeof(uint64_t));
    if (!bits) return false;

    for (i = 0; i < n; ++i) {
        uint64_t *row = bits + i * words;
        if (i == entry_block) {
            bit_set(row, i);
        } else {
            for (w = 0; w < words; ++w) row[w] = UINT64_MAX;
            if (n % 64u) row[words - 1] &= (UINT64_C(1) << (n % 64u)) - 1u;
        }
    }

    do {
        changed = false;
        for (i = 0; i < n; ++i) {
            uint64_t *row = bits + i * words;
            uint64_t *next;
            bool has_predecessor = false;
            if (i == entry_block) continue;
            next = (uint64_t *)malloc(words * sizeof(uint64_t));
            if (!next) { free(bits); return false; }
            memset(next, 0, words * sizeof(uint64_t));

            for (size_t e = 0; e < program->edge_count; ++e) {
                const N0RecEdge *edge = &program->edges[e];
                const uint64_t *pred;
                if (edge->to_block != i || edge->kind == N0REC_EDGE_CALL)
                    continue;
                pred = bits + (size_t)edge->from_block * words;
                if (!has_predecessor) {
                    memcpy(next, pred, words * sizeof(uint64_t));
                    has_predecessor = true;
                } else {
                    for (w = 0; w < words; ++w) next[w] &= pred[w];
                }
            }

            bit_set(next, i);
            if (memcmp(row, next, words * sizeof(uint64_t)) != 0) {
                memcpy(row, next, words * sizeof(uint64_t));
                changed = true;
            }
            free(next);
        }
    } while (changed);

    result->block_count = n;
    result->word_count = words;
    result->bits = bits;
    return true;
}

bool n0rec_ir_dominates(const N0RecDominators *dominators,
                        uint32_t dominator,
                        uint32_t block) {
    if (!dominators || !dominators->bits ||
        dominator >= dominators->block_count ||
        block >= dominators->block_count) return false;
    return bit_get(dominators->bits + (size_t)block * dominators->word_count,
                   dominator) != 0;
}

void n0rec_ir_free_loops(N0RecLoopSet *loops) {
    if (!loops) return;
    for (size_t i = 0; i < loops->count; ++i) free(loops->items[i].blocks);
    free(loops->items);
    memset(loops, 0, sizeof(*loops));
}

bool n0rec_ir_find_natural_loops(const N0RecProgram *program,
                                 const N0RecDominators *dominators,
                                 N0RecLoopSet *result) {
    if (!result) return false;
    memset(result, 0, sizeof(*result));
    if (!program || !dominators ||
        dominators->block_count != program->block_count ||
        (program->block_count && !dominators->bits) ||
        !n0rec_ir_validate(program, NULL, 0)) return false;

    for (size_t e = 0; e < program->edge_count; ++e) {
        const N0RecEdge *edge = &program->edges[e];
        uint32_t header = edge->to_block;
        uint32_t latch = edge->from_block;
        uint8_t *member;
        uint32_t *stack;
        size_t stack_count = 0, member_count = 0;
        N0RecNaturalLoop loop;
        N0RecNaturalLoop *grown;

        if (edge->kind == N0REC_EDGE_CALL ||
            !n0rec_ir_dominates(dominators, header, latch)) continue;

        member = (uint8_t *)calloc(program->block_count, 1);
        stack = (uint32_t *)malloc(program->block_count * sizeof(uint32_t));
        if (!member || !stack) {
            free(member);
            free(stack);
            n0rec_ir_free_loops(result);
            return false;
        }

        member[header] = 1;
        member_count = 1;
        if (!member[latch]) {
            member[latch] = 1;
            ++member_count;
        }
        if (latch != header) stack[stack_count++] = latch;

        while (stack_count) {
            uint32_t node = stack[--stack_count];
            for (size_t p = 0; p < program->edge_count; ++p) {
                const N0RecEdge *incoming = &program->edges[p];
                uint32_t predecessor = incoming->from_block;
                if (incoming->to_block != node ||
                    incoming->kind == N0REC_EDGE_CALL ||
                    member[predecessor]) continue;
                member[predecessor] = 1;
                ++member_count;
                if (predecessor != header) stack[stack_count++] = predecessor;
            }
        }

        memset(&loop, 0, sizeof(loop));
        loop.header = header;
        loop.latch = latch;
        loop.blocks = (uint32_t *)malloc(member_count * sizeof(uint32_t));
        if (!loop.blocks) {
            free(member);
            free(stack);
            n0rec_ir_free_loops(result);
            return false;
        }
        for (size_t b = 0, out = 0; b < program->block_count; ++b)
            if (member[b]) loop.blocks[out++] = (uint32_t)b;
        loop.block_count = member_count;

        grown = (N0RecNaturalLoop *)realloc(
            result->items, (result->count + 1u) * sizeof(*result->items));
        if (!grown) {
            free(loop.blocks);
            free(member);
            free(stack);
            n0rec_ir_free_loops(result);
            return false;
        }
        result->items = grown;
        result->items[result->count++] = loop;
        free(member);
        free(stack);
    }
    return true;
}


bool n0rec_ir_compute_postdominators(const N0RecProgram *program,
                                     N0RecDominators *result) {
    size_t n, words, i, w;
    uint64_t *bits;
    uint8_t *is_exit;
    uint8_t *can_reach_exit;
    bool changed;
    size_t exit_count = 0;

    if (!result) return false;
    memset(result, 0, sizeof(*result));
    if (!program || !program->block_count ||
        !n0rec_ir_validate(program, NULL, 0)) return false;

    n = program->block_count;
    words = (n + 63u) / 64u;
    if (words && n > SIZE_MAX / words / sizeof(uint64_t)) return false;
    bits = (uint64_t *)calloc(n * words, sizeof(uint64_t));
    is_exit = (uint8_t *)calloc(n, 1);
    can_reach_exit = (uint8_t *)calloc(n, 1);
    if (!bits || !is_exit || !can_reach_exit) {
        free(bits);
        free(is_exit);
        free(can_reach_exit);
        return false;
    }

    for (i = 0; i < n; ++i) {
        bool has_successor = false;
        for (size_t e = 0; e < program->edge_count; ++e) {
            const N0RecEdge *edge = &program->edges[e];
            if (edge->from_block == i && edge->kind != N0REC_EDGE_CALL) {
                has_successor = true;
                break;
            }
        }
        if (!has_successor) {
            is_exit[i] = 1;
            can_reach_exit[i] = 1;
            ++exit_count;
        }
    }
    if (!exit_count) {
        free(bits);
        free(is_exit);
        free(can_reach_exit);
        return false;
    }

    do {
        changed = false;
        for (size_t e = 0; e < program->edge_count; ++e) {
            const N0RecEdge *edge = &program->edges[e];
            if (edge->kind != N0REC_EDGE_CALL &&
                can_reach_exit[edge->to_block] &&
                !can_reach_exit[edge->from_block]) {
                can_reach_exit[edge->from_block] = 1;
                changed = true;
            }
        }
    } while (changed);
    for (i = 0; i < n; ++i) {
        if (!can_reach_exit[i]) {
            free(bits);
            free(is_exit);
            free(can_reach_exit);
            return false;
        }
    }
    free(can_reach_exit);

    for (i = 0; i < n; ++i) {
        uint64_t *row = bits + i * words;
        if (is_exit[i]) {
            bit_set(row, i);
        } else {
            for (w = 0; w < words; ++w) row[w] = UINT64_MAX;
            if (n % 64u) row[words - 1] &= (UINT64_C(1) << (n % 64u)) - 1u;
        }
    }

    do {
        changed = false;
        for (i = 0; i < n; ++i) {
            uint64_t *row = bits + i * words;
            uint64_t *next;
            bool has_successor = false;
            if (is_exit[i]) continue;
            next = (uint64_t *)malloc(words * sizeof(uint64_t));
            if (!next) {
                free(bits);
                free(is_exit);
                return false;
            }
            memset(next, 0, words * sizeof(uint64_t));

            for (size_t e = 0; e < program->edge_count; ++e) {
                const N0RecEdge *edge = &program->edges[e];
                const uint64_t *successor;
                if (edge->from_block != i || edge->kind == N0REC_EDGE_CALL)
                    continue;
                successor = bits + (size_t)edge->to_block * words;
                if (!has_successor) {
                    memcpy(next, successor, words * sizeof(uint64_t));
                    has_successor = true;
                } else {
                    for (w = 0; w < words; ++w) next[w] &= successor[w];
                }
            }

            bit_set(next, i);
            if (memcmp(row, next, words * sizeof(uint64_t)) != 0) {
                memcpy(row, next, words * sizeof(uint64_t));
                changed = true;
            }
            free(next);
        }
    } while (changed);

    free(is_exit);
    result->block_count = n;
    result->word_count = words;
    result->bits = bits;
    return true;
}

bool n0rec_ir_postdominates(const N0RecDominators *postdominators,
                            uint32_t postdominator,
                            uint32_t block) {
    return n0rec_ir_dominates(postdominators, postdominator, block);
}


void n0rec_ir_free_if_regions(N0RecIfRegionSet *regions) {
    if (!regions) return;
    free(regions->items);
    memset(regions, 0, sizeof(*regions));
}

static size_t postdominator_count(const N0RecDominators *postdominators,
                                  uint32_t block) {
    const uint64_t *row = postdominators->bits +
                          (size_t)block * postdominators->word_count;
    size_t count = 0;
    for (size_t w = 0; w < postdominators->word_count; ++w) {
        uint64_t value = row[w];
        while (value) {
            value &= value - 1u;
            ++count;
        }
    }
    return count;
}

bool n0rec_ir_find_if_regions(const N0RecProgram *program,
                              const N0RecDominators *postdominators,
                              N0RecIfRegionSet *result) {
    if (!result) return false;
    memset(result, 0, sizeof(*result));
    if (!program || !postdominators ||
        postdominators->block_count != program->block_count ||
        (program->block_count && !postdominators->bits) ||
        !n0rec_ir_validate(program, NULL, 0)) return false;

    for (uint32_t block = 0; block < program->block_count; ++block) {
        const N0RecEdge *taken = NULL;
        const N0RecEdge *fallthrough = NULL;
        uint32_t join = UINT32_MAX;
        size_t best_score = 0;

        for (size_t e = 0; e < program->edge_count; ++e) {
            const N0RecEdge *edge = &program->edges[e];
            if (edge->from_block != block) continue;
            if (edge->kind == N0REC_EDGE_BRANCH) {
                if (taken) { taken = NULL; break; }
                taken = edge;
            } else if (edge->kind == N0REC_EDGE_FALLTHROUGH) {
                if (fallthrough) { fallthrough = NULL; break; }
                fallthrough = edge;
            }
        }
        if (!taken || !fallthrough ||
            taken->condition == N0REC_CONDITION_ALWAYS ||
            fallthrough->condition == N0REC_CONDITION_ALWAYS ||
            taken->to_block == fallthrough->to_block) continue;

        for (uint32_t candidate = 0; candidate < program->block_count; ++candidate) {
            size_t score;
            if (candidate == block ||
                !n0rec_ir_postdominates(postdominators, candidate, taken->to_block) ||
                !n0rec_ir_postdominates(postdominators, candidate, fallthrough->to_block))
                continue;
            score = postdominator_count(postdominators, candidate);
            if (score > best_score) {
                best_score = score;
                join = candidate;
            }
        }
        if (join != UINT32_MAX) {
            N0RecIfRegion *grown = (N0RecIfRegion *)realloc(
                result->items, (result->count + 1u) * sizeof(*result->items));
            if (!grown) {
                n0rec_ir_free_if_regions(result);
                return false;
            }
            result->items = grown;
            result->items[result->count++] = (N0RecIfRegion){
                block, taken->to_block, fallthrough->to_block, join,
                taken->condition
            };
        }
    }
    return true;
}
