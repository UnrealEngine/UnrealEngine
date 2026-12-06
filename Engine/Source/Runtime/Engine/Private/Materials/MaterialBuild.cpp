// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	MaterialBuild.cpp: Editor, graph, and cook implementation for UMaterial.
=============================================================================*/

#include "Materials/MaterialBuildData.h"

#include "Algo/Count.h"
#include "Algo/Sort.h"
#include "Algo/Transform.h"
#include "Async/SharedLock.h"
#include "Async/UniqueLock.h"
#include "BuildSettings.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "EditorFramework/ThumbnailInfo.h"
#include "Engine/Texture.h"
#include "HAL/FileManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "MaterialAsyncCacheTracker.h"
#include "MaterialCachedData.h"
#include "MaterialCompiler.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialAttributeDefinitionMap.h"
#include "Materials/MaterialBuildHost.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialEngineData.h"
#include "Materials/MaterialExpressionBreakMaterialAttributes.h"
#include "Materials/MaterialExpressionClearCoatNormalCustomOutput.h"
#include "Materials/MaterialExpressionCloudLayer.h"
#include "Materials/MaterialExpressionComment.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionCustomOutput.h"
#include "Materials/MaterialExpressionDynamicParameter.h"
#include "Materials/MaterialExpressionFeatureLevelSwitch.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionGetMaterialAttributes.h"
#include "Materials/MaterialExpressionMakeMaterialAttributes.h"
#include "Materials/MaterialExpressionMaterialAttributeLayers.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionNamedReroute.h"
#include "Materials/MaterialExpressionQualitySwitch.h"
#include "Materials/MaterialExpressionRuntimeVirtualTextureOutput.h"
#include "Materials/MaterialExpressionSetMaterialAttributes.h"
#include "Materials/MaterialExpressionShaderStageSwitch.h"
#include "Materials/MaterialExpressionShadingModel.h"
#include "Materials/MaterialExpressionShadingPathSwitch.h"
#include "Materials/MaterialExpressionSingleLayerWaterMaterialOutput.h"
#include "Materials/MaterialExpressionStaticSwitchParameter.h"
#include "Materials/MaterialExpressionSubstrate.h"
#include "Materials/MaterialExpressionTangentOutput.h"
#include "Materials/MaterialExpressionTextureBase.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialExpressionTextureSampleParameter.h"
#include "Materials/MaterialExpressionThinTranslucentMaterialOutput.h"
#include "Materials/MaterialExpressionTransform.h"
#include "Materials/MaterialExpressionUtils.h"
#include "Materials/MaterialExpressionVertexInterpolator.h"
#include "Materials/MaterialExpressionVolumetricAdvancedMaterialInput.h"
#include "Materials/MaterialExpressionVolumetricAdvancedMaterialOutput.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialHost.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterfaceEngineData.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialRenderProxy.h"
#include "Materials/MaterialSharedBuild.h"
#include "Materials/MaterialSharedPrivate.h"
#include "Materials/MaterialStaticSwitchBranchOverrideRegistry.h"
#include "Materials/MaterialUniformExpressions.h"
#include "Materials/MaterialUpdateContext.h"
#include "MaterialShaderType.h"
#include "MaterialShared.h"
#include "Misc/FeedbackContext.h"
#include "Misc/OutputDeviceArchiveWrapper.h"
#include "Misc/ScopedSlowTask.h"
#include "ODSC/ODSCManager.h"
#include "ProfilingDebugging/LoadTimeTracker.h"
#include "RenderingThread.h"
#include "RenderUtils.h"
#include "ShaderCodeLibrary.h"
#include "ShaderCompilerCore.h"
#include "String/ParseTokens.h"
#include "UObject/EditorObjectVersion.h"
#include "UObject/FortniteMainBranchObjectVersion.h"
#include "UObject/FortniteReleaseBranchCustomObjectVersion.h"
#include "UObject/LinkerLoad.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/ReleaseObjectVersion.h"
#include "UObject/UE5MainStreamObjectVersion.h"
#include "UObject/UE5ReleaseStreamObjectVersion.h"
#include "UObject/UObjectAnnotation.h"
#include "UObject/UObjectIterator.h"

#if WITH_EDITORONLY_DATA
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/MaterialInterfaceBuildData.h"
#endif

#if WITH_EDITOR
#include "Cooker/CookDependency.h"
#include "Cooker/CookEvents.h"
#include "EdGraph/EdGraphNode.h"
#include "Editor/IEditorEngineProvider.h"
#include "Editor/IEditorMaterialGraphProvider.h"
#include "Editor/IEditorMiscProvider.h"
#include "EditorSupportDelegates.h"
#include "Logging/MessageLog.h"
#include "Materials/MaterialEditorBridge.h"
#include "Materials/MaterialInterfaceCookData.h"
#include "Materials/Translation/MaterialTranslator.h"
#include "Misc/PackageAccessTracking.h"
#include "Misc/UObjectToken.h"
#include "ScopedTransaction.h"
#include "UObject/SavePackage.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialBuildData)

#define LOCTEXT_NAMESPACE "Material"

#if WITH_EDITOR
static bool GTextureStateInShaderMapHash = true;
static FAutoConsoleVariableRef CVarTextureStateInShaderMapHash(
	TEXT("r.Material.TextureStateInShaderMapHash"),
	GTextureStateInShaderMapHash,
	TEXT("When enabled, compile-relevant texture state contributes to material shadermap DDC keys.\n")
	TEXT("Modifying this invalidates all material shadermaps."),
	ECVF_ReadOnly);

static UMaterialFunction* GConvertFromDiffSpecMaterialFunction = nullptr;

static FUObjectAnnotationSparseBool GMaterialsThatNeedSamplerFixup;
static FUObjectAnnotationSparseBool GMaterialsThatNeedExpressionsFlipped;
static FUObjectAnnotationSparseBool GMaterialsThatNeedCoordinateCheck;
static FUObjectAnnotationSparseBool GMaterialsThatNeedCommentFix;
static FUObjectAnnotationSparseBool GMaterialsThatNeedDecalFix;
static FUObjectAnnotationSparseBool GMaterialsThatNeedFeatureLevelSM6Fix;
#endif // WITH_EDITOR

namespace MaterialBuildImpl
{
	// Filtered list of properties that we follow on mobile platforms.
	struct FMobileProperty
	{
		EMaterialProperty Property;
		EShaderFrequency Frequency;
	};
	static constexpr FMobileProperty GMobileRelevantMaterialProperties[] =
	{
		{ MP_WorldPositionOffset, SF_Vertex },
		{ MP_EmissiveColor, SF_Pixel },
		{ MP_BaseColor, SF_Pixel },
		{ MP_Normal, SF_Pixel },
		{ MP_OpacityMask, SF_Pixel },
	};
}

#if WITH_EDITORONLY_DATA
TConstArrayView<TObjectPtr<UMaterialExpression>> FMaterialBuildData::GetExpressions() const
{
	return GetOwner().GetEditorOnlyData()->ExpressionCollection.Expressions;
}

TArray<TObjectPtr<UMaterialExpression>> FMaterialBuildData::GetAllExpressions() const
{
	const UMaterial& Owner = GetOwner();
	TArray<TObjectPtr<UMaterialExpression>> Expressions;
	Expressions.Append(Owner.GetEditorOnlyData()->ExpressionCollection.Expressions);

	for (const FMaterialFunctionInfo& FunctionInfo : Owner.GetCachedExpressionData().FunctionInfos)
	{
		if (!FunctionInfo.Function)
		{
			continue;
		}

		Expressions.Append(FunctionInfo.Function->GetExpressions());
	}

	return Expressions;
}
#endif

#if WITH_EDITOR
TConstArrayView<TObjectPtr<UMaterialExpressionComment>> FMaterialBuildData::GetEditorComments() const
{
	return GetOwner().GetEditorOnlyData()->ExpressionCollection.EditorComments;
}

const FMaterialExpressionCollection& FMaterialBuildData::GetExpressionCollection() const
{
	return GetOwner().GetEditorOnlyData()->ExpressionCollection;
}

FMaterialExpressionCollection& FMaterialBuildData::GetExpressionCollection()
{
	return GetOwner().GetEditorOnlyData()->ExpressionCollection;
}

void FMaterialBuildData::AssignExpressionCollection(const FMaterialExpressionCollection& InCollection)
{
	GetOwner().GetEditorOnlyData()->ExpressionCollection = InCollection;
}

bool FMaterialBuildData::SetParameterValueEditorOnly(const FName& ParameterName, const FMaterialParameterMetadata& Meta)
{
	bool bResult = false;
	for (UMaterialExpression* Expression : GetExpressions())
	{
		if (Expression && Expression->SetParameterValue(ParameterName, Meta, EMaterialExpressionSetParameterValueFlags::SendPostEditChangeProperty))
		{
			bResult = true;
		}
		else if (UMaterialExpressionMaterialFunctionCall* FunctionCall = Cast<UMaterialExpressionMaterialFunctionCall>(Expression))
		{
			if (FunctionCall->MaterialFunction)
			{
				TArray<UMaterialFunctionInterface*> Functions;
				Functions.Add(FunctionCall->MaterialFunction);
				FunctionCall->MaterialFunction->GetDependentFunctions(Functions);

				for (UMaterialFunctionInterface* Function : Functions)
				{
					for (const TObjectPtr<UMaterialExpression>& FunctionExpression : Function->GetExpressions())
					{
						if (FunctionExpression && FunctionExpression->SetParameterValue(ParameterName, Meta, EMaterialExpressionSetParameterValueFlags::SendPostEditChangeProperty))
						{
							bResult = true;
						}
					}
				}
			}
		}
	}

	return bResult;
}

bool FMaterialBuildData::SetVectorParameterValueEditorOnly(FName ParameterName, FLinearColor InValue)
{
	FMaterialParameterMetadata Meta;
	Meta.Value = InValue;
	return SetParameterValueEditorOnly(ParameterName, Meta);
}

bool FMaterialBuildData::SetScalarParameterValueEditorOnly(FName ParameterName, float InValue)
{
	FMaterialParameterMetadata Meta;
	Meta.Value = InValue;
	return SetParameterValueEditorOnly(ParameterName, Meta);
}

bool FMaterialBuildData::SetTextureParameterValueEditorOnly(FName ParameterName, UTexture* InValue)
{
	FMaterialParameterMetadata Meta;
	Meta.Value = InValue;
	return SetParameterValueEditorOnly(ParameterName, Meta);
}

bool FMaterialBuildData::SetTextureCollectionParameterValueEditorOnly(FName ParameterName, UTextureCollection* InValue)
{
	FMaterialParameterMetadata Meta;
	Meta.Value = InValue;
	return SetParameterValueEditorOnly(ParameterName, Meta);
}

bool FMaterialBuildData::SetRuntimeVirtualTextureParameterValueEditorOnly(FName ParameterName, URuntimeVirtualTexture* InValue)
{
	FMaterialParameterMetadata Meta;
	Meta.Value = InValue;
	return SetParameterValueEditorOnly(ParameterName, Meta);
}

bool FMaterialBuildData::SetSparseVolumeTextureParameterValueEditorOnly(FName ParameterName, USparseVolumeTexture* InValue)
{
	FMaterialParameterMetadata Meta;
	Meta.Value = InValue;
	return SetParameterValueEditorOnly(ParameterName, Meta);
}

bool FMaterialBuildData::SetToonProfileParameterValueEditorOnly(FName ParameterName, UToonProfile* InValue)
{
	FMaterialParameterMetadata Meta;
	Meta.Value = InValue;
	return SetParameterValueEditorOnly(ParameterName, Meta);
}

bool FMaterialBuildData::SetFontParameterValueEditorOnly(FName ParameterName, UFont* InFontValue, int32 InFontPage)
{
	FMaterialParameterMetadata Meta;
	Meta.Value = FMaterialParameterValue(InFontValue, InFontPage);
	return SetParameterValueEditorOnly(ParameterName, Meta);
}

bool FMaterialBuildData::SetStaticSwitchParameterValueEditorOnly(FName ParameterName, bool InValue, FGuid InExpressionGuid)
{
	FMaterialParameterMetadata Meta;
	Meta.Value = InValue;
	Meta.ExpressionGuid = InExpressionGuid;
	return SetParameterValueEditorOnly(ParameterName, Meta);
}

static bool ContainsForceDynamicOverride(TConstArrayView<FMaterialStaticSwitchBranchOverride> Overrides, FName ParameterName, FName ShaderPlatformName)
{
	return Overrides.ContainsByPredicate(
		[ParameterName, ShaderPlatformName](const FMaterialStaticSwitchBranchOverride& Entry)
		{
			return Entry.Override == EMaterialStaticSwitchBranchOverride::ForceDynamic && Entry.AppliesTo(ParameterName, ShaderPlatformName);
		});
}

EMaterialStaticSwitchBranchOverride FMaterialBuildData::GetStaticSwitchBranchOverride(const UMaterialExpressionStaticBoolParameter* Expression, FName ShaderPlatform) const
{
	return Expression
		? UMaterialStaticSwitchBranchOverrideRegistry::GetOverride(GetOwner(), *Expression, ShaderPlatform)
		: EMaterialStaticSwitchBranchOverride::Inherit;
}

bool FMaterialBuildData::IsStaticSwitchForcedDynamic(FName ParameterName, EShaderPlatform ShaderPlatform) const
{
	const FName ShaderPlatformName = FDataDrivenShaderPlatformInfo::GetName(ShaderPlatform);
	bool bForcedDynamic = false;
	UMaterialStaticSwitchBranchOverrideRegistry::ReadOverrides(GetOwner(),
		[ParameterName, ShaderPlatformName, &bForcedDynamic](TConstArrayView<FMaterialStaticSwitchBranchOverride> Overrides)
		{
			bForcedDynamic = ContainsForceDynamicOverride(Overrides, ParameterName, ShaderPlatformName);
		});
	return bForcedDynamic;
}

void FMaterialBuildData::RemoveForcedDynamicStaticSwitches(FStaticParameterSet& InOutParameters, EShaderPlatform ShaderPlatform) const
{
	const FName ShaderPlatformName = FDataDrivenShaderPlatformInfo::GetName(ShaderPlatform);
	UMaterialStaticSwitchBranchOverrideRegistry::ReadOverrides(GetOwner(),
		[&InOutParameters, ShaderPlatformName](TConstArrayView<FMaterialStaticSwitchBranchOverride> Overrides)
		{
			if (Overrides.IsEmpty())
			{
				return;
			}
			InOutParameters.StaticSwitchParameters.RemoveAll(
				[Overrides, ShaderPlatformName](const FStaticSwitchParameter& Parameter)
				{
					return ContainsForceDynamicOverride(Overrides, Parameter.ParameterInfo.Name, ShaderPlatformName);
				});
		});
}

void UE::MaterialBuild::RestoreForcedDynamicStaticSwitches(FMaterialShaderMapId& InOutId, const FStaticParameterSet& UnfilteredParameters)
{
	// The id's switches are the unfiltered switches minus the forced-dynamic ones, so equal counts mean none was removed.
	if (InOutId.GetStaticSwitchParameters().Num() != UnfilteredParameters.StaticSwitchParameters.Num())
	{
		InOutId.UpdateFromParameterSet(UnfilteredParameters);
	}
}

bool FMaterialBuildData::SetStaticSwitchBranchOverride(UMaterialExpressionStaticBoolParameter* Expression, FName ShaderPlatform, EMaterialStaticSwitchBranchOverride Override)
{
	if (!Expression)
	{
		return false;
	}

	UMaterialStaticSwitchBranchOverrideRegistry* Registry = Override == EMaterialStaticSwitchBranchOverride::Inherit
		? UMaterialStaticSwitchBranchOverrideRegistry::Get()
		: UMaterialStaticSwitchBranchOverrideRegistry::GetOrCreate();
	return Registry && Registry->SetOverride(GetOwner(), *Expression, ShaderPlatform, Override);
}

bool FMaterialBuildData::SetStaticComponentMaskParameterValueEditorOnly(FName ParameterName, bool R, bool G, bool B, bool A, FGuid InExpressionGuid)
{
	FMaterialParameterMetadata Meta;
	Meta.Value = FMaterialParameterValue(R, G, B, A);
	Meta.ExpressionGuid = InExpressionGuid;
	return SetParameterValueEditorOnly(ParameterName, Meta);
}
#endif

#if WITH_EDITORONLY_DATA
void BuildExpressionParametersGuidsMapRecursive(TConstArrayView<TObjectPtr<UMaterialExpression>> InMaterialExpression, TMap<FGuid, TObjectPtr<UMaterialExpression>>& OutExpressionMap)
{
	const int32 NumExpressions = InMaterialExpression.Num();
	for (int32 ExpressionIndex = 0; ExpressionIndex < NumExpressions; ++ExpressionIndex)
	{
		UMaterialExpression* ExpressionPtr = InMaterialExpression[ExpressionIndex];

	#if WITH_EDITOR
		// The parameters an expression holds inside, e.g. those of a UMSL expression, map to the expression.
		TArray<TPair<FName, FMaterialParameterMetadata>> InnerParameters;
		if (ExpressionPtr)
		{
			ExpressionPtr->GetInnerParameters(InnerParameters);
		}
		for (const TPair<FName, FMaterialParameterMetadata>& InnerParameter : InnerParameters)
		{
			if (!OutExpressionMap.Contains(InnerParameter.Value.ExpressionGuid))
			{
				OutExpressionMap.Add(InnerParameter.Value.ExpressionGuid, TObjectPtr<UMaterialExpression>(ExpressionPtr));
			}
		}
#endif // WITH_EDITOR

		if (ExpressionPtr && ExpressionPtr->bIsParameterExpression)
		{
			const FGuid ExpressionGuid = ExpressionPtr->GetParameterExpressionId();
			if (!OutExpressionMap.Contains(ExpressionGuid))
			{
				OutExpressionMap.Add(ExpressionGuid, TObjectPtr<UMaterialExpression>(ExpressionPtr));
			}
		}
		else if (UMaterialFunctionInterface* MaterialFunction = UE::MaterialBuild::GetExpressionFunctionPointer(ExpressionPtr))
		{
			BuildExpressionParametersGuidsMapRecursive(MaterialFunction->GetExpressions(), OutExpressionMap);
		}
		else if (TOptional<UE::MaterialBuild::FLayersInterfaces> LayersInterfaces = UE::MaterialBuild::GetExpressionLayers(ExpressionPtr))
		{
			for (const UMaterialFunctionInterface* Layer : LayersInterfaces->Layers)
			{
				if (Layer)
				{
					BuildExpressionParametersGuidsMapRecursive(Layer->GetExpressions(), OutExpressionMap);
				}
			}

			for (const UMaterialFunctionInterface* Blend : LayersInterfaces->Blends)
			{
				if (Blend)
				{
					BuildExpressionParametersGuidsMapRecursive(Blend->GetExpressions(), OutExpressionMap);
				}
			}
		}
	}
}

void FMaterialBuildData::BuildExpressionParametersGuidsMap(TMap<FGuid, TObjectPtr<UMaterialExpression>>& OutExpressionMap)
{
	BuildExpressionParametersGuidsMapRecursive(GetExpressions(), OutExpressionMap);
}

#endif // WITH_EDITORONLY_DATA

#if WITH_EDITORONLY_DATA

UMaterialFunctionInterface* UE::MaterialBuild::GetExpressionFunctionPointer(const UMaterialExpression* Expression)
{
	const UMaterialExpressionMaterialFunctionCall* ExpressionFunctionCall = Cast<UMaterialExpressionMaterialFunctionCall>(Expression);
	if (ExpressionFunctionCall && ExpressionFunctionCall->MaterialFunction)
	{
		return ExpressionFunctionCall->MaterialFunction;
	}
	return nullptr;
}

TOptional<UE::MaterialBuild::FLayersInterfaces> UE::MaterialBuild::GetExpressionLayers(const UMaterialExpression* Expression)
{
	const UMaterialExpressionMaterialAttributeLayers* LayersExpression = Cast<UMaterialExpressionMaterialAttributeLayers>(Expression);
	if (LayersExpression)
	{
		FLayersInterfaces Interfaces;
		Interfaces.Layers = LayersExpression->GetLayers();
		Interfaces.Blends = LayersExpression->GetBlends();
		return Interfaces;
	}
	return {};
}

static bool ForEachExpressionInFunction(UMaterialFunctionInterface* MaterialFunction, TFunctionRef<bool(UMaterialExpression*)> Predicate)
{
	if (UMaterialFunctionInterface* ParameterFunction = MaterialFunction ? MaterialFunction->GetBaseFunctionInterface() : nullptr)
	{
		TArray<UMaterialFunctionInterface*> Functions;
		ParameterFunction->GetDependentFunctions(Functions);
		Functions.AddUnique(ParameterFunction);

		for (UMaterialFunctionInterface* Function : Functions)
		{
			for (UMaterialExpression* FunctionExpression : Function->GetExpressions())
			{
				if (!Predicate(FunctionExpression))
				{
					return false;
				}
			}
		}
	}
	return true;
}

bool FMaterialBuildData::ForEachExpressionInMaterialAndFunctions(TFunctionRef<bool(UMaterialExpression*)> Predicate) const
{
	for (UMaterialExpression* Expression : GetExpressions())
	{
		if (!Predicate(Expression))
		{
			return false;
		}

		if (UMaterialFunctionInterface* MaterialFunction = UE::MaterialBuild::GetExpressionFunctionPointer(Expression))
		{
			if (!ForEachExpressionInFunction(MaterialFunction, Predicate))
			{
				return false;
			}
		}
		else if (TOptional<UE::MaterialBuild::FLayersInterfaces> LayersInterfaces = UE::MaterialBuild::GetExpressionLayers(Expression))
		{
			for (UMaterialFunctionInterface* Layer : LayersInterfaces->Layers)
			{
				if (Layer && !ForEachExpressionInFunction(Layer, Predicate))
				{
					return false;
				}
			}

			for (UMaterialFunctionInterface* Blend : LayersInterfaces->Blends)
			{
				if (Blend && !ForEachExpressionInFunction(Blend, Predicate))
				{
					return false;
				}
			}
		}
	}
	return true;
}

static UMaterialExpression* FindExpressionByGUIDRecursiveInternal(const FGuid& InGUID, TConstArrayView<TObjectPtr<UMaterialExpression>> InMaterialExpression, const UClass* ExpectedClass)
{
	auto MatchesExpectedClass = [ExpectedClass](UMaterialExpression* Expression) -> UMaterialExpression*
	{
		return (!ExpectedClass || Expression->IsA(ExpectedClass)) ? Expression : nullptr;
	};

	for (int32 ExpressionIndex = 0; ExpressionIndex < InMaterialExpression.Num(); ExpressionIndex++)
	{
		UMaterialExpression* ExpressionPtr = InMaterialExpression[ExpressionIndex];

		if (ExpressionPtr && ExpressionPtr->GetParameterExpressionId() == InGUID)
		{
			check(ExpressionPtr->bIsParameterExpression);
			return MatchesExpectedClass(ExpressionPtr);
		}
#if WITH_EDITOR
		else if (ExpressionPtr && ExpressionPtr->GetInnerParameter(InGUID, nullptr, nullptr))
		{
			return MatchesExpectedClass(ExpressionPtr);
		}
#endif // WITH_EDITOR
		else if (UMaterialFunctionInterface* MaterialFunction = UE::MaterialBuild::GetExpressionFunctionPointer(ExpressionPtr))
		{
			if (UMaterialExpression* Expression = FindExpressionByGUIDRecursiveInternal(InGUID, MaterialFunction->GetExpressions(), ExpectedClass))
			{
				return Expression;
			}
		}
		else if (TOptional<UE::MaterialBuild::FLayersInterfaces> LayersInterfaces = UE::MaterialBuild::GetExpressionLayers(ExpressionPtr))
		{
			for (const auto* Layer : LayersInterfaces->Layers)
			{
				if (Layer)
				{
					if (UMaterialExpression* Expression = FindExpressionByGUIDRecursiveInternal(InGUID, Layer->GetExpressions(), ExpectedClass))
					{
						return Expression;
					}
				}
			}

			for (const auto* Blend : LayersInterfaces->Blends)
			{
				if (Blend)
				{
					if (UMaterialExpression* Expression = FindExpressionByGUIDRecursiveInternal(InGUID, Blend->GetExpressions(), ExpectedClass))
					{
						return Expression;
					}
				}
			}
		}
	}

	return nullptr;
}

UMaterialExpression* FMaterialBuildData::FindExpressionByGUIDInternal(const FGuid& InGUID, const UClass* ExpectedClass)
{
	return FindExpressionByGUIDRecursiveInternal(InGUID, GetExpressions(), ExpectedClass);
}

static void UpdateTransientExpressionData(UMaterial& Material)
{
	for (UMaterialExpression* Expression : Material.GetPartial<FMaterialBuildData>().GetExpressions())
	{
		if (UMaterialExpressionMaterialFunctionCall* FunctionCall = Cast<UMaterialExpressionMaterialFunctionCall>(Expression))
		{
			// Update the function call node, so it can relink inputs and outputs as needed
			// Update even if MaterialFunctionNode->MaterialFunction is NULL, because we need to remove the invalid inputs in that case
			FunctionCall->UpdateFromFunctionResource();
		}
	}
}

#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR

/**
 * Call on the game thread before replacing cached expression data a material already has. Render commands already enqueued, such as the
 * UpdateStaticMeshesForMaterials command of an FMaterialUpdateContext, evaluate uniform expressions and read the default textures of that
 * data through GetDefaultTextureAtIdx, so they must finish before the game thread frees it.
 */
static void WaitForRenderingThreadBeforeReplacingCachedExpressionData()
{
	if (GIsThreadedRendering && IsInGameThread())
	{
		// Uniform expressions can be updated async using FUniformExpressionCacheAsyncUpdater. The task that can outlive
		// the render command which launched it while an FUniformExpressionCacheAsyncUpdateScope is open, so wait for that as well.
		ENQUEUE_RENDER_COMMAND(WaitForUniformExpressionCacheAsyncUpdates)(
			[](FRHICommandListImmediate&)
			{
				FUniformExpressionCacheAsyncUpdateScope::WaitForTask();
			});
		FlushRenderingCommands();
	}
}

static FSubstrateMaterialInfo GetSubstrateMaterialInfo(UMaterialEditorOnlyData* EditorOnly)
{
	FSubstrateMaterialInfo Out;
	if (Substrate::IsSubstrateEnabled() && EditorOnly->FrontMaterial.IsConnected())
	{
		check(EditorOnly->FrontMaterial.Expression);
		if (EditorOnly->FrontMaterial.Expression->IsResultSubstrateMaterial(EditorOnly->FrontMaterial.OutputIndex, {}))
		{
			EditorOnly->FrontMaterial.Expression->GatherSubstrateMaterialInfo(Out, EditorOnly->FrontMaterial.OutputIndex);
		}
	}
	return Out;
}

static void UpdatePropertyConnectedMask(const FSubstrateMaterialInfo& InSubstrateMaterialInfo, FMaterialCachedExpressionData* Out)
{
	if (Substrate::IsSubstrateEnabled() && (InSubstrateMaterialInfo.IsValid() || InSubstrateMaterialInfo.HasShadingModelFromExpression()) && Out)
	{
		// Mask of all input collected by Substrate BSDF nodes
		static const uint64 ConnectionMask =
			  (1ull << MP_BaseColor)
			| (1ull << MP_Metallic)
			| (1ull << MP_Specular)
			| (1ull << MP_Roughness)
			| (1ull << MP_Anisotropy)
			| (1ull << MP_EmissiveColor)
			| (1ull << MP_Normal)
			| (1ull << MP_Tangent)
			| (1ull << MP_SubsurfaceColor)
			| (1ull << MP_CustomData0)
			| (1ull << MP_CustomData1)
			| (1ull << MP_Opacity)
			| (1ull << MP_ShadingModel)
			| (1ull << MP_DiffuseColor)
			| (1ull << MP_SpecularColor);

		// Override the cached expression data with collected connection from InSubstrateMaterialInfo, but preserve all other input (e.g., refraction)
		Out->PropertyConnectedMask &= ~ConnectionMask;
		Out->PropertyConnectedMask |= InSubstrateMaterialInfo.GetPropertyConnected();
	}
}

#endif // WITH_EDITOR

#if WITH_EDITOR
void FMaterialBuildData::GetShaderTags(TArray<FName>& OutShaderTags) const
{
	const UMaterial& Owner = GetOwner();
	if (!Owner.CachedExpressionData || !Owner.CachedExpressionData->EditorOnlyData)
	{
		return;
	}

	OutShaderTags.Append(Owner.CachedExpressionData->EditorOnlyData->ShaderTags);
}

EMaterialTranslateValidationFlags FMaterialBuildData::GetMaterialTranslateValidationFlags() const
{
	const UMaterial& Owner = GetOwner();
	EMaterialTranslateValidationFlags Flags = EMaterialTranslateValidationFlags::None;
	if (!Owner.bRelaxRuntimeVirtualTextureRestrictions && !Owner.bRelaxRuntimeVirtualTextureRestrictionsForOldContent)
	{
		Flags |= EMaterialTranslateValidationFlags::Strict_RuntimeVirtualTexture;
	}
	return Flags;
}
#endif

#if WITH_EDITOR
bool FMaterialBuildData::NeedsRecompileForTextureEdit(UTexture const* InTexture) const
{
	const UMaterial& Owner = GetOwner();
	// A real hash that happens to equal MAX_uint64 is treated as unset, which only costs a redundant recompile
	const bool bCompareHash = GTextureStateInShaderMapHash && Owner.CachedForceRecompileTextureIdsHash != MAX_uint64;

	// Single walk that both finds InTexture and accumulates the same hash as GetForceRecompileTextureIdsHash
	bool bReferencesTexture = false;
	uint64 ForceRecompileTexturesHash = 0;
	TArray<UTexture*> ExpressionForceRecompileTextures;
	const TArray<TObjectPtr<UMaterialExpression>> Expressions = GetAllExpressions();
	for (const UMaterialExpression* MaterialExpression : Expressions)
	{
		if (!MaterialExpression)
		{
			continue;
		}

		if (!bReferencesTexture)
		{
			ExpressionForceRecompileTextures.Reset();
			MaterialExpression->GetTexturesForceMaterialRecompile(ExpressionForceRecompileTextures);
			bReferencesTexture = ExpressionForceRecompileTextures.Contains(InTexture);
			if (bReferencesTexture && !bCompareHash)
			{
				return true;
			}
		}

		if (bCompareHash)
		{
			ForceRecompileTexturesHash += MaterialExpression->GetTexturesForceMaterialRecompileHash();
		}
	}

	return bReferencesTexture && ForceRecompileTexturesHash != Owner.CachedForceRecompileTextureIdsHash;
}

void FMaterialBuildData::UpdateMaterialShaderCacheAndTextureReferences()
{
	UMaterial& Owner = GetOwner();
	//Cancel any current compilation jobs that are in flight for this material.
	Owner.CancelOutstandingCompilation();

	//Force a recompute of the DDC key
	Owner.CacheResourceShadersForRendering(true);
	
	// Ensure that the ReferencedTextureGuids array is up to date.
	if (GIsEditor)
	{
		Owner.UpdateLightmassTextureTracking();
	}

	// Ensure that any components with static elements using this material have their render state recreated
	// so changes are propagated to them. The preview material is only applied to the preview mesh component,
	// and that reregister is handled by the material editor.
	if (!Owner.bIsPreviewMaterial && !Owner.bIsFunctionPreviewMaterial && !Owner.bIsMaterialEditorStatsMaterial)
	{
		UE::Materials::GetMaterialHost().RecreateAllRenderStates();
	}
	// needed for UMaterial as it doesn't have the InitResources() override where this is called
	Owner.PropagateDataToMaterialProxy();
}

#endif //WITH_EDITOR

#if WITH_EDITORONLY_DATA
const FParameterGroupData* FMaterialBuildData::GetSortingGroup(const FString& InGroupName)
{
#if WITH_EDITOR
	UMaterialEditorOnlyData* LocalData = GetOwner().GetEditorOnlyData();
	if (LocalData)
	{
		return LocalData->ParameterGroupData.FindByKey(InGroupName);
	}
#endif
	return nullptr;
}
#endif // WITH_EDITORONLY_DATA

