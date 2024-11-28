// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Materials/MaterialIRModuleBuilder.h"

#if WITH_EDITOR

#include "Materials/MaterialIRModule.h"
#include "Materials/MaterialIRDebug.h"
#include "Materials/MaterialIR.h"
#include "Materials/MaterialIRTypes.h"
#include "Materials/MaterialIRInternal.h"
#include "MaterialShared.h"
#include "Materials/MaterialInsights.h"
#include "Engine/Texture.h"

namespace MIR = UE::MIR;

struct FAnalysisData
{
	UMaterial* Material;
	FMaterialIRModule* Module;
	FMaterialInsights* Insights; // Optional
	FMaterialCompilationOutput* CompilationOutput;
	TMap<UE::Shader::FValue, uint32> UniformDefaultValueOffsets;
	TArray<uint32, TInlineAllocator<8>> FreeOffsetsPerNumComponents[3];
};

void AnalyzeValue(FAnalysisData& Data, MIR::FValue* Value);
	
#endif // #if WITH_EDITOR
