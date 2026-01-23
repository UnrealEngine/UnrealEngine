// Copyright Epic Games, Inc. All Rights Reserved.

#include "Item/MetaHumanCrowdOutfitPipeline.h"

#include "Components/InstancedSkinnedMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Item/MetaHumanOutfitPipeline.h"
#include "MetaHumanItemEditorPipeline.h"
#include "MetaHumanCrowdLog.h"
#include "MetaHumanWardrobeItem.h"

#include "Logging/StructuredLog.h"

namespace UE::MetaHuman::MaterialUtils
{
	// WIP ISKM support
	//void SetInstanceParametersOnCustomData(
	//	const TArray<FMetaHumanMaterialParameter>& InMaterialParameters,
	//	const TMap<FName, FMetaHumanCrowdOutfitInstancedMaterial>& InInstancedComponentOverrideMaterials,
	//	const TArray<FName>& InAvailableSlots,
	//	const FInstancedStruct& InParameterValues,
	//	TArrayView<float> OutCustomData)
	//{
	//	const UScriptStruct* ParameterValueStruct = InParameterValues.GetScriptStruct();
	//	if (!ParameterValueStruct)
	//	{
	//		return;
	//	}

	//	for (TFieldIterator<FProperty> PropertyIterator(ParameterValueStruct); PropertyIterator; ++PropertyIterator)
	//	{
	//		const FMetaHumanMaterialParameter* Parameter = Algo::FindBy(InMaterialParameters, PropertyIterator->GetFName(), &FMetaHumanMaterialParameter::InstanceParameterName);
	//		if (!Parameter)
	//		{
	//			// TODO: log error as this suggests InMaterialParameters have changed since assembly
	//			continue;
	//		}

	//		// Slot names are collected either from slot indices or explicit slot names defined on the parameter
	//		TArray<FName> SlotNames;

	//		switch (Parameter->SlotTarget)
	//		{
	//			case EMetaHumanRuntimeMaterialParameterSlotTarget::SlotNames:
	//			{
	//				SlotNames = Parameter->SlotNames;
	//				break;
	//			}
	//			case EMetaHumanRuntimeMaterialParameterSlotTarget::SlotIndices:
	//			{
	//				for (int32 SlotIndex : Parameter->SlotIndices)
	//				{
	//					if (InAvailableSlots.IsValidIndex(SlotIndex))
	//					{
	//						SlotNames.Add(InAvailableSlots[SlotIndex]);
	//					}
	//				}
	//				break;
	//			}
	//			default:
	//				break;
	//		}

	//		for (const FName SlotName : SlotNames)
	//		{
	//			const FMetaHumanCrowdOutfitInstancedMaterial* InstancedMaterial = InInstancedComponentOverrideMaterials.Find(SlotName);

	//			if (!InstancedMaterial)
	//			{
	//				// TODO: log error. This shouldn't happen
	//				continue;
	//			}

	//			const FMetaHumanCrowdOutfitCustomDataFormat* CustomDataFormat = InstancedMaterial->InstanceParameterNameToCustomDataFormat.Find(Parameter->InstanceParameterName);
	//			if (!CustomDataFormat)
	//			{
	//				// TODO: log error. This shouldn't happen
	//				continue;
	//			}

	//			switch (Parameter->ParameterType)
	//			{
	//				case EMetaHumanRuntimeMaterialParameterType::Toggle:
	//				{
	//					(const FBoolProperty* CastProperty = CastField<FBoolProperty>(Property)) )

	//					const TValueOrError<bool, EPropertyBagResult> Result = InPropertyBag.GetValueBool(PropertyDesc);
	//					if (!Result.HasValue())
	//					{
	//						break;
	//					}

	//					if (!OutCustomData.IsValidIndex(CustomDataFormat->CustomDataOffset))
	//					{
	//						// TODO: log error. This shouldn't happen
	//						continue;
	//					}

	//					OutCustomData[CustomDataFormat->CustomDataOffset] = Result.GetValue() ? 1.0f : 0.0f;
	//				}
	//				break;

	//				case EMetaHumanRuntimeMaterialParameterType::Scalar:
	//				{
	//					const TValueOrError<float, EPropertyBagResult> Result = InPropertyBag.GetValueFloat(PropertyDesc);
	//					if (!Result.HasValue())
	//					{
	//						break;
	//					}

	//					if (!OutCustomData.IsValidIndex(CustomDataFormat->CustomDataOffset))
	//					{
	//						// TODO: log error. This shouldn't happen
	//						continue;
	//					}

	//					OutCustomData[CustomDataFormat->CustomDataOffset] = Result.GetValue();
	//				}
	//				break;

