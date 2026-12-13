# ==============================================================================
# TCC backend build for STAMP applications (gem5 TCC model)
# Usage: cd <app> && make -f ../common/Makefile.tcc
# ==============================================================================

include ../common/Defines.common.mk
include ./Defines.common.mk

SRCS += $(LIB)/memory.c
OBJS += $(LIB)/memory.o

GEM5_ROOT ?= $(abspath ../..)
GEM5_INC := $(GEM5_ROOT)/include
M5_BUILD ?= $(GEM5_ROOT)/util/m5/build/x86/out
M5_LIBS ?= $(M5_BUILD)/libm5.a

CFLAGS   += -DTCC -DSIMULATOR -I$(GEM5_INC) -static -O0 -g
CPPFLAGS := $(CFLAGS)
LDFLAGS  += -static
LIBS     += $(M5_LIBS) -lm

PROG := $(PROG).tcc

.PHONY: default clean
default: $(PROG)

clean:
	$(RM) $(OBJS) $(PROG) $(OUTPUT)

$(PROG): $(OBJS)
	$(LD) $(LDFLAGS) $^ $(LIBS) -o $(PROG)

include ../common/Makefile.common
