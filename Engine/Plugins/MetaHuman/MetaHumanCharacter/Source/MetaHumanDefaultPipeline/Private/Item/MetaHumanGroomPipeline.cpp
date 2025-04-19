// Copyright Epic Games, Inc. All Rights Reserved.

#include "Item/MetaHumanGroomPipeline.h"

#include "MetaHumanDefaultPipelineLog.h"
#include "MetaHumanItemEditorPipeline.h"

#include "Algo/Find.h"
#include "GroomAsset.h"
#include "GroomBindingAsset.h"
#include "GroomComponent.h"
#include "Logging/StructuredLog.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Texture.h"

UMetaHumanGroomPipeline::UMetaHumanGroomPipeline()
{
	// Initialize the specification
	{
		Specification = CreateDefaultSubobject<UMetaHumanCharacterPipelineSpecification>("Specification");

		Specification->BuildOutputStruct = FMetaHumanGroomPipelineBuildOutput::StaticStruct();
		Specification->AssemblyInputStruct = FMetaHumanGroomPipelineAssemblyInput::StaticStruct();
		Specification->AssemblyOutputStruct = FMetaHumanGroomPipelineAssemblyOutput::StaticStruct();
	}
}

#if WITH_EDITOR
void UMetaHumanGroomPipeline::SetDefaultEditorPipeline()
{
	EditorPipeline = nullptr;

	const TSubclassOf<UMetaHumanItemEditorPipeline> EditorPipelineClass = GetEditorPipelineClass();
	if (EditorPipelineClass)
	{
		EditorPipeline = NewObject<UMetaHumanItemEditorPipeline>(this, EditorPipelineClass);
	}
}

const UMetaHumanItemEditorPipeline* UMetaHumanGroomPipeline::GetEditorPipeline() const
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

TSubclassOf<UMetaHumanItemEditorPipeline> UMetaHumanGroomPipeline::GetEditorPipelineClass() const
{
	const TSoftClassPtr<UMetaHumanItemEditorPipeline> SoftEditorPipelineClass(FSoftObjectPath(TEXT("/Script/MetaHumanDefaultEditorPipeline.MetaHumanGroomEditorPipeline")));
	
	return SoftEditorPipelineClass.Get();
}
#endif

