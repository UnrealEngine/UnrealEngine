// Copyright Epic Games, Inc. All Rights Reserved.

// Substrate support of the new material translator: the Substrate emission API of the material emitter and the
// Substrate compilation output of an analyzed material module.

#include "Materials/Translation/SubstrateTranslation.h"
#include "Materials/Translation/MaterialGraph.h"
#include "Materials/Translation/MaterialModuleData.h"

#if WITH_EDITOR

#include "Engine/SubsurfaceProfile.h"
#include "Materials/Material.h"
#include "Materials/MaterialAggregate.h"
#include "Materials/Translation/MaterialEmitter.h"
#include "Materials/MaterialExpressionAbsorptionMediumMaterialOutput.h"
#include "Materials/MaterialExpressionSingleLayerWaterMaterialOutput.h"
#include "Materials/MaterialExpressionSubstrate.h"
#include "Materials/MaterialExpressionThinTranslucentMaterialOutput.h"
#include "Materials/MaterialInterface.h"
#include "MIR/MIRModule.h"
#include "MIR/MIRValues.h"
#include "Materials/SubstrateTranslatorCommon.h"
#include "MaterialDomain.h"
#include "MaterialShared.h"

/*------------------------------------------------------------------------------------------------------------------*/
/*                                          Material emitter Substrate API                                          */
/*------------------------------------------------------------------------------------------------------------------*/

MIR::FValueRef FMaterialEmitter::TrySubstrateInput(const FExpressionInput* InInput, int32 ChildOperatorIndex)
{
	return ResolveRequestedInput(InInput, Graph->RequestInputValue(InInput, GetVariant(), ChildOperatorIndex), true);
}

FSubstrateOperator& FMaterialEmitter::GetSubstrateOperator()
{
	FSubstrateOperator* Operator = nullptr;
	const int32 SubstrateOperatorIndex = Graph->Current.Position.OperatorIndex;
	if (SubstrateOperatorIndex != INDEX_NONE)
	{
		Operator = SubstrateTranslatorData->SubstrateCompilationGetOperatorFromIndex(SubstrateOperatorIndex);
	}

	if (Operator)
	{
		return *Operator;
	}

	// This returns an FSubstrateOperator&, so there is no value slot to flow a deferred error through.
	// An expression built at no valid operator position is fatal and shouldn't be dropped by the compatibility profile's dead code elimination.
	FString Message;
	if (SubstrateOperatorIndex == INDEX_NONE)
	{
		Message = TEXT("Substrate node built outside of any Substrate operator position, its SubstrateData output must feed the FrontMaterial pin or a Substrate operator input.");
	}
	else
	{
		Message = FString::Printf(TEXT("Substrate node built for Substrate operator position %d, which the topology pass never registered."), SubstrateOperatorIndex);
	}

	Module->AddError(GetCurrentSource(), MoveTemp(Message), AllocateReportIndex());

	return SubstrateTranslatorData->GetOperatorOnError();
}

