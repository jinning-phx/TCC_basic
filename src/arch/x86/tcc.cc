/*
 * Copyright (c) 2026
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the conditions in the gem5
 * license are met.
 */

#include <array>
#include <cstdint>
#include <vector>

#include "arch/generic/pcstate.hh"
#include "arch/generic/tcc.hh"
#include "arch/x86/regs/int.hh"
#include "arch/x86/regs/misc.hh"
#include "arch/x86/utility.hh"
#include "cpu/reg_class.hh"
#include "cpu/thread_context.hh"

namespace gem5
{

namespace tcc
{

namespace
{

struct RegisterValue
{
    RegId id;
    std::vector<uint8_t> bytes;

    RegisterValue(const RegId &reg_id, size_t size) : id(reg_id), bytes(size)
    {}
};

constexpr std::array<RegIndex, 12> X86MiscCheckpointRegs = {
    X86ISA::misc_reg::X87Top, X86ISA::misc_reg::Fcw,
    X86ISA::misc_reg::Fsw,    X86ISA::misc_reg::Ftw,
    X86ISA::misc_reg::Mxcsr,  X86ISA::misc_reg::Fiseg,
    X86ISA::misc_reg::Fioff,  X86ISA::misc_reg::Foseg,
    X86ISA::misc_reg::Fooff,  X86ISA::misc_reg::Fop,
    X86ISA::misc_reg::FsBase, X86ISA::misc_reg::GsBase,
};

class X86Checkpoint final : public Checkpoint
{
  private:
    std::vector<RegisterValue> registers;
    std::array<RegVal, X86MiscCheckpointRegs.size()> miscRegisters;
    RegVal rflags;
    std::unique_ptr<PCStateBase> pc;

  public:
    explicit X86Checkpoint(ThreadContext *tc)
        : rflags(X86ISA::getRFlags(tc)), pc(tc->pcState().clone())
    {
        for (const auto *reg_class : tc->getIsaPtr()->regClasses()) {
            // Save ordinary architectural state, including vector and
            // condition-code registers. Privileged miscellaneous state is
            // captured separately by the explicit whitelist below.
            if (reg_class->type() == MiscRegClass) {
                continue;
            }
            for (const auto &id : *reg_class) {
                registers.emplace_back(id, reg_class->regBytes());
                tc->getReg(id, registers.back().bytes.data());
            }
        }
        for (size_t i = 0; i < X86MiscCheckpointRegs.size(); ++i) {
            miscRegisters[i] =
                tc->readMiscRegNoEffect(X86MiscCheckpointRegs[i]);
        }
        // The begin pseudo instruction itself must not rerun on restart.
        pc->advance();
    }

    void
    restore(ThreadContext *tc) const override
    {
        for (const auto &reg : registers) {
            tc->setReg(reg.id, reg.bytes.data());
        }
        for (size_t i = 0; i < X86MiscCheckpointRegs.size(); ++i) {
            const RegIndex index = X86MiscCheckpointRegs[i];
            if (index == X86ISA::misc_reg::FsBase ||
                index == X86ISA::misc_reg::GsBase) {
                tc->setMiscReg(index, miscRegisters[i]);
            } else {
                tc->setMiscRegNoEffect(index, miscRegisters[i]);
            }
        }
        X86ISA::setRFlags(tc, rflags);
        tc->pcState(*pc);
    }
};

} // anonymous namespace

CheckpointPtr
createCheckpoint(ThreadContext *tc)
{
    return std::make_unique<X86Checkpoint>(tc);
}

void
setPseudoReturnValue(ThreadContext *tc, uint64_t value)
{
    tc->setReg(X86ISA::int_reg::Rax, value);
}

} // namespace tcc
} // namespace gem5