	//				case EMetaHumanRuntimeMaterialParameterType::Vector:
	//				{
	//					const TValueOrError<FLinearColor*, EPropertyBagResult> Result = InPropertyBag.GetValueStruct<FLinearColor>(PropertyDesc);
	//					if (!Result.HasValue()
	//						&& Result.GetValue() != nullptr)
	//					{
	//						break;
	//					}

	//					int32 ComponentCustomDataOffset = CustomDataFormat->CustomDataOffset;
	//					for (int32 ComponentIndex = 0; ComponentIndex < 4; ComponentIndex++)
	//					{
	//						bool bIsComponentUsed = false;
	//						switch (ComponentIndex)
	//						{
	//							case 0:
	//								bIsComponentUsed = CustomDataFormat->bUseChannelR;
	//								break;

	//							case 1:
	//								bIsComponentUsed = CustomDataFormat->bUseChannelG;
	//								break;

	//							case 2:
	//								bIsComponentUsed = CustomDataFormat->bUseChannelB;
	//								break;

	//							case 3:
	//								bIsComponentUsed = CustomDataFormat->bUseChannelA;
	//								break;

	//							default:
	//								checkNoEntry();
	//						}

	//						if (!bIsComponentUsed)
	//						{
	//							continue;
	//						}

	//						if (!OutCustomData.IsValidIndex(ComponentCustomDataOffset))
	//						{
	//							// TODO: log error
	//							continue;
	//						}

	//						OutCustomData[ComponentCustomDataOffset] = Result.GetValue()->Component(ComponentIndex);
	//						ComponentCustomDataOffset++;
	//					}
	//				}
	//				break;

	//				case EMetaHumanRuntimeMaterialParameterType::DoubleVector:
	//				{
	//					// TODO: support this
	//				}
	//				break;

	//				case EMetaHumanRuntimeMaterialParameterType::Texture:

	//				case EMetaHumanRuntimeMaterialParameterType::TextureCollection:

	//				case EMetaHumanRuntimeMaterialParameterType::Font:

	//				case EMetaHumanRuntimeMaterialParameterType::RuntimeVirtualTexture:

	//				case EMetaHumanRuntimeMaterialParameterType::SparseVolumeTexture:
	//					break;
	//			}
	//		}
	//	}
	//}

