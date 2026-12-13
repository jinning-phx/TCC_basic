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
#include "arch/riscv/isa.hh"
#include "arch/riscv/regs/int.hh"
#include "arch/riscv/regs/misc.hh"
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

constexpr std::array<RegIndex, 11> RiscvMiscCheckpointRegs = {
    RiscvISA::MISCREG_STATUS, RiscvISA::MISCREG_IP,
    RiscvISA::MISCREG_IE,     RiscvISA::MISCREG_FFLAGS,
    RiscvISA::MISCREG_FRM,    RiscvISA::MISCREG_VSTART,
    RiscvISA::MISCREG_VXSAT,  RiscvISA::MISCREG_VXRM,
    RiscvISA::MISCREG_VCSR,   RiscvISA::MISCREG_VL,
    RiscvISA::MISCREG_VTYPE,
};

class RiscvCheckpoint final : public Checkpoint
{
  private:
    std::vector<RegisterValue> registers;
    std::array<RegVal, RiscvMiscCheckpointRegs.size()> miscRegisters;
    std::unique_ptr<PCStateBase> pc;

  public:
    explicit RiscvCheckpoint(ThreadContext *tc) : pc(tc->pcState().clone())
    {
        for (const auto *reg_class : tc->getIsaPtr()->regClasses()) {
            // Save integer, floating-point and vector architectural state.
            // CSRs and other miscellaneous state use the explicit whitelist.
            if (reg_class->type() == MiscRegClass) {
                continue;
            }
            for (const auto &id : *reg_class) {
                // x0 is a constant, and Ureg0 is a gem5 AMO micro-op
                // temporary rather than architectural transaction state.
                if (id == RiscvISA::int_reg::Zero ||
                    id == RiscvISA::int_reg::Ureg0) {
                    continue;
                }
                registers.emplace_back(id, reg_class->regBytes());
                tc->getReg(id, registers.back().bytes.data());
            }
        }
        for (size_t i = 0; i < RiscvMiscCheckpointRegs.size(); ++i) {
            miscRegisters[i] =
                tc->readMiscRegNoEffect(RiscvMiscCheckpointRegs[i]);
        }
        pc->advance();
    }

    void
    restore(ThreadContext *tc) const override
    {
        for (const auto &reg : registers) {
            tc->setReg(reg.id, reg.bytes.data());
        }
        for (size_t i = 0; i < RiscvMiscCheckpointRegs.size(); ++i) {
            tc->setMiscRegNoEffect(RiscvMiscCheckpointRegs[i],
                                   miscRegisters[i]);
        }
        tc->pcState(*pc);
    }
};

} // anonymous namespace

CheckpointPtr
createCheckpoint(ThreadContext *tc)
{
    return std::make_unique<RiscvCheckpoint>(tc);
}

void
setPseudoReturnValue(ThreadContext *tc, uint64_t value)
{
    tc->setReg(RiscvISA::int_reg::A0, value);
}

} // namespace tcc
} // namespace gem5