FSubstrateRegisteredSharedLocalBasis FMaterialEmitter::RegisterSubstrateSharedLocalBasis(MIR::FValueRef* NormalArg, MIR::FValueRef* TangentArg)
{
	// Specific implementation for IR emitter on the common FSubstrateTranslatorData
	// Note that:
	//  - We do not have generated code or unique identifier yet at this stage.
	//  - And we do not have any unique hash for the generated IR tree.
	//  - So there is no local basis deduplication right now with the new translator based on IR.

	FString SubstrateSharedNormalParamCode;
	FString SubstrateSharedTangentParamCode;
	const uint32 FinalSharedLocalBasisIndex = SubstrateTranslatorData->GetFreeSharedLocalBasesIndex();

	FString SubstrateSharedNormalParamName;
	FString SubstrateSharedTangentParamName;

	SubstrateSharedNormalParamName = FString(TEXT("SubstrateNormal"));
	SubstrateSharedNormalParamName.AppendInt(FinalSharedLocalBasisIndex);
	SetCustomOutputs(SubstrateSharedNormalParamName, { NormalArg, 1 }, EMaterialOutputFrequency::PerPixel);
	SubstrateSharedNormalParamCode = FString::Printf(TEXT("Parameters.%s0"), *SubstrateSharedNormalParamName);

	// Always write tangent even if not used later for now.
	SubstrateSharedTangentParamName = FString(TEXT("SubstrateTangent"));
	SubstrateSharedTangentParamName.AppendInt(FinalSharedLocalBasisIndex);
	MIR::FValueRef DefaultTangent = VertexTangent();
	SetCustomOutputs(SubstrateSharedTangentParamName, { TangentArg ? TangentArg : &DefaultTangent, 1}, EMaterialOutputFrequency::PerPixel);
	SubstrateSharedTangentParamCode = FString::Printf(TEXT("Parameters.%s0"), *SubstrateSharedTangentParamName);

	Substrate::FSubstrateCompilationContext& SubstrateCtx = SubstrateTranslatorData->SubstrateCompilationContext[SubstrateTranslatorData->CurrentSubstrateCompilationContext];
	check(NormalArg != nullptr);
	check(SubstrateCtx.NextFreeSubstrateShaderNormalIndex < 255);	// Out of shared local basis slots

	static const FString NullSubstrateIRNormalTangentCode(TEXT("Parameters.TangentToWorld[2]"));	//

	FSubstrateRegisteredSharedLocalBasis SubstrateRegisteredSharedLocalBasis;
	SubstrateRegisteredSharedLocalBasis.NormalCodeChunk = FinalSharedLocalBasisIndex;
	SubstrateRegisteredSharedLocalBasis.NormalCodeChunkHash = FinalSharedLocalBasisIndex;
	SubstrateRegisteredSharedLocalBasis.TangentCodeChunk = FinalSharedLocalBasisIndex;
	SubstrateRegisteredSharedLocalBasis.TangentCodeChunkHash = FinalSharedLocalBasisIndex;
	SubstrateRegisteredSharedLocalBasis.GraphSharedLocalBasisIndex = SubstrateCtx.NextFreeSubstrateShaderNormalIndex++;

	// Find a basis which matches both the Normal & the Tangent code chunks
	TArray<Substrate::FSubstrateSharedLocalBasesInfo*> NormalInfos;
	SubstrateCtx.CodeChunkToSubstrateSharedLocalBasis.MultiFindPointer(SubstrateRegisteredSharedLocalBasis.NormalCodeChunkHash, NormalInfos);
	for (Substrate::FSubstrateSharedLocalBasesInfo* NormalInfo : NormalInfos)
	{
		// * Either we find a perfect match (normal & tangent matches)
		// * Or we find a normal which doesn't have a tangent associated with, and we set the tangent for code
		if (SubstrateRegisteredSharedLocalBasis.TangentCodeChunkHash == NormalInfo->SharedData.TangentCodeChunk)
		{
			return NormalInfo->SharedData;
		}
		else if (NormalInfo->SharedData.TangentCodeChunk == INDEX_NONE)
		{
			NormalInfo->SharedData.TangentCodeChunk = FinalSharedLocalBasisIndex;
			NormalInfo->SharedData.TangentCodeChunkHash = SubstrateRegisteredSharedLocalBasis.TangentCodeChunkHash;
			NormalInfo->TangentCode = SubstrateSharedTangentParamCode;
			NormalInfo->TangentArg = TangentArg != nullptr ? *TangentArg : MIR::FValueRef();
			return NormalInfo->SharedData;
		}
	}

	// Allocate a new slot for a new shared local basis
	SubstrateCtx.CodeChunkToSubstrateSharedLocalBasis.Add(SubstrateRegisteredSharedLocalBasis.NormalCodeChunkHash, { SubstrateRegisteredSharedLocalBasis, *SubstrateSharedNormalParamCode, *SubstrateSharedTangentParamCode, *NormalArg, TangentArg != nullptr ? *TangentArg : MIR::FValueRef()});
	return SubstrateRegisteredSharedLocalBasis;
}

/*------------------------------------------------------------------------------------------------------------------*/
/*                                          Material module analysis Substrate step                                 */
/*------------------------------------------------------------------------------------------------------------------*/

// Selects the Substrate data the base pass exports for material baking and Lightmass, matching what FExportMaterialProxy
// and FLightmassMaterialProxy request from the legacy translator.
static void GetSubstrateMaterialExport(EMaterialShaderMapUsage::Type Usage, const UMaterialInterface& MaterialInterface, ESubstrateMaterialExport& OutType, ESubstrateMaterialExportContext& OutContext, uint8& OutLegacyBlendMode)
{
	OutType = SME_None;
	OutContext = SMEC_Opaque;
	OutLegacyBlendMode = BLEND_Opaque;

	switch (Usage)
	{
		case EMaterialShaderMapUsage::MaterialExportEmissive:			OutType = SME_Emissive; return;
		case EMaterialShaderMapUsage::MaterialExportBaseColor:			OutType = SME_BaseColor; return;
		case EMaterialShaderMapUsage::MaterialExportSpecular:			OutType = SME_Specular; return;
		case EMaterialShaderMapUsage::MaterialExportRoughness:			OutType = SME_Roughness; return;
		case EMaterialShaderMapUsage::MaterialExportAnisotropy:			OutType = SME_Anisotropy; return;
		case EMaterialShaderMapUsage::MaterialExportMetallic:			OutType = SME_Metallic; return;
		case EMaterialShaderMapUsage::MaterialExportOpacity:			OutType = SME_Opacity; return;
		case EMaterialShaderMapUsage::MaterialExportOpacityMask:		OutType = SME_OpacityMask; return;
		case EMaterialShaderMapUsage::MaterialExportClearCoat:			OutType = SME_CustomData0; return;
		case EMaterialShaderMapUsage::MaterialExportClearCoatRoughness:	OutType = SME_CustomData1; return;
		case EMaterialShaderMapUsage::MaterialExportSubSurfaceColor:	OutType = SME_SubsurfaceColor; return;
		case EMaterialShaderMapUsage::MaterialExportNormal:				OutType = SME_Normal; return;
		case EMaterialShaderMapUsage::MaterialExportTangent:			OutType = SME_Tangent; return;
		case EMaterialShaderMapUsage::MaterialExportShadingModel:		OutType = SME_ShadingModel; return;
		default: break;
	}

	// Lightmass only exports Substrate data from materials with their front material connected, the others go
	// through the legacy root node properties.
	const UMaterial* Material = MaterialInterface.GetMaterial();
	if (!Substrate::IsSubstrateEnabled() || !Material || !Material->HasSubstrateFrontMaterialConnected())
	{
		return;
	}

	switch (Usage)
	{
		case EMaterialShaderMapUsage::LightmassExportDiffuse:	OutType = SME_BaseColorPostCoverage; break;
		case EMaterialShaderMapUsage::LightmassExportNormal:	OutType = SME_Normal; break;
		case EMaterialShaderMapUsage::LightmassExportOpacity:	OutType = SME_Transmittance; break;
		case EMaterialShaderMapUsage::LightmassExportEmissive:	OutType = SME_Emissive; break;
		default: return;
	}
	OutContext = IsOpaqueOrMaskedBlendMode(MaterialInterface) ? SMEC_Opaque : SMEC_Translucent;
	OutLegacyBlendMode = static_cast<uint8>(MaterialInterface.GetBlendMode());
}