	void SetInstanceParametersOnCustomData(
		const TArray<FMetaHumanMaterialParameter>& InMaterialParameters,
		const TMap<FName, FMetaHumanCrowdOutfitInstancedMaterial>& InInstancedComponentOverrideMaterials,
		const TArray<FName>& InAvailableSlots,
		const FInstancedPropertyBag& InPropertyBag,
		TArrayView<float> OutCustomData)
	{
		const UPropertyBag* PropertyBag = InPropertyBag.GetPropertyBagStruct();
		if (!PropertyBag)
		{
			return;
		}

		for (const FPropertyBagPropertyDesc& PropertyDesc : PropertyBag->GetPropertyDescs())
		{
			const FMetaHumanMaterialParameter* Parameter = Algo::FindBy(InMaterialParameters, PropertyDesc.Name, &FMetaHumanMaterialParameter::InstanceParameterName);
			if (!Parameter)
			{
				// TODO: log error as this suggests InMaterialParameters have changed since assembly
				continue;
			}

			// Slot names are collected either from slot indices or explicit slot names defined on the parameter
			TArray<FName> SlotNames;

			switch (Parameter->SlotTarget)
			{
				case EMetaHumanRuntimeMaterialParameterSlotTarget::SlotNames:
				{
					SlotNames = Parameter->SlotNames;
					break;
				}
				case EMetaHumanRuntimeMaterialParameterSlotTarget::SlotIndices:
				{
					for (int32 SlotIndex : Parameter->SlotIndices)
					{
						if (InAvailableSlots.IsValidIndex(SlotIndex))
						{
							SlotNames.Add(InAvailableSlots[SlotIndex]);
						}
					}
					break;
				}
				default:
					break;
			}

			for (const FName SlotName : SlotNames)
			{
				const FMetaHumanCrowdOutfitInstancedMaterial* InstancedMaterial = InInstancedComponentOverrideMaterials.Find(SlotName);

				if (!InstancedMaterial)
				{
					// TODO: log error. This shouldn't happen
					continue;
				}

				const FMetaHumanCrowdOutfitCustomDataFormat* CustomDataFormat = InstancedMaterial->InstanceParameterNameToCustomDataFormat.Find(Parameter->InstanceParameterName);
				if (!CustomDataFormat)
				{
					// TODO: log error. This shouldn't happen
					continue;
				}

				switch (Parameter->ParameterType)
				{
					case EMetaHumanRuntimeMaterialParameterType::Toggle:
					{
						const TValueOrError<bool, EPropertyBagResult> Result = InPropertyBag.GetValueBool(PropertyDesc);
						if (!Result.HasValue())
						{
							break;
						}

						if (!OutCustomData.IsValidIndex(CustomDataFormat->CustomDataOffset))
						{
							// TODO: log error. This shouldn't happen
							continue;
						}

						OutCustomData[CustomDataFormat->CustomDataOffset] = Result.GetValue() ? 1.0f : 0.0f;
					}
					break;

					case EMetaHumanRuntimeMaterialParameterType::Scalar:
					{
						const TValueOrError<float, EPropertyBagResult> Result = InPropertyBag.GetValueFloat(PropertyDesc);
						if (!Result.HasValue())
						{
							break;
						}

						if (!OutCustomData.IsValidIndex(CustomDataFormat->CustomDataOffset))
						{
							// TODO: log error. This shouldn't happen
							continue;
						}

						OutCustomData[CustomDataFormat->CustomDataOffset] = Result.GetValue();
					}
					break;

					case EMetaHumanRuntimeMaterialParameterType::Vector:
					{
						const TValueOrError<FLinearColor*, EPropertyBagResult> Result = InPropertyBag.GetValueStruct<FLinearColor>(PropertyDesc);
						if (!Result.HasValue()
							|| Result.GetValue() != nullptr)
						{
							break;
						}

						int32 ComponentCustomDataOffset = CustomDataFormat->CustomDataOffset;
						for (int32 ComponentIndex = 0; ComponentIndex < 4; ComponentIndex++)
						{
							bool bIsComponentUsed = false;
							switch (ComponentIndex)
							{
								case 0:
									bIsComponentUsed = CustomDataFormat->bUseChannelR;
									break;

								case 1:
									bIsComponentUsed = CustomDataFormat->bUseChannelG;
									break;

								case 2:
									bIsComponentUsed = CustomDataFormat->bUseChannelB;
									break;

								case 3:
									bIsComponentUsed = CustomDataFormat->bUseChannelA;
									break;

								default:
									checkNoEntry();
							}

							if (!bIsComponentUsed)
							{
								continue;
							}

							if (!OutCustomData.IsValidIndex(ComponentCustomDataOffset))
							{
								// TODO: log error
								continue;
							}

							OutCustomData[ComponentCustomDataOffset] = Result.GetValue()->Component(ComponentIndex);
							ComponentCustomDataOffset++;
						}
					}
					break;

					case EMetaHumanRuntimeMaterialParameterType::DoubleVector:
					{
						// TODO: support this
					}
					break;

					case EMetaHumanRuntimeMaterialParameterType::Texture:

					case EMetaHumanRuntimeMaterialParameterType::TextureCollection:

					case EMetaHumanRuntimeMaterialParameterType::Font:

					case EMetaHumanRuntimeMaterialParameterType::RuntimeVirtualTexture:

					case EMetaHumanRuntimeMaterialParameterType::SparseVolumeTexture:
						break;
				}
			}
		}
	}
} //  UE::MetaHuman::MaterialUtils

UMetaHumanCrowdOutfitPipeline::UMetaHumanCrowdOutfitPipeline()
{
	// Initialize the specification
	{
		Specification = CreateDefaultSubobject<UMetaHumanCharacterPipelineSpecification>("Specification");

		Specification->BuildOutputStruct = FMetaHumanCrowdOutfitBuildOutput::StaticStruct();
		Specification->AssemblyInputStruct = FMetaHumanCrowdOutfitAssemblyInput::StaticStruct();
		Specification->AssemblyOutputStruct = FMetaHumanCrowdOutfitAssemblyOutput::StaticStruct();
	}
}

#if WITH_EDITOR
void UMetaHumanCrowdOutfitPipeline::SetDefaultEditorPipeline()
{
	EditorPipeline = nullptr;

	const TSubclassOf<UMetaHumanItemEditorPipeline> EditorPipelineClass = GetEditorPipelineClass();
	if (EditorPipelineClass)
	{
		EditorPipeline = NewObject<UMetaHumanItemEditorPipeline>(this, EditorPipelineClass);
	}
}