static void AddSurfaceSubstrateShadingModelFromMaterialShadingModels(FSubstrateMaterialInfo& OutInfo, const FMaterialShadingModelField& InShadingModels)
{
	if (InShadingModels.HasShadingModel(MSM_Unlit))				{ OutInfo.AddShadingModel(ESubstrateShadingModel::SSM_Unlit); }
	if (InShadingModels.HasShadingModel(MSM_DefaultLit))		{ OutInfo.AddShadingModel(ESubstrateShadingModel::SSM_DefaultLit); }
	if (InShadingModels.HasShadingModel(MSM_Subsurface))		{ OutInfo.AddShadingModel(ESubstrateShadingModel::SSM_SubsurfaceWrap); }
	if (InShadingModels.HasShadingModel(MSM_PreintegratedSkin))	{ OutInfo.AddShadingModel(ESubstrateShadingModel::SSM_SubsurfaceMFP); }
	if (InShadingModels.HasShadingModel(MSM_ClearCoat))			{ OutInfo.AddShadingModel(ESubstrateShadingModel::SSM_ClearCoat); }
	if (InShadingModels.HasShadingModel(MSM_SubsurfaceProfile))	{ OutInfo.AddShadingModel(ESubstrateShadingModel::SSM_SubsurfaceProfile); }
	if (InShadingModels.HasShadingModel(MSM_TwoSidedFoliage))	{ OutInfo.AddShadingModel(ESubstrateShadingModel::SSM_SubsurfaceThinTwoSided); }
	if (InShadingModels.HasShadingModel(MSM_Hair))				{ OutInfo.AddShadingModel(ESubstrateShadingModel::SSM_Hair); }
	if (InShadingModels.HasShadingModel(MSM_Cloth))				{ OutInfo.AddShadingModel(ESubstrateShadingModel::SSM_Cloth); }
	if (InShadingModels.HasShadingModel(MSM_Eye))				{ OutInfo.AddShadingModel(ESubstrateShadingModel::SSM_Eye); }
	if (InShadingModels.HasShadingModel(MSM_SingleLayerWater))	{ OutInfo.AddShadingModel(ESubstrateShadingModel::SSM_SingleLayerWater); }
	if (InShadingModels.HasShadingModel(MSM_ThinTranslucent))	{ OutInfo.AddShadingModel(ESubstrateShadingModel::SSM_ThinTranslucent); }
}

static void AddSurfaceSubstrateShadingModelFromMaterialShadingModel(FSubstrateMaterialInfo& OutInfo, const EMaterialShadingModel& InShadingModel)
{
	if (InShadingModel < MSM_NUM)
	{
		FMaterialShadingModelField ShadingModel;
		ShadingModel.AddShadingModel(InShadingModel);
		AddSurfaceSubstrateShadingModelFromMaterialShadingModels(OutInfo, ShadingModel);
	}
}

#define SUBSTRATE_MOVE_CONNECTION 0
#define SUBSTRATE_COPY_CONNECTION 1

// Current conversion version - This means that the material has run ConvertMaterialToSubstrateMaterial() once, 
// and its data has been converted.
static int32 GetSubstrateConversionVersion()	{ return  1; }
// Default version - This means that:
//  * The material has run ConvertMaterialToSubstrateMaterial() once, but no conversion was needed 
//  * Or that the material has been updated/touched since its conversion (e.g., manual edit)
// In both case, there is no longer needs to rerun ConvertMaterialToSubstrateMaterial()
static int32 GetSubstrateNoConversionVersion()	{ return  0; }
// Invalid version - This means that the material has never run ConvertMaterialToSubstrateMaterial()
static int32 GetSubstrateInvalidVersion()		{ return -1; }
// Substrate version
// 0: Glint conversion
static int32 GetSubstrateVersion()				{ return 0; }

#if WITH_EDITOR


bool FMaterialBuildData::UserRequestsConvertMaterialToSubstrateMaterial()
{
	UMaterial& Owner = GetOwner();
	bool bUpdated = false;
	UMaterialEditorOnlyData* EditorOnly = Owner.GetEditorOnlyData();
	if (Substrate::IsSubstrateEnabled() && EditorOnly && !EditorOnly->FrontMaterial.IsConnected())
	{
		const FScopedTransaction Transaction(LOCTEXT("SubstrateConversion", "Substrate Conversion"));

		GetTransientPackage()->Modify();
		EditorOnly->Modify();
		GEditorMaterialGraphProvider->ModifyMaterialGraph(&Owner);
		Owner.Modify(true);

		bUpdated = Owner.ConvertMaterialToSubstrateMaterial(true /*bAllowEmptyMaterialUpdate*/, true /*bRequestedByUser*/);
		if (bUpdated)
		{
			GEditorMaterialGraphProvider->RebuildMaterialGraph(&Owner);

			GetTransientPackage()->MarkPackageDirty();
			EditorOnly->MarkPackageDirty();
			GEditorMaterialGraphProvider->MarkMaterialGraphPackageDirty(&Owner);
			Owner.MarkPackageDirty();

			Owner.UpdateCachedExpressionData();

			Owner.PropagateDataToMaterialProxy();

			Owner.PostEditChange();

			Owner.ForceRecompileForRendering();
		}
	}
	return bUpdated;
}

static void ConvertSlabExpressionMaterialSubSurfaceType(TConstArrayView<TObjectPtr<UMaterialExpression>> InExpressions, EBlendMode InBlendMode, bool bInIsThinSurface)
{
	for (UMaterialExpression* Expression : InExpressions)
	{
		if (UMaterialExpressionSubstrateSlabBSDF* SlabExpression = Cast<UMaterialExpressionSubstrateSlabBSDF>(Expression))
		{
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			if (!IsOpaqueBlendMode(InBlendMode))
			{
				SlabExpression->SubSurfaceType = EMaterialSubSurfaceType::MSS_SimpleVolume;
			}
			else if (SlabExpression->bUseSSSDiffusion)
			{
				SlabExpression->SubSurfaceType = EMaterialSubSurfaceType::MSS_Diffusion;
			}
			else if (bInIsThinSurface)
			{
				SlabExpression->SubSurfaceType = EMaterialSubSurfaceType::MSS_TwoSidedWrap;
			}
			else
			{
				SlabExpression->SubSurfaceType = EMaterialSubSurfaceType::MSS_Wrap;
			}
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
		}
		else if (UMaterialExpressionMaterialFunctionCall* FunctionCall = Cast<UMaterialExpressionMaterialFunctionCall>(Expression))
		{
			if (FunctionCall->MaterialFunction)
			{
				ConvertSlabExpressionMaterialSubSurfaceType(FunctionCall->MaterialFunction->GetExpressions(), InBlendMode, bInIsThinSurface);
			}
		}
	}
}

static void ConvertSlabExpressionGlintDensity(UMaterial* InMaterial)
{
	// Convert existing Substrate material with glint. 
	// The FrontMaterial is expected to be connected. We rely on the Substrate version to make different 
	// between material already converted and not (in addition to the global object version which now insure all new material will have the 
	// correct glint density parameterization)
	UMaterialEditorOnlyData* EditorOnly = InMaterial->GetEditorOnlyData();
	if (EditorOnly && EditorOnly->SubstrateVersion < 0 && EditorOnly->FrontMaterial.IsConnected())
	{
		TArray<UMaterialExpressionSubstrateSlabBSDF*> SlabExpressions;
		InMaterial->GetPartial<FMaterialBuildData>().GetAllExpressionsInMaterialAndFunctionsOfType<UMaterialExpressionSubstrateSlabBSDF>(SlabExpressions);
		for (UMaterialExpressionSubstrateSlabBSDF* SlabExpression : SlabExpressions)
		{
			if (SlabExpression->GlintValue.IsConnected())
			{
				// Gather custom output for thin translucency
				// Empty material: Create by default a slab node
				UMaterialFunction* ConversionMF = LoadObject<UMaterialFunction>(nullptr, TEXT("/Engine/Functions/Substrate/SMF_GlintConversion.SMF_GlintConversion"));
				if (ConversionMF)
				{
					ConversionMF->UpdateFromFunctionResource();
					ConversionMF->PostEditChange();
					ConversionMF->ConditionalPostLoad();

					UMaterialExpressionMaterialFunctionCall* MFCallNode = NewObject<UMaterialExpressionMaterialFunctionCall>(InMaterial);
					if (MFCallNode->SetMaterialFunction(ConversionMF))
					{
						// This is needed for input/output expressions to be set correctly, otherwise compilation will fail.
						EditorOnly->ExpressionCollection.AddExpression(MFCallNode);
						MFCallNode->MaterialExpressionEditorX = SlabExpression->MaterialExpressionEditorX - 200;
						MFCallNode->MaterialExpressionEditorY = SlabExpression->MaterialExpressionEditorY + 500;

						// Connect GlintValue graph to the MF input
						if (SlabExpression->GlintValue.IsConnected())
						{
							MFCallNode->GetInput(0/*Density*/)->Connect(SlabExpression->GlintValue.OutputIndex, SlabExpression->GlintValue.Expression);
							SlabExpression->GlintValue.Expression = nullptr;
						}

						// Connect the MF output to the GlintValue input
						SlabExpression->GlintValue.Connect(0, MFCallNode);

						MFCallNode->UpdateFromFunctionResource();
						MFCallNode->PostEditChange();
						MFCallNode->ConditionalPostLoad();
					}
				}
			}
		}

		// Update substrate version
		// Even if no glint conversion was done, we save the new Substrate's version (from -1 to 0)
		EditorOnly->SubstrateVersion = GetSubstrateVersion();
	}
}
#endif // WITH_EDITOR

template<typename InputType>
static void MoveExpressionInput(InputType& Src, InputType& OutDst)
{
	if (Src.IsConnected() || Src.IsConstant())
	{
		OutDst = MoveTemp(Src);
	}
}

#if WITH_EDITOR
// Expressions whose class can't be found load as null and get silently removed, so report them.
void UE::MaterialInterface::Private::LogDroppedMaterialExpressions(const UObject* Owner, int32 NumDropped)
{
	// The linker only warns about missing classes for public exports, so recover the class names from its export map.
	TArray<FString> ClassNames;
	if (const FLinkerLoad* Linker = Owner->GetLinker())
	{
		for (const FObjectExport& Export : Linker->ExportMap)
		{
			// bExportLoadFailed also covers other failures (outer, template, ...), so require an unresolved class import.
			const bool bClassMissing = Export.ClassIndex.IsImport() && !Linker->Imp(Export.ClassIndex).XObject;
			if (Export.bExportLoadFailed && bClassMissing && Export.OuterIndex.IsExport() && Linker->Exp(Export.OuterIndex).Object == Owner)
			{
				ClassNames.AddUnique(Linker->GetClassName(Export.ThisIndex).ToString());
			}
		}
	}

	UE_LOGF(LogMaterial, Warning, "%ls dropped %d expression(s) on load because their class could not be found%ls. "
		"Any connections through them are lost and the material may fail to compile. Recreate the missing nodes and resave the asset.",
		*Owner->GetFullName(), NumDropped,
		ClassNames.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" (%s)"), *FString::Join(ClassNames, TEXT(", "))));
}
#endif // WITH_EDITOR

#if WITH_EDITOR
static bool IsMaterialAlreadyConvertedToSubstrate(const UMaterial* InMaterial, const UMaterialEditorOnlyData* InEditorOnly)
{
	return
		InEditorOnly->FrontMaterial.IsConnected() ||
		InMaterial->GetPartial<FMaterialBuildData>().HasAnyExpressionsInMaterialAndFunctionsOfType<UMaterialExpressionSubstrateBSDF>();
}

static bool ShouldAllowSubstrateReset(const UMaterialEditorOnlyData* EditorOnly)
{
	// We do reset the conversion to as "has been run" when Substrate is authored using the root node instead of FrontMaterial.
	return !Substrate::IsHiddenMaterialAssetConversionEnabled() || (EditorOnly && EditorOnly->FrontMaterial.IsConnected());
}

// The type of the parameter named Name of Expression: its own, or one it holds inside (see UMaterialExpression::GetInnerParameters).
static EMaterialParameterType GetExpressionParameterType(const UMaterialExpression& Expression, FName Name)
{
	if (Expression.HasAParameterName())
	{
		return Expression.GetParameterType();
	}
	TArray<TPair<FName, FMaterialParameterMetadata>> InnerParameters;
	Expression.GetInnerParameters(InnerParameters);
	const TPair<FName, FMaterialParameterMetadata>* InnerParameter = InnerParameters.FindByPredicate([Name](const TPair<FName, FMaterialParameterMetadata>& Candidate) { return Candidate.Key == Name; });
	return InnerParameter ? InnerParameter->Value.Value.Type : EMaterialParameterType::None;
}

static bool GetExpressionParameterName(const UMaterialExpression* Expression, FName& OutName)
{
	bool bRet = false;
	if (Expression->HasAParameterName())
	{
		OutName = Expression->GetParameterName();
		bRet = true;
	}
	return bRet;
}

bool FMaterialBuildData::AddExpressionParameter(UMaterialExpression* Expression)
{
	if (!Expression)
	{
		return false;
	}

	if (Expression->HasAParameterName())
	{
		EditorParameters.FindOrAdd(Expression->GetParameterName()).Add(Expression);
		return true;
	}

	// The expression is listed under each parameter it holds inside, e.g. those of a UMSL expression.
	TArray<TPair<FName, FMaterialParameterMetadata>> InnerParameters;
	Expression->GetInnerParameters(InnerParameters);
	for (const TPair<FName, FMaterialParameterMetadata>& InnerParameter : InnerParameters)
	{
		EditorParameters.FindOrAdd(InnerParameter.Key).AddUnique(Expression);
	}
	return !InnerParameters.IsEmpty();
}

bool FMaterialBuildData::RemoveExpressionParameter(UMaterialExpression* Expression)
{
	if (Expression && Expression->HasAParameterName())
	{
		const FName ParameterName = Expression->GetParameterName();
		TArray<UMaterialExpression*>* ExpressionList = EditorParameters.Find(ParameterName);
		if (ExpressionList)
		{
			return ExpressionList->Remove(Expression) > 0;
		}
		return false;
	}

	// Listed under the parameters it held inside, which may have been renamed since.
	bool bRemoved = false;
	for (TPair<FName, TArray<UMaterialExpression*>>& ExpressionList : EditorParameters)
	{
		bRemoved |= ExpressionList.Value.Remove(Expression) > 0;
	}
	return bRemoved;
}

bool UE::MaterialBuild::IsParameter(const UMaterialExpression* Expression)
{
	return Expression->HasAParameterName();
}

bool UE::MaterialBuild::IsDynamicParameter(const UMaterialExpression* Expression)
{
	if (Expression->IsA(UMaterialExpressionDynamicParameter::StaticClass()))
	{
		return true;
	}

	return false;
}

void FMaterialBuildData::BuildEditorParameterList()
{
	EditorParameters.Empty();
	for (UMaterialExpression* Expression : GetExpressions())
	{
		AddExpressionParameter(Expression);
	}
}

bool FMaterialBuildData::HasDuplicateParameters(const UMaterialExpression* Expression)
{
	FName ExpressionName;
	if (GetExpressionParameterName(Expression, ExpressionName))
	{
		const TArray<UMaterialExpression*>* ExpressionList = EditorParameters.Find(ExpressionName);
		if (ExpressionList)
		{
			const EMaterialParameterType ParameterType = Expression->GetParameterType();
			for (UMaterialExpression* CurNode : *ExpressionList)
			{
				if (CurNode != Expression && GetExpressionParameterType(*CurNode, ExpressionName) == ParameterType)
				{
					return true;
				}
			}
		}
	}

	return false;
}

bool FMaterialBuildData::HasDuplicateDynamicParameters(const UMaterialExpression* InExpression)
{
	const UMaterialExpressionDynamicParameter* DynParam = Cast<UMaterialExpressionDynamicParameter>(InExpression);
	if (DynParam)
	{
		for (UMaterialExpression* Expression : GetExpressions())
		{
			UMaterialExpressionDynamicParameter* CheckDynParam = Cast<UMaterialExpressionDynamicParameter>(Expression);
			if (CheckDynParam != InExpression)
			{
				return true;
			}
		}
	}
	return false;
}

void FMaterialBuildData::UpdateExpressionDynamicParameters(const UMaterialExpression* InExpression)
{
	const UMaterialExpressionDynamicParameter* DynParam = Cast<UMaterialExpressionDynamicParameter>(InExpression);
	if (DynParam)
	{
		for (UMaterialExpression* Expression : GetExpressions())
		{
			UMaterialExpressionDynamicParameter* CheckParam = Cast<UMaterialExpressionDynamicParameter>(Expression);
			if (CheckParam && CheckParam->CopyDynamicParameterProperties(DynParam))
			{
				CheckParam->GraphNode->ReconstructNode();
			}
		}
	}
}

void FMaterialBuildData::PropagateExpressionParameterChanges(const UMaterialExpression* Parameter)
{
	FMaterialParameterMetadata Meta;
	if (Parameter->GetParameterValue(Meta))
	{
		PropagateExpressionParameterChanges(Parameter->GetParameterName(), Meta);
	}
}

void FMaterialBuildData::PropagateExpressionParameterChanges(const FName& ParameterName, const FMaterialParameterMetadata& Meta)
{
	TArray<UMaterialExpression*>* ExpressionList = EditorParameters.Find(ParameterName);
	if (ExpressionList && ExpressionList->Num() > 1)
	{
		for (UMaterialExpression* Expression : *ExpressionList)
		{
			const EMaterialExpressionSetParameterValueFlags Flags = EMaterialExpressionSetParameterValueFlags::NoUpdateExpressionGuid | EMaterialExpressionSetParameterValueFlags::AssignGroupAndSortPriority;
			if (Expression->SetParameterValue(ParameterName, Meta, Flags) && Expression->HasAParameterName())
			{
				// The comment of an expression holding several parameters, e.g. a UMSL expression, isn't the description of one.
				Expression->Modify();
				Expression->Desc = Meta.Description;

				// An expression of an asset no editor shows, e.g. one a script edits, has no node.
				if (Expression->GraphNode)
				{
					Expression->GraphNode->OnUpdateCommentText(Meta.Description);
				}
			}
		}
	}
}

void FMaterialBuildData::UpdateExpressionParameterName(UMaterialExpression* Expression)
{
	for (TMap<FName, TArray<UMaterialExpression*>>::TIterator Iter(EditorParameters); Iter; ++Iter)
	{
		if (Iter.Value().Remove(Expression) > 0)
		{
			if (Iter.Value().Num() == 0)
			{
				EditorParameters.Remove(Iter.Key());
			}

			AddExpressionParameter(Expression);
			break;
		}
	}
}


void FMaterialBuildData::RebuildShadingModelField()
{
	UMaterial& Owner = GetOwner();
	Owner.ShadingModels.ClearShadingModels();
	UMaterialEditorOnlyData* EditorOnly = Owner.GetEditorOnlyData();

	if (Substrate::IsSubstrateEnabled() && EditorOnly->FrontMaterial.IsConnected())
	{
		FSubstrateMaterialInfo SubstrateMaterialInfo = GetSubstrateMaterialInfo(EditorOnly);
		UpdatePropertyConnectedMask(SubstrateMaterialInfo, Owner.CachedExpressionData.Get());

#if WITH_EDITOR
		extern bool IsPreviewUnlitMaterial(const UMaterial * InMaterial);
		const bool bIsMaterialFunctionPreview = IsPreviewUnlitMaterial(&Owner);
#else
		const bool bIsMaterialFunctionPreview = false;
#endif

		if (SubstrateMaterialInfo.IsValid() && SubstrateMaterialInfo.GetSubstrateTreeOutOfStackDepthOccurred())
		{
			SubstrateMaterialInfo.AddShadingModel(SSM_Unlit);
			Owner.MaterialDomain = EMaterialDomain::MD_Surface;
			Owner.ShadingModel = MSM_Unlit;
			Owner.ShadingModels.AddShadingModel(MSM_Unlit);
			Owner.CancelOutstandingCompilation();
			UE_LOGF(LogMaterial, Error, "%ls: Substrate - Cyclic graph detected when we only support acyclic graph.", *Owner.GetName());
			return;
		}

		bool bSanitizeMaterial = false;
		if (!SubstrateMaterialInfo.IsValid() && !SubstrateMaterialInfo.HasShadingModelFromExpression() )
		{
			bSanitizeMaterial = true;
			UE_LOGF(LogMaterial, Error, "%ls: Material information is invalid.", *Owner.GetName());
		}

		if (SubstrateMaterialInfo.HasShadingModel(SSM_Decal))
		{
			// Keep the decals information and remove the shading from expression part 
			// since we are going to bake down the material to a single slab using parameter blending.
			SubstrateMaterialInfo.SetShadingModelFromExpression(false);
		}

		if (SubstrateMaterialInfo.CountShadingModels() > 1)
		{
			if (SubstrateMaterialInfo.HasShadingModelFromExpression())
			{
				if (Owner.BlendMode == EBlendMode::BLEND_Opaque || Owner.BlendMode == EBlendMode::BLEND_Masked)
				{
					// Nothing
				}
				else
				{
					// For transparent, we will fall back to use DefaultLit with simple volumetric
					bSanitizeMaterial = true;
				}
			}
			else if (SubstrateMaterialInfo.CountShadingModels() == 2 && SubstrateMaterialInfo.HasShadingModel(ESubstrateShadingModel::SSM_DefaultLit) && SubstrateMaterialInfo.HasShadingModel(ESubstrateShadingModel::SSM_SubsurfaceMFP))
			{
				if (Owner.BlendMode == EBlendMode::BLEND_Opaque || Owner.BlendMode == EBlendMode::BLEND_Masked)
				{
					SubstrateMaterialInfo.SetSingleShadingModel(SSM_SubsurfaceMFP);	// We only consider SSS subsurface post process for opaque materials.
				}
				else
				{
					bSanitizeMaterial = true;										// For transparent, we will fall back to use DefaultLit with simple volumetric
				}
			}
			else if (SubstrateMaterialInfo.CountShadingModels() == 2 && SubstrateMaterialInfo.HasShadingModel(ESubstrateShadingModel::SSM_DefaultLit) && SubstrateMaterialInfo.HasShadingModel(ESubstrateShadingModel::SSM_SubsurfaceProfile))
			{
				if (Owner.BlendMode == EBlendMode::BLEND_Opaque || Owner.BlendMode == EBlendMode::BLEND_Masked)
				{
					SubstrateMaterialInfo.SetSingleShadingModel(SSM_SubsurfaceProfile);// We only consider SSS subsurface post process for opaque materials.
				}
				else
				{
					bSanitizeMaterial = true;										// For transparent, we will fall back to use DefaultLit with simple volumetric
				}
			}
			else if (SubstrateMaterialInfo.CountShadingModels() > 1 && SubstrateMaterialInfo.HasShadingModel(ESubstrateShadingModel::SSM_SubsurfaceMFP))
			{
				// When we gather the worst case slab material, we can hit multiple shading models when gathering from multiple BSDF possibilities of switch nodes.
				// We do not want to sanitize the material in this case, but only keep the worst case: subsurface with all potential features on a slab.
				if (Owner.BlendMode == EBlendMode::BLEND_Opaque || Owner.BlendMode == EBlendMode::BLEND_Masked)
				{
					// We only consider SSS subsurface post process for opaque materials. This can also be triggered by switch node accumulating multiple slab node.
					// We still keep all the other material info to consider the worst case when encountering multiple shading models. And we also keep around the encountered subsurface profiles.
					SubstrateMaterialInfo.SetSingleShadingModel(SSM_SubsurfaceMFP);
				}
				else
				{
					// For transparent, we will fall back to use DefaultLit worst case with simple volumetric.
					bSanitizeMaterial = true;
				}
			}
			else if (SubstrateMaterialInfo.CountShadingModels() > 1 && SubstrateMaterialInfo.HasShadingModel(ESubstrateShadingModel::SSM_SubsurfaceProfile))
			{
				// When we gather the worst case slab material, we can hit multiple shading models when gathering from multiple BSDF possibilities of switch nodes.
				// We do not want to sanitize the material in this case, but only keep the worst case: subsurface with all potential features on a slab.
				if (Owner.BlendMode == EBlendMode::BLEND_Opaque || Owner.BlendMode == EBlendMode::BLEND_Masked)
				{
					// We only consider SSS subsurface post process for opaque materials. This can also be triggered by switch node accumulating multiple slab node.
					// We still keep all the other material info to consider the worst case when encountering multiple shading models. And we also keep around the encountered subsurface profiles.
					SubstrateMaterialInfo.SetSingleShadingModel(SSM_SubsurfaceProfile);
				}
				else
				{
					// For transparent, we will fall back to use DefaultLit worst case with simple volumetric.
					bSanitizeMaterial = true;
				}
			}
			else if (SubstrateMaterialInfo.CountShadingModels() == 2 && SubstrateMaterialInfo.HasShadingModel(ESubstrateShadingModel::SSM_Decal))
			{
				// If material has SSM_Decal it has to have 'decal' domain and DefaultLit shading model
				if (Owner.MaterialDomain != MD_DeferredDecal || !SubstrateMaterialInfo.HasShadingModel(SSM_DefaultLit))
				{
					bSanitizeMaterial = true;
				}

				// If blend mode is not one of the translucent blend modes, force sanitization
				if (!(IsTranslucentOnlyBlendMode(Owner.BlendMode) || Owner.BlendMode == BLEND_AlphaComposite || IsModulateBlendMode(Owner.BlendMode)))
				{
					bSanitizeMaterial = true;
				}
			}
			else if (SubstrateMaterialInfo.CountShadingModels() > 1 && Owner.MaterialDomain == MD_Surface)
			{
				// Some BSDF such as Eye relies on the subsurface post process to recover its diffuse albedo (see AdjustBaseColorAndSpecularColorForSubsurfaceProfileLighting).
				// That post process is only scheduled when a subsurface shading model is present in the view (see GetUseSubsurfaceProfileShadingModelMask), so we must keep MSM_Eye in the shading model field for the pass to be triggered.
				// This happens for instance when a Substrate Select node can output either a Toon or an Eye BSDF per pixel, we keep the shading model that matters.
				auto AppendScreenSpaceSubsurfaceScatteringModels = [&Owner, &SubstrateMaterialInfo]()
				{
					if (Owner.BlendMode == EBlendMode::BLEND_Opaque || Owner.BlendMode == EBlendMode::BLEND_Masked) // SSSSS only is applied in this case.
					{
						if (SubstrateMaterialInfo.HasShadingModel(SSM_SubsurfaceProfile))
						{
							Owner.ShadingModels.AddShadingModel(MSM_SubsurfaceProfile);
						}
						if (SubstrateMaterialInfo.HasShadingModel(SSM_Eye))
						{
							Owner.ShadingModels.AddShadingModel(MSM_Eye);
						}
					}
				};

				if (SubstrateMaterialInfo.HasShadingModel(SSM_Toon))
				{
					// Using default lit here would be fine but on mobile we need to know if a specific substrate material is used together in order to know when Toon shading pixels can be present and needs to be rendered.
					// We also append the MSM_DefaultLit model in case this is used with a Substrate Select node. SUBSTRATE_TODO: make that more general?
					// So Toon shading uses Strata on top of existing model that can be accounted for on mobile using the r.Mobile.ShadingModelsMask. 
					Owner.ShadingModel = MSM_Strata;
					Owner.ShadingModels.AddShadingModel(MSM_Strata);
					Owner.ShadingModels.AddShadingModel(MSM_DefaultLit);
					// Do not sanitize, we want to keep what is in the info such as all the profiles.

					AppendScreenSpaceSubsurfaceScatteringModels();
				}
				else if (Owner.BlendMode == EBlendMode::BLEND_Opaque || Owner.BlendMode == EBlendMode::BLEND_Masked)
				{
					AppendScreenSpaceSubsurfaceScatteringModels();

					// Case with SSS Profile or SSS MFP are already been handled by above cases. Simply fallback onto DefaultLit
					SubstrateMaterialInfo.SetSingleShadingModel(SSM_DefaultLit);
				}
				else
				{
					// For transparent, we will fall back to use DefaultLit worst case with simple volumetric.
					bSanitizeMaterial = true;
				}
			}
			else
			{
				// Clear the material to default Lit
				bSanitizeMaterial = true;
				UE_LOGF(LogMaterial, Error, "%ls: Material has more than a single material represented.", *Owner.GetName());
			}
		}

		if ((SubstrateMaterialInfo.HasOnlyShadingModel(SSM_SubsurfaceMFP) || SubstrateMaterialInfo.HasOnlyShadingModel(SSM_SubsurfaceProfile)) 
			&& (Owner.BlendMode != EBlendMode::BLEND_Opaque && Owner.BlendMode != EBlendMode::BLEND_Masked))
		{
			// For transparent, we will fall back to use DefaultLit with simple volumetric
			bSanitizeMaterial = true;
		}

		if (bSanitizeMaterial)
		{
			const FSubstrateMaterialInfo PreSanitizeSubstrateMaterialInfo = SubstrateMaterialInfo;
			SubstrateMaterialInfo = FSubstrateMaterialInfo();
			SubstrateMaterialInfo.AddShadingModel(SSM_DefaultLit);

			if (Owner.MaterialDomain == MD_DeferredDecal || PreSanitizeSubstrateMaterialInfo.HasShadingModel(SSM_Decal))
			{
				SubstrateMaterialInfo.AddShadingModel(SSM_Decal);
			}
			else if (Owner.MaterialDomain == MD_LightFunction)
			{
				SubstrateMaterialInfo.AddShadingModel(SSM_LightFunction);
			}
			else if (Owner.MaterialDomain == MD_Volume)
			{
				SubstrateMaterialInfo.AddShadingModel(SSM_VolumetricFogCloud);
			}
			else if (Owner.MaterialDomain == MD_PostProcess)
			{
				SubstrateMaterialInfo.AddShadingModel(SSM_PostProcess);
			}
			else if (Owner.MaterialDomain == MD_UI)
			{
				SubstrateMaterialInfo.AddShadingModel(SSM_UI);
			}
			else if (Owner.MaterialDomain == MD_RuntimeVirtualTexture)
			{
				// TODO
			}
			else if (Owner.MaterialDomain == MD_Surface)
			{
				// Nothing to do, the node should have added its own type. And if not type but from expression, we are going to generate that below.
				//AddSurfaceSubstrateShadingModelFromMaterialShadingModel(SubstrateMaterialInfo, ShadingModel);
			}
		}
		
		if (SubstrateMaterialInfo.HasShadingModelFromExpression())
		{
			Owner.MaterialDomain = EMaterialDomain::MD_Surface;
			Owner.ShadingModel = MSM_FromMaterialExpression;

			{
				TArray<UMaterialExpressionShadingModel*> ShadingModelExpressions;
				GetAllExpressionsInMaterialAndFunctionsOfType(ShadingModelExpressions);

				for (UMaterialExpressionShadingModel* MatExpr : ShadingModelExpressions)
				{
					// Ensure the Shading model is valid
					if (MatExpr->ShadingModel < MSM_NUM)
					{
						Owner.ShadingModels.AddShadingModel(MatExpr->ShadingModel);
						AddSurfaceSubstrateShadingModelFromMaterialShadingModel(SubstrateMaterialInfo, MatExpr->ShadingModel);
					}
				}

				// If no expressions have been found, set a default
				if (!Owner.ShadingModels.IsValid())
				{
					Owner.ShadingModels.AddShadingModel(MSM_DefaultLit);
					AddSurfaceSubstrateShadingModelFromMaterialShadingModel(SubstrateMaterialInfo, MSM_DefaultLit);
				}
			}
		}
		else
		{
			if (bIsMaterialFunctionPreview)
			{
				// Keep material domain selected from the preview window and set unlit for preview to work.
				Owner.ShadingModel = MSM_Unlit;
			}
			// Now derive some properties from the material into the legacy fields
			else if (SubstrateMaterialInfo.HasOnlyShadingModel(SSM_Unlit))
			{
				Owner.MaterialDomain = EMaterialDomain::MD_Surface;
				Owner.ShadingModel = MSM_Unlit;
			}
			else if (SubstrateMaterialInfo.HasOnlyShadingModel(SSM_DefaultLit))
			{
				Owner.MaterialDomain = EMaterialDomain::MD_Surface;
				Owner.ShadingModel = MSM_DefaultLit;
			}
			else if (SubstrateMaterialInfo.HasOnlyShadingModel(SSM_SubsurfaceProfile) || SubstrateMaterialInfo.HasOnlyShadingModel(SSM_SubsurfaceMFP))
			{
				Owner.MaterialDomain = EMaterialDomain::MD_Surface;
				Owner.ShadingModel = MSM_SubsurfaceProfile;
				if (Owner.BlendMode != EBlendMode::BLEND_Opaque && Owner.BlendMode != EBlendMode::BLEND_Masked)
				{
					UE_LOGF(LogMaterial, Error, "%ls: Material has subsurface data, and its blending mode is not set to Opaque or Masked. Forcing blend mode to Opaque.", *Owner.GetName());
					Owner.BlendMode = EBlendMode::BLEND_Opaque;
				}
			}
			else if (SubstrateMaterialInfo.HasOnlyShadingModel(SSM_SubsurfaceWrap))
			{
				Owner.MaterialDomain = EMaterialDomain::MD_Surface;
				Owner.ShadingModel = MSM_Subsurface;
				// This is a valid shading mode for both opaque/masked/translucent blend modes
			}
			else if (SubstrateMaterialInfo.HasOnlyShadingModel(SSM_SubsurfaceThinTwoSided))
			{
				Owner.MaterialDomain = EMaterialDomain::MD_Surface;
				Owner.ShadingModel = MSM_TwoSidedFoliage;
			}
			else if (SubstrateMaterialInfo.HasOnlyShadingModel(SSM_ThinTranslucent))
			{
				Owner.MaterialDomain = EMaterialDomain::MD_Surface;
				Owner.ShadingModel = MSM_ThinTranslucent;
			}
			else if (SubstrateMaterialInfo.HasOnlyShadingModel(SSM_VolumetricFogCloud))
			{
				Owner.MaterialDomain = EMaterialDomain::MD_Volume;
				// Volumetric shading model do support Unlit as an EmissiveOnly mode, on top of the lit mode.
				TArray<UMaterialExpressionSubstrateVolumetricFogCloudBSDF*> ShadingModelExpressions;
				GetAllExpressionsInMaterialAndFunctionsOfType(ShadingModelExpressions);
				if (ShadingModelExpressions.Num() > 0)
				{
					// We can only keep a single shading model due to an assert in UMaterialInstance::UpdateOverridableBaseProperties which want a single shading model for non material attribute workflow.
					UMaterialExpressionSubstrateVolumetricFogCloudBSDF* MatExpr = ShadingModelExpressions[0];
					Owner.ShadingModel = MatExpr->bEmissiveOnly ? MSM_Unlit : MSM_DefaultLit;
				}
				Owner.BlendMode = EBlendMode::BLEND_Additive;
			}
			else if (SubstrateMaterialInfo.HasOnlyShadingModel(SSM_Hair))
			{
				Owner.MaterialDomain = EMaterialDomain::MD_Surface;
				Owner.ShadingModel = MSM_Hair;
			}
			else if (SubstrateMaterialInfo.HasOnlyShadingModel(SSM_Eye))
			{
				Owner.MaterialDomain = EMaterialDomain::MD_Surface;
				Owner.ShadingModel = MSM_Eye;
			}
			else if (SubstrateMaterialInfo.HasOnlyShadingModel(SSM_Cloth))
			{
				Owner.MaterialDomain = EMaterialDomain::MD_Surface;
				Owner.ShadingModel = MSM_Cloth;
			}
			else if (SubstrateMaterialInfo.HasOnlyShadingModel(SSM_ClearCoat))
			{
				Owner.MaterialDomain = EMaterialDomain::MD_Surface;
				Owner.ShadingModel = MSM_ClearCoat;
			}
			else if (SubstrateMaterialInfo.HasOnlyShadingModel(SSM_SingleLayerWater))
			{
				Owner.MaterialDomain = EMaterialDomain::MD_Surface;
				Owner.ShadingModel = MSM_SingleLayerWater;
				if (Owner.BlendMode != EBlendMode::BLEND_Opaque && Owner.BlendMode != EBlendMode::BLEND_Masked)
				{
					Owner.BlendMode = EBlendMode::BLEND_Opaque;
				}
			}
			else if (SubstrateMaterialInfo.HasOnlyShadingModel(SSM_Toon))
			{
				Owner.MaterialDomain = EMaterialDomain::MD_Surface;
				// Using default lit here would be fine but on mobile we need to know if a specific substrate material is used together in order to know when Toon shading pixels can be present and needs to be rendered.
				// So Toon shading uses Strata as shading model that can be accounted for on mobile using the r.Mobile.ShadingModelsMask. 
				Owner.ShadingModel = MSM_Strata;
			}
			else if (SubstrateMaterialInfo.HasOnlyShadingModel(SSM_LightFunction))
			{
				Owner.MaterialDomain = EMaterialDomain::MD_LightFunction;
				Owner.ShadingModel = MSM_Unlit;
				Owner.BlendMode = EBlendMode::BLEND_Opaque;
			}
			else if (SubstrateMaterialInfo.HasOnlyShadingModel(SSM_PostProcess))
			{
				Owner.MaterialDomain = EMaterialDomain::MD_PostProcess;
				Owner.ShadingModel = MSM_Unlit;
				// We keep the blend mode resulting from ConvertLegacyToSubstrateBlendMode because post processes can be translucent.
				// However, we do force opaque mode if blending has been disabled via the post-process specific BlendableOutputAlpha option.
				if (!Owner.IsPostProcessMaterialOutputingAlpha())
				{
					Owner.BlendMode = BLEND_Opaque;
				}
				}
			else if (SubstrateMaterialInfo.HasOnlyShadingModel(SSM_UI))
			{
				Owner.MaterialDomain = EMaterialDomain::MD_UI;
				Owner.ShadingModel = MSM_Unlit;
			}
			else if (SubstrateMaterialInfo.HasShadingModel(SSM_Decal))
			{
				// Decal can have multiple shading model
				Owner.MaterialDomain = EMaterialDomain::MD_DeferredDecal;
				Owner.ShadingModel = MSM_DefaultLit;

				if (!(IsTranslucentOnlyBlendMode(Owner.BlendMode) || Owner.BlendMode == BLEND_AlphaComposite || IsModulateBlendMode(Owner.BlendMode)))
				{
					Owner.BlendMode = BLEND_TranslucentGreyTransmittance;
				}
			}

			// Also update the ShadingModels for remaining pipeline operation
			Owner.ShadingModels.AddShadingModel(Owner.ShadingModel);
		}

		FMaterialInterfaceEngineData& EngineData = Owner.GetPartial<FMaterialInterfaceEngineData>();

		// Now, reset the subsurface profile (in case it has been removed from any slab before) and set it only if needed.
		EngineData.SubsurfaceProfile = nullptr;
		if ((SubstrateMaterialInfo.HasShadingModel(SSM_Eye) || SubstrateMaterialInfo.HasShadingModel(SSM_SubsurfaceProfile)) && SubstrateMaterialInfo.CountSubsurfaceProfiles() > 0)
		{
			EngineData.SubsurfaceProfile = SubstrateMaterialInfo.GetSubsurfaceProfile(0);
		}

		// Set subsurface profiles if any
		EngineData.SubsurfaceProfiles.SetNum(SubstrateMaterialInfo.CountSubsurfaceProfiles());
		for (int32 It = 0, Count = SubstrateMaterialInfo.CountSubsurfaceProfiles(); It < Count; ++It)
		{
			EngineData.SubsurfaceProfiles[It] = SubstrateMaterialInfo.GetSubsurfaceProfile(It);
		}

		// Set specular profile if any
		EngineData.SpecularProfiles.SetNum(SubstrateMaterialInfo.CountSpecularProfiles());
		for (int32 It = 0, Count = SubstrateMaterialInfo.CountSpecularProfiles(); It < Count; ++It)
		{
			EngineData.SpecularProfiles[It] = SubstrateMaterialInfo.GetSpecularProfile(It);
		}

		// Set Toon profile if any
		EngineData.ToonProfiles.SetNum(SubstrateMaterialInfo.CountToonProfiles());
		for (int32 It = 0, Count = SubstrateMaterialInfo.CountToonProfiles(); It < Count; ++It)
		{
			const FSubstrateMaterialInfo::FDefaultToonProfileEntry* Entry = SubstrateMaterialInfo.GetToonProfile(It);
			EngineData.ToonProfiles[It].ToonProfile = Entry->ToonProfile;
			EngineData.ToonProfiles[It].ParameterName = Entry->ParameterName;
		}
	}
	// If using shading model from material expression, go through the expressions and look for the ShadingModel expression to figure out what shading models need to be supported in this material.
	// This might not be the same as what is actually compiled in to the shader, since there might be feature switches, static switches etc. that skip certain shading models.
	else if (Owner.ShadingModel == MSM_FromMaterialExpression)
	{
		TArray<UMaterialExpressionShadingModel*> ShadingModelExpressions;
		GetAllExpressionsInMaterialAndFunctionsOfType(ShadingModelExpressions);

		Owner.ShadingModel = MSM_FromMaterialExpression;

		for (UMaterialExpressionShadingModel* MatExpr : ShadingModelExpressions)
		{
			// Ensure the Shading model is valid
			if (MatExpr->ShadingModel < MSM_NUM)
			{
				Owner.ShadingModels.AddShadingModel(MatExpr->ShadingModel);
			}
		}

		// If no expressions have been found, set a default
		if (!Owner.ShadingModels.IsValid())
		{
			Owner.ShadingModels.AddShadingModel(MSM_DefaultLit);
		}
	}
	else 
	{
		// If a shading model has been selected directly for the material, set it here
		Owner.ShadingModels.AddShadingModel(Owner.ShadingModel);
	}

#if WITH_EDITORONLY_DATA
	// Build a string with all the shading models on this material. Used to display the used shading models in this material
	auto ShadingModelToStringLambda = 
	[](EMaterialShadingModel InShadingModel) -> FString
	{ 
		return StaticEnum<EMaterialShadingModel>()->GetDisplayNameTextByValue(InShadingModel).ToString();
	};
	UsedShadingModels = GetShadingModelFieldString(Owner.ShadingModels, FShadingModelToStringDelegate::CreateLambda(ShadingModelToStringLambda), " | ");
#endif
}
#endif // WITH_EDITOR

