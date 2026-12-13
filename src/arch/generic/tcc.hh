/*
 * Copyright (c) 2026
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the conditions in the gem5
 * license are met.
 */

#ifndef __ARCH_GENERIC_TCC_HH__
#define __ARCH_GENERIC_TCC_HH__

#include <cstdint>
#include <memory>

namespace gem5
{

class ThreadContext;

namespace tcc
{

/**
 * ISA-specific architectural checkpoint used by pseudo-instruction driven
 * TCC transactions.
 */
class Checkpoint
{
  public:
    virtual ~Checkpoint() = default;
    virtual void restore(ThreadContext *tc) const = 0;
};

using CheckpointPtr = std::unique_ptr<Checkpoint>;

CheckpointPtr createCheckpoint(ThreadContext *tc);

/** Store the return value of a synchronous pseudo instruction. */
void setPseudoReturnValue(ThreadContext *tc, uint64_t value);

} // namespace tcc
} // namespace gem5

#endif // __ARCH_GENERIC_TCC_HH__