const UMetaHumanItemEditorPipeline* UMetaHumanCrowdOutfitPipeline::GetEditorPipeline() const
{
	// If there's no editor pipeline instance, we can use the Class Default Object, because 
	// pipelines are stateless and won't be modified when used.
	//
	// This is unfortunately a slow path, as it involves looking the class up by name. We could
	// cache this if it becomes a performance issue.
	if (!EditorPipeline)
	{
		const TSubclassOf<UMetaHumanItemEditorPipeline> EditorPipelineClass = GetEditorPipelineClass();
		if (EditorPipelineClass)
		{
			return EditorPipelineClass.GetDefaultObject();
		}
	}

	return EditorPipeline;
}

TSubclassOf<UMetaHumanItemEditorPipeline> UMetaHumanCrowdOutfitPipeline::GetEditorPipelineClass() const
{
	const TSoftClassPtr<UMetaHumanItemEditorPipeline> SoftEditorPipelineClass(FSoftObjectPath(TEXT("/Script/MetaHumanCrowdEditor.MetaHumanCrowdOutfitEditorPipeline")));
	
	return SoftEditorPipelineClass.Get();
}
#endif

void UMetaHumanCrowdOutfitPipeline::AssembleItem(
	const FMetaHumanPaletteItemPath& BaseItemPath,
	const TArray<FMetaHumanPipelineSlotSelectionData>& SlotSelections,
	const FMetaHumanPaletteBuiltData& ItemBuiltData,
	const FInstancedStruct& AssemblyInput,
	TNotNull<UObject*> OuterForGeneratedObjects,
	const FOnAssemblyComplete& OnComplete) const
{
	const FInstancedStruct& BuildOutput = ItemBuiltData.ItemBuiltData[BaseItemPath].BuildOutput;

	if (!BuildOutput.GetPtr<FMetaHumanCrowdOutfitBuildOutput>())
	{
		UE_LOGFMT(LogMetaHumanCrowd, Error, "Build output not provided to Crowd Outfit pipeline during assembly");
		
		OnComplete.ExecuteIfBound(FMetaHumanAssemblyOutput());
		return;
	}

	if (!AssemblyInput.GetPtr<FMetaHumanCrowdOutfitAssemblyInput>())
	{
		UE_LOGFMT(LogMetaHumanCrowd, Error, "Assembly input not provided to Crowd Outfit pipeline during assembly");
		
		OnComplete.ExecuteIfBound(FMetaHumanAssemblyOutput());
		return;
	}

	const FMetaHumanCrowdOutfitBuildOutput& OutfitBuildOutput = BuildOutput.Get<FMetaHumanCrowdOutfitBuildOutput>();
	const FMetaHumanCrowdOutfitAssemblyInput& OutfitAssemblyInput = AssemblyInput.Get<FMetaHumanCrowdOutfitAssemblyInput>();

	FMetaHumanAssemblyOutput AssemblyOutput;
	FMetaHumanCrowdOutfitAssemblyOutput& OutfitAssemblyOutput = AssemblyOutput.PipelineAssemblyOutput.InitializeAs<FMetaHumanCrowdOutfitAssemblyOutput>();

	const TObjectPtr<USkeletalMesh>* OutfitMesh = OutfitBuildOutput.BodyToOutfitMeshMap.Find(OutfitAssemblyInput.BodyItem);
	if (!OutfitMesh)
	{
		UE_LOGFMT(LogMetaHumanCrowd, Error, "Failed to find outfit mesh for Body item {Body} during Crowd Outfit assembly", OutfitAssemblyInput.BodyItem.ToDebugString());
		
		OnComplete.ExecuteIfBound(FMetaHumanAssemblyOutput());
		return;
	}

	OutfitAssemblyOutput.OutfitMesh = *OutfitMesh;

	if (SourceOutfitItem)
	{
		if (const UMetaHumanOutfitPipeline* SourcePipeline = Cast<UMetaHumanOutfitPipeline>(SourceOutfitItem->GetPipeline()))
		{
			FMetaHumanInstanceParameterOutput InstanceParameterOutput;
			FMetaHumanOutfitPipelineParameterContext& ParameterContext = InstanceParameterOutput.ParameterContext.InitializeAs<FMetaHumanOutfitPipelineParameterContext>();

			SourcePipeline->GenerateInstanceParameters(
				OutfitAssemblyOutput.OutfitMesh,
				OuterForGeneratedObjects,
				InstanceParameterOutput.Parameters,
				ParameterContext,
				OutfitAssemblyOutput.MeshComponentOverrideMaterials,
				AssemblyOutput.Metadata);

			if (InstanceParameterOutput.Parameters.IsValid())
			{
				OutfitAssemblyOutput.InstancedComponentOverrideMaterials = InstancedComponentOverrideMaterials;
				OutfitAssemblyOutput.AvailableSlots = ParameterContext.AvailableSlots;
				OutfitAssemblyOutput.RuntimeMaterialParameters = SourcePipeline->RuntimeMaterialParameters;

				AssemblyOutput.InstanceParameters.Add(BaseItemPath, MoveTemp(InstanceParameterOutput));
			}
		}
	}

	OnComplete.ExecuteIfBound(MoveTemp(AssemblyOutput));
}