void UE::MaterialBuild::UpdateMaterialShaders(TArray<const FShaderType*>& ShaderTypesToFlush, TArray<const FShaderPipelineType*>& ShaderPipelineTypesToFlush, TArray<const FVertexFactoryType*>& VFTypesToFlush, EShaderPlatform ShaderPlatform)
{
	bool bAnyMaterialShaderTypes = VFTypesToFlush.Num() > 0 || ShaderPipelineTypesToFlush.Num() > 0;

	if (!bAnyMaterialShaderTypes)
	{
		for (int32 TypeIndex = 0; TypeIndex < ShaderTypesToFlush.Num(); TypeIndex++)
		{
			if (ShaderTypesToFlush[TypeIndex]->GetMaterialShaderType() || ShaderTypesToFlush[TypeIndex]->GetMeshMaterialShaderType())
			{
				bAnyMaterialShaderTypes = true;
				break;
			}
		}
	}

	if (bAnyMaterialShaderTypes)
	{
		// Create a material update context so we can safely update materials.
		{
			FMaterialUpdateContext UpdateContext(FMaterialUpdateContext::EOptions::Default, ShaderPlatform);

			int32 NumMaterials = 0;

			for (TObjectIterator<UMaterial> It(/*AdditionalExclusionFlags = */RF_ClassDefaultObject, /*InInternalExclusionFlags = */EInternalObjectFlags::Garbage); It; ++It)
			{
				NumMaterials++;
			}

			GWarn->StatusUpdate(0, NumMaterials, NSLOCTEXT("Material", "BeginAsyncMaterialShaderCompilesTask", "Kicking off async material shader compiles..."));

			int32 UpdateStatusDivisor = FMath::Max<int32>(NumMaterials / 20, 1);
			int32 MaterialIndex = 0;

			// Reinitialize the material shader maps
			for (TObjectIterator<UMaterial> It(/*AdditionalExclusionFlags = */RF_ClassDefaultObject, /*InInternalExclusionFlags = */EInternalObjectFlags::Garbage); It; ++It)
			{
				UMaterial* BaseMaterial = *It;
				UpdateContext.AddMaterial(BaseMaterial);
				BaseMaterial->CacheResourceShadersForRendering(false);

				// Limit the frequency of progress updates
				if (MaterialIndex % UpdateStatusDivisor == 0)
				{
					GWarn->UpdateProgress(MaterialIndex, NumMaterials);
				}
				MaterialIndex++;
			}

			// The material update context will safely update all dependent material instances when
			// it leaves scope.
		}

#if WITH_EDITOR
		// Update any FMaterials not belonging to a UMaterialInterface, for example FExpressionPreviews
		// If we did not do this, the editor would crash the next time it tried to render one of those previews
		// And didn't find a shader that had been flushed for the preview's shader map.
		FMaterial::UpdateEditorLoadedMaterialResources(ShaderPlatform);
#endif
	}
}

#if WITH_EDITOR
void UE::MaterialBuild::CompileMaterialsForRemoteRecompile(
	const TArray<UMaterialInterface*>& MaterialsToCompile,
	EShaderPlatform ShaderPlatform,
	ITargetPlatform* TargetPlatform,
	TMap<FString, TArray<TRefCountPtr<FMaterialShaderMap> > >& OutShaderMaps)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UMaterial::CompileMaterialsForRemoteRecompile);

	// Build a map from UMaterial / UMaterialInstance to the resources which are being compiled
	TMap<FString, TArray<TRefCountPtr<FMaterialResource>> > CompilingResources;

	// compile the requested materials
	for (int32 Index = 0; Index < MaterialsToCompile.Num(); Index++)
	{
		// get the material resource from the UMaterialInterface
		UMaterialInterface* Material = MaterialsToCompile[Index];
		UMaterialInstance* MaterialInstance = Cast<UMaterialInstance>(Material);
		UMaterial* BaseMaterial = Cast<UMaterial>(Material);

		TArray<FMaterialResourceForCooking> ResourcesForCooking;
		if (MaterialInstance && MaterialInstance->bHasStaticPermutationResource)
		{
			MaterialInstance->CacheResourceShadersForCooking(ShaderPlatform, ResourcesForCooking,
				EMaterialShaderPrecompileMode::Default, TargetPlatform, true /* Blocking */);
		}
		else if (BaseMaterial)
		{
			BaseMaterial->CacheResourceShadersForCooking(ShaderPlatform, ResourcesForCooking,
				TargetPlatform, true /* Blocking */);
		}

		if (!ResourcesForCooking.IsEmpty())
		{
			TArray<TRefCountPtr<FMaterialResource>>& ResourceArray = CompilingResources.Add(Material->GetPathName(), 
				TArray<TRefCountPtr<FMaterialResource>>());
			ResourceArray.Reserve(ResourcesForCooking.Num());
			for (FMaterialResourceForCooking& ResourceForCooking : ResourcesForCooking)
			{
				ResourceArray.Add(MoveTemp(ResourceForCooking.Resource));
			}
		}
	}

	// Wait until all compilation is finished and all of the gathered FMaterialResources have their GameThreadShaderMap up to date
	UE::Materials::GetMaterialBuildHost().FinishAllShaderCompilation();

	// This is heavy handed, but wait until we've set the render thread shader map before proceeding to delete the FMaterialResource below.
	// This is code that should be run on the cooker so shouldn't be a big deal.
	FlushRenderingCommands();

	for(TMap<FString, TArray<TRefCountPtr<FMaterialResource>> >::TIterator It(CompilingResources); It; ++It)
	{
		TArray<TRefCountPtr<FMaterialResource>>& ResourceArray = It.Value();
		TArray<TRefCountPtr<FMaterialShaderMap>>& OutShaderMapArray = OutShaderMaps.Add(It.Key(), TArray<TRefCountPtr<FMaterialShaderMap>>());

		for (int32 Index = 0; Index < ResourceArray.Num(); Index++)
		{
			TRefCountPtr<FMaterialResource> CurrentResource = MoveTemp(ResourceArray[Index]);
			OutShaderMapArray.Add(CurrentResource->GetGameThreadShaderMap());
		}
	}
}

void UE::MaterialBuild::CompileODSCMaterialsForRemoteRecompile(TArray<FODSCRequestPayload> ShadersToRecompile, TMap<FString, TArray<TRefCountPtr<class FMaterialShaderMap>>>& OutShaderMaps, 
													   TFunction<UMaterialInterface*(const FString&)> ODSCCustomLoadMaterial)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UMaterial::CompileODSCMaterialsForRemoteRecompile);

	// Build a map from UMaterial / UMaterialInstance to the resources which are being compiled
	TMap<FString, TArray<FMaterialResource*> > CompilingResources;

	if (ShadersToRecompile.Num())
	{
		UE_LOGF(LogShaders, Display, "Received %d shaders to compile.", ShadersToRecompile.Num());
	}

	// Group all shader types we need to compile by material so we can issue them all in a single call.
	struct FShadersToCompile
	{
		EShaderPlatform ShaderPlatform;
		ERHIFeatureLevel::Type FeatureLevel;
		EMaterialQualityLevel::Type QualityLevel;
		TArray<const FVertexFactoryType*> VFTypes;
		TArray<const FShaderPipelineType*> PipelineTypes;
		TArray<const FShaderType*> ShaderTypes;
		FString OriginalMaterialName;
	};
	TMap<UMaterialInterface*, FShadersToCompile> CoalescedShadersToCompile;
	
	TSet<FString> MaterialsFailingToLoad;
	for (const FODSCRequestPayload& payload : ShadersToRecompile)
	{
		UE_LOGF(LogShaders, Verbose, "");
		UE_LOGF(LogShaders, Verbose, "Material:    %ls ", *payload.MaterialName);

		UMaterialInterface* MaterialInterface = nullptr;
		if (ODSCCustomLoadMaterial)
		{
			MaterialInterface = ODSCCustomLoadMaterial(payload.MaterialName);
		}
		else
		{
			MaterialInterface = LoadObject<UMaterialInterface>(nullptr, *payload.MaterialName);
		}

		if (!MaterialInterface)
		{
			MaterialsFailingToLoad.Add(payload.MaterialName);
		}

		if (MaterialInterface)
		{
			FShadersToCompile& Shaders = CoalescedShadersToCompile.FindOrAdd(MaterialInterface);
			const FVertexFactoryType* VFType = FVertexFactoryType::GetVFByName(payload.VertexFactoryName);
			const FShaderPipelineType* PipelineType = FShaderPipelineType::GetShaderPipelineTypeByName(payload.PipelineName);

			Shaders.ShaderPlatform = payload.ShaderPlatform;
			Shaders.FeatureLevel = payload.FeatureLevel;
			Shaders.QualityLevel = payload.QualityLevel;
			Shaders.OriginalMaterialName = payload.MaterialName;

			if (VFType)
			{
				UE_LOGF(LogShaders, Verbose, "VF Type:     %ls ", *payload.VertexFactoryName);
			}

			if (PipelineType)
			{
				UE_LOGF(LogShaders, Verbose, "Pipeline Type: %ls", *payload.PipelineName);

				Shaders.VFTypes.Add(VFType);
				Shaders.PipelineTypes.Add(PipelineType);
				Shaders.ShaderTypes.Add(nullptr);
			}
			else
			{
				for (const FString& ShaderTypeName : payload.ShaderTypeNames)
				{
					const FShaderType* ShaderType = FShaderType::GetShaderTypeByName(*ShaderTypeName);
					if (ShaderType)
					{
						UE_LOGF(LogShaders, Verbose, "\tShader Type: %ls", *ShaderTypeName);

						Shaders.VFTypes.Add(VFType);
						Shaders.PipelineTypes.Add(nullptr);
						Shaders.ShaderTypes.Add(ShaderType);
					}
				}
			}
		}
	}

	// pass one, cache the coalesced shaders in case there are ordering dependencies in the list
	for (const auto& Entry : CoalescedShadersToCompile)
	{
		UMaterialInterface* MaterialInterface = Entry.Key;
		const FShadersToCompile& Shaders = Entry.Value;
		MaterialInterface->CacheGivenTypesForCooking(Shaders.ShaderPlatform, Shaders.FeatureLevel, Shaders.QualityLevel, Shaders.VFTypes, Shaders.PipelineTypes, Shaders.ShaderTypes);
	}

	// pass two can now run through the shaders in the same order successfully
	for (const auto& Entry : CoalescedShadersToCompile)
	{
		UMaterialInterface* MaterialInterface = Entry.Key;
		const FShadersToCompile& Shaders = Entry.Value;

		FMaterialResource* MaterialResource = MaterialInterface->GetMaterialResource(Shaders.ShaderPlatform, Shaders.QualityLevel);
		if (!MaterialResource)
		{
			// An instance without a static permutation owns no resource; its shaders are its parent's, so there is nothing to collect here.
			UE_LOGF(LogShaders, Display, "%ls has no material resource for this platform and quality level; skipping.", *Shaders.OriginalMaterialName);
			continue;
		}
		check(MaterialResource->GetFeatureLevel() == Shaders.FeatureLevel);
		check(MaterialResource->GetShaderPlatform() == Shaders.ShaderPlatform);
		TArray<FMaterialResource*>& ResourceArray = CompilingResources.Add(Shaders.OriginalMaterialName, TArray<FMaterialResource*>());
		ResourceArray.Add(MaterialResource);
	}

	// Wait for the shader maps of the gathered FMaterialResources only. Waiting for all compilation would also wait for whatever else
	// is compiling, which in an editor can be a long backlog, for example every material that uses a material function that was just edited.
	{
		TArray<FMaterial*> ResourcesToFinish;
		for (const TPair<FString, TArray<FMaterialResource*>>& CompilingPair : CompilingResources)
		{
			ResourcesToFinish.Append(CompilingPair.Value);
		}
		FMaterial::FinishCompilation(TEXT("ODSC request"), ResourcesToFinish);
	}

	// This is heavy handed, but wait until we've set the render thread shader map before proceeding to delete the FMaterialResource below.
	// This is code that should be run on the cooker so shouldn't be a big deal.
	FlushRenderingCommands();

	int32 NumShaders = 0;
	int32 NumShaderPipelines = 0;
	int32 NumShaderMaps = 0;
	for (TMap<FString, TArray<FMaterialResource*> >::TIterator It(CompilingResources); It; ++It)
	{
		TArray<FMaterialResource*>& ResourceArray = It.Value();
		TArray<TRefCountPtr<FMaterialShaderMap> >& OutShaderMapArray = OutShaderMaps.Add(It.Key(), TArray<TRefCountPtr<FMaterialShaderMap> >());

		for (int32 Index = 0; Index < ResourceArray.Num(); Index++)
		{
			FMaterialResource* CurrentResource = ResourceArray[Index];
			FMaterialShaderMap* MaterialShaderMap = CurrentResource->GetGameThreadShaderMap();
			OutShaderMapArray.Add(MaterialShaderMap);

			int32 ThisMaterialNumShaders = 0;
			int32 ThisMaterialNumShaderPipelines = 0;
			MaterialShaderMap->CountNumShaders(ThisMaterialNumShaders, ThisMaterialNumShaderPipelines);

			NumShaders += ThisMaterialNumShaders;
			NumShaderPipelines += ThisMaterialNumShaderPipelines;
			++NumShaderMaps;
		}
	}

	UE_LOGF(LogShaders, Display, "Sending %d shaders, %d pipelines for %d shader maps", NumShaders, NumShaderPipelines, NumShaderMaps);

	// Report errors last to ensure visibility: some messages may have been output during shader compilation
	for (FString& MaterialFailingToLoad : MaterialsFailingToLoad)
	{
		UE_LOGF(LogShaders, Warning, "Failed to load %ls, skipping shader reloading", *MaterialFailingToLoad);
	}
}
#endif // WITH_EDITOR

#if WITH_EDITOR

FExpressionInput* FMaterialBuildData::GetExpressionInputForProperty(EMaterialProperty InProperty)
{
	FMaterialInputDescription InputDescription;
	if (GetExpressionInputDescription(InProperty, InputDescription))
	{
		if (!InputDescription.bHidden)
		{
			return InputDescription.Input;
		}
	}
	return nullptr;
}

static void SetMaterialInputDescription(FColorMaterialInput& Input, bool bHidden, FMaterialInputDescription& OutDescription)
{
	OutDescription.Type = UE::Shader::EValueType::Float3;
	OutDescription.Input = &Input;
	OutDescription.bUseConstant = Input.UseConstant;
	OutDescription.bHidden = bHidden;
	const FLinearColor ConstantColor(Input.Constant);
	OutDescription.ConstantValue = UE::Shader::FValue(ConstantColor.R, ConstantColor.G, ConstantColor.B);
}

static void SetMaterialInputDescription(FVectorMaterialInput& Input, bool bHidden, FMaterialInputDescription& OutDescription)
{
	OutDescription.Type = UE::Shader::EValueType::Float3;
	OutDescription.Input = &Input;
	OutDescription.bUseConstant = Input.UseConstant;
	OutDescription.bHidden = bHidden;
	OutDescription.ConstantValue = Input.Constant;
}

static void SetMaterialInputDescription(FVector2MaterialInput& Input, bool bHidden, FMaterialInputDescription& OutDescription)
{
	OutDescription.Type = UE::Shader::EValueType::Float2;
	OutDescription.Input = &Input;
	OutDescription.bUseConstant = Input.UseConstant;
	OutDescription.bHidden = bHidden;
	OutDescription.ConstantValue = Input.Constant;
}

static void SetMaterialInputDescription(FScalarMaterialInput& Input, bool bHidden, FMaterialInputDescription& OutDescription)
{
	OutDescription.Type = UE::Shader::EValueType::Float1;
	OutDescription.Input = &Input;
	OutDescription.bUseConstant = Input.UseConstant;
	OutDescription.bHidden = bHidden;
	OutDescription.ConstantValue = Input.Constant;
}

static void SetMaterialInputDescription(FShadingModelMaterialInput& Input, bool bHidden, FMaterialInputDescription& OutDescription)
{
	OutDescription.Type = UE::Shader::EValueType::Int1;
	OutDescription.Input = &Input;
	OutDescription.bUseConstant = false;
	OutDescription.bHidden = bHidden;
}

static void SetMaterialInputDescription(FMaterialAttributesInput& Input, bool bHidden, FMaterialInputDescription& OutDescription)
{
	OutDescription.Type = UE::Shader::EValueType::Struct;
	OutDescription.Input = &Input;
	OutDescription.bUseConstant = false;
	OutDescription.bHidden = bHidden;
}

static void SetMaterialInputDescription(FSubstrateMaterialInput& Input, bool bHidden, FMaterialInputDescription& OutDescription)
{
	OutDescription.Type = UE::Shader::EValueType::Struct;
	OutDescription.Input = &Input;
	OutDescription.bUseConstant = false;
	OutDescription.bHidden = bHidden;
}

bool FMaterialBuildData::GetExpressionInputDescription(EMaterialProperty InProperty, FMaterialInputDescription& OutDescription)
{
	UMaterialEditorOnlyData* EditorOnly = GetOwner().GetEditorOnlyData();
	switch (InProperty)
	{
	case MP_EmissiveColor: SetMaterialInputDescription(EditorOnly->EmissiveColor, false, OutDescription); return true;
	case MP_Opacity: SetMaterialInputDescription(EditorOnly->Opacity, false, OutDescription); return true;
	case MP_OpacityMask: SetMaterialInputDescription(EditorOnly->OpacityMask, false, OutDescription); return true;
	case MP_BaseColor: SetMaterialInputDescription(EditorOnly->BaseColor, false, OutDescription); return true;
	case MP_Metallic: SetMaterialInputDescription(EditorOnly->Metallic, false, OutDescription); return true;
	case MP_Specular: SetMaterialInputDescription(EditorOnly->Specular, false, OutDescription); return true;
	case MP_Roughness: SetMaterialInputDescription(EditorOnly->Roughness, false, OutDescription); return true;
	case MP_Anisotropy: SetMaterialInputDescription(EditorOnly->Anisotropy, false, OutDescription); return true;
	case MP_Normal: SetMaterialInputDescription(EditorOnly->Normal, false, OutDescription); return true;
	case MP_Tangent: SetMaterialInputDescription(EditorOnly->Tangent, false, OutDescription); return true;
	case MP_WorldPositionOffset: SetMaterialInputDescription(EditorOnly->WorldPositionOffset, false, OutDescription); return true;
	case MP_Displacement: SetMaterialInputDescription(EditorOnly->Displacement, false, OutDescription); return true;
	case MP_SubsurfaceColor: SetMaterialInputDescription(EditorOnly->SubsurfaceColor, false, OutDescription); return true;
	case MP_CustomData0: SetMaterialInputDescription(EditorOnly->ClearCoat, false, OutDescription); return true;
	case MP_CustomData1: SetMaterialInputDescription(EditorOnly->ClearCoatRoughness, false, OutDescription); return true;
	case MP_AmbientOcclusion: SetMaterialInputDescription(EditorOnly->AmbientOcclusion, false, OutDescription); return true;
	case MP_Refraction: SetMaterialInputDescription(EditorOnly->Refraction, false, OutDescription); return true;
	case MP_MaterialAttributes: SetMaterialInputDescription(EditorOnly->MaterialAttributes, false, OutDescription); return true;
	case MP_PixelDepthOffset: SetMaterialInputDescription(EditorOnly->PixelDepthOffset, false, OutDescription); return true;
	case MP_ShadingModel: SetMaterialInputDescription(EditorOnly->ShadingModelFromMaterialExpression, false, OutDescription); return true;
	case MP_SurfaceThickness: SetMaterialInputDescription(EditorOnly->SurfaceThickness, false, OutDescription); return true;
	case MP_FrontMaterial: SetMaterialInputDescription(EditorOnly->FrontMaterial, false, OutDescription); return true;
	default:
		if (InProperty >= MP_CustomizedUVs0 && InProperty <= MP_CustomizedUVs7)
		{
			SetMaterialInputDescription(EditorOnly->CustomizedUVs[InProperty - MP_CustomizedUVs0], false, OutDescription);
			return true;
		}
		return false;
	}
}

#endif // WITH_EDITOR

#if WITH_EDITORONLY_DATA
void FMaterialBuildData::GetAllFunctionOutputExpressions(TArray<class UMaterialExpressionFunctionOutput*>& OutFunctionOutputs) const
{
	for (UMaterialExpression* Expression : GetExpressions())
	{
		UMaterialExpressionFunctionOutput* FunctionOutput = Cast<UMaterialExpressionFunctionOutput>(Expression);
		if (FunctionOutput)
		{
			OutFunctionOutputs.Add(FunctionOutput);
		}
	}
}

void FMaterialBuildData::GetAllCustomOutputExpressions(TArray<class UMaterialExpressionCustomOutput*>& OutCustomOutputs) const
{
	for (UMaterialExpression* Expression : GetExpressions())
	{
		UMaterialExpressionCustomOutput* CustomOutput = Cast<UMaterialExpressionCustomOutput>(Expression);
		if (CustomOutput)
		{
			OutCustomOutputs.Add(CustomOutput);
		}
	}
}

void FMaterialBuildData::GetAllExpressionsForCustomInterpolators(TArray<class UMaterialExpression*>& OutExpressions) const
{
	for (UMaterialExpression* Expression : GetExpressions())
	{
		if (Expression &&
			(Expression->IsA(UMaterialExpressionVertexInterpolator::StaticClass()) ||
			Expression->IsA(UMaterialExpressionMaterialFunctionCall::StaticClass()) ||
			Expression->IsA(UMaterialExpressionMaterialAttributeLayers::StaticClass())) )
		{
				OutExpressions.Add(Expression);
		}
	}
}

bool FMaterialBuildData::SupportsShadingModelOverride() const
{
	// If the material contains a Substrate's SubstrateShadingModels node, then we can support shading model override.
	// That is when SubstrateShadingModels nodes are used. And only if hidden conversion is not enabled, otherwise we always display it.
	bool Out = true;
	if (Substrate::IsSubstrateEnabled() && !Substrate::IsHiddenMaterialAssetConversionEnabled())
	{
		for (UMaterialExpression* Expression : GetExpressions())
		{		
			if (UMaterialExpressionSubstrateShadingModels* ShadingModelNode = Cast<UMaterialExpressionSubstrateShadingModels>(Expression))
			{
				return true;
			}
		}
		Out = false;
	}
	return Out;
}
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
bool FMaterialBuildData::GetAllReferencedExpressions(TArray<UMaterialExpression*>& OutExpressions, struct FStaticParameterSet* InStaticParameterSet,
	ERHIFeatureLevel::Type InFeatureLevel, EMaterialQualityLevel::Type InQuality, ERHIShadingPath::Type InShadingPath, const bool bInRecurseIntoMaterialFunctions, TSet<UClass*>* InMobileCustomOutputExpressionTypesToQuery)
{
	using namespace MaterialBuildImpl;
	UMaterial& Owner = GetOwner();

	TSet<UMaterialExpression*> TmpExpressions;
	OutExpressions.Empty();

	// For mobile only consider nodes connected to material properties that affect mobile, and exclude any custom outputs
	if (InFeatureLevel <= ERHIFeatureLevel::ES3_1)
	{
		if (Owner.bUseMaterialAttributes)
		{
			TArray<UMaterialExpression*> MPRefdExpressions;
			if (GetExpressionsInPropertyChain(MP_MaterialAttributes, MPRefdExpressions, InStaticParameterSet, InFeatureLevel, InQuality, InShadingPath, bInRecurseIntoMaterialFunctions) == true)
			{
				for (int32 AddIdx = 0; AddIdx < MPRefdExpressions.Num(); AddIdx++)
				{
					TmpExpressions.Add(MPRefdExpressions[AddIdx]);
				}
			}
		}
		else
		{
			for (FMobileProperty MobileProperty : GMobileRelevantMaterialProperties)
			{
				EMaterialProperty MaterialProp = MobileProperty.Property;
				TArray<UMaterialExpression*> MPRefdExpressions;
				if (GetExpressionsInPropertyChain(MaterialProp, MPRefdExpressions, InStaticParameterSet, InFeatureLevel, InQuality, InShadingPath, bInRecurseIntoMaterialFunctions) == true)
				{
					for (int32 AddIdx = 0; AddIdx < MPRefdExpressions.Num(); AddIdx++)
					{
						TmpExpressions.Add(MPRefdExpressions[AddIdx]);
					}
				}
			}
		}

		// TODO: Need an actual ShaderPlatform for a more precise result. This just grabs the handiest one on the current machine.
		EShaderPlatform ShaderPlatform = GetFeatureLevelShaderPlatform(ERHIFeatureLevel::ES3_1);
		
		bool bMobileUseVirtualTexturing = UseVirtualTexturing(ShaderPlatform);
		if (bMobileUseVirtualTexturing || (InMobileCustomOutputExpressionTypesToQuery && InMobileCustomOutputExpressionTypesToQuery->Num() > 0))
		{
			TArray<class UMaterialExpressionCustomOutput*> CustomOutputExpressions;
			GetAllCustomOutputExpressions(CustomOutputExpressions);
			for (UMaterialExpressionCustomOutput* Expression : CustomOutputExpressions)
			{
				if ((bMobileUseVirtualTexturing && Expression->IsA<UMaterialExpressionRuntimeVirtualTextureOutput>()) ||
					(InMobileCustomOutputExpressionTypesToQuery && InMobileCustomOutputExpressionTypesToQuery->Contains(Expression->GetClass())))
				{
					TSet<FExpressionInput*> ProcessedInputs;
					RecursiveGetExpressionChain(Expression, ProcessedInputs, TmpExpressions, InStaticParameterSet, InFeatureLevel, InQuality, InShadingPath, SF_NumFrequencies, MP_MAX, bInRecurseIntoMaterialFunctions);
				}
			}
		}
	}
	else
	{
	    for (int32 MPIdx = 0; MPIdx < MP_MAX; MPIdx++)
	    {
		    EMaterialProperty MaterialProp = EMaterialProperty(MPIdx);
		    TArray<UMaterialExpression*> MPRefdExpressions;
			if (GetExpressionsInPropertyChain(MaterialProp, MPRefdExpressions, InStaticParameterSet, InFeatureLevel, InQuality, InShadingPath, bInRecurseIntoMaterialFunctions) == true)
			{
			    for (int32 AddIdx = 0; AddIdx < MPRefdExpressions.Num(); AddIdx++)
			    {
				    TmpExpressions.Add(MPRefdExpressions[AddIdx]);
			    }
		    }
	    }
    
	    TArray<class UMaterialExpressionCustomOutput*> CustomOutputExpressions;
	    GetAllCustomOutputExpressions(CustomOutputExpressions);
	    for (UMaterialExpressionCustomOutput* Expression : CustomOutputExpressions)
	    {
			TSet<FExpressionInput*> ProcessedInputs;
			RecursiveGetExpressionChain(Expression, ProcessedInputs, TmpExpressions, InStaticParameterSet, InFeatureLevel, InQuality, InShadingPath, SF_NumFrequencies, MP_MAX, bInRecurseIntoMaterialFunctions);
		}

		// If this is a material function, we want to also trace function outputs
		TArray<class UMaterialExpressionFunctionOutput*> FunctionOutputExpressions;
		GetAllFunctionOutputExpressions(FunctionOutputExpressions);
		for (UMaterialExpressionFunctionOutput* Expression : FunctionOutputExpressions)
		{
			TSet<FExpressionInput*> ProcessedInputs;
			RecursiveGetExpressionChain(Expression, ProcessedInputs, TmpExpressions, InStaticParameterSet, InFeatureLevel, InQuality, InShadingPath, SF_NumFrequencies, MP_MAX, bInRecurseIntoMaterialFunctions);
		}
	}


	OutExpressions = TmpExpressions.Array();

	return true;
}


