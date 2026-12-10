// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

namespace llvm
{
class CallBase;
class Function;
}

namespace llvm::AutoRTFM {

void ForceFixupCall(CallBase* const Call, Function* Target = nullptr);

} // llvm::AutoRTFM

