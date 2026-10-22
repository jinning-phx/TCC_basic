GEM5_ROOT ?= ../..
M5_BUILD ?= $(GEM5_ROOT)/util/m5/build/x86/out
CC ?= gcc

CFLAGS := -O0 -g -std=gnu11 -static -nostdlib -nostartfiles -nodefaultlibs \
	-I$(GEM5_ROOT)/include -I$(GEM5_ROOT)/util/m5/src
M5_LIB := $(M5_BUILD)/libm5.a

V25_TESTS := tm_smoke_v25 tcc_visibility_v25 tcc_clone_conflict_v25 \
		tcc_successive_partial_line_v25 tcc_commit_ready_conflict_v25 \
		tcc_checkpoint_restore_v25 tcc_sem_fp_checkpoint_v25 \
		tcc_x87_env_checkpoint_v25 tcc_segment_base_checkpoint_v25 \
		tcc_nontransactional_writer_v25 \
		tcc_explicit_restart_v25 \
		tcc_l1_replacement_v25 tcc_phase_collision_v25 \
		tcc_memory_queue_contention_v25 \
		tcc_phase_read_collision_v25 tcc_read_collect_collision_v25 \
		tcc_stale_refill_commit_v25 \
		tcc_transactional_rmw_v25 \
		tcc_publish_write_collision_v25 tcc_release_write_collision_v25 \
		tcc_store_commit_collision_v25 tcc_store_write_collision_v25 \
		tcc_ifetch_commit_collision_v25 tcc_ifetch_write_collision_v25 \
		tcc_repeat_read_conflict_v25 \
		tcc_blocking_commit_boundary_v25 \
		tcc_empty_commit_v25 tcc_empty_recovery_v25 \
		tcc_pretoken_partial_reprepare_v25

.PHONY: all clean m5

all: $(V25_TESTS)

m5:
	$(MAKE) -C $(GEM5_ROOT)/util/m5 build/x86/out/libm5.a

tm_smoke_v25: tm_smoke.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

tcc_visibility_v25: tcc_visibility.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

tcc_clone_conflict_v25: tcc_clone_conflict.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

tcc_commit_ready_conflict_v25: tcc_commit_ready_conflict.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

tcc_checkpoint_restore_v25: tcc_checkpoint_restore.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

tcc_sem_fp_checkpoint_v25: tcc_sem_fp_checkpoint.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

tcc_x87_env_checkpoint_v25: tcc_x87_env_checkpoint.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

tcc_segment_base_checkpoint_v25: tcc_segment_base_checkpoint.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

tcc_nontransactional_writer_v25: tcc_nontransactional_writer.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

tcc_explicit_restart_v25: tcc_explicit_restart.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

tcc_successive_partial_line_v25: tcc_successive_partial_line.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

tcc_l1_replacement_v25: tcc_l1_replacement.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

tcc_phase_collision_v25: tcc_phase_collision.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

tcc_memory_queue_contention_v25: tcc_memory_queue_contention.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

tcc_phase_read_collision_v25: tcc_phase_collision.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -DACCESS_MODE=0 -o $@ $< $(M5_LIB)

tcc_read_collect_collision_v25: tcc_read_collect_collision.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

tcc_stale_refill_commit_v25: tcc_read_collect_collision.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -DVERIFY_POST_COMMIT -o $@ $< $(M5_LIB)

tcc_transactional_rmw_v25: tcc_transactional_rmw.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

tcc_empty_recovery_v25: tcc_empty_recovery.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

tcc_publish_write_collision_v25: tcc_publish_write_collision.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -DSTORE_DELAY=2 -DFINE_NOPS=4 -o $@ $< $(M5_LIB)

tcc_release_write_collision_v25: tcc_publish_write_collision.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -DITERATIONS=16 -DSTORE_DELAY=10 -o $@ $< $(M5_LIB)

tcc_store_commit_collision_v25: tcc_store_commit_collision.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

tcc_store_write_collision_v25: tcc_store_write_collision.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

tcc_ifetch_commit_collision_v25: tcc_ifetch_collision.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -DTCC_COMMIT_WRITER -o $@ $< $(M5_LIB)

tcc_ifetch_write_collision_v25: tcc_ifetch_collision.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

tcc_repeat_read_conflict_v25: tcc_repeat_read_conflict.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

tcc_blocking_commit_boundary_v25: tcc_blocking_commit_boundary.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

tcc_empty_commit_v25: tcc_empty_commit.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

tcc_pretoken_partial_reprepare_v25: tcc_pretoken_partial_reprepare.c m5op.h $(M5_LIB)
	$(CC) $(CFLAGS) -o $@ $< $(M5_LIB)

clean:
	$(RM) $(V25_TESTS)