bool FMaterialBuildData::GetExpressionsInPropertyChain(EMaterialProperty InProperty, 
	TArray<UMaterialExpression*>& OutExpressions, struct FStaticParameterSet* InStaticParameterSet,
	ERHIFeatureLevel::Type InFeatureLevel, EMaterialQualityLevel::Type InQuality, ERHIShadingPath::Type InShadingPath, const bool bInRecurseIntoMaterialFunctions)
{
	TSet<UMaterialExpression*> TmpExpressions;
	OutExpressions.Empty();
	FExpressionInput* StartingExpression = GetExpressionInputForProperty(InProperty);

	if (StartingExpression == NULL)
	{
		// Failed to find the starting expression
		return false;
	}

	TSet<FExpressionInput*> ProcessedInputs;
	if (StartingExpression->Expression)
	{
		ProcessedInputs.Add(StartingExpression);
		
		EShaderFrequency ShaderFrequency = SF_NumFrequencies;
		// These properties are "special", attempting to pass them to FMaterialAttributeDefinitionMap::GetShaderFrequency() will generate log spam
		if (!(InProperty == MP_MaterialAttributes || InProperty == MP_CustomOutput))
		{
			ShaderFrequency = FMaterialAttributeDefinitionMap::GetShaderFrequency(InProperty);
		}

		RecursiveGetExpressionChain(StartingExpression->Expression, ProcessedInputs, TmpExpressions, InStaticParameterSet, InFeatureLevel, InQuality, InShadingPath, ShaderFrequency, InProperty, bInRecurseIntoMaterialFunctions);
	}
	OutExpressions = TmpExpressions.Array();
	return true;
}

bool FMaterialBuildData::RecursiveGetExpressionChain(
	UMaterialExpression* InExpression, TSet<FExpressionInput*>& InOutProcessedInputs, 
	TSet<UMaterialExpression*>& OutExpressions, struct FStaticParameterSet* InStaticParameterSet,
	ERHIFeatureLevel::Type InFeatureLevel, EMaterialQualityLevel::Type InQuality, ERHIShadingPath::Type InShadingPath, EShaderFrequency InShaderFrequency, EMaterialProperty InProperty, const bool bInRecurseIntoMaterialFunctions)
{
	using namespace MaterialBuildImpl;

	OutExpressions.Add(InExpression);
	TArray<FExpressionInput*, TInlineAllocator<8>> Inputs;
	TArray<EShaderFrequency, TInlineAllocator<8>> InputsFrequency;
	
	UMaterialExpressionFeatureLevelSwitch* FeatureLevelSwitchExp;
	UMaterialExpressionQualitySwitch* QualitySwitchExp;
	UMaterialExpressionShadingPathSwitch* ShadingPathSwitchExp;
	UMaterialExpressionMakeMaterialAttributes* MakeMaterialAttributesExp;
	UMaterialExpressionSetMaterialAttributes* SetMaterialAttributesExp;
	UMaterialExpressionShaderStageSwitch* ShaderStageSwitchExp;
	UMaterialExpressionNamedRerouteUsage* RerouteUsageExp;
	UMaterialExpressionMaterialFunctionCall* MaterialFunctionCallExp;

	const bool bMobileOnly = InFeatureLevel <= ERHIFeatureLevel::ES3_1;

	// special case the various switch nodes to only follow the currently active path
	if (InFeatureLevel != ERHIFeatureLevel::Num && (FeatureLevelSwitchExp = Cast<UMaterialExpressionFeatureLevelSwitch>(InExpression)) != nullptr)
	{
		if (FeatureLevelSwitchExp->Inputs[InFeatureLevel].IsConnected())
		{
			Inputs.Add(&FeatureLevelSwitchExp->Inputs[InFeatureLevel]);
			InputsFrequency.Add(InShaderFrequency);
		}
		else
		{
			Inputs.Add(&FeatureLevelSwitchExp->Default);
			InputsFrequency.Add(InShaderFrequency);
		}
	}
	else if (InQuality != EMaterialQualityLevel::Num && (QualitySwitchExp = Cast<UMaterialExpressionQualitySwitch>(InExpression)) != nullptr)
	{
		if (QualitySwitchExp->Inputs[InQuality].IsConnected())
		{
			Inputs.Add(&QualitySwitchExp->Inputs[InQuality]);
			InputsFrequency.Add(InShaderFrequency);
		}
		else
		{
			Inputs.Add(&QualitySwitchExp->Default);
			InputsFrequency.Add(InShaderFrequency);
		}
	}
	else if (InShadingPath != ERHIShadingPath::Num && (ShadingPathSwitchExp = Cast<UMaterialExpressionShadingPathSwitch>(InExpression)) != nullptr)
	{
		if (ShadingPathSwitchExp->Inputs[InShadingPath].IsConnected())
		{
			Inputs.Add(&ShadingPathSwitchExp->Inputs[InShadingPath]);
			InputsFrequency.Add(InShaderFrequency);
		}
		else
		{
			Inputs.Add(&ShadingPathSwitchExp->Default);
			InputsFrequency.Add(InShaderFrequency);
		}
	}
	else if (InShaderFrequency != SF_NumFrequencies && (ShaderStageSwitchExp = Cast<UMaterialExpressionShaderStageSwitch>(InExpression)) != nullptr)
	{
		if (UMaterialExpressionShaderStageSwitch::ShouldUsePixelShaderInput(InShaderFrequency))
		{
			Inputs.Add(&ShaderStageSwitchExp->PixelShader);
			InputsFrequency.Add(InShaderFrequency);
		}
		else
		{
			Inputs.Add(&ShaderStageSwitchExp->VertexShader);
			InputsFrequency.Add(InShaderFrequency);
		}
	}
	else if ((MakeMaterialAttributesExp = Cast<UMaterialExpressionMakeMaterialAttributes>(InExpression)) != nullptr)
	{
		// MP_MAX means we want to follow all properties
		// MP_MaterialAttributes means we want to follow properties that are part of the material attributes, which, in the case of UMaterialExpressionMakeMaterialAttributes, means: every one of them
		if ((InProperty == MP_MAX) || (InProperty == MP_MaterialAttributes))
		{
			// If we're requested to return only the properties relevant for mobile, only follow up those: 
			if (bMobileOnly)
			{
				for (FMobileProperty MobileProperty : GMobileRelevantMaterialProperties)
				{
					FExpressionInput* Input = MakeMaterialAttributesExp->GetExpressionInput(MobileProperty.Property);
					if (Input != nullptr)
					{
						Inputs.Add(Input);
						InputsFrequency.Add(MobileProperty.Frequency);
					}
				}
			}
			else
			{
				// Follow all properties.
				Inputs.Empty(InExpression->CountInputs());
				for (FExpressionInputIterator It{ InExpression }; It; ++It)
				{
					Inputs.Push(It.Input);
				}

				InputsFrequency.Init(InShaderFrequency, Inputs.Num());
			}
		}
		else
		{
			// Only follow the specified InProperty.
			FExpressionInput* Input = MakeMaterialAttributesExp->GetExpressionInput(InProperty);
			if ((Input != nullptr) 
				&& (!bMobileOnly || UMaterial::IsPropertyRelevantForMobile(InProperty)))
			{
				Inputs.Add(Input);
				InputsFrequency.Add(InShaderFrequency);
			}
		}
	}
	else if ((SetMaterialAttributesExp = Cast<UMaterialExpressionSetMaterialAttributes>(InExpression)) != nullptr)
	{
		checkf(SetMaterialAttributesExp->GetInput(0) && (SetMaterialAttributesExp->GetInputValueType(0) == MCT_MaterialAttributes), TEXT("There must always be one input at least : the material attribute pin"));
		// Always add the material attribute input, so that we keep on traversing up the property chain : 
		Inputs.Add(SetMaterialAttributesExp->GetInput(0));
		InputsFrequency.Add(InShaderFrequency);

		TArray<EMaterialProperty> AttributeProperties;
		AttributeProperties.Reserve(SetMaterialAttributesExp->AttributeSetTypes.Num());
		Algo::Transform(SetMaterialAttributesExp->AttributeSetTypes, AttributeProperties, [](const FGuid& InAttributeID) { return FMaterialAttributeDefinitionMap::GetProperty(InAttributeID); });
		
		// MP_MAX means we want to follow all properties
		// MP_MaterialAttributes means we want to follow properties that are part of the material attributes, which, in the case of UMaterialExpressionSetMaterialAttributes, means: every one of them
		if ((InProperty == MP_MAX) || (InProperty == MP_MaterialAttributes))
		{
			// If we're requested to return only the properties relevant for mobile, only follow up those: 
			if (bMobileOnly)
			{
				for (FMobileProperty MobileProperty : GMobileRelevantMaterialProperties)
				{
					int32 FoundAttributeIndex = INDEX_NONE;
					if (AttributeProperties.Find(MobileProperty.Property, FoundAttributeIndex))
					{
						FExpressionInput* AttributeInput = SetMaterialAttributesExp->GetInput(FoundAttributeIndex + 1); // Need +1 for MaterialAttributes input pin.
						Inputs.Add(AttributeInput);
						InputsFrequency.Add(MobileProperty.Frequency);
					}
				}
			}
			else
			{
				// Follow all properties.
				Inputs.Empty(InExpression->CountInputs());
				for (FExpressionInputIterator It{ InExpression }; It; ++It)
				{
					Inputs.Push(It.Input);
				}
				InputsFrequency.Init(InShaderFrequency, Inputs.Num());
			}
		}
		else
		{
			// Only follow the specified InProperty.
			int32 FoundAttributeIndex = INDEX_NONE;
			if (AttributeProperties.Find(InProperty, FoundAttributeIndex))
			{
				FExpressionInput* AttributeInput = SetMaterialAttributesExp->GetInput(FoundAttributeIndex + 1); // Need +1 for MaterialAttributes input pin.
				if ((AttributeInput != nullptr)
					&& (!bMobileOnly || UMaterial::IsPropertyRelevantForMobile(InProperty)))
				{ 
					Inputs.Add(AttributeInput);
					InputsFrequency.Add(InShaderFrequency);
				}
			}
		}
	}
	else if ((RerouteUsageExp = Cast<UMaterialExpressionNamedRerouteUsage>(InExpression)) != nullptr)
	{
		// continue searching from the reroute declaration
		if (RerouteUsageExp->Declaration != nullptr)
		{
			RecursiveGetExpressionChain(RerouteUsageExp->Declaration, InOutProcessedInputs, OutExpressions, InStaticParameterSet, InFeatureLevel, InQuality, InShadingPath, InShaderFrequency, InProperty, bInRecurseIntoMaterialFunctions);
		}
	}
	else if (bInRecurseIntoMaterialFunctions && (MaterialFunctionCallExp = Cast<UMaterialExpressionMaterialFunctionCall>(InExpression)) != nullptr)
	{
		// NOTE: we do the simple thing here, and assume that ALL of the MaterialFunction outputs are connected,
		// and that all of the inputs feed into each output.  This simplifies the problem enough that we don't need
		// to build another structure to track processed inputs within each MaterialFunctionCall separately.
		// However, it does mean that we may add some expression nodes (from inside MaterialFunction) to OutExpressions,
		// that would not be considered active by an analysis that traces actual connections into the MaterialFunction
		UMaterialFunctionInterface* MFI = MaterialFunctionCallExp->MaterialFunction.Get();
		if (MFI != nullptr)
		{
			TArray<FFunctionExpressionInput> FuncInputs;
			TArray<FFunctionExpressionOutput> FuncOutputs;
			MFI->GetInputsAndOutputs(FuncInputs, FuncOutputs);

			// here we assume ALL outputs of the MaterialFunctionCall are active
			for (FFunctionExpressionOutput& Out : FuncOutputs)
			{
				if (Out.ExpressionOutput)
				{
					Inputs.Add(&Out.ExpressionOutput->A);
					InputsFrequency.Add(InShaderFrequency);
				}
			}
		}

		// here we assume ALL inputs to the MaterialFunctionCall are active
		Inputs.Reserve(Inputs.Num() + InExpression->CountInputs());
		for (FExpressionInputIterator It{ InExpression }; It; ++It)
		{
			Inputs.Push(It.Input);
			InputsFrequency.Push(InShaderFrequency);
		}
	}
	else
	{
		Inputs.Empty(InExpression->CountInputs());
		for (FExpressionInputIterator It{ InExpression }; It; ++It)
		{
			Inputs.Push(It.Input);
		}

		InputsFrequency.Init(InShaderFrequency, Inputs.Num());
	}

	check(Inputs.Num() == InputsFrequency.Num());

	for (int32 InputIdx = 0; InputIdx < Inputs.Num(); InputIdx++)
	{
		FExpressionInput* InnerInput = Inputs[InputIdx];
		if (InnerInput != NULL)
		{
			if (!InOutProcessedInputs.Contains(InnerInput))
			{
				if (InnerInput->Expression)
				{
					bool bProcessInput = true;
					if (InStaticParameterSet != NULL)
					{
						// By default, static switches use B...
						// Is this a static switch parameter?
						//@todo. Handle Terrain weight map layer expression here as well!
						UMaterialExpressionStaticSwitchParameter* StaticSwitchExp = Cast<UMaterialExpressionStaticSwitchParameter>(InExpression);
						if (StaticSwitchExp != NULL)
						{
							bool bUseInputA = StaticSwitchExp->DefaultValue;
							FName StaticSwitchExpName = StaticSwitchExp->ParameterName;
							for (int32 CheckIdx = 0; CheckIdx < InStaticParameterSet->StaticSwitchParameters.Num(); CheckIdx++)
							{
								FStaticSwitchParameter& SwitchParam = InStaticParameterSet->StaticSwitchParameters[CheckIdx];
								if (SwitchParam.ParameterInfo.Name == StaticSwitchExpName)
								{
									// Found it...
									if (SwitchParam.bOverride == true)
									{
										bUseInputA = SwitchParam.Value;
										break;
									}
								}
							}

							if (bUseInputA == true)
							{
								if (InnerInput->Expression != StaticSwitchExp->A.Expression)
								{
									bProcessInput = false;
								}
							}
							else
							{
								if (InnerInput->Expression != StaticSwitchExp->B.Expression)
								{
									bProcessInput = false;
								}
							}
						}
					}

					if (bProcessInput == true)
					{
						InOutProcessedInputs.Add(InnerInput);
						RecursiveGetExpressionChain(InnerInput->Expression, InOutProcessedInputs, OutExpressions, InStaticParameterSet, InFeatureLevel, InQuality, InShadingPath, InputsFrequency[InputIdx], InProperty, bInRecurseIntoMaterialFunctions);
					}
				}
			}
		}
	}

	return true;
}
#endif // WITH_EDITOR

#if WITH_EDITOR
bool FMaterialBuildData::CheckInValidStateForCompilation(class FMaterialCompiler* Compiler) const
{
	const UMaterial& Owner = GetOwner();
	bool bSuccess = true;
	
	// Check and report errors due to duplicate parameters set to distinct values.
	for (const auto& Param : Owner.CachedExpressionData->ParameterExpressionsAndValues)
	{
		const FString ParamName = Param.Key.ToString();
		const FMaterialCachedExpressionData::FParamExpressionsValues& ParameterExpressionsValues = Param.Value;
		if (ParameterExpressionsValues.bHasDuplicatesWithDifferentValues)
		{
			bSuccess = false;
			for (const auto& ExpressionsValues : ParameterExpressionsValues.ExpressionsValues)
			{
				UMaterialExpression* Expression = ExpressionsValues.Get<0>();
				const FString& ParamValue = ExpressionsValues.Get<1>();

				FString ErrorMessage = FString::Printf(TEXT("Parameter %s with default value %s from asset %s has duplicates with different default values."),
					*ParamName, *ParamValue, *Expression->GetAssetPathName());

				Compiler->AppendExpressionError(Expression,  *ErrorMessage);
			}
		}
	}
	return bSuccess;
}

#endif // WITH_EDITOR

#if WITH_EDITOR
bool FMaterialBuildData::IsPropertyActiveInEditor(EMaterialProperty InProperty) const
{
	const UMaterial& Owner = GetOwner();
	// explicitly DON'T use getters for BlendMode/ShadingModel...these getters may return an optimized value
	// we want the actual value that's been set by the user in the material editor
	return UMaterial::IsPropertyActiveInternal(InProperty,
		Owner.MaterialDomain,
		Owner.BlendMode,
		Owner.ShadingModels,
		Owner.TranslucencyLightingMode,
		Owner.RefractionMethod,
		Owner.IsTessellationEnabled(),
		Owner.IsPostProcessMaterialOutputingAlpha(),
		Owner.bUsesDistortion,
		Owner.IsShadingModelFromMaterialExpression(),
		Owner.IsTranslucencyWritingVelocity(),
		Owner.IsThinSurface(),
		Owner.IsPropertySupported(InProperty),
		Owner.GetEditorOnlyData()->FrontMaterial.IsConnected());
}
#endif // WITH_EDITOR

#if WITH_EDITORONLY_DATA
void UE::MaterialBuild::FlipExpressionPositions(TConstArrayView<TObjectPtr<UMaterialExpression>> Expressions, TConstArrayView<TObjectPtr<UMaterialExpressionComment>> Comments, bool bScaleCoords, UMaterial* InMaterial)
{
	// Rough estimate of average increase in node size for the new editor
	const float PosScaling = bScaleCoords ? 1.25f : 1.0f;

	if (InMaterial)
	{
		int32& MaterialEditorX = InMaterial->GetPartial<FMaterialBuildData>().EditorX;
		MaterialEditorX = -MaterialEditorX;
	}
	for (int32 ExpressionIndex = 0; ExpressionIndex < Expressions.Num(); ExpressionIndex++)
	{
		UMaterialExpression* Expression = Expressions[ExpressionIndex];
		if (Expression)
		{
			Expression->MaterialExpressionEditorX = -Expression->MaterialExpressionEditorX * PosScaling;
			Expression->MaterialExpressionEditorY *= PosScaling;
		}
	}
	for (int32 ExpressionIndex = 0; ExpressionIndex < Comments.Num(); ExpressionIndex++)
	{
		UMaterialExpressionComment* Comment = Comments[ExpressionIndex];
		if (Comment)
		{
			Comment->MaterialExpressionEditorX = (-Comment->MaterialExpressionEditorX - Comment->SizeX) * PosScaling;
			Comment->MaterialExpressionEditorY *= PosScaling;
			Comment->SizeX *= PosScaling;
			Comment->SizeY *= PosScaling;
		}
	}
}

void UE::MaterialBuild::FixCommentPositions(TConstArrayView<TObjectPtr<UMaterialExpressionComment>> Comments)
{
	// equivalent to 1/1.25 * 0.25 to get the amount that should have been used when first flipping
	const float SizeScaling = 0.2f;

	for (int32 Index = 0; Index < Comments.Num(); Index++)
	{
		UMaterialExpressionComment* Comment = Comments[Index];
		Comment->MaterialExpressionEditorX -= Comment->SizeX * SizeScaling;
	}
}

bool FMaterialBuildData::HasFlippedCoordinates()
{
	UMaterial& Owner = GetOwner();
	uint32 ReversedInputCount = 0;
	uint32 StandardInputCount = 0;

	const int32 MaterialEditorX = EditorX;
	// Check inputs to see if they are right of the root node
	for (int32 InputIndex = 0; InputIndex < MP_MAX; InputIndex++)
	{
		FExpressionInput* Input = GetExpressionInputForProperty((EMaterialProperty)InputIndex);
		if (Input && Input->Expression)
		{
			if (Input->Expression->MaterialExpressionEditorX > MaterialEditorX)
			{
				++ReversedInputCount;
			}
			else
			{
				++StandardInputCount;
			}
		}
	}

	// Can't be sure coords are flipped if most are set out correctly
	return ReversedInputCount > StandardInputCount;
}

bool UE::MaterialBuild::FixFeatureLevelNodesForSM6(TArray<UMaterialExpression*> const& InExpressions)
{
	bool bRequiredChange = false;
	for (int32 ExpressionIndex = 0; ExpressionIndex < InExpressions.Num(); ExpressionIndex++)
	{
		UMaterialExpressionFeatureLevelSwitch* Expression = Cast<UMaterialExpressionFeatureLevelSwitch>(InExpressions[ExpressionIndex]);
		if (Expression != nullptr)
		{
			FExpressionInput const& ExpressionSM5 = Expression->Inputs[ERHIFeatureLevel::SM5];
			FExpressionInput& ExpressionSM6 = Expression->Inputs[ERHIFeatureLevel::SM6];

			if (ExpressionSM5.IsConnected() && !ExpressionSM6.IsConnected())
			{
				ExpressionSM6.Connect(ExpressionSM5.OutputIndex, ExpressionSM5.Expression);
				bRequiredChange = true;
			}
		}
	}

	return bRequiredChange;
}

#endif //WITH_EDITORONLY_DATA


namespace UE::Materials::Private
{

struct FMaterialBuildAccess
{
#if WITH_EDITORONLY_DATA
	static void GatherCustomOutputExpressions(const FMaterialResource& Resource, TArray<UMaterialExpressionCustomOutput*>& OutCustomOutputs)
	{
		Resource.Material->GetPartial<FMaterialBuildData>().GetAllCustomOutputExpressions(OutCustomOutputs);
	}

	static void GatherExpressionsForCustomInterpolators(const FMaterialResource& Resource, TArray<UMaterialExpression*>& OutExpressions)
	{
		Resource.Material->GetPartial<FMaterialBuildData>().GetAllExpressionsForCustomInterpolators(OutExpressions);
	}

	static void SerializeEditorOnly(UMaterial& Material, FArchive& Ar)
	{
		if (Material.MaterialDomain == MD_Volume && Ar.IsLoading() && Ar.CustomVer(FRenderingObjectVersion::GUID) < FRenderingObjectVersion::VolumeExtinctionBecomesRGB)
		{
			// Note: we work on _DEPRECATED data because that will be used later to create the EditorOnly data in PostLoad().
			FMaterialBuildData& BuildData = Material.GetPartial<FMaterialBuildData>();
			if (BuildData.Opacity_DEPRECATED.IsConnected()) // Base material input cannot have default values so we only deal with connected expression
			{
				// Change expression output from the Opacity to SubSurfaceColor that is now representing RGB extinction. Leave opacity connected as it is unused now anyway
				BuildData.SubsurfaceColor_DEPRECATED.Connect(BuildData.Opacity_DEPRECATED.OutputIndex, BuildData.Opacity_DEPRECATED.Expression);
				// Now disconnect Opacity
				BuildData.Opacity_DEPRECATED.Expression = nullptr;

				// Now force the material to recompile and we use a hash of the original StateId.
				// This is to avoid having different StateId each time we load the material and to not forever recompile it,i.e. use a cached version.
				static constexpr FGuid VolumeExtinctionBecomesRGBConversionGuid(TEXT("2768E88D-9B58-4C53-9CB9-75696D1DF0CD"));
				Material.ReleaseResourcesAndMutateDDCKey(VolumeExtinctionBecomesRGBConversionGuid);
			}
		}
	}

	static void PostLoadEditorOnlyPre(UMaterial& Material)
	{
	const FPackageFileVersion UEVer = Material.GetLinkerUEVersion();
	const int32 RenderObjVer = Material.GetLinkerCustomVersion(FRenderingObjectVersion::GUID);
	const int32 UE5MainVer = Material.GetLinkerCustomVersion(FUE5MainStreamObjectVersion::GUID);

	UMaterialEditorOnlyData* EditorOnly = Material.GetEditorOnlyData();
	check(EditorOnly != nullptr);

	FMaterialBuildData& BuildData = Material.GetPartial<FMaterialBuildData>();

	MoveExpressionInput(BuildData.BaseColor_DEPRECATED, EditorOnly->BaseColor);
	MoveExpressionInput(BuildData.Metallic_DEPRECATED, EditorOnly->Metallic);
	MoveExpressionInput(BuildData.Specular_DEPRECATED, EditorOnly->Specular);
	MoveExpressionInput(BuildData.Roughness_DEPRECATED, EditorOnly->Roughness);
	MoveExpressionInput(BuildData.Anisotropy_DEPRECATED, EditorOnly->Anisotropy);
	MoveExpressionInput(BuildData.Normal_DEPRECATED, EditorOnly->Normal);
	MoveExpressionInput(BuildData.Tangent_DEPRECATED, EditorOnly->Tangent);
	MoveExpressionInput(BuildData.EmissiveColor_DEPRECATED, EditorOnly->EmissiveColor);
	MoveExpressionInput(BuildData.Tangent_DEPRECATED, EditorOnly->Tangent);
	MoveExpressionInput(BuildData.Opacity_DEPRECATED, EditorOnly->Opacity);
	MoveExpressionInput(BuildData.OpacityMask_DEPRECATED, EditorOnly->OpacityMask);
	MoveExpressionInput(BuildData.WorldPositionOffset_DEPRECATED, EditorOnly->WorldPositionOffset);
	MoveExpressionInput(BuildData.SubsurfaceColor_DEPRECATED, EditorOnly->SubsurfaceColor);
	MoveExpressionInput(BuildData.ClearCoat_DEPRECATED, EditorOnly->ClearCoat);
	MoveExpressionInput(BuildData.ClearCoatRoughness_DEPRECATED, EditorOnly->ClearCoatRoughness);
	MoveExpressionInput(BuildData.AmbientOcclusion_DEPRECATED, EditorOnly->AmbientOcclusion);
	MoveExpressionInput(BuildData.Refraction_DEPRECATED, EditorOnly->Refraction);
	MoveExpressionInput(BuildData.MaterialAttributes_DEPRECATED, EditorOnly->MaterialAttributes);
	MoveExpressionInput(BuildData.PixelDepthOffset_DEPRECATED, EditorOnly->PixelDepthOffset);
	MoveExpressionInput(BuildData.ShadingModelFromMaterialExpression_DEPRECATED, EditorOnly->ShadingModelFromMaterialExpression);
	MoveExpressionInput(BuildData.FrontMaterial_DEPRECATED, EditorOnly->FrontMaterial);
	for (int32 i = 0; i < 8; ++i)
	{
		MoveExpressionInput(BuildData.CustomizedUVs_DEPRECATED[i], EditorOnly->CustomizedUVs[i]);
	}

	DoMaterialAttributeReorder(&BuildData.DiffuseColor_DEPRECATED, UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&BuildData.SpecularColor_DEPRECATED, UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->BaseColor, UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->Metallic, UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->Specular, UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->Roughness, UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->Anisotropy, UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->Normal, UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->Tangent, UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->EmissiveColor, UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->Opacity, UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->OpacityMask, UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->WorldPositionOffset, UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->SubsurfaceColor, UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->ClearCoat, UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->ClearCoatRoughness, UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->AmbientOcclusion, UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->Refraction, UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->CustomizedUVs[0], UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->CustomizedUVs[1], UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->CustomizedUVs[2], UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->CustomizedUVs[3], UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->CustomizedUVs[4], UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->CustomizedUVs[5], UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->CustomizedUVs[6], UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->CustomizedUVs[7], UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->PixelDepthOffset, UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->ShadingModelFromMaterialExpression, UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->FrontMaterial, UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->SurfaceThickness, UEVer, RenderObjVer, UE5MainVer);
	DoMaterialAttributeReorder(&EditorOnly->Displacement, UEVer, RenderObjVer, UE5MainVer);

	if (BuildData.ParameterGroupData_DEPRECATED.Num() > 0)
	{
		ensure(EditorOnly->ParameterGroupData.Num() == 0);
		EditorOnly->ParameterGroupData = MoveTemp(BuildData.ParameterGroupData_DEPRECATED);
	}

	if (BuildData.Expressions_DEPRECATED.Num() > 0)
	{
		ensure(EditorOnly->ExpressionCollection.Expressions.Num() == 0);
		EditorOnly->ExpressionCollection.Expressions = MoveTemp(BuildData.Expressions_DEPRECATED);
	}

	if (BuildData.EditorComments_DEPRECATED.Num() > 0)
	{
		ensure(EditorOnly->ExpressionCollection.EditorComments.Num() == 0);
		EditorOnly->ExpressionCollection.EditorComments = MoveTemp(BuildData.EditorComments_DEPRECATED);
	}

	// Can't use new material compilation validations on existing materials.
	Material.bRelaxRuntimeVirtualTextureRestrictionsForOldContent = (UE5MainVer < FUE5MainStreamObjectVersion::RuntimeVirtualTextureMaterialValidation);

	}

