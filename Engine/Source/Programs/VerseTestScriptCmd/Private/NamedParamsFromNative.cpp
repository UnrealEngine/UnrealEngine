// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseTestScriptCmd.InterfaceWithNamedParams.gen.h"
#include "VerseTestScriptCmd.InterfaceWithNamedParams.gen.ipp"
#include "VerseTestScriptCmd.InterfaceWithNamedParams.test_interface.gen.h"
#include "VerseTestScriptCmd.InterfaceWithNamedParams.test_interface.gen.ipp"
#include "VerseVM/VVMExecutionContext.h"

namespace verse {
TOptional<EVerseTrue> InterfaceWithNamedParams::CallWithABC(TInterfaceInstance<verse::test_interface> Interface,
                                                            int64 A,
                                                            int64 B,
                                                            TOptional<int64> const& C,
                                                            TOptional<int64> const& D)
{
    return *Interface->TestFunction(verse::FExecutionContext::GetActiveContext(), A, B, C, D);
}
}