void GenerateSubstrateMaterialCompilationOutputAndDefines(MIR::FModule& Module, Substrate::FSubstrateTranslatorData& SubstrateTranslatorData, const FMaterialModuleParams& Params)
{
	// Node previews display through the material-preview export, which makes the base pass output the emissive channel
	// the preview value flows through (see PreviewInput in the graph builder).
	ESubstrateMaterialExport ExportType = SME_MaterialPreview;
	ESubstrateMaterialExportContext ExportContext = SMEC_Opaque;
	uint8 ExportLegacyBlendMode = BLEND_Opaque;
	if (!Params.PreviewExpression)
	{
		GetSubstrateMaterialExport(Params.ShaderMapId ? Params.ShaderMapId->Usage : EMaterialShaderMapUsage::Default, *Params.MaterialInterface, ExportType, ExportContext, ExportLegacyBlendMode);
	}

	// Write substrate tree specific code.
	if (SubstrateTranslatorData.bSubstrateEnabled)
	{
		const bool bSubstrateFrontMaterialProvided = FMaterialModuleData::Get(Module).IsMaterialPropertyUsed(MP_FrontMaterial);
		const bool bValid = SubstrateTranslatorData.GenerateSubstrateTreeHLSLCode(bSubstrateFrontMaterialProvided);
		FMaterialModuleData::Get(Module).SubstrateData.TreeHLSL = SubstrateTranslatorData.SubstrateTreeHLSL;

		// TODO add that back
		// if (!bValid)
		// {
		// 	TranslationResult = EHLSLMaterialTranslatorResult::Failure;
		// 	return;
		// }
	}

	const bool bOpacityPropertyIsUsed = FMaterialModuleData::Get(Module).IsMaterialPropertyUsed(MP_Opacity);
	FString DescriptionStringCommentForDebug;
	Substrate::FSubstrateDefines OutSubstrateDefines;
	SubstrateTranslatorData.GenerateMaterialCompilationOutputAndDefines(
		bOpacityPropertyIsUsed,
		(int32)ExportType, (int32)ExportContext, (int32)ExportLegacyBlendMode,
		DescriptionStringCommentForDebug,
		&OutSubstrateDefines);

	if (SubstrateTranslatorData.bSubstrateEnabled)
	{
		FString HLSLSubstrateTypeString = TEXT("FSubstrateData");	// TODO we would need to abstract that away only when lowering the IR
		SubstrateTranslatorData.GeneratePixelMemberDeclarationHLSLCode(FMaterialModuleData::Get(Module).SubstrateData.PixelMembersDeclarationHLSL, HLSLSubstrateTypeString);
		SubstrateTranslatorData.GeneratePixelInputInitializerHLSLCode(FMaterialModuleData::Get(Module).SubstrateData.PixelInputInitializerValuesHLSL);
		SubstrateTranslatorData.GeneratePixelNormalInitializerHLSLCode(FMaterialModuleData::Get(Module).SubstrateData.PixelInputInitializerValuesHLSL);
	}

	// Copie Substrate defines
	// SUBSTRATE_TODO: have SubstrateTranslatorData and both translator use the same define format to just add to the existing array one
	for (auto& Define : OutSubstrateDefines)
	{
		FMaterialModuleData::Get(Module).IntegerEnvironmentDefines.Add(FName(*Define.Key), Define.Value);
	}
}

#endif // WITH_EDITOR