	static void PostLoadEditorOnlyPost(UMaterial& Material)
	{
		const int32 UE5MainVer = Material.GetLinkerCustomVersion(FUE5MainStreamObjectVersion::GUID);
		if (Material.MaterialDomain == MD_Volume && UE5MainVer < FUE5MainStreamObjectVersion::MaterialHasIsUsedWithVolumetricCloudFlag)
		{
			FMaterialBuildData& BuildData = Material.GetPartial<FMaterialBuildData>();
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			Material.bUsedWithVolumetricCloud = BuildData.HasAnyExpressionsInMaterialAndFunctionsOfType<UMaterialExpressionCloudSampleAttribute>()
				|| BuildData.HasAnyExpressionsInMaterialAndFunctionsOfType<UMaterialExpressionVolumetricAdvancedMaterialOutput>()
				|| BuildData.HasAnyExpressionsInMaterialAndFunctionsOfType<UMaterialExpressionVolumetricAdvancedMaterialInput>();
			if (Material.bUsedWithVolumetricCloud)
			{
				static constexpr FGuid BackwardsCompatibilityUsedWithVolumetricCloudConversionGuid(TEXT("6F6336BF-D377-4FA5-9887-A7457BE6DE92"));
				Material.ReleaseResourcesAndMutateDDCKey(BackwardsCompatibilityUsedWithVolumetricCloudConversionGuid);
			}
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
		}
	}
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
	static int32 CompilePropertyAndSetMaterialProperty(const FMaterialResource& Resource, EMaterialProperty Property, FMaterialCompiler* Compiler, EShaderFrequency OverrideShaderFrequency, bool bUsePreviousFrameTime)
	{
	if (Compiler->ShouldStopTranslating())
	{
		return INDEX_NONE;
	}

	// needs to be called in this function!!
	// sets CurrentShaderFrequency
	Compiler->SetMaterialProperty(Property, OverrideShaderFrequency, bUsePreviousFrameTime);

	EShaderFrequency ShaderFrequency = Compiler->GetCurrentShaderFrequency();
	
	int32 SelectionColorIndex = INDEX_NONE;
	int32 SelectionColorToggle = INDEX_NONE;

	if (ShaderFrequency == SF_Pixel &&
		Resource.GetMaterialDomain() != MD_Volume &&
		Compiler->IsDevelopmentFeatureEnabled(NAME_SelectionColor))
	{
		// RGB stores SelectionColor value, A is toggle on/off switch for SelectionColor
		int32 SelectionColorVector = Compiler->VectorParameter(NAME_SelectionColor, FLinearColor::Transparent);
		SelectionColorIndex = Compiler->ComponentMask(SelectionColorVector, 1, 1, 1, 0);
		SelectionColorToggle = Compiler->ComponentMask(SelectionColorVector, 0, 0, 0, 1);
	}

	//Compile the material instance if we have one.
	UMaterialInterface* MaterialInterface = Resource.MaterialInstance ? static_cast<UMaterialInterface*>(Resource.MaterialInstance) : Resource.Material.Get();

	int32 Ret = INDEX_NONE;

	switch(Property)
	{
		case MP_EmissiveColor:
			if (SelectionColorIndex != INDEX_NONE)
			{
				// Alpha channel is used to as toggle between EmissiveColor and SelectionColor
				Ret = Compiler->Lerp(MaterialInterface->CompileProperty(Compiler, MP_EmissiveColor, MFCF_ForceCast), SelectionColorIndex, SelectionColorToggle);
			}
			else
			{
				Ret = MaterialInterface->CompileProperty(Compiler, MP_EmissiveColor);
			}
			break;

		case MP_DiffuseColor: 
			Ret = MaterialInterface->CompileProperty(Compiler, MP_DiffuseColor, MFCF_ForceCast);
			break;

		case MP_BaseColor: 
			Ret = MaterialInterface->CompileProperty(Compiler, MP_BaseColor, MFCF_ForceCast);
			break;

		case MP_Opacity:
		case MP_OpacityMask:
			// Force basic opaque surfaces to skip masked/translucent-only attributes.
			// Some features can force the material to create a masked variant which unintentionally runs this dormant code
			if (Resource.GetMaterialDomain() != MD_Surface || !IsOpaqueBlendMode(Resource.GetBlendMode()) || (Resource.GetShadingModels().IsLit() && !Resource.GetShadingModels().HasOnlyShadingModel(MSM_DefaultLit)))
			{
				Ret = MaterialInterface->CompileProperty(Compiler, Property);
			}
			else
			{
				Ret = FMaterialAttributeDefinitionMap::CompileDefaultExpression(Compiler, Property);
			}
			break;
		case MP_ShadingModel:
			Ret = MaterialInterface->CompileProperty(Compiler, Property);
			break;
		case MP_MaterialAttributes:
			Ret = MaterialInterface->CompileProperty(Compiler, Property);
			break;

		default:
			Ret = MaterialInterface->CompileProperty(Compiler, Property);
	};
	
	EMaterialValueType AttributeType = FMaterialAttributeDefinitionMap::GetValueType(Property);

	if (Ret != INDEX_NONE)
	{
		FMaterialUniformExpression* Expression = Compiler->GetParameterUniformExpression(Ret);

		if (Expression && Expression->IsConstant())
		{
			// Where possible we want to preserve constant expressions allowing default value checks
			EMaterialValueType ResultType = Compiler->GetParameterType(Ret);
			EMaterialValueType ExactAttributeType = (AttributeType == MCT_Float) ? MCT_Float1 : AttributeType;
			EMaterialValueType ExactResultType = (ResultType == MCT_Float) ? MCT_Float1 : ResultType;

			if (ExactAttributeType == ExactResultType)
			{
				return Ret;
			}
			else if (ResultType == MCT_Float || (ExactAttributeType == MCT_Float1 && ResultType & MCT_Float))
			{
				return Compiler->ComponentMask(Ret, true, ExactAttributeType >= MCT_Float2, ExactAttributeType >= MCT_Float3, ExactAttributeType >= MCT_Float4);
			}
		}
	}

	// MaterialAttributes are expected to give a void statement, don't need to cast that
	if (Property != MP_MaterialAttributes)
	{
		// Output should always be the right type for this property
		Ret = Compiler->ForceCast(Ret, AttributeType);
	}
	return Ret;
	}

	static int32 CompileCustomAttribute(const FMaterialResource& Resource, const FGuid& AttributeID, FMaterialCompiler* Compiler)
	{
		return Resource.Material->CompilePropertyEx(Compiler, AttributeID);
	}

	static void RemoveForcedDynamicStaticSwitches(const FMaterialResource& Resource, FStaticParameterSet& CompositedStaticParameters, EShaderPlatform Platform)
	{
		Resource.Material->GetPartial<FMaterialBuildData>().RemoveForcedDynamicStaticSwitches(CompositedStaticParameters, Platform);
	}

	static void PostLoadEditorPrePropagate(UMaterial& Material)
	{
		UMaterialEditorOnlyData* EditorOnly = Material.GetEditorOnlyData();
		check(EditorOnly != nullptr);
		FMaterialBuildData& BuildData = Material.GetPartial<FMaterialBuildData>();

		// Clean up any removed material expression classes. If running in editor, also release resources and mutate DDC key.
		if (const int32 NumDropped = EditorOnly->ExpressionCollection.Expressions.Remove(nullptr))
		{
			UE::MaterialInterface::Private::LogDroppedMaterialExpressions(&Material, NumDropped);

			if (GIsEditor)
			{
				// Expressions changed: mutate with a fixed guid, so the StateId is the same in every session until resaved
				static const FGuid RemovedNullExpressionsTransformationGuid(0x7E03AE12, 0x94C64B51, 0xB3F29DA7, 0x5C18D064);
				Material.ReleaseResourcesAndMutateDDCKey(RemovedNullExpressionsTransformationGuid);
			}
		}

		if (!Material.StateId.IsValid())
		{
			// Fixup for some legacy content
			// This path means recompiling every time the material is loaded until it is saved
			FPlatformMisc::CreateGuid(Material.StateId);
		}

		Material.BackwardsCompatibilityInputConversion();
		Material.BackwardsCompatibilityVirtualTextureOutputConversion();
		Material.BackwardsCompatibilityDecalConversion();

		// Capture whether this material arrived with the legacy assume opaque flag set.
		BuildData.bCanMaskedBeAssumedOpaqueWasSet = Material.bCanMaskedBeAssumedOpaque;

		if (GMaterialsThatNeedSamplerFixup.Get(&Material))
		{
			GMaterialsThatNeedSamplerFixup.Clear(&Material);
			for (UMaterialExpression* Expression : BuildData.GetExpressions())
			{
				UMaterialExpressionTextureBase* TextureExpression = Cast<UMaterialExpressionTextureBase>(Expression);
				if (TextureExpression && TextureExpression->Texture)
				{
					switch (TextureExpression->Texture->CompressionSettings)
					{
					case TC_Normalmap:
						TextureExpression->SamplerType = SAMPLERTYPE_Normal;
						break;

					case TC_Grayscale:
						TextureExpression->SamplerType = TextureExpression->Texture->SRGB ? SAMPLERTYPE_Grayscale : SAMPLERTYPE_LinearGrayscale;
						break;

					case TC_Masks:
						TextureExpression->SamplerType = SAMPLERTYPE_Masks;
						break;

					case TC_Alpha:
						TextureExpression->SamplerType = SAMPLERTYPE_Alpha;
						break;
					default:
						TextureExpression->SamplerType = TextureExpression->Texture->SRGB ? SAMPLERTYPE_Color : SAMPLERTYPE_LinearColor;
						break;
					}
				}
			}
		}
	}

	static void PostLoadEditorPostPropagate(UMaterial& Material)
	{
		const int32 FortMainVer = Material.GetLinkerCustomVersion(FFortniteMainBranchObjectVersion::GUID);

		// cooked materials will not have any expressions in them, so this will obliterate the saved cached expression data
		if (!Material.GetOutermost()->bIsCookedForEditor)
		{
			// Fix up if we are missing expressions
			if (Material.GetPartial<FMaterialBuildData>().GetExpressions().Num() == 0)
			{
				if (FMaterialEditorBridge::InitExpressions)
				{
					FMaterialEditorBridge::InitExpressions(&Material);
				}
			}
			Material.UpdateCachedExpressionData();
		}
		else
		{
#if WITH_EDITORONLY_DATA
			// cooked materials will need to update their expressions, but not their cached expression data.
			UpdateTransientExpressionData(Material);
#endif
		}

		// Convert UMaterialExpressionSubstrateSlabBSDF::bUseSSSDiffution into UMaterialExpressionSubstrateSlabBSDF::SubSurfaceType
		if (Substrate::IsSubstrateEnabled())
		{
			if (FortMainVer < FFortniteMainBranchObjectVersion::AddMaterialSubstrateSubsurfaceType)
			{
				ConvertSlabExpressionMaterialSubSurfaceType(Material.GetPartial<FMaterialBuildData>().GetExpressions(), Material.BlendMode, Material.bIsThinSurface);
			}

			if (FortMainVer < FFortniteMainBranchObjectVersion::ConvertGlintDensity)
			{
				ConvertSlabExpressionGlintDensity(&Material);
			}

			// Substrate materials conversion needs to be done after expressions are cached, otherwise material function won't have
			// valid inputs in certain cases
			if (Material.ConvertMaterialToSubstrateMaterial(true /*bAllowEmptyMaterialUpdate*/))
			{
				// Call PropagateDataToMaterialProxy in order to propagate Subsurface profiles and specular profiles data to the material proxy
				Material.PropagateDataToMaterialProxy();
			}
		}

		// Avoid running the following checks when running cooks
		if (!IsRunningCookCommandlet())
		{
			if (Material.FloatPrecisionMode == EMaterialFloatPrecisionMode::MFPM_Half && Material.GetLinkerCustomVersion(FFortniteReleaseBranchCustomObjectVersion::GUID) < FFortniteReleaseBranchCustomObjectVersion::MaterialHalfPrecisionFixup)
			{
				if (UE::ShaderCompiler::GetDefaultShaderFloatPrecisionOverride(GetFeatureLevelShaderPlatform(ERHIFeatureLevel::ES3_1)) == UE::ShaderCompiler::EShaderFloatPrecisionOverride::Full)
				{
					// Choosing 'Use Half Precision' on a per material property in the Material Editor was not working as intended when the cvar r.Mobile.FloatPrecisionMode=2 (it was a no-op)
					// With this option now fixed, we revert this material's Float Precision option from Half --> Default to maintain the generated code the same and avoid performance/visual regressions
					Material.FloatPrecisionMode = EMaterialFloatPrecisionMode::MFPM_Default;

					const FText FloatPrecisionModeSelectedOnMaterial =
						FText::Format(LOCTEXT("MapCheck_Message_MaterialUseHalfPrecisionCheck",
							"Material {0} had the option \"Use Half Precision\" from Float Precision Mode checked. This option was not working as intended before so it's being reverted to Default to maintain previous behaviour."),
							FText::FromName(Material.GetFName()));

					FMessageLog("MapCheck").Warning()
						->AddToken(FTextToken::Create(FloatPrecisionModeSelectedOnMaterial))
						->AddToken(FActionToken::Create(LOCTEXT("MapCheck_SaveMaterialWithDefaultFloatingPointPrecision", "Please save the material to keep this change"),
							LOCTEXT("MapCheck_SaveMaterialWithDefaultFloatingPointPrecision_Desc", "Reverts this material precision from Half -> Default to preserve previous behaviour and saves it"),
							FOnActionTokenExecuted::CreateWeakLambda(&Material, [&Material]()
								{
									Material.Modify();
									Material.MarkPackageDirty();
									UPackage* Package = Material.GetOutermost();

									FSavePackageArgs SaveArgs;
									SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;

									const FString PackageFilename = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
									UPackage::SavePackage(Package, &Material, *PackageFilename, SaveArgs);
								})));
				}
			}
		}
	}

	static void PostLoadEditorPostCollections(UMaterial& Material)
	{
		const int32 UE5MainVer = Material.GetLinkerCustomVersion(FUE5MainStreamObjectVersion::GUID);
		UMaterialEditorOnlyData* EditorOnly = Material.GetEditorOnlyData();
		check(EditorOnly != nullptr);

		if (GMaterialsThatNeedExpressionsFlipped.Get(&Material))
		{
			GMaterialsThatNeedExpressionsFlipped.Clear(&Material);
			UE::MaterialBuild::FlipExpressionPositions(Material.GetPartial<FMaterialBuildData>().GetExpressions(), EditorOnly->ExpressionCollection.EditorComments, true, &Material);
		}
		else if (GMaterialsThatNeedCoordinateCheck.Get(&Material))
		{
			GMaterialsThatNeedCoordinateCheck.Clear(&Material);
			if (Material.GetPartial<FMaterialBuildData>().HasFlippedCoordinates())
			{
				UE::MaterialBuild::FlipExpressionPositions(Material.GetPartial<FMaterialBuildData>().GetExpressions(), EditorOnly->ExpressionCollection.EditorComments, false, &Material);
			}
			UE::MaterialBuild::FixCommentPositions(EditorOnly->ExpressionCollection.EditorComments);
		}
		else if (GMaterialsThatNeedCommentFix.Get(&Material))
		{
			GMaterialsThatNeedCommentFix.Clear(&Material);
			UE::MaterialBuild::FixCommentPositions(EditorOnly->ExpressionCollection.EditorComments);
		}

		if (GMaterialsThatNeedFeatureLevelSM6Fix.Get(&Material))
		{
			GMaterialsThatNeedFeatureLevelSM6Fix.Clear(&Material);
			if (UE::MaterialBuild::FixFeatureLevelNodesForSM6(EditorOnly->ExpressionCollection.Expressions))
			{
				// Change this guid if you change the conversion logic.
				static constexpr FGuid BackwardsCompatibilityFeatureLevelSM6ConversionGuid(TEXT("FC75DED7-2FB3-463B-B56C-8295871A340C"));
				Material.ReleaseResourcesAndMutateDDCKey(BackwardsCompatibilityFeatureLevelSM6ConversionGuid);
			}
		}

		// Before, refraction was only enabled when the refraction pin was plugged in.
		// Now it is enabled only when not OFF. Otherwise:
		//    - if plugged the pin override the physically based material refraction
		//    - if unplugged the refraction is converted from the material F0.
		if (UE5MainVer < FUE5MainStreamObjectVersion::MaterialRefractionModeNone)
		{
			const bool bRefractionPinPluggedIn = Material.IsRefractionPinPluggedIn(EditorOnly);

			// Update to the new variable, accounting for the old default value.
			Material.RefractionMethod = Material.RefractionMode_DEPRECATED;

			if (!bRefractionPinPluggedIn)
			{
				// The root node refraction pin was not plugged in so set refraction mode as none.
				// We do this for all domains and blending modes (translucent, opaque, etc).
				Material.RefractionMethod = RM_None;

				// Need to mutate since UPROPERTY like bUsesDistortion is changed and shaders need to recompile.
				static constexpr FGuid MaterialRefractionModeOFFConversionGuid(TEXT("094C0316-EA95-4B39-A3FA-CA126A92989B"));
				Material.ReleaseResourcesAndMutateDDCKey(MaterialRefractionModeOFFConversionGuid);
			}
			// else keep the current refraction mode.
		}
	}

	static void BackwardsCompatibilityInputConversion(UMaterial& Material)
	{
	if( Material.ShadingModel != MSM_Unlit )
	{
		FMaterialBuildData& BuildData = Material.GetPartial<FMaterialBuildData>();
		UMaterialEditorOnlyData* EditorOnly = Material.GetEditorOnlyData();
		bool bIsDS = BuildData.DiffuseColor_DEPRECATED.IsConnected() || BuildData.SpecularColor_DEPRECATED.IsConnected();
		bool bIsBMS = EditorOnly->BaseColor.IsConnected() || EditorOnly->Metallic.IsConnected() || EditorOnly->Specular.IsConnected();

		if( bIsDS && !bIsBMS )
		{
			// ConvertFromDiffSpec
			if (!GConvertFromDiffSpecMaterialFunction)
			{
				GConvertFromDiffSpecMaterialFunction = LoadObject< UMaterialFunction >(nullptr, TEXT("/Engine/Functions/Engine_MaterialFunctions01/Shading/ConvertFromDiffSpec.ConvertFromDiffSpec"), nullptr, LOAD_None, nullptr);
				checkf(GConvertFromDiffSpecMaterialFunction, TEXT("Cannot load ConvertFromDiffSpec"));
				GConvertFromDiffSpecMaterialFunction->AddToRoot();
				check(!GConvertFromDiffSpecMaterialFunction->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad));
			}

			check( GConvertFromDiffSpecMaterialFunction );

			UMaterialExpressionMaterialFunctionCall* FunctionExpression = NewObject<UMaterialExpressionMaterialFunctionCall>(&Material);
			EditorOnly->ExpressionCollection.Expressions.Add( FunctionExpression );

			FunctionExpression->MaterialExpressionEditorX += 200;

			FunctionExpression->MaterialFunction = GConvertFromDiffSpecMaterialFunction;
			FunctionExpression->UpdateFromFunctionResource();

			if( BuildData.DiffuseColor_DEPRECATED.IsConnected() )
			{
				FunctionExpression->GetInput(0)->Connect( BuildData.DiffuseColor_DEPRECATED.OutputIndex, BuildData.DiffuseColor_DEPRECATED.Expression );
			}

			if( BuildData.SpecularColor_DEPRECATED.IsConnected() )
			{
				FunctionExpression->GetInput(1)->Connect( BuildData.SpecularColor_DEPRECATED.OutputIndex, BuildData.SpecularColor_DEPRECATED.Expression );
			}

			EditorOnly->BaseColor.Connect( 0, FunctionExpression );
			EditorOnly->Metallic.Connect( 1, FunctionExpression );
			EditorOnly->Specular.Connect( 2, FunctionExpression );
		}
	}
	}

	static void BackwardsCompatibilityVirtualTextureOutputConversion(UMaterial& Material)
	{
	// Remove MD_RuntimeVirtualTexture support and replace with an explicit UMaterialExpressionRuntimeVirtualTextureOutput.
	if (Material.MaterialDomain == MD_RuntimeVirtualTexture)
	{
		// Change this guid if you change the conversion code below
		static constexpr FGuid BackwardsCompatibilityVirtualTextureOutputConversionGuid(TEXT("BABD7074-001F-4FC2-BDE5-3A0C436F4414"));

		UMaterialEditorOnlyData* EditorOnly = Material.GetEditorOnlyData();

		Material.MaterialDomain = MD_Surface;

		if (!Material.bUseMaterialAttributes)
		{
			const FMaterialBuildData& BuildData = Material.GetPartial<FMaterialBuildData>();
			// Create a new UMaterialExpressionRuntimeVirtualTextureOutput node and route the old material attribute output to it.
			UMaterialExpressionRuntimeVirtualTextureOutput* OutputExpression = NewObject<UMaterialExpressionRuntimeVirtualTextureOutput>(&Material);
			EditorOnly->ExpressionCollection.Expressions.Add(OutputExpression);

			OutputExpression->MaterialExpressionEditorX = BuildData.EditorX;
			OutputExpression->MaterialExpressionEditorY = BuildData.EditorY - 300;

			if (EditorOnly->BaseColor.IsConnected())
			{
				OutputExpression->GetInput(0)->Connect(EditorOnly->BaseColor.OutputIndex, EditorOnly->BaseColor.Expression);
			}
			if (EditorOnly->Specular.IsConnected())
			{
				OutputExpression->GetInput(1)->Connect(EditorOnly->Specular.OutputIndex, EditorOnly->Specular.Expression);
			}
			if (EditorOnly->Roughness.IsConnected())
			{
				OutputExpression->GetInput(2)->Connect(EditorOnly->Roughness.OutputIndex, EditorOnly->Roughness.Expression);
			}
			if (EditorOnly->Normal.IsConnected())
			{
				if (Material.bTangentSpaceNormal)
				{
					OutputExpression->GetInput(3)->Connect(EditorOnly->Normal.OutputIndex, EditorOnly->Normal.Expression);
				}
				else
				{
					// Apply the tangent space to world transform that would be applied in the material output.
					UMaterialExpressionTransform* TransformExpression = NewObject<UMaterialExpressionTransform>(&Material);
					EditorOnly->ExpressionCollection.Expressions.Add(TransformExpression);

					TransformExpression->MaterialExpressionEditorX = BuildData.EditorX - 300;
					TransformExpression->MaterialExpressionEditorY = BuildData.EditorY - 300;
					TransformExpression->TransformSourceType = TRANSFORMSOURCE_Tangent;
					TransformExpression->TransformType = TRANSFORM_World;
					TransformExpression->Input.Connect(EditorOnly->Normal.OutputIndex, EditorOnly->Normal.Expression);

					OutputExpression->GetInput(3)->Connect(0, TransformExpression);
				}
			}
			if (EditorOnly->Opacity.IsConnected())
			{
				OutputExpression->GetInput(5)->Connect(EditorOnly->Opacity.OutputIndex, EditorOnly->Opacity.Expression);
			}

			if (!IsOpaqueBlendMode(Material.BlendMode))
			{
				// Full alpha blend modes were mostly/always used with MD_RuntimeVirtualTexture to allow pin connections.
				// But we will assume the intention for any associated MD_Surface output is opaque or alpha mask and force convert here.
				if (EditorOnly->Opacity.IsConnected())
				{
					EditorOnly->OpacityMask.Connect(EditorOnly->Opacity.OutputIndex, EditorOnly->Opacity.Expression);
					EditorOnly->Opacity.Expression = nullptr;
				}
				Material.BlendMode = EditorOnly->OpacityMask.IsConnected() ? BLEND_Masked : BLEND_Opaque;
				Material.bCanMaskedBeAssumedOpaque = !EditorOnly->OpacityMask.Expression && !(EditorOnly->OpacityMask.UseConstant && EditorOnly->OpacityMask.Constant < 0.999f);
			}
		}

		// Recompile after changes with a guid representing the conversion applied here.
		Material.ReleaseResourcesAndMutateDDCKey(BackwardsCompatibilityVirtualTextureOutputConversionGuid);
	}
	}

	static void BackwardsCompatibilityDecalConversion(UMaterial& Material)
	{
	if (GMaterialsThatNeedDecalFix.Get(&Material))
	{
		// Change this guid if you change the conversion code below
		static constexpr FGuid BackwardsCompatibilityDecalConversionGuid(TEXT("352069F8-1B8C-406A-9B88-6946BCDF2C10"));
		
		UMaterialEditorOnlyData* EditorOnly = Material.GetEditorOnlyData();

		GMaterialsThatNeedDecalFix.Clear(&Material);

		// Move stain and alpha composite setting into material blend mode.
		if (Material.DecalBlendMode == DBM_AlphaComposite)
		{
			Material.BlendMode = BLEND_AlphaComposite;
		}
		else if (Material.DecalBlendMode == DBM_Stain)
		{
			Material.BlendMode = BLEND_Modulate;
		}
		else
		{
			Material.BlendMode = BLEND_Translucent;
		}

		// Disconnect outputs according to old DBuffer blend mode.
		if (Material.DecalBlendMode == DBM_DBuffer_Normal || Material.DecalBlendMode == DBM_DBuffer_Roughness || Material.DecalBlendMode == DBM_DBuffer_NormalRoughness)
		{
			EditorOnly->BaseColor.Expression = nullptr;
		}
		if (Material.DecalBlendMode == DBM_DBuffer_Color || Material.DecalBlendMode == DBM_DBuffer_Roughness || Material.DecalBlendMode == DBM_DBuffer_ColorRoughness || Material.DecalBlendMode == DBM_AlphaComposite)
		{
			EditorOnly->Normal.Expression = nullptr;
		}
		if (Material.DecalBlendMode == DBM_DBuffer_Color || Material.DecalBlendMode == DBM_DBuffer_Normal || Material.DecalBlendMode == DBM_DBuffer_ColorNormal)
		{
			EditorOnly->Roughness.Expression = EditorOnly->Specular.Expression = EditorOnly->Metallic.Expression = nullptr;
		}

		// Previously translucent decals used default values in all unconnected attributes (except for normal).
		// For backwards compatibility we connect those attributes with defaults.
		if (Material.DecalBlendMode == DBM_Translucent || Material.DecalBlendMode == DBM_AlphaComposite || Material.DecalBlendMode == DBM_Stain)
		{
			const FMaterialBuildData& BuildData = Material.GetPartial<FMaterialBuildData>();
			if (!EditorOnly->BaseColor.IsConnected() || !EditorOnly->Metallic.IsConnected())
			{
				UMaterialExpressionConstant* Expression = NewObject<UMaterialExpressionConstant>(&Material);
				EditorOnly->ExpressionCollection.Expressions.Add(Expression);

				Expression->MaterialExpressionEditorX = BuildData.EditorX - 100;
				Expression->MaterialExpressionEditorY = BuildData.EditorY - 120;
				Expression->R = 0.f;

				if (!EditorOnly->BaseColor.IsConnected())
				{
					EditorOnly->BaseColor.Connect(0, Expression);
				}
				if (!EditorOnly->Metallic.IsConnected())
				{
					EditorOnly->Metallic.Connect(0, Expression);
				}
			}

			if (!EditorOnly->Roughness.IsConnected() || !EditorOnly->Specular.IsConnected())
			{
				UMaterialExpressionConstant* Expression = NewObject<UMaterialExpressionConstant>(&Material);
				EditorOnly->ExpressionCollection.Expressions.Add(Expression);

				Expression->MaterialExpressionEditorX = BuildData.EditorX - 100;
				Expression->MaterialExpressionEditorY = BuildData.EditorY - 60;
				Expression->R = .5f;

				if (!EditorOnly->Roughness.IsConnected())
				{
					EditorOnly->Roughness.Connect(0, Expression);
				}
				if (!EditorOnly->Specular.IsConnected())
				{
					EditorOnly->Specular.Connect(0, Expression);
				}
			}
		}

		// Recompile after changes with a guid representing the conversion applied here.
		Material.ReleaseResourcesAndMutateDDCKey(BackwardsCompatibilityDecalConversionGuid);
	}
	}