void UMetaHumanGroomPipeline::AssembleItem(
	const FMetaHumanPaletteItemPath& BaseItemPath,
	const TArray<FMetaHumanPipelineSlotSelectionData>& SlotSelections,
	const FInstancedStruct& BuildOutput,
	const FInstancedStruct& AssemblyInput,
	TNotNull<UObject*> OuterForGeneratedObjects,
	const FOnAssemblyComplete& OnComplete) const
{
	if (!BuildOutput.GetPtr<FMetaHumanGroomPipelineBuildOutput>())
	{
		UE_LOGFMT(LogMetaHumanDefaultPipeline, Error, "Build output not provided to Groom pipeline during assembly");
		
		OnComplete.ExecuteIfBound(FMetaHumanAssemblyOutput());
		return;
	}

	if (!AssemblyInput.GetPtr<FMetaHumanGroomPipelineAssemblyInput>())
	{
		UE_LOGFMT(LogMetaHumanDefaultPipeline, Error, "Assembly input not provided to Groom pipeline during assembly");
		
		OnComplete.ExecuteIfBound(FMetaHumanAssemblyOutput());
		return;
	}

	const FMetaHumanGroomPipelineBuildOutput& GroomBuildOutput = BuildOutput.Get<FMetaHumanGroomPipelineBuildOutput>();
	const FMetaHumanGroomPipelineAssemblyInput& GroomAssemblyInput = AssemblyInput.Get<FMetaHumanGroomPipelineAssemblyInput>();

	const TObjectPtr<UGroomBindingAsset>* GroomBindingPtr = GroomBuildOutput.Bindings.FindByPredicate(
		[TargetMesh = GroomAssemblyInput.TargetMesh](const TObjectPtr<UGroomBindingAsset>& Binding)
		{
			return Binding
				&& TargetMesh == Binding->GetTargetSkeletalMesh();
		});

	if (!GroomBindingPtr)
	{
		UE_LOGFMT(LogMetaHumanDefaultPipeline, Error, "The requested skeletal mesh ({Mesh}) was not found in the Groom pipeline's build output", GetPathNameSafe(GroomAssemblyInput.TargetMesh));
		OnComplete.ExecuteIfBound(FMetaHumanAssemblyOutput());
		return;
	}

	FMetaHumanAssemblyOutput AssemblyOutput;
	FMetaHumanInstanceParameterOutput InstanceParameterOutput;

	FMetaHumanGroomPipelineAssemblyOutput& GroomAssemblyOutput = AssemblyOutput.PipelineAssemblyOutput.InitializeAs<FMetaHumanGroomPipelineAssemblyOutput>();
	GroomAssemblyOutput.Binding = *GroomBindingPtr;

	// TODO: Could initialise this only if there are parameters
	FMetaHumanGroomPipelineParameterContext& ParameterContext = InstanceParameterOutput.ParameterContext.InitializeAs<FMetaHumanGroomPipelineParameterContext>();

	if (GroomAssemblyOutput.Binding)
	{
		if (const UGroomAsset* Groom = GroomAssemblyOutput.Binding->GetGroom())
		{
			for (const FHairGroupsMaterial& GroupMaterial : Groom->GetHairGroupsMaterials())
			{
				if (GroomAssemblyOutput.OverrideMaterials.Contains(GroupMaterial.SlotName))
				{
					// A slot with the same name has already been processed.
					//
					// We can only support one slot for each slot name.
					continue;
				}

				TObjectPtr<UMaterialInterface> AssemblyMaterial = GroupMaterial.Material;

				const TObjectPtr<UMaterialInterface>* PipelineMaterialOverride = OverrideMaterials.Find(GroupMaterial.SlotName);
				if (PipelineMaterialOverride != nullptr)
				{
					AssemblyMaterial = *PipelineMaterialOverride;
				}

				if (!AssemblyMaterial)
				{
					// No material is assigned to this slot
					continue;
				}

				const bool bIsMaterialExposedToInstanceParameter = RuntimeMaterialParameters.ContainsByPredicate(
					[SlotName = GroupMaterial.SlotName](const FMetaHumanGroomMaterialParameter& GroomMaterialParameter)
					{
						return GroomMaterialParameter.MaterialSlot == SlotName;
					});

				if (bIsMaterialExposedToInstanceParameter)
				{
					TArray<FPropertyBagPropertyDesc> ParameterProperties;
					ParameterProperties.Reserve(RuntimeMaterialParameters.Num());
					for (const FMetaHumanGroomMaterialParameter& GroomMaterialParameter : RuntimeMaterialParameters)
					{
						if (GroomMaterialParameter.MaterialSlot == GroupMaterial.SlotName)
						{
							FPropertyBagPropertyDesc PropertyDesc;
							PropertyDesc.Name = GroomMaterialParameter.InstanceParameterName;

#if WITH_EDITORONLY_DATA
							for (const TPair<FName, FString>& ItPair : GroomMaterialParameter.PropertyMetadata)
							{
								PropertyDesc.MetaData.Add(FPropertyBagPropertyDescMetaData(ItPair.Key, ItPair.Value));
							}
#endif

							// Determine property type from parameter type
							bool bSuccess = false;
							switch (GroomMaterialParameter.ParameterType)
							{
								case EMetaHumanRuntimeMaterialParameterType::Toggle:
								{
									PropertyDesc.ValueType = EPropertyBagPropertyType::Bool;

									FMaterialParameterMetadata Value;
									bSuccess = AssemblyMaterial->GetParameterValue(EMaterialParameterType::Scalar, GroomMaterialParameter.MaterialParameter, Value);
								}
								break;

								case EMetaHumanRuntimeMaterialParameterType::Scalar:
								{
									PropertyDesc.ValueType = EPropertyBagPropertyType::Float;

									FMaterialParameterMetadata Value;
									bSuccess = AssemblyMaterial->GetParameterValue(EMaterialParameterType::Scalar, GroomMaterialParameter.MaterialParameter, Value);
								}
								break;

								case EMetaHumanRuntimeMaterialParameterType::Vector:
								{
									PropertyDesc.ValueType = EPropertyBagPropertyType::Struct;
									PropertyDesc.ValueTypeObject = TBaseStructure<FLinearColor>::Get();

									FMaterialParameterMetadata Value;
									bSuccess = AssemblyMaterial->GetParameterValue(EMaterialParameterType::Vector, GroomMaterialParameter.MaterialParameter, Value);
								}
								break;

								case EMetaHumanRuntimeMaterialParameterType::DoubleVector:

								case EMetaHumanRuntimeMaterialParameterType::Texture:
								{
									PropertyDesc.ValueType = EPropertyBagPropertyType::Object;
									PropertyDesc.ValueTypeObject = UTexture::StaticClass();

									FMaterialParameterMetadata Value;
									bSuccess = AssemblyMaterial->GetParameterValue(EMaterialParameterType::Texture, GroomMaterialParameter.MaterialParameter, Value);
								}

								case EMetaHumanRuntimeMaterialParameterType::TextureCollection:

								case EMetaHumanRuntimeMaterialParameterType::Font:

								case EMetaHumanRuntimeMaterialParameterType::RuntimeVirtualTexture:

								case EMetaHumanRuntimeMaterialParameterType::SparseVolumeTexture:
									break;
							}

							if (!bSuccess)
							{
								continue;
							}

							ParameterProperties.Add(PropertyDesc);
						}
					}

					if (ParameterProperties.Num() == 0)
					{
						continue;
					}

					if (!AssemblyMaterial->IsA<UMaterialInstanceDynamic>())
					{
						AssemblyMaterial = UMaterialInstanceDynamic::Create(AssemblyMaterial, OuterForGeneratedObjects);
						AssemblyOutput.Metadata.Emplace(AssemblyMaterial, TEXT("Grooms"), AssemblyMaterial->GetName());
					}

					InstanceParameterOutput.Parameters.AddProperties(ParameterProperties);

					for (const FMetaHumanGroomMaterialParameter& GroomMaterialParameter : RuntimeMaterialParameters)
					{
						if (GroomMaterialParameter.MaterialSlot == GroupMaterial.SlotName)
						{
							// Get current parameter value and set property value
							switch (GroomMaterialParameter.ParameterType)
							{
								case EMetaHumanRuntimeMaterialParameterType::Toggle:
								{
									float Value = 0.0f;
									verify(AssemblyMaterial->GetScalarParameterValue(GroomMaterialParameter.MaterialParameter, Value));
									InstanceParameterOutput.Parameters.SetValueBool(GroomMaterialParameter.InstanceParameterName, Value > 0.0f);
								}
								break;

								case EMetaHumanRuntimeMaterialParameterType::Scalar:
								{
									float Value = 0.0f;
									verify(AssemblyMaterial->GetScalarParameterValue(GroomMaterialParameter.MaterialParameter, Value));
									InstanceParameterOutput.Parameters.SetValueFloat(GroomMaterialParameter.InstanceParameterName, Value);
								}
								break;

								case EMetaHumanRuntimeMaterialParameterType::Vector:
								{
									FLinearColor Value(ForceInit);
									verify(AssemblyMaterial->GetVectorParameterValue(GroomMaterialParameter.MaterialParameter, Value));
									InstanceParameterOutput.Parameters.SetValueStruct(GroomMaterialParameter.InstanceParameterName, Value);
								}
								break;

								case EMetaHumanRuntimeMaterialParameterType::DoubleVector:

								case EMetaHumanRuntimeMaterialParameterType::Texture:
								{
									UTexture* Value = nullptr;
									verify(AssemblyMaterial->GetTextureParameterValue(GroomMaterialParameter.MaterialParameter, Value));
									InstanceParameterOutput.Parameters.SetValueObject(GroomMaterialParameter.InstanceParameterName, Value);
								}
								break;

								case EMetaHumanRuntimeMaterialParameterType::TextureCollection:

								case EMetaHumanRuntimeMaterialParameterType::Font:

								case EMetaHumanRuntimeMaterialParameterType::RuntimeVirtualTexture:

								case EMetaHumanRuntimeMaterialParameterType::SparseVolumeTexture:
									break;

							}

						}
					}

					ParameterContext.MaterialSlotToMaterialInstance.Add(GroupMaterial.SlotName, CastChecked<UMaterialInstanceDynamic>(AssemblyMaterial));
				}

				if (AssemblyMaterial != GroupMaterial.Material)
				{
					GroomAssemblyOutput.OverrideMaterials.Add(GroupMaterial.SlotName, AssemblyMaterial);
				}
			}
		}
	}

	if (InstanceParameterOutput.Parameters.IsValid())
	{
		AssemblyOutput.InstanceParameters.Add(BaseItemPath, MoveTemp(InstanceParameterOutput));
	}

	OnComplete.ExecuteIfBound(MoveTemp(AssemblyOutput));
}

