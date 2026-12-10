// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ForceFixupCall.h"

#include "llvm/IR/DIBuilder.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/InstrTypes.h"

namespace llvm::AutoRTFM {

void ForceFixupCall(CallBase* const Call, Function* Target /* = nullptr */)
{
    if (!Target)
    {
        Target = Call->getCalledFunction();
    }
    
    if (Target)
    {
        // Only set the calling convention if we have a function we called!
        Call->setCallingConv(Target->getCallingConv());

        // Copy all the parameter and return attributes.
        // These can affect calling convention, so caller and function must match.
        for (int AttrIdx = Attribute::AttrKind::FirstEnumAttr; AttrIdx <= Attribute::AttrKind::LastIntAttr; AttrIdx++)
        {
            Attribute::AttrKind Kind = static_cast<Attribute::AttrKind>(AttrIdx);
            if (Target->hasRetAttribute(Kind))
            {
                Call->addRetAttr(Target->getRetAttribute(Kind));
            }
            for (size_t I = 0, N = std::min<size_t>(Target->arg_size(), Call->arg_size()); I < N; I++)
            {
                Argument& TargetArg = *Target->getArg(I);
                if (TargetArg.hasAttribute(Kind))
                {
                    Call->addParamAttr(I, TargetArg.getAttribute(Kind));
                }
            }
        }
    }

    // Special check to fix verifier issue - we can have a function that
    // has no debug info on the instructions, but the function itself
    // has a debug location (vtable lookups on MSVC seem to be this
    // way anyway). Because we introduce a non-vtable call with the
    // lookup function, it means if the parent has a debug location and
    // our call doesn't, we fail verification!
    if (!Call->getDebugLoc())
    {
        if (DISubprogram* const DIS = Call->getFunction()->getSubprogram())
        {
            Call->setDebugLoc(DILocation::get(Call->getContext(), DIS->getLine(), 0, DIS->getNonLexicalBlockFileScope()));
        }
    }
}

} // llvm::AutoRTFM