	static bool ConvertToSubstrate(UMaterial& Material, bool bAllowEmptyMaterialUpdate, bool bRequestedByUser)
	{
	/*
	* The data flow for legacy material conversion node that can be used in isolation is as such:
	*
	* --- Conversion time - UMaterial::ConvertMaterialToSubstrateMaterial()
	*     Shading model => legacy node setup (shading model from expression? relink input : otherwise set the shading model on the conversion node itself)
	*
	* --- GatherSubstrateMaterialInfo
	*     Send back what is the shading model used, or if it is "from expression"
	*
	* --- UMaterial::RebuildShadingModelField()
	*     Set material Domain, ShadingModel and ShadingModels according to the returned value from GatherSubstrateMaterialInfo gathered from the graph.
	*     Those values are not authorable but do enable shading models via defines from the HLSLTranslator. Seeing them being correct also helps to understand and debug.
	*
	* --- Material instance shading model override
	*     Overridden from the HLSLTranslator when detected by comparing base and instanced materials.
	*/
	if (!Substrate::IsSubstrateEnabled())
	{
		return false;
	}

	UMaterialEditorOnlyData* EditorOnly = Material.GetEditorOnlyData();

	// * If the current material has already been converted & versioned, skip the conversion. 
	// * Store the current version of Substrate's auto-conversion
	//   This allows to version the conversion, and safely update auto-converted materials if they have been saved.
	// * If no conversion was needed, the conversion version is set to 0, to avoid rerunning this function
	if ((EditorOnly->SubstrateConversionVersion == GetSubstrateConversionVersion() || EditorOnly->SubstrateConversionVersion == GetSubstrateNoConversionVersion()) && EditorOnly->SubstrateVersion == GetSubstrateVersion() && !bRequestedByUser)
	{
		return false;
	}
	else if (bRequestedByUser && EditorOnly->FrontMaterial.IsConnected())
	{
		Material.GetPartial<FMaterialBuildData>().RebuildShadingModelField();
		return false; // We do not convert if the front material pin has is already connected.
	}
	else if(Substrate::IsHiddenMaterialAssetConversionEnabled() && !bRequestedByUser)
	{
		Material.GetPartial<FMaterialBuildData>().RebuildShadingModelField();
		return false; // This is to work with ShouldAllowSubstrateReset. So that a material authored with IsHiddenMaterialAssetConversionEnabled using the root node inputs can then be converted to substrate.
	}

	// Store current node post from the root node.
	FMaterialBuildData& BuildData = Material.GetPartial<FMaterialBuildData>();
	int32 CurrentNodePosX = BuildData.EditorX;
	int32 ConstantNodePosX = BuildData.EditorX;
	int32 ConstantNodePosY = BuildData.EditorY;
	const int32 TranslationOffsetX = 350.0f;
	auto SetPosXAndMoveReferenceToTheRight = [&](UMaterialExpression* Node)
	{
		Node->MaterialExpressionEditorX = CurrentNodePosX;
		CurrentNodePosX += TranslationOffsetX;
	};
	auto ReplaceNodeAndMoveToTheRight = [&](UMaterialExpression* NodeToReplace, UMaterialExpression* NewNode)
	{
		NewNode->MaterialExpressionEditorX = NodeToReplace->MaterialExpressionEditorX;
		NewNode->MaterialExpressionEditorY = NodeToReplace->MaterialExpressionEditorY;
		NodeToReplace->MaterialExpressionEditorX = NewNode->MaterialExpressionEditorX + TranslationOffsetX;
		CurrentNodePosX = FMath::Max(NodeToReplace->MaterialExpressionEditorX + TranslationOffsetX, CurrentNodePosX);
	};
	auto BeginConstantNodeLayout = [&]()
	{
		// Leave some space for constants
		CurrentNodePosX += TranslationOffsetX;
	};
	auto LaydownConstant = [&](UMaterialExpression* Node)
	{
		// Position the constant on the constant column, each one on top of each other
		Node->MaterialExpressionEditorX = ConstantNodePosX;
		Node->MaterialExpressionEditorY = ConstantNodePosY;
		ConstantNodePosY += Node->IsA<UMaterialExpressionConstant>() ? 80 : 200;
	};

	// Recommendation: use the non indexed version whenever possible. However, indexed version are mandatory for material function which do not have explicit input.
	auto ConnectionToIndexed = [](auto& OldNodeInput, UMaterialExpression* NewNode, uint32 NewInputIndex, uint32 OperationType = SUBSTRATE_MOVE_CONNECTION)
	{
		if (OldNodeInput.IsConnected())
		{
			NewNode->GetInput(NewInputIndex)->Connect(OldNodeInput.OutputIndex, OldNodeInput.Expression);
			if (OperationType == SUBSTRATE_MOVE_CONNECTION)
			{
				OldNodeInput.Expression = nullptr;
			}
		}
	};
	auto ConnectionTo = [](auto& OldNodeInput, FExpressionInput& NewNodeInput, uint32 OperationType = SUBSTRATE_MOVE_CONNECTION)
	{
		if (OldNodeInput.IsConnected())
		{
			NewNodeInput.Connect(OldNodeInput.OutputIndex, OldNodeInput.Expression);
			if (OperationType == SUBSTRATE_MOVE_CONNECTION)
			{
				OldNodeInput.Expression = nullptr;
			}
		}
	};
	auto ScalarMatInputConnectionToIndexed = [&](FScalarMaterialInput& OldNodeInput, UMaterialExpression* NewNode, uint32 NewInputIndex, EMaterialProperty Property, uint32 OperationType = SUBSTRATE_MOVE_CONNECTION)
	{
		FVector4f DefaultPinValue = FMaterialAttributeDefinitionMap::GetDefaultValue(Property);

		if (OldNodeInput.IsConnected())
		{
			ConnectionToIndexed(OldNodeInput, NewNode, NewInputIndex, OperationType);
		}
		else if (OldNodeInput.UseConstant && DefaultPinValue.X != OldNodeInput.Constant)
		{
			UMaterialExpressionConstant* ExpressionConstant = NewObject<UMaterialExpressionConstant>(&Material);
			ExpressionConstant->Material = &Material;
			EditorOnly->ExpressionCollection.AddExpression(ExpressionConstant);
			ExpressionConstant->R = OldNodeInput.Constant;
			NewNode->GetInput(NewInputIndex)->Connect(0, ExpressionConstant);
			if (OperationType == SUBSTRATE_MOVE_CONNECTION)
			{
				OldNodeInput.Expression = nullptr;
			}
			LaydownConstant(ExpressionConstant);
		}
	};
	auto ScalarMatInputConnectionTo = [&](FScalarMaterialInput& OldNodeInput, FExpressionInput& NewNodeInput, EMaterialProperty Property, uint32 OperationType = SUBSTRATE_MOVE_CONNECTION)
	{
		FVector4f DefaultPinValue = FMaterialAttributeDefinitionMap::GetDefaultValue(Property);

		if (OldNodeInput.IsConnected())
		{
			ConnectionTo(OldNodeInput, NewNodeInput, OperationType);
		}
		else if (OldNodeInput.UseConstant && DefaultPinValue.X != OldNodeInput.Constant)
		{
			UMaterialExpressionConstant* ExpressionConstant = NewObject<UMaterialExpressionConstant>(&Material);
			ExpressionConstant->Material = &Material;
			EditorOnly->ExpressionCollection.AddExpression(ExpressionConstant);
			ExpressionConstant->R = OldNodeInput.Constant;
			NewNodeInput.Connect(0, ExpressionConstant);
			if (OperationType == SUBSTRATE_MOVE_CONNECTION)
			{
				OldNodeInput.Expression = nullptr;
			}
			LaydownConstant(ExpressionConstant);
		}
	};
	auto ColorMatInputConnectionToIndexed = [&](FColorMaterialInput& OldNodeInput, UMaterialExpression* NewNode, uint32 NewInputIndex, EMaterialProperty Property, uint32 OperationType = SUBSTRATE_MOVE_CONNECTION)
	{
		FVector4f DefaultPinValue = FMaterialAttributeDefinitionMap::GetDefaultValue(Property);
		FLinearColor DefaultPinLinearColor = FLinearColor(DefaultPinValue.X, DefaultPinValue.Y, DefaultPinValue.Z);
		FLinearColor CurrentPinLinearColor = OldNodeInput.Constant;

		if (OldNodeInput.IsConnected())
		{
			ConnectionToIndexed(OldNodeInput, NewNode, NewInputIndex, OperationType);
		}
		else if (OldNodeInput.UseConstant && DefaultPinLinearColor != CurrentPinLinearColor)
		{
			UMaterialExpressionConstant3Vector* ExpressionConstant = NewObject<UMaterialExpressionConstant3Vector>(&Material);
			ExpressionConstant->Material = &Material;
			EditorOnly->ExpressionCollection.AddExpression(ExpressionConstant);
			ExpressionConstant->Constant = CurrentPinLinearColor;
			NewNode->GetInput(NewInputIndex)->Connect(0, ExpressionConstant);
			if (OperationType == SUBSTRATE_MOVE_CONNECTION)
			{
				OldNodeInput.Expression = nullptr;
			}
			LaydownConstant(ExpressionConstant);
		}
	};
	auto ColorMatInputConnectionTo = [&](FColorMaterialInput& OldNodeInput, FExpressionInput& NewNodeInput, EMaterialProperty Property, uint32 OperationType = SUBSTRATE_MOVE_CONNECTION)
	{
		FVector4f DefaultPinValue = FMaterialAttributeDefinitionMap::GetDefaultValue(Property);
		FLinearColor DefaultPinLinearColor = FLinearColor(DefaultPinValue.X, DefaultPinValue.Y, DefaultPinValue.Z);
		FLinearColor CurrentPinLinearColor = OldNodeInput.Constant;

		if (OldNodeInput.IsConnected())
		{
			ConnectionTo(OldNodeInput, NewNodeInput, OperationType);
		}
		else if (OldNodeInput.UseConstant && DefaultPinLinearColor != CurrentPinLinearColor)
		{
			UMaterialExpressionConstant3Vector* ExpressionConstant = NewObject<UMaterialExpressionConstant3Vector>(&Material);
			ExpressionConstant->Material = &Material;
			EditorOnly->ExpressionCollection.AddExpression(ExpressionConstant);
			ExpressionConstant->Constant = CurrentPinLinearColor;
			NewNodeInput.Connect(0, ExpressionConstant);
			if (OperationType == SUBSTRATE_MOVE_CONNECTION)
			{
				OldNodeInput.Expression = nullptr;
			}
			LaydownConstant(ExpressionConstant);
		}
	};
	auto Vector3MatInputConnectionToIndexed = [&](FVectorMaterialInput& OldNodeInput, UMaterialExpression* NewNode, uint32 NewInputIndex, EMaterialProperty Property, uint32 OperationType = SUBSTRATE_MOVE_CONNECTION)
	{
		FVector4f DefaultPinValue = FMaterialAttributeDefinitionMap::GetDefaultValue(Property);
		FVector3f DefaultPinVec3f = FVector3f(DefaultPinValue.X, DefaultPinValue.Y, DefaultPinValue.Z);
		FVector3f CurrentPinVec3f = FVector3f(OldNodeInput.Constant.X, OldNodeInput.Constant.Y, OldNodeInput.Constant.Z);

		if (OldNodeInput.IsConnected())
		{
			ConnectionToIndexed(OldNodeInput, NewNode, NewInputIndex, OperationType);
		}
		else if (OldNodeInput.UseConstant && DefaultPinVec3f != CurrentPinVec3f)
		{
			UMaterialExpressionConstant3Vector* ExpressionConstant = NewObject<UMaterialExpressionConstant3Vector>(&Material);
			ExpressionConstant->Material = &Material;
			EditorOnly->ExpressionCollection.AddExpression(ExpressionConstant);
			ExpressionConstant->Constant = CurrentPinVec3f;
			NewNode->GetInput(NewInputIndex)->Connect(0, ExpressionConstant);
			if (OperationType == SUBSTRATE_MOVE_CONNECTION)
			{
				OldNodeInput.Expression = nullptr;
			}
			LaydownConstant(ExpressionConstant);
		}
	};
	auto Vector3MatInputConnectionTo = [&](FVectorMaterialInput& OldNodeInput, FExpressionInput& NewNodeInput, EMaterialProperty Property, uint32 OperationType = SUBSTRATE_MOVE_CONNECTION)
	{
		FVector4f DefaultPinValue = FMaterialAttributeDefinitionMap::GetDefaultValue(Property);
		FVector3f DefaultPinVec3f = FVector3f(DefaultPinValue.X, DefaultPinValue.Y, DefaultPinValue.Z);
		FVector3f CurrentPinVec3f = FVector3f(OldNodeInput.Constant.X, OldNodeInput.Constant.Y, OldNodeInput.Constant.Z);

		if (OldNodeInput.IsConnected())
		{
			ConnectionTo(OldNodeInput, NewNodeInput, OperationType);
		}
		else if (OldNodeInput.UseConstant && DefaultPinVec3f != CurrentPinVec3f)
		{
			UMaterialExpressionConstant3Vector* ExpressionConstant = NewObject<UMaterialExpressionConstant3Vector>(&Material);
			ExpressionConstant->Material = &Material;
			EditorOnly->ExpressionCollection.AddExpression(ExpressionConstant);
			ExpressionConstant->Constant = CurrentPinVec3f;
			NewNodeInput.Connect(0, ExpressionConstant);
			if (OperationType == SUBSTRATE_MOVE_CONNECTION)
			{
				OldNodeInput.Expression = nullptr;
			}
			LaydownConstant(ExpressionConstant);
		}
	};

	bool bCustomNodesGathered = false;
	UMaterialExpressionThinTranslucentMaterialOutput* ThinTranslucentOutput = nullptr;
	UMaterialExpressionSingleLayerWaterMaterialOutput* SingleLayerWaterOutput = nullptr;
	UMaterialExpressionClearCoatNormalCustomOutput* ClearCoatBottomNormalOutput = nullptr;
	UMaterialExpressionTangentOutput* TangentOutput = nullptr;
	auto GatherCustomNodes = [&]()
	{
		if (!bCustomNodesGathered)
		{
			bCustomNodesGathered = true;
			TArray<class UMaterialExpressionCustomOutput*> CustomOutputExpressions;
			BuildData.GetAllCustomOutputExpressions(CustomOutputExpressions);
			for (UMaterialExpressionCustomOutput* Expression : CustomOutputExpressions)
			{
				// Gather custom output for thin translucency
				if (ThinTranslucentOutput == nullptr && Cast<UMaterialExpressionThinTranslucentMaterialOutput>(Expression))
				{
					ThinTranslucentOutput = Cast<UMaterialExpressionThinTranslucentMaterialOutput>(Expression);
				}

				// Gather custom output for single layer water
				if (SingleLayerWaterOutput == nullptr && Cast<UMaterialExpressionSingleLayerWaterMaterialOutput>(Expression))
				{
					SingleLayerWaterOutput = Cast<UMaterialExpressionSingleLayerWaterMaterialOutput>(Expression);
				}

				// Gather custom output for clear coat
				if (ClearCoatBottomNormalOutput == nullptr && Cast<UMaterialExpressionClearCoatNormalCustomOutput>(Expression))
				{
					ClearCoatBottomNormalOutput = Cast<UMaterialExpressionClearCoatNormalCustomOutput>(Expression);
				}

				// Gather custom output for tangent (unused atm)
				if (TangentOutput == nullptr && Cast<UMaterialExpressionTangentOutput>(Expression))
				{
					TangentOutput = Cast<UMaterialExpressionTangentOutput>(Expression);
				}

				if (ThinTranslucentOutput && SingleLayerWaterOutput && ClearCoatBottomNormalOutput && TangentOutput)
				{
					break;
				}
			}
		}
	};

	bool bInvalidateShader = false;
	bool bEmptyShader = false;
	// We only convert materials to substrate when IsHiddenMaterialAssetConversionEnabled is false.
	// However, we do run the Substrate conversion/update code to make sure material with FrontMaterial plugged in are still converted.
	if (Substrate::IsSubstrateEnabled() && (!Substrate::IsHiddenMaterialAssetConversionEnabled() || bRequestedByUser))
	{
		BeginConstantNodeLayout();

		// SSS Profile
		const bool bHasShadingModelMixture		= Material.ShadingModels.CountShadingModels() > 1;
		const bool bRequireSubsurfacePasses		= Material.ShadingModels.HasShadingModel(MSM_SubsurfaceProfile) || Material.ShadingModels.HasShadingModel(MSM_Subsurface) || Material.ShadingModels.HasShadingModel(MSM_PreintegratedSkin) || Material.ShadingModels.HasShadingModel(MSM_Eye);
		const bool bRequireNoSubsurfaceProfile	= !bHasShadingModelMixture && (Material.ShadingModel == MSM_Subsurface || Material.ShadingModel == MSM_PreintegratedSkin); // Insure there is no profile, as this would take priority otherwise

		// Empty material (i.e., material without any expression) can be 'patched' with UE4Legacy's MF in order to have correct visuals by default
		const bool bUpdateEmptyMaterial = bAllowEmptyMaterialUpdate && !Material.bUseMaterialAttributes && !EditorOnly->FrontMaterial.IsConnected() && Material.GetPartial<FMaterialBuildData>().GetExpressions().IsEmpty();

		bool bRelinkCustomOutputNodes = false;
		UMaterialExpressionSubstrateShadingModels* ConvertNode = nullptr;
		// Connect all the legacy pin into the conversion node
		{
			const bool bHasAnySubstrateNodes = BuildData.HasAnyExpressionsInMaterialAndFunctionsOfType<UMaterialExpressionSubstrateBSDF>();
			if (Material.bUseMaterialAttributes && EditorOnly->MaterialAttributes.Expression && !EditorOnly->FrontMaterial.IsConnected() && !EditorOnly->MaterialAttributes.Expression->IsResultSubstrateMaterial(EditorOnly->MaterialAttributes.OutputIndex, {}) && !bHasAnySubstrateNodes) // M_Rifle cause issues there
			{
				UMaterialExpressionSubstrateConvertMaterialAttributes* ConvertAttributeNode = NewObject<UMaterialExpressionSubstrateConvertMaterialAttributes>(&Material);
				EditorOnly->ExpressionCollection.AddExpression(ConvertAttributeNode);
				ConvertAttributeNode->Material = &Material;
				SetPosXAndMoveReferenceToTheRight(ConvertAttributeNode);
				ConvertAttributeNode->SubsurfaceProfile = bRequireNoSubsurfaceProfile ? nullptr : Material.GetPartial<FMaterialInterfaceEngineData>().SubsurfaceProfile;

				// * Copy the material attribute connection to the conversion node.
				// * Leave the material attribute existing connection plugged to the root node, 
				//   so that other input (PixelDepthOffset, WorldPositionOffset, ...) get pull 
				//   from the material attributes node
				ConnectionTo(EditorOnly->MaterialAttributes, ConvertAttributeNode->MaterialAttributes, SUBSTRATE_COPY_CONNECTION);

				// Reconnect custom output to material attribute conversion node
				{
					check(ConvertAttributeNode);
					GatherCustomNodes();

					if (SingleLayerWaterOutput)
					{
						ConnectionTo(SingleLayerWaterOutput->ScatteringCoefficients,	ConvertAttributeNode->WaterScatteringCoefficients);
						ConnectionTo(SingleLayerWaterOutput->AbsorptionCoefficients,	ConvertAttributeNode->WaterAbsorptionCoefficients);
						ConnectionTo(SingleLayerWaterOutput->PhaseG,					ConvertAttributeNode->WaterPhaseG);
						ConnectionTo(SingleLayerWaterOutput->ColorScaleBehindWater,		ConvertAttributeNode->ColorScaleBehindWater);
					}
				}

				// If the graph contains a 'tangent output' node and uses 'eye' shading model, we add the custom tangent to the material attribute list
				const bool bRequireCustomTangent = Material.ShadingModels.HasShadingModel(MSM_Eye) && TangentOutput;
				if (bRequireCustomTangent)
				{
					const FGuid MaterialAttributeGuid = FMaterialAttributeDefinitionMap::GetID(MP_MaterialAttributes);
					const FGuid CustomEyeTangentGuid = FMaterialAttributeDefinitionMap::GetCustomAttributeID(TEXT("CustomEyeTangent"));

					UMaterialExpressionSetMaterialAttributes* SetAttributesNode = NewObject<UMaterialExpressionSetMaterialAttributes>(&Material);
					EditorOnly->ExpressionCollection.AddExpression(SetAttributesNode); // Add the SetAttributesNode to ensure the MaterialAttribute input are correctly tracked & cached
					SetAttributesNode->Material = &Material;
					SetAttributesNode->Inputs[0].Connect(0, EditorOnly->MaterialAttributes.Expression);
					SetAttributesNode->AttributeSetTypes.Add(CustomEyeTangentGuid);
					SetAttributesNode->Inputs.Add(TangentOutput->Input);

					// Connect to conversion node
					ConvertAttributeNode->MaterialAttributes.Connect(0, SetAttributesNode);

					// Connect to root node
					EditorOnly->MaterialAttributes.Connect(0, SetAttributesNode);
				}

				// Connect converted Substrate data to root node
				EditorOnly->FrontMaterial.Connect(0, ConvertAttributeNode);

				// Shading Model
				// * either use the shader graph expression 
				// * or add a constant shading model
				if (Material.ShadingModel == MSM_FromMaterialExpression)
				{
					ConvertAttributeNode->ShadingModelOverride = MSM_FromMaterialExpression;
				}
				else
				{
					// Store Substrate shading model of the converted material. 
					check(Material.ShadingModels.CountShadingModels() == 1);
					ConvertAttributeNode->ShadingModelOverride = Material.ShadingModel;

					// Apply is thin surface if needed
					if (Material.ShadingModel == MSM_TwoSidedFoliage)
					{
						Material.bIsThinSurface = true;
					}
				}

				if (Material.MaterialDomain == MD_DeferredDecal)
				{
					// For now we don't enforce shading model since it could be driven by expression and we don't have much 
					// control on this, but only DefaultLit should be supported.

					// Now pass through the convert to decal node, which flag the material as SSM_Decal, which will set the domain to Decal.
					UMaterialExpressionSubstrateConvertToDecal* ConvertToDecalNode = NewObject<UMaterialExpressionSubstrateConvertToDecal>(&Material);
					EditorOnly->ExpressionCollection.AddExpression(ConvertToDecalNode);
					ConvertAttributeNode->Material = &Material;
					ReplaceNodeAndMoveToTheRight(ConvertAttributeNode, ConvertToDecalNode);
					ConvertToDecalNode->DecalMaterial.Connect(0, ConvertAttributeNode);

					EditorOnly->FrontMaterial.Connect(0, ConvertToDecalNode);
				}

				Material.BlendMode = ConvertLegacyBlendMode(Material.BlendMode, Material.ShadingModels);
				Material.RefractionCoverageMode = RCM_CoverageIgnored;
				bInvalidateShader = true;
			}
			else if (bUpdateEmptyMaterial)
			{
				// Empty material: Create by default a slab node
				UMaterialFunction* DefaultMF = LoadObject<UMaterialFunction>(nullptr, TEXT("/Engine/Functions/Substrate/SMF_UE4Legacy.SMF_UE4Legacy")); 
				if (DefaultMF)
				{
					DefaultMF->UpdateFromFunctionResource();
					DefaultMF->PostEditChange();
					DefaultMF->ConditionalPostLoad();

					UMaterialExpressionMaterialFunctionCall* MFCallNode = NewObject<UMaterialExpressionMaterialFunctionCall>(&Material);
					if (MFCallNode->SetMaterialFunction(DefaultMF))
					{
						// This is needed for input/output expressions to be set correctly, otherwise compilation will fail.
						EditorOnly->ExpressionCollection.AddExpression(MFCallNode);

						SetPosXAndMoveReferenceToTheRight(MFCallNode);
						EditorOnly->FrontMaterial.Connect(0, MFCallNode);

						MFCallNode->UpdateFromFunctionResource();
						MFCallNode->PostEditChange();
						MFCallNode->ConditionalPostLoad();

						ColorMatInputConnectionToIndexed(EditorOnly->BaseColor,		MFCallNode, 0, MP_BaseColor);
						ScalarMatInputConnectionToIndexed(EditorOnly->Metallic,		MFCallNode, 1, MP_Metallic);
						ScalarMatInputConnectionToIndexed(EditorOnly->Specular,		MFCallNode, 2, MP_Specular);
						ScalarMatInputConnectionToIndexed(EditorOnly->Roughness,	MFCallNode, 3, MP_Roughness);
						Vector3MatInputConnectionToIndexed(EditorOnly->Normal,		MFCallNode, 4, MP_Normal);
						ColorMatInputConnectionToIndexed(EditorOnly->EmissiveColor,	MFCallNode, 5, MP_EmissiveColor);
						ScalarMatInputConnectionToIndexed(EditorOnly->Opacity,		MFCallNode, 6, MP_Opacity);
					}
				}
				else
				{
					// Or if it cannot be found, a slab node
					UMaterialExpressionSubstrateSlabBSDF* SlabNode = NewObject<UMaterialExpressionSubstrateSlabBSDF>(&Material);
					EditorOnly->ExpressionCollection.AddExpression(SlabNode);
					SlabNode->Material = &Material;
					SetPosXAndMoveReferenceToTheRight(SlabNode);
					EditorOnly->FrontMaterial.Connect(0, SlabNode);
				}
				bRelinkCustomOutputNodes = false;
				bInvalidateShader = true;
				bEmptyShader = true;
			}
			else if (!Material.bUseMaterialAttributes && !EditorOnly->FrontMaterial.IsConnected() && !bHasAnySubstrateNodes)
			{
				if (Material.MaterialDomain == MD_Surface)
				{
					ConvertNode = NewObject<UMaterialExpressionSubstrateShadingModels>(&Material);
					EditorOnly->ExpressionCollection.AddExpression(ConvertNode); // Add the SetAttributesNode to ensure the MaterialAttribute input are correctly tracked & cached
					ConvertNode->Material = &Material;
					SetPosXAndMoveReferenceToTheRight(ConvertNode);
					ConvertNode->SubsurfaceProfile = bRequireNoSubsurfaceProfile ? nullptr : Material.GetPartial<FMaterialInterfaceEngineData>().SubsurfaceProfile;
					ColorMatInputConnectionTo(EditorOnly->BaseColor,			ConvertNode->BaseColor,			MP_BaseColor);
					ScalarMatInputConnectionTo(EditorOnly->Metallic,			ConvertNode->Metallic,			MP_Metallic);
					ScalarMatInputConnectionTo(EditorOnly->Specular,			ConvertNode->Specular,			MP_Specular);
					ScalarMatInputConnectionTo(EditorOnly->Roughness,			ConvertNode->Roughness,			MP_Roughness);
					ScalarMatInputConnectionTo(EditorOnly->Anisotropy,			ConvertNode->Anisotropy,		MP_Anisotropy);
					ColorMatInputConnectionTo(EditorOnly->EmissiveColor,		ConvertNode->EmissiveColor,		MP_EmissiveColor);
					Vector3MatInputConnectionTo(EditorOnly->Normal,				ConvertNode->Normal,			MP_Normal, SUBSTRATE_COPY_CONNECTION);
					Vector3MatInputConnectionTo(EditorOnly->Tangent,			ConvertNode->Tangent,			MP_Tangent);
					ColorMatInputConnectionTo(EditorOnly->SubsurfaceColor,		ConvertNode->SubSurfaceColor,	MP_SubsurfaceColor);
					ScalarMatInputConnectionTo(EditorOnly->ClearCoat,			ConvertNode->ClearCoat,			MP_CustomData0);
					ScalarMatInputConnectionTo(EditorOnly->ClearCoatRoughness,	ConvertNode->ClearCoatRoughness,MP_CustomData1);
					ScalarMatInputConnectionTo(EditorOnly->Opacity,				ConvertNode->Opacity,			MP_Opacity, SUBSTRATE_COPY_CONNECTION);	// We only copy, to keep Opacity on the root node in case BLEND_AlphaComposite is selected.
					bRelinkCustomOutputNodes = true;
			
					// Shading Model
					// * either use the shader graph expression 
					// * or add a constant shading model
					if (Material.ShadingModel == MSM_FromMaterialExpression)
					{
						if (!EditorOnly->ShadingModelFromMaterialExpression.IsConnected())
						{
							ConvertNode->ShadingModelOverride = MSM_DefaultLit;
						}
						else
						{
							// Reconnect the shading model expression. 
							// Note: assign the expression directly, as using ConvertNode->GetInput(19)->Connect(..) causes the expression to not be assigned
							ConvertNode->ShadingModel.Connect(EditorOnly->ShadingModelFromMaterialExpression.OutputIndex, EditorOnly->ShadingModelFromMaterialExpression.Expression);
						}

						// Store Substrate shading model of the converted material. 
						GatherCustomNodes();
						if (SingleLayerWaterOutput)
						{
							Material.ShadingModels.AddShadingModel(MSM_SingleLayerWater);
						}

						check(Material.ShadingModels.CountShadingModels() >= 1);
					}
					else
					{
						ConvertNode->ShadingModelOverride = Material.ShadingModel;
						check(Material.ShadingModels.CountShadingModels() == 1);

						if (Material.ShadingModel == MSM_TwoSidedFoliage)
						{
							Material.bIsThinSurface = true;
						}
					}

					EditorOnly->FrontMaterial.Connect(0, ConvertNode);

					bInvalidateShader = true;
				}
				else if (Material.MaterialDomain == MD_Volume)
				{
					UMaterialExpressionSubstrateVolumetricFogCloudBSDF* VolBSDF = NewObject<UMaterialExpressionSubstrateVolumetricFogCloudBSDF>(&Material);
					EditorOnly->ExpressionCollection.AddExpression(VolBSDF);
					VolBSDF->Material = &Material;
					SetPosXAndMoveReferenceToTheRight(VolBSDF);
					ColorMatInputConnectionTo(EditorOnly->BaseColor,		VolBSDF->Albedo,			MP_BaseColor);	
					ColorMatInputConnectionTo(EditorOnly->SubsurfaceColor,	VolBSDF->Extinction,		MP_SubsurfaceColor);
					ColorMatInputConnectionTo(EditorOnly->EmissiveColor,	VolBSDF->EmissiveColor,		MP_EmissiveColor);	
					ScalarMatInputConnectionTo(EditorOnly->AmbientOcclusion,VolBSDF->AmbientOcclusion,	MP_AmbientOcclusion);

					VolBSDF->bEmissiveOnly = Material.ShadingModel == MSM_Unlit;

					// SUBSTRATE_TODO remove the VolumetricAdvancedOutput node and add the input onto FogCloudBSDF even if only used by the cloud renderer?
					EditorOnly->FrontMaterial.Connect(0, VolBSDF);
					bInvalidateShader = true;
				}
				else if (Material.MaterialDomain == MD_LightFunction)
				{
					// Some materials don't have their shading mode set correctly to Unlit. Since only Unlit is supported, forcing it here.
					Material.ShadingModel = MSM_Unlit;
					Material.ShadingModels.ClearShadingModels();
					Material.ShadingModels.AddShadingModel(MSM_Unlit);

					// Only Emissive & Opacity are valid input for PostProcess material
					UMaterialExpressionSubstrateLightFunction* LightFunctionNode = NewObject<UMaterialExpressionSubstrateLightFunction>(&Material);
					EditorOnly->ExpressionCollection.AddExpression(LightFunctionNode);
					LightFunctionNode->Material = &Material;
					SetPosXAndMoveReferenceToTheRight(LightFunctionNode);
					ColorMatInputConnectionTo(EditorOnly->EmissiveColor, LightFunctionNode->Color, MP_EmissiveColor);

					EditorOnly->FrontMaterial.Connect(0, LightFunctionNode);
					bInvalidateShader = true;
				}
				else if (Material.MaterialDomain == MD_PostProcess)
				{
					// Some materials don't have their shading mode set correctly to Unlit. Since only Unlit is supported, forcing it here.
					Material.ShadingModel = MSM_Unlit;
					Material.ShadingModels.ClearShadingModels();
					Material.ShadingModels.AddShadingModel(MSM_Unlit);

					if (Material.MaterialDomain == MD_PostProcess && !Material.IsPostProcessMaterialOutputingAlpha())
					{
						Material.BlendMode = BLEND_Opaque;
					}

					UMaterialExpressionSubstratePostProcess* PostProcNode = NewObject<UMaterialExpressionSubstratePostProcess>(&Material);
					EditorOnly->ExpressionCollection.AddExpression(PostProcNode);
					PostProcNode->Material = &Material;
					SetPosXAndMoveReferenceToTheRight(PostProcNode);

					ColorMatInputConnectionTo(EditorOnly->EmissiveColor, PostProcNode->Color, MP_EmissiveColor);
					ScalarMatInputConnectionTo(EditorOnly->Opacity, PostProcNode->Opacity, MP_Opacity, SUBSTRATE_COPY_CONNECTION);	// We only copy, to keep Opacity on the root node in case BLEND_AlphaComposite is selected.

					EditorOnly->FrontMaterial.Connect(0, PostProcNode);
					bInvalidateShader = true;
				}
				else if (Material.MaterialDomain == MD_DeferredDecal)
				{
					// Some decal materials don't have their shading mode set correctly to DefaultLit. Since only DefaultLit is supported, forcing it here.
					Material.ShadingModel = MSM_DefaultLit;
					Material.ShadingModels.ClearShadingModels();
					Material.ShadingModels.AddShadingModel(MSM_DefaultLit);

					ConvertNode = NewObject<UMaterialExpressionSubstrateShadingModels>(&Material);
					EditorOnly->ExpressionCollection.AddExpression(ConvertNode);
					ConvertNode->Material = &Material;
					SetPosXAndMoveReferenceToTheRight(ConvertNode);
					ColorMatInputConnectionTo(EditorOnly->BaseColor,			ConvertNode->BaseColor,			MP_BaseColor);
					ScalarMatInputConnectionTo(EditorOnly->Metallic,			ConvertNode->Metallic,			MP_Metallic);
					ScalarMatInputConnectionTo(EditorOnly->Specular,			ConvertNode->Specular,			MP_Specular);
					ScalarMatInputConnectionTo(EditorOnly->Roughness,			ConvertNode->Roughness,			MP_Roughness);
					ScalarMatInputConnectionTo(EditorOnly->Anisotropy,			ConvertNode->Anisotropy,		MP_Anisotropy);
					ColorMatInputConnectionTo(EditorOnly->EmissiveColor,		ConvertNode->EmissiveColor,		MP_EmissiveColor);
					Vector3MatInputConnectionTo(EditorOnly->Normal,				ConvertNode->Normal,			MP_Normal, SUBSTRATE_COPY_CONNECTION);
					Vector3MatInputConnectionTo(EditorOnly->Tangent,			ConvertNode->Tangent,			MP_Tangent);
					ColorMatInputConnectionTo(EditorOnly->SubsurfaceColor,		ConvertNode->SubSurfaceColor,	MP_SubsurfaceColor);
					ScalarMatInputConnectionTo(EditorOnly->ClearCoat,			ConvertNode->ClearCoat,			MP_CustomData0);
					ScalarMatInputConnectionTo(EditorOnly->ClearCoatRoughness,	ConvertNode->ClearCoatRoughness,MP_CustomData1);
					ScalarMatInputConnectionTo(EditorOnly->Opacity,				ConvertNode->Opacity,			MP_Opacity, SUBSTRATE_COPY_CONNECTION);	// We only copy, to keep Opacity on the root node in case BLEND_AlphaComposite is selected.

					// Add constant for the Unlit shading model
					ConvertNode->ShadingModelOverride = Material.ShadingModel;
					check(Material.ShadingModels.CountShadingModels() == 1);

					// Now pass through the convert to decal node, which flag the material as SSM_Decal, which will set the domain to Decal.
					UMaterialExpressionSubstrateConvertToDecal* ConvertToDecalNode= NewObject<UMaterialExpressionSubstrateConvertToDecal>(&Material);
					EditorOnly->ExpressionCollection.AddExpression(ConvertToDecalNode);
					ConvertToDecalNode->Material = &Material;
					ReplaceNodeAndMoveToTheRight(ConvertToDecalNode, ConvertNode);
					ConvertToDecalNode->DecalMaterial.Connect(0, ConvertNode);

					EditorOnly->FrontMaterial.Connect(0, ConvertToDecalNode);
					bInvalidateShader = true;
				}
				else if (Material.MaterialDomain == MD_UI)
				{
					// Some materials don't have their shading mode set correctly to Unlit. Since only Unlit is supported, forcing it here.
					Material.ShadingModel = MSM_Unlit;
					Material.ShadingModels.ClearShadingModels();
					Material.ShadingModels.AddShadingModel(MSM_Unlit);

					UMaterialExpressionSubstrateUI* UINode = NewObject<UMaterialExpressionSubstrateUI>(&Material);
					EditorOnly->ExpressionCollection.AddExpression(UINode);
					UINode->Material = &Material;
					SetPosXAndMoveReferenceToTheRight(UINode);
					ColorMatInputConnectionTo(EditorOnly->EmissiveColor,UINode->Color,	MP_EmissiveColor);
					ScalarMatInputConnectionTo(EditorOnly->Opacity,		UINode->Opacity,MP_Opacity, SUBSTRATE_COPY_CONNECTION);	// We only copy, to keep Opacity on the root node in case BLEND_AlphaComposite is selected.

					EditorOnly->FrontMaterial.Connect(0, UINode);
					bInvalidateShader = true;
				}

				Material.BlendMode = ConvertLegacyBlendMode(Material.BlendMode, Material.ShadingModels);
				Material.RefractionCoverageMode = RCM_CoverageIgnored;
			}
		}

		if (bRelinkCustomOutputNodes)
		{
			check(ConvertNode);
			GatherCustomNodes();

			if (ThinTranslucentOutput)
			{
				FExpressionInput* TransmittanceColorInput = &ThinTranslucentOutput->TransmittanceColor;
				FExpressionInput* ThinTranslucentSurfaceCoverageInput = &ThinTranslucentOutput->SurfaceCoverage;
				if (TransmittanceColorInput && TransmittanceColorInput->IsConnected())
				{
					ConvertNode->TransmittanceColor.Connect(TransmittanceColorInput->OutputIndex, TransmittanceColorInput->Expression);
				}
				if (ThinTranslucentSurfaceCoverageInput && ThinTranslucentSurfaceCoverageInput->IsConnected())
				{
					ConvertNode->ThinTranslucentSurfaceCoverage.Connect(ThinTranslucentSurfaceCoverageInput->OutputIndex, ThinTranslucentSurfaceCoverageInput->Expression);
				}
			}
			if (SingleLayerWaterOutput)
			{
				ConnectionTo(SingleLayerWaterOutput->ScatteringCoefficients,	ConvertNode->WaterScatteringCoefficients);
				ConnectionTo(SingleLayerWaterOutput->AbsorptionCoefficients,	ConvertNode->WaterAbsorptionCoefficients);
				ConnectionTo(SingleLayerWaterOutput->PhaseG,					ConvertNode->WaterPhaseG);
				ConnectionTo(SingleLayerWaterOutput->ColorScaleBehindWater,		ConvertNode->ColorScaleBehindWater);
			}
			if (ClearCoatBottomNormalOutput)
			{
				ConnectionTo(ClearCoatBottomNormalOutput->Input, ConvertNode->ClearCoatNormal, SUBSTRATE_COPY_CONNECTION);
			}
			if (TangentOutput)
			{
				ConnectionTo(TangentOutput->Input, ConvertNode->Tangent, SUBSTRATE_COPY_CONNECTION);
			}
		}
	}

	// Glint conversion parametrization
	if (EditorOnly->SubstrateVersion < 0)
	{
		// This is now done in ConvertSlabExpressionGlintDensity() during the material's PostLoad() function
		// This conversion change SubstrateVersion from -1 -> 0
	}
	//else if (EditorOnly->SubstrateVersion < 1)
	//{ [...] }

	if (bInvalidateShader)
	{
		// Now force the material to recompile and we use a hash of the original StateId.
		// This is to avoid having different StateId each time we load the material and to not forever recompile it, i.e. use a cached version.
		static constexpr FGuid LegacyToSubstrateConversionGuid(TEXT("0DAD35FE-21AE-4274-8B41-6C9D47285D8A"));
		Material.ReleaseResourcesAndMutateDDCKey(LegacyToSubstrateConversionGuid);
	}

	// For rebuild the shading mode since we have change it
	BuildData.RebuildShadingModelField();

	if (bInvalidateShader)
	{
		// Set the root node position.
		BuildData.EditorX = CurrentNodePosX;

		// We might have moved connections above so update the CachedExpressionData from the EditorOnly connection data (ground truth).
		Material.UpdateCachedExpressionData();
	}

	// Store the versions, 
	if (bInvalidateShader)
	{
		// 1. Store current Substrate version
		EditorOnly->SubstrateVersion = GetSubstrateVersion();

		// 2. Store current Substrate conversion version
		const bool bIsUpToDate = EditorOnly->SubstrateConversionVersion == GetSubstrateNoConversionVersion() || EditorOnly->SubstrateConversionVersion == GetSubstrateConversionVersion();
		if (!bIsUpToDate)
		{
			if (bEmptyShader) // == new shader
			{
				EditorOnly->SubstrateConversionVersion = GetSubstrateNoConversionVersion();
			}
			else // == Converted shader
			{
				EditorOnly->SubstrateConversionVersion = GetSubstrateConversionVersion();
				EditorOnly->bIsSubsutrateAutoConvertedAndNotSaved = true;
			}
		}
	}

	return bInvalidateShader;
	}