void UMetaHumanGroomPipeline::SetInstanceParameters(const FInstancedStruct& ParameterContext, const FInstancedPropertyBag& Parameters) const
{
	if (!ParameterContext.GetPtr<FMetaHumanGroomPipelineParameterContext>())
	{
		// Can't do anything without context
		return;
	}

	const FMetaHumanGroomPipelineParameterContext& GroomParameterContext = ParameterContext.Get<FMetaHumanGroomPipelineParameterContext>();

	const UPropertyBag* PropertyBag = Parameters.GetPropertyBagStruct();
	if (!PropertyBag)
	{
		return;
	}

	for (const FPropertyBagPropertyDesc& PropertyDesc : PropertyBag->GetPropertyDescs())
	{
		const FMetaHumanGroomMaterialParameter* Parameter = Algo::FindBy(RuntimeMaterialParameters, PropertyDesc.Name, &FMetaHumanGroomMaterialParameter::InstanceParameterName);
		if (!Parameter)
		{
			// TODO: log error as this suggests RuntimeMaterialParameters have changed since assembly
			continue;
		}

		const TObjectPtr<UMaterialInstanceDynamic>* MaterialInstancePtr = GroomParameterContext.MaterialSlotToMaterialInstance.Find(Parameter->MaterialSlot);
		if (!MaterialInstancePtr
			|| !*MaterialInstancePtr)
		{
			// TODO: log error. This shouldn't happen
			continue;
		}

		UMaterialInstanceDynamic* MaterialInstance = *MaterialInstancePtr;
		switch (Parameter->ParameterType)
		{
			case EMetaHumanRuntimeMaterialParameterType::Toggle:
			{
				const TValueOrError<bool, EPropertyBagResult> Result = Parameters.GetValueBool(PropertyDesc);
				if (!Result.HasValue())
				{
					break;
				}

				MaterialInstance->SetScalarParameterValueByInfo(Parameter->MaterialParameter, Result.GetValue() ? 1.0f : 0.0f);
			}
			break;

			case EMetaHumanRuntimeMaterialParameterType::Scalar:
			{
				const TValueOrError<float, EPropertyBagResult> Result = Parameters.GetValueFloat(PropertyDesc);
				if (!Result.HasValue())
				{
					break;
				}

				MaterialInstance->SetScalarParameterValueByInfo(Parameter->MaterialParameter, Result.GetValue());
			}
			break;

			case EMetaHumanRuntimeMaterialParameterType::Vector:
			{
				const TValueOrError<FLinearColor*, EPropertyBagResult> Result = Parameters.GetValueStruct<FLinearColor>(PropertyDesc);
				if (!Result.HasValue()
					&& Result.GetValue() != nullptr)
				{
					break;
				}

				MaterialInstance->SetVectorParameterValueByInfo(Parameter->MaterialParameter, *Result.GetValue());
			}
			break;

			case EMetaHumanRuntimeMaterialParameterType::DoubleVector:

			case EMetaHumanRuntimeMaterialParameterType::Texture:
			{
				const TValueOrError<UObject*, EPropertyBagResult> Result = Parameters.GetValueObject(PropertyDesc, UTexture::StaticClass());
				if (!Result.HasValue())
				{
					break;
				}

				MaterialInstance->SetTextureParameterValueByInfo(Parameter->MaterialParameter, Cast<UTexture>(Result.GetValue()));
				break;
			}

			case EMetaHumanRuntimeMaterialParameterType::TextureCollection:

			case EMetaHumanRuntimeMaterialParameterType::Font:

			case EMetaHumanRuntimeMaterialParameterType::RuntimeVirtualTexture:

			case EMetaHumanRuntimeMaterialParameterType::SparseVolumeTexture:
				break;
		}
	}
}

TNotNull<const UMetaHumanCharacterPipelineSpecification*> UMetaHumanGroomPipeline::GetSpecification() const
{
	return Specification;
}

void UMetaHumanGroomPipeline::ApplyGroomAssemblyOutputToGroomComponent(const FMetaHumanGroomPipelineAssemblyOutput& GroomAssemblyOutput, UGroomComponent* GroomComponent)
{
	GroomComponent->SetGroomAsset(GroomAssemblyOutput.Binding ? GroomAssemblyOutput.Binding->GetGroom() : nullptr);
	GroomComponent->SetBindingAsset(GroomAssemblyOutput.Binding);

	GroomComponent->EmptyOverrideMaterials();
	for (const TPair<FName, TObjectPtr<UMaterialInterface>>& OverrideMaterial : GroomAssemblyOutput.OverrideMaterials)
	{
		const int32 MaterialIndex = GroomComponent->GetMaterialIndex(OverrideMaterial.Key);
		if (MaterialIndex != INDEX_NONE)
		{
			GroomComponent->SetMaterial(MaterialIndex, OverrideMaterial.Value);
		}
	}
}
