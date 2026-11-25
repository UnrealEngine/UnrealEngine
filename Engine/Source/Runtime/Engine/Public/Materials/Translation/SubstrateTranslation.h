// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreTypes.h"

#if WITH_EDITOR

#include "Containers/ContainersFwd.h"

#define UE_API ENGINE_API

class FMaterialEmitter;
struct FExpressionInput;
struct FMaterialModuleParams;
namespace MIR { class FEmitter; }
namespace MIR { class FModule; }
namespace MIR { struct FAggregate; }
namespace MIR { struct FType; }
namespace MIR { struct FUserData; }
namespace MIR { struct FValueRef; }

// Substrate support of the material translator. Substrate expressions emit their BSDFs and operators as extern
// instructions, without knowing where they sit in the Substrate tree of the material. Once the material is emitted,
// EmitSubstrateFrontMaterial walks those instructions from the front material to build the tree, and emits them again
// with the operator and closure indices, layer flags and shared local bases the tree gives them.

/*------------------------------------------ Substrate materials as values -------------------------------------------*/

namespace MaterialTranslation
{

// Returns the type of a Substrate material, FSubstrateData in shaders.
UE_API MIR::FType GetSubstrateDataType();

// Returns whether Type is the type of a Substrate material.
UE_API bool IsSubstrateData(const MIR::FType& Type);

// Emits the Substrate material of an input left unconnected.
UE_API MIR::FValueRef EmitSubstrateDefaultSlab(MIR::FEmitter& Em);

// Aggregate constructor (see MIR::FAggregateConstructor) giving the attributes holding a Substrate material the one of an
// input left unconnected, and leaving the others to their default.
MIR::FValueRef ConstructSubstrateAggregateAttribute(MIR::FEmitter& Em, const MIR::FAggregate& Aggregate, int32 AttributeIndex);

/*------------------------------------- Steps of a material translation, in order -------------------------------------*/

// Decides how the material translates with Substrate, from its settings and the settings of the project. Call once
// before building any expression.
void InitializeSubstrateTranslation(FMaterialEmitter& Em, const FMaterialModuleParams& Params);

// Appends the root node inputs EmitSubstrateFrontMaterial reads, for the caller to build first. None when the material
// does not translate with Substrate.
void GetSubstrateFrontMaterialInputs(FMaterialEmitter& Em, TArray<const FExpressionInput*>& OutInputs);

// Emits the Substrate tree of the material for every compilation context and outputs it. The tree is rooted at the front
// material input, or converted from the root node of a material authored without Substrate, which reads MaterialAttributes
// when the material uses material attributes. A material translated to preview a node outputting a Substrate material
// roots the tree at that node. Call at the material root scope, once the expressions are built. Returns the front
// material of the material, null when the material does not translate with Substrate.
MIR::FValueRef EmitSubstrateFrontMaterial(FMaterialEmitter& Em, MIR::FValueRef MaterialAttributes);

// Emits the color previewing the Substrate node the material is translated to preview, read from the front material
// EmitSubstrateFrontMaterial emitted. It is an error when the material translates without Substrate.
MIR::FValueRef EmitSubstratePreviewColor(FMaterialEmitter& Em);

// Records what the analyzed module tells the shader compiler about its Substrate tree: the tree and pixel members HLSL
// and the Substrate environment defines, including the Substrate data the base pass exports for material baking,
// Lightmass and node previews.
void GenerateSubstrateMaterialCompilationOutputAndDefines(MIR::FModule& Module, MIR::FUserData& BuildUserData, const FMaterialModuleParams& Params);

// Records in the compilation output of the material whether it uses anisotropy, which a Substrate BSDF can ask for
// whatever the material properties say. bUsesAnisotropy is what the material properties say.
void UpdateSubstrateAnisotropy(MIR::FUserData& BuildUserData, bool bUsesAnisotropy);

/*------------------------------------------------- For expressions --------------------------------------------------*/

// Records that a shading model the platform does not support was replaced by default lit.
void SetSubstrateShadingModelOverriddenToDefaultLit(FMaterialEmitter& Em);

} // namespace MaterialTranslation

#undef UE_API

#endif // WITH_EDITOR