	static void UpdateCachedExpressionData(UMaterial& Material)
	{
		//@note FH: temporary preemptive PostLoad until zenloader load ordering improvements
		Material.ConditionalPostLoad();

		TRACE_CPUPROFILER_EVENT_SCOPE(UMaterial::UpdateCachedExpressionData);

		if (Material.bLoadedCachedExpressionData)
		{
			const FMaterialCachedExpressionData& UsedCachedData = Material.GetCachedExpressionData();
			// Try to always use Editor Only Data textures in Editor, if it exists
			if (UsedCachedData.EditorOnlyData->EditorReferencedDefaultTextures.Num() != 0)
			{
				Material.ReferencedDefaultTextures = UsedCachedData.EditorOnlyData->EditorReferencedDefaultTextures;
			}

			// Don't need to rebuild cached data if it was serialized
			return;
		}

		FMaterialCachedExpressionData* LocalCachedExpressionData = new FMaterialCachedExpressionData();

		// Run graph analysis to harvest material information used to select which shader permutations are needed to be generated (e.g. detect what material properties are written to
		// taking under consideration the presence of static switches to select among two input subgraphs).
		LocalCachedExpressionData->AnalyzeMaterial(Material);

		if (LocalCachedExpressionData->bHasMaterialLayers)
		{
			// Set all layers as linked to parent (there is no parent for base UMaterials)
			LocalCachedExpressionData->EditorOnlyData->MaterialLayers.LinkAllLayersToParent();
		}

		LocalCachedExpressionData->Validate(Material);

		if (Substrate::IsSubstrateEnabled())
		{
			UMaterialEditorOnlyData* EditorOnly = Material.GetEditorOnlyData();
			FSubstrateMaterialInfo SubstrateMaterialInfo = GetSubstrateMaterialInfo(EditorOnly);
			UpdatePropertyConnectedMask(SubstrateMaterialInfo, LocalCachedExpressionData);
		}

		// Render commands in flight may still read the data being replaced.
		if (Material.CachedExpressionData)
		{
			WaitForRenderingThreadBeforeReplacingCachedExpressionData();
		}

		Material.CachedExpressionData.Reset(LocalCachedExpressionData);
		Material.EditorOnlyData->CachedExpressionData = LocalCachedExpressionData->EditorOnlyData;
		Material.ReferencedDefaultTextures = Material.CachedExpressionData->EditorOnlyData->EditorReferencedDefaultTextures;

		UE::Materials::GetMaterialHost().NotifyReferencedTextureChanged(&Material);
	}

	static void PostEditChangePropertyInternal(UMaterial& Material, FPropertyChangedEvent& PropertyChangedEvent, int32 EffectOnShadersInt)
	{
		const UMaterial::EPostEditChangeEffectOnShaders EffectOnShaders = static_cast<UMaterial::EPostEditChangeEffectOnShaders>(EffectOnShadersInt);
	// Native callers can skip PreEditChange. Record cancellation before callbacks can read modified source; preserve duplicate handling below.
	if (PropertyChangedEvent.ChangeType != EPropertyChangeType::Duplicate)
	{
		FMaterialAsyncCacheTracker::Get().CancelForEdit(Material);
	}

	// PreEditChange is not enforced to be called before PostEditChange.
	// CacheResourceShadersForRendering if called will cause a rendering thread race condition with a debug mechanism (bDeletedThroughDeferredCleanup) if there is no flush or
	// FMaterialUpdateContext present.
	FlushRenderingCommands();

	Material.UMaterialInterface::PostEditChangeProperty(PropertyChangedEvent);

	FProperty* PropertyThatChanged = PropertyChangedEvent.Property;

	// Duplicate notifications bypass recompilation below. Finish any remaining pending cache; edits that notified PreEditChange were already cancelled.
	if (PropertyChangedEvent.ChangeType == EPropertyChangeType::Duplicate)
	{
		Material.FinishPendingShaderMaps();
	}

	//Cancel any current compilation jobs that are in flight for this material.
	Material.CancelOutstandingCompilation();

	const UMaterialEditorOnlyData* EditorOnly = Material.GetEditorOnlyData();

	if (Substrate::IsSubstrateEnabled() && ShouldAllowSubstrateReset(EditorOnly))
	{
		// If a modification is made to the material, revert the auto-conversion version, to mark the material as 'edited'
		const bool bResetConversionVersion = PropertyThatChanged != nullptr || PropertyChangedEvent.ChangeType != EPropertyChangeType::Unspecified;
		if (bResetConversionVersion && EditorOnly)
		{
			Material.GetEditorOnlyData()->ResetSubstrateConversionVersion();
		}

		// Apply Substrate material conversion if needed.
		// For imported materials, the conversion won't happen during the PostLoad() phase. 
		// Usually material importers create material by code, and then calls PostEditChange(), which calls PostEditChangeProperty()
		// This late conversion ensures that imported materials are converted properly with Substrate.
		if (!IsMaterialAlreadyConvertedToSubstrate(&Material, EditorOnly))
		{
			Material.ConvertMaterialToSubstrateMaterial(false /*bAllowEmptyMaterialUpdate*/);
		}
	}

	// Check for distortion in material 
	Material.bUsesDistortion = Material.RefractionMethod != RM_None;

	// If BLEND_TranslucentColoredTransmittance is selected while Substrate is not enabled, force BLEND_Translucent blend mode
	if (!Substrate::IsSubstrateEnabled() && Material.BlendMode == BLEND_TranslucentColoredTransmittance)
	{
		Material.BlendMode = BLEND_Translucent;
	}

	bool bRequiresCompilation = true;
	if( PropertyThatChanged ) 
	{
		// Don't recompile the material if we only changed the PhysMaterial property.
		if (PropertyThatChanged->GetName() == TEXT("PhysMaterial") || PropertyThatChanged->GetName() == TEXT("PhysMaterialMask") || PropertyThatChanged->GetName() == TEXT("PhysicalMaterialMap"))
		{
			bRequiresCompilation = false;
		}
	}

	Material.TranslucencyDirectionalLightingIntensity = FMath::Clamp(Material.TranslucencyDirectionalLightingIntensity, .1f, 10.0f);

	// Don't want to recompile after a duplicate because it's just been done by PostLoad, nor during interactive changes to prevent constant recompilation while spinning properties.
	if( PropertyChangedEvent.ChangeType == EPropertyChangeType::Duplicate || PropertyChangedEvent.ChangeType == EPropertyChangeType::Interactive )
	{
		bRequiresCompilation = false;
	}
	
	if (bRequiresCompilation)
	{
		Material.UpdateCachedExpressionData();

		// When redirecting an object pointer, we trust that the DDC hash will detect the change and that we don't need to force a recompile.
		const bool bRegenerateId = PropertyChangedEvent.ChangeType != EPropertyChangeType::Redirected && EffectOnShaders != UMaterial::EPostEditChangeEffectOnShaders::DoesNotInvalidate;
		Material.CacheResourceShadersForRendering(bRegenerateId, EMaterialShaderPrecompileMode::None);

		// Ensure that the ReferencedTextureGuids array is up to date.
		if (GIsEditor)
		{
			Material.UpdateLightmassTextureTracking();
		}

		// Ensure that any components with static elements using this material have their render state recreated
		// so changes are propagated to them. The preview material is only applied to the preview mesh component,
		// and that reregister is handled by the material editor.
		if (!Material.bIsPreviewMaterial && !Material.bIsFunctionPreviewMaterial && !Material.bIsMaterialEditorStatsMaterial)
		{
			UE::Materials::GetMaterialHost().RecreateAllRenderStates();
		}
	}

	// The edit is done, unless interactive, so the caches its notifications cancelled can begin again: those of this material if it
	// did not recompile above, and those of its instances.
	if (PropertyChangedEvent.ChangeType != EPropertyChangeType::Interactive)
	{
		FMaterialAsyncCacheTracker::Get().RecacheCancelledFor(Material);
	}

	// needed for UMaterial as it doesn't have the InitResources() override where this is called
	Material.PropagateDataToMaterialProxy();

	// many property changes can require rebuild of graph so always mark as changed
	// not interested in PostEditChange calls though as the graph may have instigated it
	if (PropertyThatChanged && Material.GetPartial<FMaterialBuildData>().MaterialGraph)
	{
		GEditorMaterialGraphProvider->RebuildMaterialGraph(&Material);
	}
	}

	static bool SetMaterialUsageEditor(UMaterial& Material, int32 UsageInt)
	{
		const EMaterialUsage Usage = static_cast<EMaterialUsage>(UsageInt);
		// For materials which do not have their bUsedWith____ correctly set the DefaultMaterial<type> should be used in game
		// Leaving this GIsEditor ensures that in game on PC will not look different than on the Consoles as we will not be compiling shaders on the fly
		//
		// Using FApp::IsGame is not enough, during UWorld::SendAllEndOfFrameUpdates() it returns false even it PIE is running.
		// Ideally, FApp::IsGame should be revisited, but to avoid causing regressions, we also check IsPlayingSessionInEditor.
		bool bIsGame = FApp::IsGame();
		{
			IEditorEngineProvider* EditorEngine = GetEditorEngineProvider();
			bIsGame = bIsGame || (EditorEngine && EditorEngine->IsPlayingSessionInEditor());
		}
		if (GIsEditor && !bIsGame && Material.bAutomaticallySetUsageInEditor)
		{
			check(IsInGameThread());
			//Do not warn the user during automation testing
			if (!GIsAutomationTesting)
			{
				UE_LOGF(LogMaterial, Display, "Material %ls needed to set usage flag %ls", *Material.GetPathName(), *Material.GetUsageName(Usage));
			}

			// Scripted graph edits (MaterialEditingLibrary) don't run PostEditChange, so the cached
			// expression data can be stale here — and it feeds the shader map id we're about to compile against.
			Material.UpdateCachedExpressionData();

			// Open a material update context so this material can be modified safely.
			{
				FMaterialUpdateContext UpdateContext(
					// We need to sync with the rendering thread but don't reregister components
					// because SetMaterialUsage may be called during registration!
					FMaterialUpdateContext::EOptions::SyncWithRenderingThread
				);
				UpdateContext.AddMaterial(&Material);

				// If the flag is missing in the editor, set it, and recompile shaders.
				Material.SetUsageByFlag(Usage, true);

				// Mutate the Id deterministically per usage, so an unsaved material keeps the same Id in every session
				FGuid UsageTransformationGuid(0x3BD47C08u, 0x91E25AF6u, 0x6A80D13Bu, 0xE49C72D5u);
				UsageTransformationGuid.D ^= static_cast<uint32>(Usage) * 0x9E3779B9u;
				Material.ReleaseResourcesAndMutateDDCKey(UsageTransformationGuid);
				Material.CacheResourceShadersForRendering(false);
			}

			// Mark the package dirty so that hopefully it will be saved with the new usage flag.
			// This is important because the only way an artist can fix an infinite 'compile on load' scenario is by saving with the new usage flag
			if (!Material.MarkPackageDirty())
			{
				FFormatNamedArguments Arguments;
				Arguments.Add(TEXT("Material"), FText::FromString(Material.GetPathName()));
				Arguments.Add(TEXT("Usage"), FText::FromString(*Material.GetUsageName(Usage)));
				TSharedRef<FTokenizedMessage> Message = FMessageLog("MapCheck").Warning()
					->AddToken(FUObjectToken::Create(&Material));

				const UPackage* Package = Material.GetPackage();
				if (Package && Package->bIsCookedForEditor)
				{
					// A cooked package can never be dirtied or saved, so a fix action would do nothing.
					Message->AddToken(FTextToken::Create(FText::Format(LOCTEXT("MapCheck_SetMaterialUsagePrebuilt", "Material {Material} is missing the usage flag {Usage}. This prebuilt asset cannot be edited or saved in this editor, so the flag applies to this session only and the material may not render correctly when run outside the editor."), Arguments)));
				}
				else
				{
					// Dirtying is refused during package load, undo/redo and reload; the fix action lets the user mark the package dirty afterwards.
					Message->AddToken(FTextToken::Create(FText::Format(LOCTEXT("MapCheck_SetMaterialUsage", "Material {Material} was missing the usage flag {Usage}. If the material asset is not re-saved, it may not render correctly when run outside the editor."), Arguments)))
						->AddToken(FActionToken::Create(LOCTEXT("MapCheck_FixMaterialUsage", "Fix"), LOCTEXT("MapCheck_FixMaterialUsage_Desc", "Click to set the usage flag correctly and mark the asset file as needing to be saved."), FOnActionTokenExecuted::CreateUObject(&Material, &UMaterial::FixupMaterialUsageAfterLoad), true));
				}
				FMessageLog("MapCheck").Open(EMessageSeverity::Warning);
			}

			// Notify any open material editors.
			FEditorSupportDelegates::MaterialUsageFlagsChanged.Broadcast(&Material, Usage);
			return true;
		}
		else
		{
			const uint32 UsageFlagBit = (1u << Usage);
			if ((Material.UsageFlagWarnings & UsageFlagBit) == 0)
			{
				UE_LOGF(LogMaterial, Warning, "Material %ls missing usage flag %ls! Default Material will be used in game.", *Material.GetPathName(), *Material.GetUsageName(Usage));

				if (Material.bAutomaticallySetUsageInEditor)
				{
					UE_LOGF(LogMaterial, Warning, "     The material will recompile every editor launch until resaved.");
				}

				Material.UsageFlagWarnings |= UsageFlagBit;
			}

			// Return failure if the flag is missing in game, since compiling shaders in game is not supported on some platforms.
			return false;
		}
	}

	static void AllMaterialsCacheResourceShadersForRendering(bool bUpdateProgressDialog, bool bCacheAllRemainingShaders)
	{
		FScopedSlowTask SlowTask(100.f, NSLOCTEXT("Engine", "CacheMaterialShadersMessage", "Caching material shaders"), true);
		if (bUpdateProgressDialog)
		{
			SlowTask.Visibility = ESlowTaskVisibility::ForceVisible;
			SlowTask.MakeDialog();
		}

		TArray<UObject*> MaterialArray;
		GetObjectsOfClass(UMaterial::StaticClass(), MaterialArray, true, RF_ClassDefaultObject, EInternalObjectFlags::None);
		float TaskIncrement = (float)100.0f / MaterialArray.Num();

		// ensure default materials are cached first. Default materials must be available to fallback to during async compile.
		MaterialArray.Sort([](const UObject& L, const UObject& R)
		{
			return ((const UMaterial&)L).IsDefaultMaterial() > ((const UMaterial&)R).IsDefaultMaterial();
		});

		// Default materials are cached completely first, then every other material begins so their translation DDC lookups overlap, and finishes as they complete.
		const EMaterialShaderPrecompileMode PrecompileMode = bCacheAllRemainingShaders ? EMaterialShaderPrecompileMode::Default : EMaterialShaderPrecompileMode::None;

		const int32 NumDefaultMaterials = (int32)Algo::CountIf(MaterialArray, [](const UObject* MaterialObj) { return ((const UMaterial*)MaterialObj)->IsDefaultMaterial(); });

		MaterialTranslation::CacheMaterialsForBulkRecompile(MaterialArray.Num(), NumDefaultMaterials,
			[&MaterialArray, PrecompileMode](int32 MaterialIndex)
			{
				((UMaterial*)MaterialArray[MaterialIndex])->BeginCacheResourceShadersForRendering(false, PrecompileMode);
			},
			[&MaterialArray, &SlowTask, bUpdateProgressDialog, TaskIncrement](int32 MaterialIndex)
			{
				((UMaterial*)MaterialArray[MaterialIndex])->FinishCacheResourceShadersForRendering();

				if (bUpdateProgressDialog)
				{
					SlowTask.EnterProgressFrame(TaskIncrement);
				}
			});
	}
#endif // WITH_EDITOR
};

#if WITH_EDITOR
struct FMaterialCookAccess
{
	static void CacheResourceShadersForCooking(UMaterial& Material, EShaderPlatform ShaderPlatform, TArray<FMaterialResourceForCooking>& OutCachedMaterialResources, const ITargetPlatform* TargetPlatform, bool bBlocking)
	{
		FMaterialAsyncCacheTracker::FResourceCacheScope ResourceCacheScope(Material);
		FMaterialAsyncCacheTracker::Get().PrepareForResourceCache(Material);

		// Only new resources need to have CacheShaders() called on them, whereas OutCachedMaterialResources
		// may already contain resources for another shader platform
		TArray<FMaterialResource*> NewResourcesToCache;
		Material.GetNewResources(ShaderPlatform, NewResourcesToCache);

		// The editor needs to block if the caching call comes from cook on the fly, where the polling mechanisms are not active.
		// This is important so that the jobs finish and the CacheShadersCompletion() callback is triggered via FinishCacheShaders()!
		if (bBlocking)
		{
			Material.CacheShadersForResources(ShaderPlatform, NewResourcesToCache, EMaterialShaderPrecompileMode::Background, TargetPlatform);
		}
		else
		{
			// For cooking, we can call the begin function and it will be completed as part of the polling mechanism.
			Material.BeginCacheShadersForResources(ShaderPlatform, NewResourcesToCache, EMaterialShaderPrecompileMode::Background, TargetPlatform);
		}

		OutCachedMaterialResources.Reserve(OutCachedMaterialResources.Num() + NewResourcesToCache.Num());
		for (FMaterialResource* Resource : NewResourcesToCache)
		{
			OutCachedMaterialResources.Add({ Resource, ShaderPlatform });
		}
	}
};
#endif // WITH_EDITOR

#if WITH_EDITORONLY_DATA
const UClass* GetMaterialEditorOnlyDataClassImpl()
{
	return UMaterialEditorOnlyData::StaticClass();
}

UMaterialEditorOnlyData* CastToMaterialEditorOnlyDataImpl(UObject* Object)
{
	return CastChecked<UMaterialEditorOnlyData>(Object, ECastCheckedType::NullAllowed);
}

void DeclareMaterialConstructClassesImpl(TArray<FTopLevelAssetPath>& OutConstructClasses, const UClass* SpecificSubclass)
{
	OutConstructClasses.Add(FTopLevelAssetPath(UMaterialEditorOnlyData::StaticClass()));
}

void FMaterialResource_GatherCustomOutputExpressionsImpl(const FMaterialResource& Resource, TArray<UMaterialExpressionCustomOutput*>& OutCustomOutputs)
{
	FMaterialBuildAccess::GatherCustomOutputExpressions(Resource, OutCustomOutputs);
}

void FMaterialResource_GatherExpressionsForCustomInterpolatorsImpl(const FMaterialResource& Resource, TArray<UMaterialExpression*>& OutExpressions)
{
	FMaterialBuildAccess::GatherExpressionsForCustomInterpolators(Resource, OutExpressions);
}

void Material_SerializeEditorOnlyImpl(UMaterial& Material, FArchive& Ar)
{
	FMaterialBuildAccess::SerializeEditorOnly(Material, Ar);
}

void Material_PostLoadEditorOnlyPreImpl(UMaterial& Material)
{
	FMaterialBuildAccess::PostLoadEditorOnlyPre(Material);
}

void Material_PostLoadEditorOnlyExpressionsImpl(UMaterial& Material)
{
	// Ensure expressions have been postloaded before we use them for compiling
	// Any UObjects used by material compilation must be postloaded here
	for (UMaterialExpression* Expression : Material.GetPartial<FMaterialBuildData>().GetExpressions())
	{
		if (Expression)
		{
			Expression->ConditionalPostLoad();
		}
	}
}

void Material_PostLoadEditorOnlyPostImpl(UMaterial& Material)
{
	FMaterialBuildAccess::PostLoadEditorOnlyPost(Material);
}

bool Material_UpdateLightmassTextureTrackingImpl(UMaterial& Material)
{
	bool bTexturesHaveChanged = false;
	TArray<UTexture*> UsedTextures;
	TArray<FGuid>& ReferencedTextureGuids = Material.GetPartial<FMaterialBuildData>().ReferencedTextureGuids;

	Material.GetUsedTextures(UsedTextures);
	if (UsedTextures.Num() != ReferencedTextureGuids.Num())
	{
		bTexturesHaveChanged = true;
		// Just clear out all the guids and the code below will
		// fill them back in...
		ReferencedTextureGuids.Empty(UsedTextures.Num());
		ReferencedTextureGuids.AddZeroed(UsedTextures.Num());
	}

	for (int32 CheckIdx = 0; CheckIdx < UsedTextures.Num(); CheckIdx++)
	{
		UTexture* Texture = UsedTextures[CheckIdx];
		if (Texture)
		{
			if (ReferencedTextureGuids[CheckIdx] != Texture->GetLightingGuid())
			{
				ReferencedTextureGuids[CheckIdx] = Texture->GetLightingGuid();
				bTexturesHaveChanged = true;
			}
		}
		else
		{
			if (ReferencedTextureGuids[CheckIdx] != FGuid(0, 0, 0, 0))
			{
				ReferencedTextureGuids[CheckIdx] = FGuid(0, 0, 0, 0);
				bTexturesHaveChanged = true;
			}
		}
	}

	return bTexturesHaveChanged;
}

void Material_AppendReferencedTextureGuidsImpl(const UMaterial& Material, TArray<FGuid>& OutGuids)
{
	OutGuids.Append(Material.GetPartial<FMaterialBuildData>().ReferencedTextureGuids);
}

void Material_AddBuildDataReferencedObjectsImpl(UMaterial& Material, FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(Material.GetPartial<FMaterialBuildData>().MaterialGraph, &Material);
}

bool Material_IsFrontMaterialConnectedImpl(const UMaterial& Material, bool bCheckRefractionMismatch)
{
#if WITH_EDITOR
	const UMaterialEditorOnlyData* EditorOnly = Material.GetEditorOnlyData();
	if (!EditorOnly)
	{
		return false;
	}
	if (bCheckRefractionMismatch)
	{
		ensureMsgf(!(EditorOnly->Refraction.IsConnected() && !Material.GetCachedExpressionData().IsPropertyConnected(MP_Refraction)),
			TEXT("GetCachedExpressionData() says refraction isn't connected, but GetEditorOnlyData() says it is"));
	}
	return EditorOnly->FrontMaterial.IsConnected();
#else
	return false;
#endif
}

bool Material_IterateDependentFunctionsImpl(const UMaterial& Material, TFunctionRef<bool(UMaterialFunctionInterface*)> Predicate)
{
	for (UMaterialExpression* Expression : Material.GetPartial<FMaterialBuildData>().GetExpressions())
	{
		if (UMaterialExpressionMaterialFunctionCall* FunctionCall = Cast<UMaterialExpressionMaterialFunctionCall>(Expression))
		{
			if (!FunctionCall->IterateDependentFunctions(Predicate))
			{
				return false;
			}
		}
		else if (UMaterialExpressionMaterialAttributeLayers* Layers = Cast<UMaterialExpressionMaterialAttributeLayers>(Expression))
		{
			if (!Layers->IterateDependentFunctions(Predicate))
			{
				return false;
			}
		}
	}
	return true;
}
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
int32 FMaterialResource_CompilePropertyAndSetMaterialPropertyImpl(const FMaterialResource& Resource, EMaterialProperty Property, FMaterialCompiler* Compiler, EShaderFrequency OverrideShaderFrequency, bool bUsePreviousFrameTime)
{
	return FMaterialBuildAccess::CompilePropertyAndSetMaterialProperty(Resource, Property, Compiler, OverrideShaderFrequency, bUsePreviousFrameTime);
}

int32 FMaterialResource_CompileCustomAttributeImpl(const FMaterialResource& Resource, const FGuid& AttributeID, FMaterialCompiler* Compiler)
{
	return FMaterialBuildAccess::CompileCustomAttribute(Resource, AttributeID, Compiler);
}

void FMaterialResource_RemoveForcedDynamicStaticSwitchesImpl(const FMaterialResource& Resource, FStaticParameterSet& CompositedStaticParameters, EShaderPlatform Platform)
{
	FMaterialBuildAccess::RemoveForcedDynamicStaticSwitches(Resource, CompositedStaticParameters, Platform);
}

void Material_SerializeEditorImpl(UMaterial& Material, FArchive& Ar)
{
	// CachedExpressionData is moved to UMaterialInterface
	// Actual data will be regenerated on load in editor, so here we just need to handle skipping over any legacy data that might be in the archive
	{
		bool bLocalSavedCachedExpressionData_DEPRECATED = false;
		if (Ar.CustomVer(FUE5MainStreamObjectVersion::GUID) >= FUE5MainStreamObjectVersion::MaterialSavedCachedData &&
			Ar.CustomVer(FUE5ReleaseStreamObjectVersion::GUID) < FUE5ReleaseStreamObjectVersion::MaterialInterfaceSavedCachedData)
		{
			Ar << bLocalSavedCachedExpressionData_DEPRECATED;
		}

		if (Ar.IsLoading() && Material.GetPartial<FMaterialBuildData>().bSavedCachedExpressionData_DEPRECATED)
		{
			Material.GetPartial<FMaterialBuildData>().bSavedCachedExpressionData_DEPRECATED = false;
			bLocalSavedCachedExpressionData_DEPRECATED = true;
		}

		if (bLocalSavedCachedExpressionData_DEPRECATED)
		{
			FMaterialCachedExpressionData LocalCachedExpressionData;
			UScriptStruct* Struct = FMaterialCachedExpressionData::StaticStruct();
			Struct->SerializeTaggedProperties(Ar, (uint8*)&LocalCachedExpressionData, Struct, nullptr);
		}
	}

	if (Ar.UEVer() < VER_UE4_FLIP_MATERIAL_COORDS)
	{
		GMaterialsThatNeedExpressionsFlipped.Set(&Material);
	}
	else if (Ar.UEVer() < VER_UE4_FIX_MATERIAL_COORDS)
	{
		GMaterialsThatNeedCoordinateCheck.Set(&Material);
	}
	else if (Ar.UEVer() < VER_UE4_FIX_MATERIAL_COMMENTS)
	{
		GMaterialsThatNeedCommentFix.Set(&Material);
	}

	if (Ar.UEVer() < VER_UE4_ADD_LINEAR_COLOR_SAMPLER)
	{
		GMaterialsThatNeedSamplerFixup.Set(&Material);
	}

	if (Ar.IsLoading() && Ar.CustomVer(FUE5MainStreamObjectVersion::GUID) < FUE5MainStreamObjectVersion::RemoveDecalBlendMode)
	{
		if (Material.MaterialDomain == MD_DeferredDecal)
		{
			GMaterialsThatNeedDecalFix.Set(&Material);
		}
	}

	if (Ar.IsLoading() && Ar.CustomVer(FUE5MainStreamObjectVersion::GUID) < FUE5MainStreamObjectVersion::MaterialFeatureLevelNodeFixForSM6)
	{
		GMaterialsThatNeedFeatureLevelSM6Fix.Set(&Material);
	}
}

void Material_PostLoadEditorPrePropagateImpl(UMaterial& Material)
{
	FMaterialBuildAccess::PostLoadEditorPrePropagate(Material);
}

void Material_PostLoadEditorPostPropagateImpl(UMaterial& Material)
{
	FMaterialBuildAccess::PostLoadEditorPostPropagate(Material);
}

void Material_PostLoadEditorPostCollectionsImpl(UMaterial& Material)
{
	FMaterialBuildAccess::PostLoadEditorPostCollections(Material);
}

void Material_BackwardsCompatibilityInputConversionImpl(UMaterial& Material)
{
	FMaterialBuildAccess::BackwardsCompatibilityInputConversion(Material);
}

void Material_BackwardsCompatibilityVirtualTextureOutputConversionImpl(UMaterial& Material)
{
	FMaterialBuildAccess::BackwardsCompatibilityVirtualTextureOutputConversion(Material);
}

void Material_BackwardsCompatibilityDecalConversionImpl(UMaterial& Material)
{
	FMaterialBuildAccess::BackwardsCompatibilityDecalConversion(Material);
}

bool Material_ConvertToSubstrateImpl(UMaterial& Material, bool bAllowEmptyMaterialUpdate, bool bRequestedByUser)
{
	return FMaterialBuildAccess::ConvertToSubstrate(Material, bAllowEmptyMaterialUpdate, bRequestedByUser);
}

void Material_UpdateCachedExpressionDataImpl(UMaterial& Material)
{
	FMaterialBuildAccess::UpdateCachedExpressionData(Material);
}

