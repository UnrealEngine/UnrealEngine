// Copyright Epic Games, Inc. All Rights Reserved.

#include "Item/MetaHumanCrowdGroomPipeline.h"

#include "MetaHumanCrowdLog.h"

#include "Logging/StructuredLog.h"
#include "GroomBindingAsset.h"
#include "MetaHumanCharacterPalette.h"
#include "MetaHumanItemEditorPipeline.h"

UMetaHumanCrowdGroomPipeline::UMetaHumanCrowdGroomPipeline()
{
	// Initialize the specification
	{
		Specification = CreateDefaultSubobject<UMetaHumanCharacterPipelineSpecification>("Specification");
		Specification->BuildOutputStruct = FMetaHumanCrowdGroomBuildOutput::StaticStruct();
		Specification->AssemblyInputStruct = FMetaHumanCrowdGroomAssemblyInput::StaticStruct();
		Specification->AssemblyOutputStruct = FMetaHumanCrowdGroomAssemblyOutput::StaticStruct();
	}
}

#if WITH_EDITOR
void UMetaHumanCrowdGroomPipeline::SetDefaultEditorPipeline()
{
	EditorPipeline = nullptr;

	const TSubclassOf<UMetaHumanItemEditorPipeline> EditorPipelineClass = GetEditorPipelineClass();
	if (EditorPipelineClass)
	{
		EditorPipeline = NewObject<UMetaHumanItemEditorPipeline>(this, EditorPipelineClass);
	}
}

const UMetaHumanItemEditorPipeline* UMetaHumanCrowdGroomPipeline::GetEditorPipeline() const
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

TSubclassOf<UMetaHumanItemEditorPipeline> UMetaHumanCrowdGroomPipeline::GetEditorPipelineClass() const
{
	const TSoftClassPtr<UMetaHumanItemEditorPipeline> SoftEditorPipelineClass(FSoftObjectPath(TEXT("/Script/MetaHumanCrowdEditor.MetaHumanCrowdGroomEditorPipeline")));
	
	return SoftEditorPipelineClass.Get();
}
#endif

