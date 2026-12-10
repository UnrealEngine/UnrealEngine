// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM/Constants.h"
#include "Diagnostics.h"

#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/PostOrderIterator.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/IR/CFG.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/Instructions.h"

namespace llvm::AutoRTFM {

struct ModeStackEntry
{
    autortfm_mode Mode;
    CallBase* Call;
};

using ModeStack = SmallVector<ModeStackEntry, 4>;

// Returns true if the given function contains any calls to BeginModeF.
bool FunctionHasBeginModeMarkers(Function& F, Function* BeginModeF);

// Walks a function's basic blocks in reverse post-order, maintaining a
// mode stack of autortfm_begin_mode / autortfm_end_mode marker calls.
// Calls visitor methods at each instruction and propagates the stack to
// successor blocks.
//
// BeginModeF / EndModeF: the autortfm_begin_mode / autortfm_end_mode
// function declarations (EndModeF may be null).
//
// End-mode pops use strict LIFO: the top of stack must match the mode
// encoded in the end_mode call. Mismatches emit a compiler error.
//
// Visitor interface:
//   void OnInstruction(Instruction& I, const ModeStack& Stack)
//     Called for every instruction before the stack is modified.
//
//   void OnBeginMode(CallBase* CB, autortfm_mode Mode,
//                    const ModeStack& PrePushStack)
//     Called after a begin_mode call pushes onto the stack. PrePushStack
//     is the state before the push.
//
//   void OnEndMode(CallBase* CB, autortfm_mode PoppedMode,
//                  const ModeStack& PostPopStack)
//     Called after an end_mode call pops from the stack. PostPopStack
//     is the state after the pop.
//
//   void OnCall(CallBase* CB, const ModeStack& Stack)
//     Called for non-marker CallBase instructions.
template <typename VisitorT>
void WalkModeStack(
    Function& F,
    Function* BeginModeF,
    Function* EndModeF,
    VisitorT& Visitor)
{
    DenseMap<const BasicBlock*, ModeStack> BlockStacks;
    BlockStacks.try_emplace(&F.getEntryBlock());

    // Walk in reverse post-order so we process dominators before successors.
    ReversePostOrderTraversal<Function*> RPOT(&F);
    for (BasicBlock* BB : RPOT)
    {
        auto StackIt = BlockStacks.find(BB);
        if (StackIt == BlockStacks.end())
        {
            continue;
        }
        ModeStack Stack = StackIt->second;

        for (Instruction& I : *BB)
        {
            Visitor.OnInstruction(I, Stack);

            CallBase* const CB = dyn_cast<CallBase>(&I);
            if (!CB)
            {
                continue;
            }
            Function* const CalledF = CB->getCalledFunction();

            if (CalledF == BeginModeF)
            {
                int const ModeVal =
                    cast<ConstantInt>(CB->getArgOperand(0))->getSExtValue();
                autortfm_mode const Mode = static_cast<autortfm_mode>(ModeVal);

                ModeStack PrePushStack = Stack;
                Stack.push_back({Mode, CB});
                Visitor.OnBeginMode(CB, Mode, PrePushStack);
            }
            else if (EndModeF && CalledF == EndModeF)
            {
                autortfm_mode const EndModeValue = static_cast<autortfm_mode>(
                    cast<ConstantInt>(CB->getArgOperand(1))->getSExtValue());

                if (Stack.empty() || Stack.back().Mode != EndModeValue)
                {
                    Error{F} << "AutoRTFM: autortfm_end_mode(" << EndModeValue
                             << ") does not match top of mode stack in '"
                             << F.getName() << "'";
                    llvm::errs() << "Function IR: \n";
                    F.print(llvm::errs());
                }
                else
                {
                    Stack.pop_back();
                    Visitor.OnEndMode(CB, EndModeValue, Stack);
                }
            }
            else
            {
                Visitor.OnCall(CB, Stack);
            }
        }

        // Propagate the stack to each successor. Compare depths only because
        // LLVM may introduce PHI nodes for handles at merge points, and tail
        // merging can merge end_mode calls from paths with different modes.
        for (BasicBlock* Succ : successors(BB))
        {
            auto [It, Inserted] = BlockStacks.try_emplace(Succ, Stack);
            if (!Inserted && It->second.size() != Stack.size())
            {
                // EH pads (cleanuppad, catchswitch) may be shared by
                // invokes at different mode stack depths. This is benign
                // when the pad terminates the process (noexcept terminate
                // handler). Accept the mismatch for EH pads.
                // TODO: This silently accepts ANY mismatch at EH pads,
                // not just terminate handlers. Consider tightening to
                // only accept if the EH pad ends with unreachable.
                if (!Succ->isEHPad())
                {
                    Error{F} << "AutoRTFM: mode stack mismatch at merge point in '"
                             << F.getName()
                             << "' - autortfm_begin_mode/autortfm_end_mode region "
                                "structure was broken by optimization";
                    llvm::errs() << "Function IR: \n";
                    F.print(llvm::errs());
                }
            }
        }
    }
}

} // namespace llvm::AutoRTFM