bool Material_CanEditChangeImpl(const UMaterial& Material, const FProperty* InProperty)
{
	if (InProperty)
	{
		const UMaterialEditorOnlyData* EditorOnly = Material.GetEditorOnlyData();
		FString PropertyName = InProperty->GetName();
		const bool bSubstrateEnabled = Substrate::IsSubstrateEnabled();
		const bool bFrontMaterialConnected = EditorOnly->FrontMaterial.IsConnected();
		const bool bSubstrateHiddenMaterialAssetConversion = bSubstrateEnabled && Substrate::IsHiddenMaterialAssetConversionEnabled() && !bFrontMaterialConnected;

		if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, MaterialDomain))
		{
			// Material domain is no longer tweakable with Substrate. It is instead derived from the graph.
			return !bSubstrateEnabled || bSubstrateHiddenMaterialAssetConversion;
		}

		if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(FMaterialEngineProperties, PhysMaterial) || PropertyName == GET_MEMBER_NAME_STRING_CHECKED(FMaterialEngineProperties, PhysMaterialMask))
		{
			return Material.MaterialDomain == MD_Surface;
		}

		if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, OpacityMaskClipValue) ||
			PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, DitherOpacityMask)
			)
		{
			return IsMaskedBlendMode(Material.BlendMode) ||
			Material.bCastDynamicShadowAsMasked ||
			Material.IsTranslucencyWritingCustomDepth() ||
			Material.IsTranslucencyWritingVelocity();
		}

		if ( PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bCastDynamicShadowAsMasked) )
		{
			return IsTranslucentOnlyBlendMode(Material.BlendMode);
		}

		if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, MaterialDecalResponse))
		{
			static auto* CVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.DBuffer"));
			static auto* CVarMobile = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.Mobile.DBuffer"));

			return Material.MaterialDomain == MD_Surface && (CVar->GetValueOnGameThread() > 0 || CVarMobile->GetValueOnGameThread() > 0);
		}		

		if(Material.MaterialDomain == MD_PostProcess)
		{
			// some settings don't make sense for postprocess materials

			if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bTangentSpaceNormal) ||
				PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bDisableDepthTest) ||
				PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bUseMaterialAttributes)
				)
			{
				return false;
			}
		}

		if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bFullyRough) ||
			PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bNormalCurvatureToRoughness) ||
			PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, TwoSided) ||
			PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bUseLightmapDirectionality) ||
			PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bUseHQForwardReflections) ||
			PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bForwardBlendsSkyLightCubemaps) ||
			PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bUsePlanarForwardReflections)
			)
		{
			return Material.MaterialDomain == MD_Surface;
		}

		if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, BlendableLocation) ||
			PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, BlendablePriority) || 
			PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, BlendableOutputAlpha) ||
			PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bDisablePreExposureScale) ||
			PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bIsBlendable) ||
			PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bEnableStencilTest) ||
			PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, StencilCompare) ||
			PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, StencilRefValue) ||
			PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, NeuralProfileId) ||
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bUsedWithNeuralNetworks)
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
			)
		{
			return Material.MaterialDomain == MD_PostProcess;
		}

		if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, UserSceneTexture) ||
			PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, UserTextureDivisor) ||
			PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, ResolutionRelativeToInput))
		{
			// "Replacing Tonemapper" blendable location doesn't support a UserSceneTexture output
			return Material.MaterialDomain == MD_PostProcess && Material.BlendableLocation != BL_ReplacingTonemapper;
		}

		if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, BlendMode))
		{
			if (bSubstrateEnabled && bFrontMaterialConnected)
			{
				return ((Material.MaterialDomain != MD_PostProcess && Material.MaterialDomain != MD_LightFunction && Material.MaterialDomain != MD_Volume) || Material.IsPostProcessMaterialOutputingAlpha());
			}
			else
			{
				return (Material.MaterialDomain == MD_DeferredDecal || Material.MaterialDomain == MD_Surface || Material.MaterialDomain == MD_Volume || Material.MaterialDomain == MD_UI || Material.IsPostProcessMaterialOutputingAlpha());
			}
		}
	
		if (PropertyName == TEXT("ShadingModel"))
		{
			// Volume can also use the unlit mode for emissive only volumetric effect (also overridable on material instance)
			return (!bSubstrateEnabled || bSubstrateHiddenMaterialAssetConversion) && (Material.MaterialDomain == MD_Surface || Material.MaterialDomain == MD_Volume);
		}

		if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bIsThinSurface))
		{
			return bSubstrateEnabled && Material.MaterialDomain == MD_Surface;
		}

		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bUsedWithStaticMesh))
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
		{
			// Don't bother to allow changes on Volume, it has shaders mixed into LocalVertexFactory which are needed.
			// Deferred decal materials draw projected decals with their own vertex factory, and only need this usage when applied to meshes.
			return Material.MaterialDomain == MD_Surface || Material.MaterialDomain == MD_DeferredDecal || Material.MaterialDomain == MD_UI || Material.MaterialDomain == MD_PostProcess || Material.MaterialDomain == MD_LightFunction;
		}
		else if (FCString::Strncmp(*PropertyName, TEXT("bUsedWith"), 9) == 0)
		{
			return Material.MaterialDomain == MD_DeferredDecal || Material.MaterialDomain == MD_Surface || Material.MaterialDomain == MD_Volume;
		}
		else if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bUsesDistortion))
		{
			return Material.MaterialDomain == MD_DeferredDecal || Material.MaterialDomain == MD_Surface;
		}
		else if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, RefractionDepthBias))
		{
			return EditorOnly->Refraction.IsConnected();
		}

		if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, RefractionCoverageMode))
		{
			return bSubstrateEnabled && !bSubstrateHiddenMaterialAssetConversion;
		}

		// Not gated on the blend mode: material instances can override an opaque parent's blend mode to translucent, and
		// the OIT weights only live on the parent.
		if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, OITWeights))
		{
			return Material.MaterialDomain != MD_DeferredDecal;
		}

		if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bHasPixelAnimation))
		{
			return Material.MaterialDomain == MD_Surface && IsOpaqueOrMaskedBlendMode(Material.BlendMode);
		}

		if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, TranslucencyPass)
			|| PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bEnableResponsiveAA)
			|| PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bScreenSpaceReflections)
			|| PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bContactShadows)
			|| PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bDisableDepthTest)
			|| PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bUseTranslucencyVertexFog)
			|| PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bComputeFogPerPixel)
			|| PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bOutputTranslucentVelocity)
			|| PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bIsTranslucencyVelocityFromDepth))
		{
			return Material.MaterialDomain != MD_DeferredDecal && IsTranslucentBlendMode(Material.BlendMode);
		}

		if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bApplyCloudFogging))
		{
			const bool bApplyFogging = Material.bUseTranslucencyVertexFog;
			return bApplyFogging && Material.MaterialDomain != MD_DeferredDecal && IsTranslucentBlendMode(Material.BlendMode);
		}

		if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, bIsSky))
		{
			return (!bSubstrateEnabled && (Material.MaterialDomain != MD_DeferredDecal && Material.GetShadingModels().IsUnlit() && !IsTranslucentBlendMode(Material.BlendMode)))
				|| (bSubstrateEnabled && (Material.MaterialDomain != MD_DeferredDecal && !IsTranslucentBlendMode(Material.BlendMode)));
		}

		if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, TranslucencyLightingMode)
			|| PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, TranslucencyDirectionalLightingIntensity)
			|| PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, TranslucentShadowDensityScale)
			|| PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, TranslucentSelfShadowDensityScale)
			|| PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, TranslucentSelfShadowSecondDensityScale)
			|| PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, TranslucentSelfShadowSecondOpacity)
			|| PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, TranslucentBackscatteringExponent)
			|| PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, TranslucentMultipleScatteringExtinction)
			|| PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UMaterial, TranslucentShadowStartOffset))
		{
			return (!bSubstrateEnabled && (Material.MaterialDomain != MD_DeferredDecal && IsTranslucentBlendMode(Material.BlendMode) && Material.GetShadingModels().IsLit()))
				|| (bSubstrateEnabled && (Material.MaterialDomain != MD_DeferredDecal && IsTranslucentBlendMode(Material.BlendMode)));
		}

		if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(FMaterialInterfaceEngineData, SubsurfaceProfile))
		{
			return Material.MaterialDomain == MD_Surface && UseSubsurfaceProfile(Material.GetShadingModels()) && IsOpaqueOrMaskedBlendMode(Material.BlendMode);
		}

		if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(FLightmassMaterialInterfaceSettings, bCastShadowAsMasked))
		{
			return !IsOpaqueBlendMode(Material.BlendMode) && Material.BlendMode != BLEND_Modulate;
		}
	}

	return true;
}

void Material_PostEditChangePropertyImpl(UMaterial& Material, FPropertyChangedEvent& PropertyChangedEvent)
{
	Material.PostEditChangePropertyInternal(PropertyChangedEvent, UMaterial::EPostEditChangeEffectOnShaders::Default);
}

void Material_PostEditChangePropertyInternalImpl(UMaterial& Material, FPropertyChangedEvent& PropertyChangedEvent, int32 EffectOnShaders)
{
	FMaterialBuildAccess::PostEditChangePropertyInternal(Material, PropertyChangedEvent, EffectOnShaders);
}

bool Material_GetGroupSortPriorityImpl(const UMaterial& Material, const FString& InGroupName, int32& OutSortPriority)
{
	const UMaterialEditorOnlyData* LocalData = Material.GetEditorOnlyData();
	if (LocalData)
	{
		const FParameterGroupData* ParameterGroupDataElement = LocalData->ParameterGroupData.FindByPredicate([&InGroupName](const FParameterGroupData& DataElement)
		{
			return InGroupName == DataElement.GroupName;
		});
		if (ParameterGroupDataElement != nullptr)
		{
			OutSortPriority = ParameterGroupDataElement->GroupSortPriority;
			return true;
		}
	}
	return false;
}

bool Material_GetTexturesInPropertyChainImpl(UMaterial& Material, EMaterialProperty InProperty, TArray<UTexture*>& OutTextures, TArray<FName>* OutTextureParamNames, FStaticParameterSet* InStaticParameterSet, ERHIFeatureLevel::Type InFeatureLevel, EMaterialQualityLevel::Type InQuality)
{
	TArray<UMaterialExpression*> ChainExpressions;
	if (Material.GetPartial<FMaterialBuildData>().GetExpressionsInPropertyChain(InProperty, ChainExpressions, InStaticParameterSet, InFeatureLevel, InQuality) == true)
	{
		// Extract the texture and texture parameter expressions...
		for (int32 ExpressionIdx = 0; ExpressionIdx < ChainExpressions.Num(); ExpressionIdx++)
		{
			UMaterialExpression* MatExp = ChainExpressions[ExpressionIdx];
			if (MatExp != nullptr)
			{
				// Is it a texture sample or texture parameter sample?
				UMaterialExpressionTextureBase* TextureSampleExp = Cast<UMaterialExpressionTextureBase>(MatExp);
				if (TextureSampleExp != nullptr)
				{
					// Check the default texture...
					if (TextureSampleExp->Texture != nullptr)
					{
						OutTextures.Add(TextureSampleExp->Texture);
					}

					if (OutTextureParamNames != nullptr)
					{
						// If the expression is a parameter, add it's name to the texture names array
						UMaterialExpressionTextureSampleParameter* TextureSampleParamExp = Cast<UMaterialExpressionTextureSampleParameter>(MatExp);
						if (TextureSampleParamExp != nullptr)
						{
							OutTextureParamNames->AddUnique(TextureSampleParamExp->ParameterName);
						}
					}
				}
			}
		}

		return true;
	}

	return false;
}

void Material_RecursiveUpdateRealtimePreviewImpl(UMaterial& Material, UMaterialExpression* InExpression, TArray<UMaterialExpression*>& InOutExpressionsToProcess)
{
	// remove ourselves from the list to process
	InOutExpressionsToProcess.Remove(InExpression);

	bool bOldRealtimePreview = InExpression->bRealtimePreview;

	// See if we know ourselves if we need realtime preview or not.
	InExpression->bRealtimePreview = InExpression->NeedsRealtimePreview();

	if (InExpression->bRealtimePreview)
	{
		if (InExpression->bRealtimePreview != bOldRealtimePreview)
		{
			InExpression->bNeedToUpdatePreview = true;
		}

		return;
	}

	// We need to examine our inputs. If any of them need realtime preview, so do we.
	for (FExpressionInputIterator It{ InExpression }; It; ++It)
	{
		if (It.Input != nullptr && It.Input->Expression != nullptr)
		{
			// See if we still need to process this expression, and if so do that first.
			if (InOutExpressionsToProcess.Find(It.Input->Expression) != INDEX_NONE)
			{
				Material_RecursiveUpdateRealtimePreviewImpl(Material, It.Input->Expression, InOutExpressionsToProcess);
			}

			// If our input expression needed realtime preview, we do too.
			if (It.Input->Expression->bRealtimePreview)
			{
				InExpression->bRealtimePreview = true;
				if (InExpression->bRealtimePreview != bOldRealtimePreview)
				{
					InExpression->bNeedToUpdatePreview = true;
				}
				return;
			}
		}
	}

	if (InExpression->bRealtimePreview != bOldRealtimePreview)
	{
		InExpression->bNeedToUpdatePreview = true;
	}
}

int32 Material_CompilePropertyExImpl(UMaterial& Material, FMaterialCompiler* Compiler, const FGuid& AttributeID)
{
	const EMaterialProperty Property = FMaterialAttributeDefinitionMap::GetProperty(AttributeID);
	UMaterialEditorOnlyData* EditorOnly = Material.GetEditorOnlyData();

	if( Material.bUseMaterialAttributes && MP_DiffuseColor != Property && MP_SpecularColor != Property && MP_FrontMaterial != Property)
	{
		return EditorOnly->MaterialAttributes.CompileWithDefault(Compiler, AttributeID);
	}

	switch (Property)
	{
		case MP_Opacity:				return EditorOnly->Opacity.CompileWithDefault(Compiler, Property);
		case MP_OpacityMask:			return EditorOnly->OpacityMask.CompileWithDefault(Compiler, Property);
		case MP_Metallic:				return EditorOnly->Metallic.CompileWithDefault(Compiler, Property);
		case MP_Specular:				return EditorOnly->Specular.CompileWithDefault(Compiler, Property);
		case MP_Roughness:				return EditorOnly->Roughness.CompileWithDefault(Compiler, Property);
		case MP_Anisotropy:				return EditorOnly->Anisotropy.CompileWithDefault(Compiler, Property);
		case MP_CustomData0:			return EditorOnly->ClearCoat.CompileWithDefault(Compiler, Property);
		case MP_CustomData1:			return EditorOnly->ClearCoatRoughness.CompileWithDefault(Compiler, Property);
		case MP_AmbientOcclusion:		return EditorOnly->AmbientOcclusion.CompileWithDefault(Compiler, Property);
		case MP_Refraction:				return EditorOnly->Refraction.CompileWithDefault(Compiler, Property);
		case MP_EmissiveColor:			return EditorOnly->EmissiveColor.CompileWithDefault(Compiler, Property);
		case MP_BaseColor:				return EditorOnly->BaseColor.CompileWithDefault(Compiler, Property);
		case MP_SubsurfaceColor:		return EditorOnly->SubsurfaceColor.CompileWithDefault(Compiler, Property);
		case MP_Tangent:				return EditorOnly->Tangent.CompileWithDefault(Compiler, Property);
		case MP_WorldPositionOffset:	return EditorOnly->WorldPositionOffset.CompileWithDefault(Compiler, Property);
		case MP_Displacement:			return EditorOnly->Displacement.CompileWithDefault(Compiler, Property);
		case MP_PixelDepthOffset:		return EditorOnly->PixelDepthOffset.CompileWithDefault(Compiler, Property);
		case MP_ShadingModel:			return EditorOnly->ShadingModelFromMaterialExpression.CompileWithDefault(Compiler, Property);
		case MP_SurfaceThickness:		return EditorOnly->SurfaceThickness.CompileWithDefault(Compiler, Property);
		case MP_FrontMaterial:			return EditorOnly->FrontMaterial.CompileWithDefault(Compiler, Property);

		case MP_Normal:
			// If material is not using tangent space normals, and nothing is connected to the normal pin,
			// instead of setting the normal to the constant use the vertex normal.
			if (!Material.bTangentSpaceNormal && EditorOnly->Normal.UseConstant)
			{
				return Compiler->VertexNormal();
			}
			return EditorOnly->Normal.CompileWithDefault(Compiler, Property);

		default:
			if (Property >= MP_CustomizedUVs0 && Property <= MP_CustomizedUVs7)
			{
				const int32 TextureCoordinateIndex = Property - MP_CustomizedUVs0;

				if (TextureCoordinateIndex < Material.NumCustomizedUVs && EditorOnly->CustomizedUVs[TextureCoordinateIndex].Expression)
				{
					return EditorOnly->CustomizedUVs[TextureCoordinateIndex].CompileWithDefault(Compiler, Property);
				}
				else
				{
					// The user did not customize this UV, pass through the vertex texture coordinates
					return Compiler->TextureCoordinate(TextureCoordinateIndex, false, false);
				}
			}
		
	}

	check(0);
	return INDEX_NONE;
}

bool Material_ShouldForcePlanePreviewImpl(UMaterial& Material)
{
	bool bUserModifiedShape = false;
	if (GetEditorMiscProvider())
	{
		bUserModifiedShape = GetEditorMiscProvider()->GetThumbnailInfoUserModifiedShape(Material.GetPartial<FMaterialInterfaceBuildData>().ThumbnailInfo.Get());
	}
	// UI and particle sprite material thumbnails always get a 2D plane centered at the camera which is a better representation of the what the material will look like
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	const bool bUsedWithNiagara = Material.bUsedWithNiagaraSprites || Material.bUsedWithNiagaraRibbons || Material.bUsedWithNiagaraMeshParticles;
	return Material.UMaterialInterface::ShouldForcePlanePreview() || Material.IsUIMaterial() || (Material.bUsedWithParticleSprites && !bUserModifiedShape) || (bUsedWithNiagara && !bUserModifiedShape);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

bool Material_IsRefractionPinPluggedInImpl(UMaterial& Material, const UMaterialEditorOnlyData* EditorOnly)
{
	// check for a distortion value
	if (EditorOnly->Refraction.Expression
		|| (EditorOnly->Refraction.UseConstant && FMath::Abs(EditorOnly->Refraction.Constant - 1.0f) >= UE_KINDA_SMALL_NUMBER))
	{
		return true;
	}

	// check the material attributes for refraction expressions as well
	if (EditorOnly->MaterialAttributes.Expression)
	{
		// The node that possibly sets the refraction attribute can be anywhere in the sub-graph that eventually connects
		// to the material output expression. We need to look for any node of type [Make/Set]MaterialAttributes in this subgraph
		// and check whether it writes to the Refraction attribute.

		// For that we use GetAllExpressionsInMaterialAndFunctionsOfType which truly parse all functions.
		// It however do not check if the node is really connected to the graph so it can be over conservative.

		TArray<UMaterialExpressionMakeMaterialAttributes*> MakeAttributeExpressions;
		Material.GetPartial<FMaterialBuildData>().GetAllExpressionsInMaterialAndFunctionsOfType<UMaterialExpressionMakeMaterialAttributes>(MakeAttributeExpressions);
		for (UMaterialExpressionMakeMaterialAttributes* MakeAttributeExpression : MakeAttributeExpressions)
		{
			if (MakeAttributeExpression && MakeAttributeExpression->Refraction.Expression)
			{
				return true;
			}
		}

		TArray<UMaterialExpressionSetMaterialAttributes*> SetMaterialAttributesExpressions;
		Material.GetPartial<FMaterialBuildData>().GetAllExpressionsInMaterialAndFunctionsOfType<UMaterialExpressionSetMaterialAttributes>(SetMaterialAttributesExpressions);
		for (UMaterialExpressionSetMaterialAttributes* SetMaterialAttributesExpression : SetMaterialAttributesExpressions)
		{
			for (int32 InputIndex = 0; InputIndex < SetMaterialAttributesExpression->Inputs.Num(); InputIndex++)
			{
				FName InputName = SetMaterialAttributesExpression->GetInputName(InputIndex);
				if (InputName == TEXT("Refraction"))
				{
					return true;
				}
			}
		}
	}

	return false;
}

bool Material_SetMaterialUsageEditorImpl(UMaterial& Material, int32 Usage)
{
	return FMaterialBuildAccess::SetMaterialUsageEditor(Material, Usage);
}

uint64 Material_GetForceRecompileTextureIdsHashImpl(const UMaterial& Material)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UMaterial::GetForceRecompileTextureIdsHash);
	if (!GTextureStateInShaderMapHash)
	{
		return 0;
	}

	uint64 ForceRecompileTexturesHash = 0;
	const TArray<TObjectPtr<UMaterialExpression>> Expressions = Material.GetPartial<FMaterialBuildData>().GetAllExpressions();
	for (const UMaterialExpression* MaterialExpression : Expressions)
	{
		if (!MaterialExpression)
		{
			continue;
		}

		const uint64 ExpressionForceRecompileTextureHashes = MaterialExpression->GetTexturesForceMaterialRecompileHash();
		ForceRecompileTexturesHash += ExpressionForceRecompileTextureHashes;
	}

	return ForceRecompileTexturesHash;
}

void Material_AllMaterialsCacheResourceShadersForRenderingImpl(bool bUpdateProgressDialog, bool bCacheAllRemainingShaders)
{
	FMaterialBuildAccess::AllMaterialsCacheResourceShadersForRendering(bUpdateProgressDialog, bCacheAllRemainingShaders);
}

void Material_PreSaveEditorImpl(UMaterial& Material, FObjectPreSaveContext ObjectSaveContext)
{
	// Saves the shader map derived data (e.g. Lightmass texture GUIDs), which is deferred while the shader map is pending.
	Material.FinishPendingShaderMaps();
	// Even where FinishPendingShaderMaps defers by design (inside a completion or recache), saving would persist stale data.
	FMaterialAsyncCacheTracker::Get().CheckFinished(Material, TEXT("PreSave"));
}

void Material_RebuildShadingModelFieldImpl(UMaterial& Material)
{
	Material.GetPartial<FMaterialBuildData>().RebuildShadingModelField();
}

// ---- IMaterialCookHost implementations ----

void SerializeInlineShaderMapsForCookImpl(UMaterialInterface& Material, FArchive& Ar, TArray<FMaterialResource>& OutLoadedResources)
{
	LLM_SCOPE(ELLMTag::Shaders);
	SCOPED_LOADTIMER(SerializeInlineShaderMaps);

	Ar.UsingCustomVersion(FEditorObjectVersion::GUID);
	Ar.UsingCustomVersion(FReleaseObjectVersion::GUID);

	if (Ar.IsSaving())
	{
		FMaterialInterfaceCookData& CookData = Material.GetPartial<FMaterialInterfaceCookData>();
		UE::TSharedLock CookingResourcesLock(CookData.CachedMaterialResourcesForCookingMutex);

		int32 NumResourcesToSave = 0;
		const TArray<FMaterialResourceForCooking>* MaterialResourcesToSavePtr = nullptr;
		if (Ar.IsCooking() && Ar.IsPersistent() && !Ar.IsObjectReferenceCollector() && !Ar.ShouldSkipBulkData())
		{
			MaterialResourcesToSavePtr = CookData.CachedMaterialResourcesForCooking.Find(Ar.CookingTarget());
			check(MaterialResourcesToSavePtr != nullptr || Ar.GetLinker() == nullptr);
			if (MaterialResourcesToSavePtr != nullptr)
			{
				NumResourcesToSave = MaterialResourcesToSavePtr->Num();
			}
		}

		Ar << NumResourcesToSave;

		if (MaterialResourcesToSavePtr && NumResourcesToSave > 0)
		{
			FMaterialResourceMemoryWriter ResourceAr(Ar);
			for (const FMaterialResourceForCooking& ResourceForCooking : *MaterialResourcesToSavePtr)
			{
				FMaterialResource& Resource = *ResourceForCooking.Resource;
				FMaterialResourceWriteScope Scope(&ResourceAr, Resource);
				Resource.SerializeInlineShaderMap(ResourceAr);
			}
		}
	}
	else if (Ar.IsLoading())
	{
		int32 NumLoadedResources = 0;
		Ar << NumLoadedResources;

		if (NumLoadedResources > 0)
		{
			ERHIFeatureLevel::Type FeatureLevel = ERHIFeatureLevel::Num;
			EMaterialQualityLevel::Type QualityLevel = EMaterialQualityLevel::Num;
			OutLoadedResources.Empty(NumLoadedResources);
			FMaterialResourceProxyReader ResourceAr(Ar, FeatureLevel, QualityLevel);
			for (int32 ResourceIndex = 0; ResourceIndex < NumLoadedResources; ++ResourceIndex)
			{
				FMaterialResource& LoadedResource = OutLoadedResources[OutLoadedResources.AddDefaulted()];
				LoadedResource.SerializeInlineShaderMap(ResourceAr, NAME_None);
			}
		}
	}
}

void AddCookedMaterialResourceReferencesImpl(UMaterial& Material, FReferenceCollector& Collector)
{
	for (TPair<const ITargetPlatform*, TArray<FMaterialResourceForCooking>>& It : Material.GetPartial<FMaterialInterfaceCookData>().CachedMaterialResourcesForCooking)
	{
		for (FMaterialResourceForCooking& CurrentResource : It.Value)
		{
			if (CurrentResource.Resource)
			{
				CurrentResource.Resource->AddReferencedObjects(Collector);
			}
		}
	}

}

void DumpCookedMaterialResourcesDebugInfoImpl(const UMaterialInterface& Material, FOutputDevice& OutputDevice)
{
	for (const TPair<const ITargetPlatform*, TArray<FMaterialResourceForCooking>>& It : Material.GetPartial<FMaterialInterfaceCookData>().CachedMaterialResourcesForCooking)
	{
		for (const FMaterialResourceForCooking& ResourceForCooking : It.Value)
		{
			ResourceForCooking.Resource->DumpDebugInfo(OutputDevice);
		}
	}
}

void Material_OnCookEventImpl(UMaterial& Material, UE::Cook::ECookEvent CookEvent, UE::Cook::FCookEventContext& CookContext)
{
	if (CookEvent == UE::Cook::ECookEvent::PlatformCookDependencies && CookContext.IsCooking())
	{
		const ITargetPlatform* TargetPlatform = CookContext.GetTargetPlatform();
		check(TargetPlatform);

		TArray<FMaterialResourceForCooking>* Resources = Material.GetPartial<FMaterialInterfaceCookData>().CachedMaterialResourcesForCooking.Find(TargetPlatform);
		UE::MaterialInterface::Private::RecordMaterialDependenciesForCook(CookContext,
			Resources ? *Resources : TArray<FMaterialResourceForCooking>());

		// Functions (nested ones included) and collections feed the shader map and parameter GUIDs; declare them, since
		// the recorded shader map id is not re-read at key time.
		{
			UE_COOK_DISABLE_PACKAGE_ACCESS_TRACKING_SCOPED();
			const FName PackageName = Material.GetPackage()->GetFName();
			TArray<FName, TInlineAllocator<16>> DependencyPackages;
			const FMaterialCachedExpressionData& CachedData = Material.GetCachedExpressionData();
			for (const FMaterialFunctionInfo& Info : CachedData.FunctionInfos)
			{
				if (Info.Function && Info.Function->GetPackage()->GetFName() != PackageName)
				{
					DependencyPackages.AddUnique(Info.Function->GetPackage()->GetFName());
				}
			}
			for (const FMaterialParameterCollectionInfo& Info : CachedData.ParameterCollectionInfos)
			{
				if (Info.ParameterCollection && Info.ParameterCollection->GetPackage()->GetFName() != PackageName)
				{
					DependencyPackages.AddUnique(Info.ParameterCollection->GetPackage()->GetFName());
				}
			}
			Algo::Sort(DependencyPackages, FNameLexicalLess());
			for (FName DependencyPackage : DependencyPackages)
			{
				CookContext.AddLoadBuildDependency(UE::Cook::FCookDependency::Package(DependencyPackage));
			}
		}
	}
}

void Material_BeginCacheForCookedPlatformDataImpl(UMaterial& Material, const ITargetPlatform* TargetPlatform)
{
	LLM_SCOPE(ELLMTag::Materials);
	FMaterialInterfaceCookData& CookData = Material.GetPartial<FMaterialInterfaceCookData>();
	if (!CookData.CachedMaterialResourcesForCooking.Contains(TargetPlatform))
	{
		TArray<FName> DesiredShaderFormats;
		TargetPlatform->GetAllTargetedShaderFormats(DesiredShaderFormats);
		GetCmdLineFilterShaderFormats(DesiredShaderFormats);

		{
			UE::TUniqueLock Lock(CookData.CachedMaterialResourcesForCookingMutex);
			CookData.CachedMaterialResourcesForCooking.Add(TargetPlatform);
		}

		// Begin caching shaders for all the shader formats that the cooking target requires, then publish the material
		// resources being compiled into CachedMaterialResourcesForCooking in one step
		TArray<FMaterialResourceForCooking> NewResources;
		for (int32 FormatIndex = 0; FormatIndex < DesiredShaderFormats.Num(); FormatIndex++)
		{
			const EShaderPlatform LegacyShaderPlatform = ShaderFormatToLegacyShaderPlatform(DesiredShaderFormats[FormatIndex]);
			Material.CacheResourceShadersForCooking(LegacyShaderPlatform, NewResources, TargetPlatform);
		}

		UE::TUniqueLock Lock(CookData.CachedMaterialResourcesForCookingMutex);
		CookData.CachedMaterialResourcesForCooking.FindOrAdd(TargetPlatform).Append(MoveTemp(NewResources));
	}
}

bool Material_IsCachedCookedPlatformDataLoadedImpl(UMaterial& Material, const ITargetPlatform* TargetPlatform)
{
	LLM_SCOPE(ELLMTag::Materials);
	const TArray<FMaterialResourceForCooking>* CachedMaterialResourcesForPlatform = Material.GetPartial<FMaterialInterfaceCookData>().CachedMaterialResourcesForCooking.Find(TargetPlatform);

	if (UE_LOG_ACTIVE(LogMaterial, VeryVerbose))
	{
		TStringBuilder<2048> CookStateInfo;
		Material.AppendCompileStateDebugInfo(CookStateInfo);
		UE_LOGF(LogMaterial, VeryVerbose, "Material [%ls] Cook State:", *Material.GetName());

		UE::String::ParseTokens(CookStateInfo.ToView(), TEXT('\n'),
			[](FStringView Line)
			{
				UE_LOGF(LogMaterial, VeryVerbose, "%.*ls", Line.Len(), Line.GetData());
			}, UE::String::EParseTokensOptions::SkipEmpty);
	}

	// this should always succeed if BeginCacheForCookedPlatformData is called first
	if (CachedMaterialResourcesForPlatform != nullptr)
	{
		for (const FMaterialResourceForCooking& MaterialResource : *CachedMaterialResourcesForPlatform)
		{
			if (MaterialResource.Resource->IsCompilationFinished() == false)
			{
				return false;
			}
		}
		return true;
	}
	return false;
}

void Material_ClearCachedCookedPlatformDataImpl(UMaterial& Material, const ITargetPlatform* TargetPlatform)
{
	if (GIsBuildMachine)
	{
		// Dump debug info for the DefaultMaterial.
		TRACE_CPUPROFILER_EVENT_SCOPE(DumpDebugShaderInfoDefaultMaterial);

		if (Material.IsDefaultMaterial() && Material.MaterialDomain == EMaterialDomain::MD_Surface)
		{
			// Make the file in the automation directory so it will be uploaded as a build artifact.
			const FString Filename = FString::Printf(TEXT("%s%s-%s-%s.csv"), FApp::GetProjectName(), BuildSettings::GetBuildVersion(), *Material.GetName(), *FDateTime::Now().ToString());
			const FString FilenameFull = FPaths::Combine(*FPaths::EngineDir(), TEXT("Programs"), TEXT("AutomationTool"), TEXT("Saved"), TEXT("Logs"), Filename);

			if (FArchive* FileArchive = IFileManager::Get().CreateDebugFileWriter(*FilenameFull))
			{
				FOutputDeviceArchiveWrapper Wrapper(FileArchive);
				Material.DumpDebugInfo(Wrapper);
				FileArchive->Close();
				delete FileArchive;
			}
		}
	}

	FMaterialInterfaceCookData& CookData = Material.GetPartial<FMaterialInterfaceCookData>();
	TArray<TRefCountPtr<FMaterialResource>> MaterialsToDelete;
	{
		TArray<FMaterialResourceForCooking> CachedMaterialResourcesForPlatform;
		{
			UE::TUniqueLock Lock(CookData.CachedMaterialResourcesForCookingMutex);
			CookData.CachedMaterialResourcesForCooking.RemoveAndCopyValue(TargetPlatform, CachedMaterialResourcesForPlatform);
		}
		MaterialsToDelete.Reserve(CachedMaterialResourcesForPlatform.Num());
		for (FMaterialResourceForCooking& MaterialToDelete : CachedMaterialResourcesForPlatform)
		{
			MaterialsToDelete.Add(MoveTemp(MaterialToDelete.Resource));
		}
	}
	FMaterial::DeferredDeleteArray(MaterialsToDelete);
}

void Material_ClearAllCachedCookedPlatformDataImpl(UMaterial& Material)
{
	FMaterialInterfaceCookData& CookData = Material.GetPartial<FMaterialInterfaceCookData>();
	TMap<const ITargetPlatform*, TArray<FMaterialResourceForCooking>> ResourcesToClear;
	{
		UE::TUniqueLock Lock(CookData.CachedMaterialResourcesForCookingMutex);
		ResourcesToClear = MoveTemp(CookData.CachedMaterialResourcesForCooking);
		CookData.CachedMaterialResourcesForCooking.Empty();
	}

	TArray<TRefCountPtr<FMaterialResource>> MaterialsToDelete;
	for (TPair<const ITargetPlatform*, TArray<FMaterialResourceForCooking>>& It : ResourcesToClear)
	{
		MaterialsToDelete.Reserve(MaterialsToDelete.Num() + It.Value.Num());
		for (FMaterialResourceForCooking& MaterialToDelete : It.Value)
		{
			MaterialsToDelete.Add(MoveTemp(MaterialToDelete.Resource));
		}
	}
	FMaterial::DeferredDeleteArray(MaterialsToDelete);
}

void Material_SaveShaderStableKeysInnerImpl(UMaterial& Material, const ITargetPlatform* TP, const FStableShaderKeyAndValue& InSaveKeyVal)
{
	FStableShaderKeyAndValue SaveKeyVal(InSaveKeyVal);
	SaveKeyVal.MaterialDomain = FName(*MaterialDomainString(Material.MaterialDomain));
	// Child material instances call this while saving their own package, possibly on a save thread
	const FMaterialInterfaceCookData& CookData = Material.GetPartial<FMaterialInterfaceCookData>();
	UE::TSharedLock Lock(CookData.CachedMaterialResourcesForCookingMutex);
	const TArray<FMaterialResourceForCooking>* MatRes = CookData.CachedMaterialResourcesForCooking.Find(TP);
	if (MatRes)
	{
		for (const FMaterialResourceForCooking& Mat : *MatRes)
		{
			if (Mat.Resource)
			{
				Mat.Resource->SaveShaderStableKeys(SaveKeyVal);
			}
		}
	}
}

void Material_AppendCompileStateDebugInfoImpl(const UMaterial& Material, FStringBuilderBase& OutDebugInfo)
{
	const FMaterialInterfaceCookData& CookData = Material.GetPartial<FMaterialInterfaceCookData>();
	if (!CookData.CachedMaterialResourcesForCooking.IsEmpty())
	{
		for (auto Iter = CookData.CachedMaterialResourcesForCooking.CreateConstIterator(); Iter; ++Iter)
		{
			for (const FMaterialResourceForCooking& Resource : Iter.Value())
			{
				OutDebugInfo << "Resource for platform " << LexToString(Resource.Platform) << ", IsCachingShaders=" << (Resource.Resource->IsCachingShaders() ? "true" : "false") << "\n";
				Resource.Resource->AppendCompileStateDebugInfo(OutDebugInfo);
			}
		}
	}
	else
	{
		OutDebugInfo << "No resources created\n";
	}
}

void Material_CacheResourceShadersForCookingImpl(UMaterial& Material, EShaderPlatform ShaderPlatform, TArray<FMaterialResourceForCooking>& OutCachedMaterialResources, const ITargetPlatform* TargetPlatform, bool bBlocking)
{
	FMaterialCookAccess::CacheResourceShadersForCooking(Material, ShaderPlatform, OutCachedMaterialResources, TargetPlatform, bBlocking);
}
#endif // WITH_EDITOR

} // namespace UE::Materials::Private

#undef LOCTEXT_NAMESPACE
