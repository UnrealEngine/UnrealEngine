// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "D3D12ThirdParty.h"

/**
 * Build a serialized root signature for a compute shader from its UE shader blob.
 * Uses the same root signature construction logic as RHICreateComputeShader.
 *
 * @param ShaderCode            Full UE shader blob (SRT + native bytecode + optional data)
 * @param ResourceBindingTier   Resource binding tier to use for the root signature layout
 * @param OutRootSigBlob        Receives the serialized root signature blob
 * @param OutNativeBytecodeOffset  Receives the offset to native DXBC/DXIL bytecode within ShaderCode
 * @return true on success
 */
D3D12RHI_API bool BuildComputeShaderRootSignature(
	const TConstArrayView<uint8>& ShaderCode,
	D3D12_RESOURCE_BINDING_TIER ResourceBindingTier,
	TRefCountPtr<ID3DBlob>& OutRootSigBlob,
	int32& OutNativeBytecodeOffset);
