// Copyright Epic Games, Inc. All Rights Reserved.

// The state of a translation to MIR and the pipeline steps that the translation of a material
// (MaterialTranslator_MIR.cpp) and the translation of a layer root (MaterialLayerTranslation.cpp) share.

#pragma once

#if WITH_EDITOR

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "MaterialExpressionIO.h"
#include "Materials/SubstrateTranslatorCommon.h"
#include "Materials/Translation/MaterialEmitter.h"
#include "Materials/Translation/MaterialFrontend.h"
#include "Materials/Translation/MaterialGraph.h"
#include "Materials/Translation/MaterialModuleData.h"
#include "MIR/MIRModule.h"
#include "MIR/MIRModuleAnalyzer.h"
#include "MIR/MIRUserData.h"
#include "Misc/MemStack.h"
#include "Misc/Optional.h"
#include "SceneTypes.h"
#include "UObject/ObjectPtr.h"

class UMaterialExpression;

namespace UE::MaterialTranslatorMIR
{

// Everything the translation of a material to MIR works on: the settings it is translated with, the module it generates,
// and the state the build of the module and its analysis share.
struct FTranslation
{
	FTranslation(FMaterialModuleParams&& InParams, MIR::FModule& InModule)
		: Params(MoveTemp(InParams))
		, Module(&InModule)
		, ModuleData(FMaterialModuleData::Get(InModule))
		, BuildUserData(SharedAllocator)
		, Frontend(InModule.GetAllocator(), Params.TargetInsights, ModuleData.UniformSources)
		, Emitter(InModule)
	{
	}

	UE_NONCOPYABLE(FTranslation);

	// The settings of the translation, see MakeMaterialModuleParams.
	const FMaterialModuleParams Params;

	// The module being generated, and its material data.
	MIR::FModule* Module;
	FMaterialModuleData& ModuleData;

	// State shared by the build and the analysis: the build populates it, the analysis reads it back.
	FMemStackBase SharedAllocator;
	MIR::FUserData BuildUserData;
	Substrate::FSubstrateTranslatorData SubstrateTranslatorData;

	// The frontend values and errors are attributed through, also recording editor-facing metadata. Its sources live in
	// the module, which the errors attributed to them outlive.
	FMaterialFrontend Frontend;

	// IR value emitter used by expression Build() methods.
	FMaterialEmitter Emitter;

	// The expression graph being built, which the emitter resolves inputs, outputs and subgraphs against. Created once the
	// emitter is initialized.
	TOptional<FMaterialGraph> Graph;

	// Default zero-valued material attributes aggregate.
	MIR::FValue* DefaultMaterialAggregate{};

	// Preview expression input for the material editor preview.
	FColorMaterialInput PreviewInput;

	// Substrate previews compile the selected tree, but display its preview color through emissive.
	bool bPreviewRootsSubstrateTree = false;

	// True when the material's EMaterialFloatPrecisionMode is MFPM_Half_WithShaderParameters, which makes leaf
	// parameter values default to half precision unless overridden by explicit user markup.
	bool bDefaultUniformsHalf = false;
};

// Returns whether the given property is a customized UV.
inline bool IsMaterialPropertyCustomizedUV(EMaterialProperty Property)
{
	return Property >= MP_CustomizedUVs0 && Property <= MP_LastCustomizedUVs;
}

// Sets up the module, the emitter and the builder auxiliary data, everything the expression graph traversal needs.
// T.Graph must have been created.
void InitializeBuild(FTranslation& T);

// Builds the expressions on the build stack until it is empty.
void BuildExpressionStack(FTranslation& T);

// Returns the settings the module of T is analyzed with.
MIR::FModuleAnalyzerSettings MakeModuleAnalyzerSettings(FTranslation& T);

// Forwards the errors of a failed module generation to the given arrays, when not null, and to the expressions they come from.
void ForwardModuleErrors(TArray<FString>* OutCompileErrors, TArray<TObjectPtr<UMaterialExpression>>* OutErrorExpressions, const MIR::FModule& OutModule);

} // namespace UE::MaterialTranslatorMIR

#endif // WITH_EDITOR
