// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

namespace UE::WebGPUShaderFormat::SpirvPasses
{
	bool HasNoTypedResult(uint32 Opcode);
	void ClampNonFiniteConstants(TArray<uint32>& Spirv);
	bool DropImageGatherExtended(TArray<uint32>& Spirv);
	bool GiveStorageImagesAFormat(TArray<uint32>& Spirv);
	int32 CarryLoopValuesThroughVariables(TArray<uint32>& Spirv);
	int32 ScalarizeAtomicVectorBuffers(TArray<uint32>& Spirv);
	int32 NormalizeFragmentInterpolation(TArray<uint32>& Spirv);
	int32 SelectDynamicLocalStores(TArray<uint32>& Spirv);
	int32 NarrowBarrierMemoryScope(TArray<uint32>& Spirv);
	int32 PromoteMemoryBarriers(TArray<uint32>& Spirv, TBitArray<>& OutDeviceScope, uint32& OutPromotedScope, int32* OutGroupSyncBarriers = nullptr);
	int32 DropPromotedBarriers(TArray<uint32>& Spirv, uint32 PromotedScope, const TBitArray<>& DroppedPromoted);
	int32 HideConstantOperands(TArray<uint32>& Spirv);
	bool CollapseSwitchForwarders(TArray<uint32>& Spirv);
}
