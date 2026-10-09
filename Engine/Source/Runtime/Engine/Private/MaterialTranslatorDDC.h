// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_EDITOR

#include "Containers/ContainersFwd.h"  // TMap, FString
#include "IO/IoHash.h"                 // FIoHash

class FMaterial;
class FMaterialCompilationOutput;
class FMaterialShaderMapId;
class ITargetPlatform;
struct FShaderCompilerEnvironment;

// Whether MIR translations of Material are read from and written to the DDC. Preview and transient materials never are.
bool IsMIRTranslationDDCAllowed(const FMaterial& Material);

// The DDC key a MIR translation of Material with ShaderMapId is stored under.
FIoHash ComputeMIRTranslationDDCKeyHash(const FMaterial& Material, const FMaterialShaderMapId& ShaderMapId);

// Reads the MIR translation stored under KeyHash with a blocking request. Returns true on a hit.
bool GetMIRTranslationFromDDC(
	const FIoHash& KeyHash,
	const FMaterial& Material,
	const ITargetPlatform* TargetPlatform,
	FMaterialCompilationOutput& OutCompilationOutput,
	TMap<FString, FString>& OutShaderStringParameters,
	FShaderCompilerEnvironment& OutEnvironment,
	double& OutDeserializeSeconds);

// Stores a MIR translation under KeyHash without waiting for the write.
void PutMIRTranslationToDDC(
	const FIoHash& KeyHash,
	const FMaterial& Material,
	FMaterialCompilationOutput& CompilationOutput,
	TMap<FString, FString>& ShaderStringParameters,
	FShaderCompilerEnvironment& Environment);

#endif // WITH_EDITOR
