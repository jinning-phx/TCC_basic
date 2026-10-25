GEM5_ROOT ?= ../..
M5_BUILD ?= $(GEM5_ROOT)/util/m5/build/x86/out
CC ?= gcc

CFLAGS := -O0 -g -std=gnu11 -static -nostdlib -nostartfiles -nodefaultlibs \
	-I$(GEM5_ROOT)/include -I$(GEM5_ROOT)/util/m5/src
CFLAGS += $(EXTRA_CFLAGS)
M5_LIB := $(M5_BUILD)/libm5.a

TESTS := sem_rmw sem_commit_wait sem_read_overflow sem_write_overflow sem_write_overflow_mp sem_order_phase sem_io_begin sem_io_begin_mp sem_random_txn sem_io_auto sem_fp_checkpoint sem_locked_rmw sem_syscall_pseudo_overflow sem_waw_war sem_s12_permission sem_partial_line sem_foreign_write sem_mmap_io sem_mmap_store sem_mmap_replay sem_false_violation sem_false_violation_ctl
TESTS += sem_phase_api

.PHONY: all clean
all: $(TESTS)

sem_rmw: sem_rmw.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

sem_commit_wait: sem_commit_wait.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

sem_read_overflow: sem_read_overflow.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

sem_write_overflow: sem_write_overflow.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

sem_write_overflow_mp: sem_write_overflow_mp.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

sem_order_phase: sem_order_phase.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

sem_phase_api: sem_phase_api.c m5op.h $(M5_LIB) ; $(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

sem_io_begin: sem_io_begin.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

sem_io_begin_mp: sem_io_begin_mp.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

sem_random_txn: sem_random_txn.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

sem_fp_checkpoint: sem_fp_checkpoint.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

sem_locked_rmw: sem_locked_rmw.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

sem_syscall_pseudo_overflow: sem_syscall_pseudo_overflow.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

sem_waw_war: sem_waw_war.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

sem_s12_permission: sem_s12_permission.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

sem_partial_line: sem_partial_line.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

sem_io_auto: sem_io_auto.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

sem_foreign_write: sem_foreign_write.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

sem_mmap_io: sem_mmap_io.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

sem_mmap_store: sem_mmap_store.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

sem_mmap_replay: sem_mmap_replay.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

clean:
	$(RM) $(TESTS)

sem_false_violation: sem_false_violation.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

sem_false_violation_ctl: sem_false_violation.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -DFV_CONTROL -o $@ $< $(M5_LIB)
