#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#include "protocols/bruteforce_types.h"
#include "protocols/psa_crypto_bf.h"
#include "protocols/renault_v1.h"

static BruteForceState g_psa_state;
static Hitag2BfState g_hitag2_state;

__attribute__((export_name("bf_malloc")))
void* bf_malloc_export(size_t n) {
    return malloc(n);
}

__attribute__((export_name("bf_free")))
void bf_free_export(void* p) {
    free(p);
}

__attribute__((export_name("bf_get_psa_state_ptr")))
BruteForceState* bf_get_psa_state_ptr_export(void) {
    return &g_psa_state;
}

__attribute__((export_name("bf_get_psa_state_size")))
size_t bf_get_psa_state_size_export(void) {
    return sizeof(BruteForceState);
}

__attribute__((export_name("bf_get_hitag2_state_ptr")))
Hitag2BfState* bf_get_hitag2_state_ptr_export(void) {
    return &g_hitag2_state;
}

__attribute__((export_name("bf_get_hitag2_state_size")))
size_t bf_get_hitag2_state_size_export(void) {
    return sizeof(Hitag2BfState);
}

__attribute__((export_name("bf_run_psa")))
uint32_t bf_run_psa_export(void) {
    g_psa_state.on_done = NULL;
    g_psa_state.on_done_ctx = NULL;
    psa_brute_force_run(&g_psa_state);
    return (uint32_t)g_psa_state.status;
}

__attribute__((export_name("bf_run_hitag2")))
uint32_t bf_run_hitag2_export(void) {
    g_hitag2_state.on_done = NULL;
    g_hitag2_state.on_done_ctx = NULL;
    hitag2_brute_force_thread_entry(&g_hitag2_state);
    return (uint32_t)g_hitag2_state.status;
}
