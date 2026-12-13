/*
 * Transactional RV64A operations.
 *
 * AMOs execute against the transaction's committed value plus its private
 * write overlay.  Their new value must remain private until commit and the
 * operation must disappear on abort.  Successful SC requests likewise become
 * private stores, while LR/SC reservation failures produce no write.
 */

#include <stdint.h>

#include "riscv_testlib.h"

static volatile uint64_t value __attribute__((aligned(8)));
static volatile int64_t signed_value __attribute__((aligned(8)));
static volatile int32_t value32 __attribute__((aligned(4)));
static volatile uint64_t observed_old;
static volatile uint64_t observed_value;
static volatile uint64_t operation_result;

static void
fail(const char *message, uint64_t length)
{
    rv_out(message, length);
    rv_finish(1);
}

static uint64_t
load_reserved(volatile uint64_t *address)
{
    uint64_t result;
    __asm__ volatile("lr.d %0, (%1)"
                     : "=r"(result) : "r"(address) : "memory");
    return result;
}

static uint64_t
store_conditional(volatile uint64_t *address, uint64_t new_value)
{
    uint64_t result;
    __asm__ volatile("sc.d %0, %2, (%1)"
                     : "=&r"(result)
                     : "r"(address), "r"(new_value)
                     : "memory");
    return result;
}

static uint64_t
atomic_minu(volatile uint64_t *address, uint64_t operand)
{
    register uint64_t a0 __asm__("a0") = operand;
    register volatile uint64_t *a1 __asm__("a1") = address;
    __asm__ volatile("amominu.d a0, a0, (a1)"
                     : "+r"(a0) : "r"(a1) : "memory");
    return a0;
}

static uint64_t
atomic_maxu(volatile uint64_t *address, uint64_t operand)
{
    register uint64_t a0 __asm__("a0") = operand;
    register volatile uint64_t *a1 __asm__("a1") = address;
    __asm__ volatile("amomaxu.d a0, a0, (a1)"
                     : "+r"(a0) : "r"(a1) : "memory");
    return a0;
}

static int32_t
atomic_add_w(volatile int32_t *address, int32_t operand)
{
    register int32_t a0 __asm__("a0") = operand;
    register volatile int32_t *a1 __asm__("a1") = address;
    __asm__ volatile("amoadd.w a0, a0, (a1)"
                     : "+r"(a0) : "r"(a1) : "memory");
    return a0;
}

static int64_t
atomic_min(volatile int64_t *address, int64_t operand)
{
    register int64_t a0 __asm__("a0") = operand;
    register volatile int64_t *a1 __asm__("a1") = address;
    __asm__ volatile("amomin.d a0, a0, (a1)"
                     : "+r"(a0) : "r"(a1) : "memory");
    return a0;
}

static int64_t
atomic_max(volatile int64_t *address, int64_t operand)
{
    register int64_t a0 __asm__("a0") = operand;
    register volatile int64_t *a1 __asm__("a1") = address;
    __asm__ volatile("amomax.d a0, a0, (a1)"
                     : "+r"(a0) : "r"(a1) : "memory");
    return a0;
}

static int32_t
load_reserved_w(volatile int32_t *address)
{
    int32_t result;
    __asm__ volatile("lr.w %0, (%1)"
                     : "=r"(result) : "r"(address) : "memory");
    return result;
}

static uint32_t
store_conditional_w(volatile int32_t *address, int32_t new_value)
{
    uint32_t result;
    __asm__ volatile("sc.w %0, %2, (%1)"
                     : "=&r"(result)
                     : "r"(address), "r"(new_value)
                     : "memory");
    return result;
}

