// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace llvm
{
class CallBase;
class Function;
}

namespace llvm::AutoRTFM {

void ForceFixupCall(CallBase* const Call, Function* Target = nullptr);

} // llvm::AutoRTFM

