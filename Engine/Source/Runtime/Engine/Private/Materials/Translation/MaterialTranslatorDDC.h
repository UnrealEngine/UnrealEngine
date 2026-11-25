// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_EDITOR

#include "Containers/ContainersFwd.h"
#include "IO/IoHash.h"
#include "Templates/FunctionFwd.h"

class FMaterial;
class FMaterialCompilationOutput;
class FMaterialShaderMapId;
class ITargetPlatform;
struct FShaderCompilerEnvironment;

namespace MaterialTranslation
{

// Whether MIR translations of Material are read from and written to the DDC. Preview and transient materials never are.
bool IsMIRTranslationDDCAllowed(const FMaterial& Material);

// The DDC key a MIR translation of Material with ShaderMapId is stored under. Reuses the key the active prefetch batch built for
// Material when nothing the key depends on changed.
FIoHash FindOrComputeMIRTranslationDDCKeyHash(const FMaterial& Material, const FMaterialShaderMapId& ShaderMapId);

// Reads the MIR translation stored under KeyHash, from the active prefetch batch when it looked the key up, otherwise with a
// blocking request. Returns true on a hit. bOutPrefetched reports whether the prefetch batch served the call.
bool GetMIRTranslationFromDDC(
	const FIoHash& KeyHash,
	const FMaterial& Material,
	const ITargetPlatform* TargetPlatform,
	FMaterialCompilationOutput& OutCompilationOutput,
	TMap<FString, FString>& OutShaderStringParameters,
	FShaderCompilerEnvironment& OutEnvironment,
	bool& bOutPrefetched,
	double& OutDeserializeSeconds);

// Stores a MIR translation under KeyHash without waiting for the write.
void PutMIRTranslationToDDC(
	const FIoHash& KeyHash,
	const FMaterial& Material,
	FMaterialCompilationOutput& CompilationOutput,
	TMap<FString, FString>& ShaderStringParameters,
	FShaderCompilerEnvironment& Environment);

// Overlaps the MIR translation DDC lookups of a bulk recompile instead of blocking on one round trip per material.
// Owners are caller defined indices, typically one per UMaterial or UMaterialInstance.
// The first NumLeadingOwners (default materials, which others fall back to) are begun and finished one at a time before the rest begin.
// The rest begin in index order, during which FMaterial::BeginCacheShaders queues lookups, issued as one request, then finish preferring owners whose lookups have all completed.
void CacheWithMaterialTranslationPrefetch(
	int32 NumOwners,
	int32 NumLeadingOwners,
	TFunctionRef<void(int32 OwnerIndex)> BeginOwner, 
	TFunctionRef<void(int32 OwnerIndex)> FinishOwner);

// Called by FMaterial::BeginCacheShaders when the resource will be translated rather than served by a registered or DDC loaded
// shader map. Queues its translation lookup for the current owner of an active CacheWithMaterialTranslationPrefetch, if there is one.
void QueueMaterialTranslationPrefetch(const FMaterial& Material, const FMaterialShaderMapId& ShaderMapId);

} // namespace MaterialTranslation

#endif // WITH_EDITOR