void
_start(void)
{
    /* AMO side effects must be discarded by an explicit abort. */
    value = 10;
    m5_tm_begin();
    __atomic_fetch_add(&value, 5, __ATOMIC_SEQ_CST);
    m5_tm_abort();
    if (value != 10) {
        static const char message[] =
            "FAIL: aborted transactional AMO leaked its update\n";
        fail(message, sizeof(message) - 1);
    }

    /* The AMO must observe and build on the transaction's private overlay. */
    value = 100;
    observed_old = 0;
    observed_value = 0;
    m5_tm_begin();
    value = 200;
    observed_old = __atomic_fetch_add(&value, 1, __ATOMIC_SEQ_CST);
    observed_value = value;
    while (!m5_tm_commit()) {
    }
    if (observed_old != 200 || observed_value != 201 || value != 201) {
        static const char message[] =
            "FAIL: transactional AMO missed private overlay or old value\n";
        fail(message, sizeof(message) - 1);
    }

    value = 0x1234;
    observed_old = 0;
    m5_tm_begin();
    observed_old = __atomic_exchange_n(
        &value, 0x5678, __ATOMIC_SEQ_CST);
    while (!m5_tm_commit()) {
    }
    if (observed_old != 0x1234 || value != 0x5678) {
        static const char message[] =
            "FAIL: transactional AMOSWAP returned or committed wrong data\n";
        fail(message, sizeof(message) - 1);
    }

    value = 0xf0;
    m5_tm_begin();
    __atomic_fetch_and(&value, 0x3c, __ATOMIC_SEQ_CST);
    __atomic_fetch_or(&value, 0x81, __ATOMIC_SEQ_CST);
    __atomic_fetch_xor(&value, 0x0f, __ATOMIC_SEQ_CST);
    while (!m5_tm_commit()) {
    }
    if (value != 0xbe) {
        static const char message[] =
            "FAIL: transactional bitwise AMO sequence produced wrong value\n";
        fail(message, sizeof(message) - 1);
    }

    value = 7;
    m5_tm_begin();
    observed_old = atomic_minu(&value, 3);
    observed_value = atomic_maxu(&value, 9);
    while (!m5_tm_commit()) {
    }
    if (observed_old != 7 || observed_value != 3 || value != 9) {
        static const char message[] =
            "FAIL: transactional AMOMIN/AMOMAX semantics are wrong\n";
        fail(message, sizeof(message) - 1);
    }

    signed_value = 5;
    m5_tm_begin();
    observed_old = atomic_min(&signed_value, -3);
    observed_value = atomic_max(&signed_value, -1);
    while (!m5_tm_commit()) {
    }
    if (observed_old != 5 || observed_value != (uint64_t)-3 ||
        signed_value != -1) {
        static const char message[] =
            "FAIL: signed AMOMIN/AMOMAX semantics are wrong\n";
        fail(message, sizeof(message) - 1);
    }

    value32 = 40;
    observed_old = 0;
    observed_value = 0;
    m5_tm_begin();
    observed_old = atomic_add_w(&value32, 5);
    observed_value = value32;
    while (!m5_tm_commit()) {
    }
    if (observed_old != 40 || observed_value != 45 || value32 != 45) {
        static const char message[] =
            "FAIL: transactional 32-bit AMO semantics are wrong\n";
        fail(message, sizeof(message) - 1);
    }

    /* A successful LR/SC pair is a private transactional read and write. */
    value = 7;
    uint64_t lr_old = 0;
    uint64_t sc_result = 1;
    m5_tm_begin();
    lr_old = load_reserved(&value);
    sc_result = store_conditional(&value, 8);
    while (!m5_tm_commit()) {
    }
    if (lr_old != 7 || sc_result != 0 || value != 8) {
        static const char message[] =
            "FAIL: successful transactional LR/SC produced wrong state\n";
        fail(message, sizeof(message) - 1);
    }

    /* SC without a matching LR must fail and remain side-effect free. */
    value = 20;
    operation_result = 1;
    m5_tm_begin();
    operation_result = store_conditional(&value, 21);
    while (!m5_tm_commit()) {
    }
    if (value != 20 || operation_result != 1) {
        static const char message[] =
            "FAIL: failed transactional SC modified memory\n";
        fail(message, sizeof(message) - 1);
    }

    /* Successful SC remains rollbackable while the transaction is active. */
    value = 30;
    m5_tm_begin();
    (void)load_reserved(&value);
    (void)store_conditional(&value, 31);
    m5_tm_abort();
    if (value != 30) {
        static const char message[] =
            "FAIL: aborted transactional LR/SC leaked its update\n";
        fail(message, sizeof(message) - 1);
    }

    value32 = 7;
    int32_t lr_w_old = 0;
    uint32_t sc_w_result = 1;
    m5_tm_begin();
    lr_w_old = load_reserved_w(&value32);
    sc_w_result = store_conditional_w(&value32, 8);
    while (!m5_tm_commit()) {
    }
    if (lr_w_old != 7 || sc_w_result != 0 || value32 != 8) {
        static const char message[] =
            "FAIL: transactional 32-bit LR/SC semantics are wrong\n";
        fail(message, sizeof(message) - 1);
    }

    static const char message[] =
        "PASS: transactional AMO and LR/SC semantics correct\n";
    rv_out(message, sizeof(message) - 1);
    rv_finish(0);
}