void UMetaHumanCrowdOutfitPipeline::SetInstanceParameters(const FInstancedStruct& ParameterContext, const FInstancedPropertyBag& Parameters) const
{
	if (SourceOutfitItem)
	{
		if (const UMetaHumanOutfitPipeline* SourcePipeline = Cast<UMetaHumanOutfitPipeline>(SourceOutfitItem->GetPipeline()))
		{
			SourcePipeline->SetInstanceParameters(ParameterContext, Parameters);
		}
	}
}

TNotNull<const UMetaHumanCharacterPipelineSpecification*> UMetaHumanCrowdOutfitPipeline::GetSpecification() const
{
	return Specification;
}

void UMetaHumanCrowdOutfitPipeline::ApplyCrowdOutfitAssemblyOutputToMeshComponent(const FMetaHumanCrowdOutfitAssemblyOutput& OutfitAssemblyOutput, USkeletalMeshComponent* Component)
{
	Component->SetSkeletalMesh(OutfitAssemblyOutput.OutfitMesh);
	Component->EmptyOverrideMaterials();

	for (const TPair<FName, TObjectPtr<UMaterialInterface>>& OverrideMaterial : OutfitAssemblyOutput.MeshComponentOverrideMaterials)
	{
		const int32 MaterialIndex = Component->GetMaterialIndex(OverrideMaterial.Key);
		if (MaterialIndex != INDEX_NONE)
		{
			Component->SetMaterial(MaterialIndex, OverrideMaterial.Value);
		}
	}
}

void UMetaHumanCrowdOutfitPipeline::ApplyCrowdOutfitAssemblyOutputToInstancedMeshComponent(const FMetaHumanCrowdOutfitAssemblyOutput& OutfitAssemblyOutput, UInstancedSkinnedMeshComponent* Component)
{
	Component->SetSkinnedAssetAndUpdate(OutfitAssemblyOutput.OutfitMesh);
	Component->EmptyOverrideMaterials();

	// Apply non-instanced override materials first, so that materials without instance parameters
	// will carry over automatically to the instanced path without needing to be set up in both 
	// places.
	for (const TPair<FName, TObjectPtr<UMaterialInterface>>& OverrideMaterial : OutfitAssemblyOutput.MeshComponentOverrideMaterials)
	{
		const int32 MaterialIndex = Component->GetMaterialIndex(OverrideMaterial.Key);
		if (MaterialIndex != INDEX_NONE)
		{
			Component->SetMaterial(MaterialIndex, OverrideMaterial.Value);
		}
	}

	for (const TPair<FName, FMetaHumanCrowdOutfitInstancedMaterial>& OverrideMaterial : OutfitAssemblyOutput.InstancedComponentOverrideMaterials)
	{
		const int32 MaterialIndex = Component->GetMaterialIndex(OverrideMaterial.Key);
		if (MaterialIndex != INDEX_NONE)
		{
			Component->SetMaterial(MaterialIndex, OverrideMaterial.Value.InstancedComponentMaterial);
		}
	}
}

void UMetaHumanCrowdOutfitPipeline::ApplyCrowdOutfitInstanceParametersToCustomData(
	const FMetaHumanCrowdOutfitAssemblyOutput& OutfitAssemblyOutput,
	const FInstancedStruct& Parameters,
	TArray<float>& OutCustomData)
{
	//UE::MetaHuman::MaterialUtils::SetInstanceParametersOnCustomData(
	//	OutfitAssemblyOutput.RuntimeMaterialParameters,
	//	OutfitAssemblyOutput.InstancedComponentOverrideMaterials,
	//	OutfitAssemblyOutput.AvailableSlots,
	//	Parameters,
	//	OutCustomData)
}

void UMetaHumanCrowdOutfitPipeline::ApplyCrowdOutfitInstanceParametersToCustomData(
	const FMetaHumanCrowdOutfitAssemblyOutput& OutfitAssemblyOutput,
	const FInstancedPropertyBag& Parameters,
	TArray<float>& OutCustomData)
{
	UE::MetaHuman::MaterialUtils::SetInstanceParametersOnCustomData(
		OutfitAssemblyOutput.RuntimeMaterialParameters,
		OutfitAssemblyOutput.InstancedComponentOverrideMaterials,
		OutfitAssemblyOutput.AvailableSlots,
		Parameters,
		OutCustomData);
}