void UMetaHumanCrowdGroomPipeline::AssembleItem(
	const FMetaHumanPaletteItemPath& BaseItemPath,
	const TArray<FMetaHumanPipelineSlotSelectionData>& SlotSelections,
	const FMetaHumanPaletteBuiltData& ItemBuiltData,
	const FInstancedStruct& AssemblyInput,
	TNotNull<UObject*> OuterForGeneratedObjects,
	const FOnAssemblyComplete& OnComplete) const
{
	const FInstancedStruct& BuildOutput = ItemBuiltData.ItemBuiltData[BaseItemPath].BuildOutput;

	if (!BuildOutput.GetPtr<FMetaHumanCrowdGroomBuildOutput>())
	{
		UE_LOGFMT(LogMetaHumanCrowd, Error, "Build output not provided to Crowd Groom pipeline during assembly");
		
		OnComplete.ExecuteIfBound(FMetaHumanAssemblyOutput());
		return;
	}

	if (!AssemblyInput.GetPtr<FMetaHumanCrowdGroomAssemblyInput>())
	{
		UE_LOGFMT(LogMetaHumanCrowd, Error, "Assembly input not provided to Crowd Groom pipeline during assembly");
		
		OnComplete.ExecuteIfBound(FMetaHumanAssemblyOutput());
		return;
	}

	const FMetaHumanCrowdGroomBuildOutput& GroomBuildOutput = BuildOutput.Get<FMetaHumanCrowdGroomBuildOutput>();
	const FMetaHumanCrowdGroomAssemblyInput& GroomAssemblyInput = AssemblyInput.Get<FMetaHumanCrowdGroomAssemblyInput>();

	FMetaHumanAssemblyOutput AssemblyOutput;
	FMetaHumanCrowdGroomAssemblyOutput& GroomAssemblyOutput = AssemblyOutput.PipelineAssemblyOutput.InitializeAs<FMetaHumanCrowdGroomAssemblyOutput>();
	
	const TObjectPtr<UGroomBindingAsset>* GroomBindingPtr = GroomBuildOutput.Bindings.FindByPredicate(
	[TargetMesh = GroomAssemblyInput.TargetMesh](const TObjectPtr<UGroomBindingAsset>& Binding)
	{
		return Binding
			&& TargetMesh == Binding->GetTargetSkeletalMesh();
	});

	if (!GroomBindingPtr)
	{
		UE_LOGFMT(LogMetaHumanCrowd, Error, "The requested skeletal mesh ({Mesh}) was not found in the Groom pipeline's build output", GetPathNameSafe(GroomAssemblyInput.TargetMesh));
		OnComplete.ExecuteIfBound(FMetaHumanAssemblyOutput());
		return;
	}

	GroomAssemblyOutput.Binding = *GroomBindingPtr;

	//FMetaHumanGroomPipelineParameterContext& ParameterContext = InstanceParameterOutput.ParameterContext.InitializeAs<FMetaHumanGroomPipelineParameterContext>();

	//TSet<FName> UsedMaterialNames;

	//if (GroomAssemblyOutput.Binding)
	//{
	//	if (const UGroomAsset* Groom = GroomAssemblyOutput.Binding->GetGroom())
	//	{
	//		const TArray<FHairGroupsMaterial>& HairGroupMaterials = Groom->GetHairGroupsMaterials();

	//		for (int32 SlotIndex = 0; SlotIndex < HairGroupMaterials.Num(); ++SlotIndex)
	//		{
	//			const FHairGroupsMaterial& GroupMaterial = HairGroupMaterials[SlotIndex];

	//			ParameterContext.AvailableSlots.Add(GroupMaterial.SlotName);

	//			if (GroomAssemblyOutput.OverrideMaterials.Contains(GroupMaterial.SlotName))
	//			{
	//				// A slot with the same name has already been processed.
	//				//
	//				// We can only support one slot for each slot name.
	//				continue;
	//			}

	//			TObjectPtr<UMaterialInterface> AssemblyMaterial = GroupMaterial.Material;

	//			const TObjectPtr<UMaterialInterface>* PipelineMaterialOverride = OverrideMaterials.Find(GroupMaterial.SlotName);
	//			if (PipelineMaterialOverride != nullptr)
	//			{
	//				AssemblyMaterial = *PipelineMaterialOverride;
	//			}

	//			if (!AssemblyMaterial)
	//			{
	//				// No material is assigned to this slot
	//				continue;
	//			}

	//			bool bNewMaterial = false;

	//			if (!AssemblyMaterial->IsA<UMaterialInstanceDynamic>())
	//			{
	//				bNewMaterial = true;
	//				AssemblyMaterial = UMaterialInstanceDynamic::Create(AssemblyMaterial, nullptr);
	//			}

	//			UMaterialInstanceDynamic* AssemblyMaterialDynamic = CastChecked<UMaterialInstanceDynamic>(AssemblyMaterial);
	//			OverrideInitialMaterialValues(AssemblyMaterialDynamic, GroupMaterial.SlotName, SlotIndex);

	//			const TArray<FMetaHumanMaterialParameter> MaterialParamsForThisSlot = RuntimeMaterialParameters.FilterByPredicate(
	//				[SlotName = GroupMaterial.SlotName, SlotIndex](const FMetaHumanMaterialParameter& Parameter)
	//				{
	//					switch (Parameter.SlotTarget)
	//					{
	//					case EMetaHumanRuntimeMaterialParameterSlotTarget::SlotNames:
	//						return Parameter.SlotNames.Contains(SlotName);
	//					case EMetaHumanRuntimeMaterialParameterSlotTarget::SlotIndices:
	//						return Parameter.SlotIndices.Contains(SlotIndex);
	//					default:
	//						return false;
	//					}
	//				});

	//			const bool bSuccessful = UE::MetaHuman::MaterialUtils::ParametersToPropertyBag(
	//				AssemblyMaterialDynamic,
	//				MaterialParamsForThisSlot,
	//				InstanceParameterOutput.Parameters);

	//			if (!bSuccessful)
	//			{
	//				continue;
	//			}
				
	//			if (bNewMaterial)
	//			{
	//				FString StrippedMaterialName;
	//				{
	//					StrippedMaterialName = AssemblyMaterial->GetName();
						
	//					constexpr FStringView PrefixMID = TEXTVIEW("MID_");
	//					constexpr FStringView PrefixMI = TEXTVIEW("MI_");

	//					// UMaterialInstanceDynamic::Create, called above, adds "MID_" to the front 
	//					// of the parent material name, so a well named Material Instance Constant
	//					// will end up as "MID_MI_...".
	//					//
	//					// This code aims to strip both of these prefixes.

	//					if (StrippedMaterialName.StartsWith(PrefixMID))
	//					{
	//						StrippedMaterialName = StrippedMaterialName.RightChop(PrefixMID.Len());
	//					}

	//					if (StrippedMaterialName.StartsWith(PrefixMI))
	//					{
	//						StrippedMaterialName = StrippedMaterialName.RightChop(PrefixMI.Len());
	//					}
	//				}

	//				FName GeneratedName = FName(FString::Format(TEXT("MI_{0}_{1}"), 
	//					{ BaseItemPath.GetPathEntry(BaseItemPath.GetNumPathEntries() - 1).ToAssetNameString(), StrippedMaterialName }));

	//				// Start with no number, then increment if there's a collision
	//				GeneratedName.SetNumber(0);

	//				while (UsedMaterialNames.Contains(GeneratedName))
	//				{
	//					GeneratedName.SetNumber(GeneratedName.GetNumber() + 1);
	//				}
	//				UsedMaterialNames.Add(GeneratedName);

	//				AssemblyOutput.Metadata.Emplace(AssemblyMaterial, TEXT("Grooms"), GeneratedName.ToString());
	//				AssemblyMaterial->Rename(nullptr, OuterForGeneratedObjects);
	//			}
	//			ParameterContext.MaterialSlotToMaterialInstance.Add(GroupMaterial.SlotName, AssemblyMaterialDynamic);

	//			if (AssemblyMaterial != GroupMaterial.Material)
	//			{
	//				GroomAssemblyOutput.OverrideMaterials.Add(GroupMaterial.SlotName, AssemblyMaterial);
	//			}
	//		}
	//	}
	//}

	//if (InstanceParameterOutput.Parameters.IsValid())
	//{
	//	AssemblyOutput.InstanceParameters.Add(BaseItemPath, MoveTemp(InstanceParameterOutput));
	//}

	//GroomAssemblyOutput.GroomMesh = *GroomMesh;

	//if (SourceGroomItem)
	//{
	//	if (const UMetaHumanGroomPipeline* SourcePipeline = Cast<UMetaHumanGroomPipeline>(SourceGroomItem->GetPipeline()))
	//	{
	//		FMetaHumanInstanceParameterOutput InstanceParameterOutput;
	//		FMetaHumanGroomPipelineParameterContext& ParameterContext = InstanceParameterOutput.ParameterContext.InitializeAs<FMetaHumanGroomPipelineParameterContext>();

	//		SourcePipeline->GenerateInstanceParameters(
	//			GroomAssemblyOutput.GroomMesh,
	//			OuterForGeneratedObjects,
	//			InstanceParameterOutput.Parameters,
	//			ParameterContext,
	//			GroomAssemblyOutput.MeshComponentOverrideMaterials,
	//			AssemblyOutput.Metadata);

	//		if (InstanceParameterOutput.Parameters.IsValid())
	//		{
	//			GroomAssemblyOutput.InstancedComponentOverrideMaterials = InstancedComponentOverrideMaterials;
	//			GroomAssemblyOutput.AvailableSlots = ParameterContext.AvailableSlots;
	//			GroomAssemblyOutput.RuntimeMaterialParameters = SourcePipeline->RuntimeMaterialParameters;

	//			AssemblyOutput.InstanceParameters.Add(BaseItemPath, MoveTemp(InstanceParameterOutput));
	//		}
	//	}
	//}

	OnComplete.ExecuteIfBound(MoveTemp(AssemblyOutput));
}

void UMetaHumanCrowdGroomPipeline::SetInstanceParameters(const FInstancedStruct& ParameterContext, const FInstancedPropertyBag& Parameters) const
{
	//if (SourceGroomItem)
	//{
	//	if (const UMetaHumanGroomPipeline* SourcePipeline = Cast<UMetaHumanGroomPipeline>(SourceGroomItem->GetPipeline()))
	//	{
	//		SourcePipeline->SetInstanceParameters(ParameterContext, Parameters);
	//	}
	//}
}

TNotNull<const UMetaHumanCharacterPipelineSpecification*> UMetaHumanCrowdGroomPipeline::GetSpecification() const
{
	return Specification;
}
