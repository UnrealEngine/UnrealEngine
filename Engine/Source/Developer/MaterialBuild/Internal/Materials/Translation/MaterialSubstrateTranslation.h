// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreTypes.h"

#if WITH_EDITOR

#include "Containers/ContainersFwd.h"
#include "MIR/MIREmitter.h"

#define UE_API MATERIALBUILD_API

class FMaterialEmitter;
struct FExpressionInput;
struct FMaterialModuleParams;
namespace MIR { class FModule; }
namespace MIR { struct FAggregate; }
namespace MIR { struct FUserData; }

// Substrate support of the material translator. Substrate expressions emit their BSDFs and operators as extern
// instructions, without knowing where they sit in the Substrate tree of the material. Once the material is emitted,
// FSubstrateTranslator::EmitFrontMaterial walks those instructions from the front material to build the tree, and emits
// them again with the operator and closure indices, layer flags and shared local bases the tree gives them.

namespace MaterialTranslation
{

// The Substrate translation, which the material translator and expressions call. Its state is in the build user data.
class FSubstrateTranslator
{
public:
	/*----------------------------------------- Substrate materials as values ------------------------------------------*/

	// Returns the type of a Substrate material, FSubstrateData in shaders.
	UE_API static MIR::FType GetDataType();

	// Returns whether Type, a user type, is the type of a Substrate material. Callers use IsSubstrateData.
	UE_API static bool IsData(const MIR::FType& Type);

	// Emits the Substrate material of an input left unconnected.
	UE_API static MIR::FValueRef EmitDefaultSlab(MIR::FEmitter& Em);

	/*------------------------------------ Steps of a material translation, in order ------------------------------------*/

	// Decides how the material translates with Substrate, from its settings and the settings of the project. Call once
	// before building any expression.
	static void Initialize(FMaterialEmitter& Em, const FMaterialModuleParams& Params);

	// Appends the root node inputs EmitFrontMaterial reads, for the caller to build first. None when the material does not
	// translate with Substrate.
	static void GetFrontMaterialInputs(FMaterialEmitter& Em, TArray<const FExpressionInput*>& OutInputs);

	// Emits the Substrate tree of the material for every compilation context and outputs it. The tree is rooted at the
	// front material input, or converted from the root node of a material authored without Substrate, which reads
	// MaterialAttributes when the material uses material attributes. A material translated to preview a node outputting a
	// Substrate material roots the tree at that node. Call at the material root scope, once the expressions are built.
	// Returns the front material of the material, null when the material does not translate with Substrate.
	static MIR::FValueRef EmitFrontMaterial(FMaterialEmitter& Em, MIR::FValueRef MaterialAttributes);

	// Emits the color previewing the Substrate node the material is translated to preview, read from the front material
	// EmitFrontMaterial emitted. It is an error when the material translates without Substrate.
	static MIR::FValueRef EmitPreviewColor(FMaterialEmitter& Em);

	// Records what the analyzed module tells the shader compiler about its Substrate tree: the tree and pixel members HLSL
	// and the Substrate environment defines, including the Substrate data the base pass exports for material baking,
	// Lightmass and node previews.
	static void GenerateOutputAndDefines(MIR::FModule& Module, MIR::FUserData& BuildUserData, const FMaterialModuleParams& Params);

	// Records in the compilation output of the material whether it uses anisotropy, which a Substrate BSDF can ask for
	// whatever the material properties say. bUsesAnisotropy is what the material properties say.
	static void UpdateAnisotropy(MIR::FUserData& BuildUserData, bool bUsesAnisotropy);

	/*------------------------------------------------ For expressions -------------------------------------------------*/

	// Records that a shading model the platform does not support was replaced by default lit.
	static void SetShadingModelOverriddenToDefaultLit(FMaterialEmitter& Em);
};

// Returns whether Type is the type of a Substrate material. That is a user type, so other types don't call the translator.
inline bool IsSubstrateData(const MIR::FType& Type) { return Type.IsUserType() && FSubstrateTranslator::IsData(Type); }

// Aggregate constructor (see MIR::FAggregateConstructor) giving the attributes holding a Substrate material the one of an
// input left unconnected, and leaving the others to their default.
inline MIR::FValueRef ConstructSubstrateAggregateAttribute(MIR::FEmitter& Em, const MIR::FAggregate& Aggregate, int32 AttributeIndex)
{
	return IsSubstrateData(Aggregate.Attributes[AttributeIndex].Type) ? FSubstrateTranslator::EmitDefaultSlab(Em) : MIR::FValueRef();
}

} // namespace MaterialTranslation

#undef UE_API

#endif // WITH_EDITOR
