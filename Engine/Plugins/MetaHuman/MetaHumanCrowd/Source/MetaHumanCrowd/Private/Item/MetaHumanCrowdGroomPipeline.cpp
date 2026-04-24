// Copyright Epic Games, Inc. All Rights Reserved.

#include "Item/MetaHumanCrowdGroomPipeline.h"
#include "Item/MetaHumanMaterialPipelineCommon.h"
#include "MetaHumanPostAssemblyParameterOutput.h"

#include "MetaHumanCrowdLog.h"

#include "Logging/StructuredLog.h"
#include "MetaHumanCrowdMaterialUtils.h"
#include "GroomBindingAsset.h"
#include "UObject/ObjectSaveContext.h"
#include "MetaHumanCharacterPalette.h"
#include "MetaHumanItemEditorPipeline.h"

UMetaHumanCrowdGroomPipeline::UMetaHumanCrowdGroomPipeline()
{
	// Initialize the specification
	{
		Specification = CreateDefaultSubobject<UMetaHumanCharacterPipelineSpecification>("Specification", /*bTransient*/ true);
		Specification->BuildOutputStruct = FMetaHumanCrowdGroomBuildOutput::StaticStruct();
		Specification->AssemblyInputStruct = FMetaHumanCrowdGroomAssemblyInput::StaticStruct();
		Specification->AssemblyOutputStruct = FMetaHumanCrowdGroomAssemblyOutput::StaticStruct();
	}

#if WITH_EDITOR
	UpdateParameters();
#endif
}

#if WITH_EDITOR
void UMetaHumanCrowdGroomPipeline::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCrowdGroomPipeline, bUseCustomRuntimeMaterialParameters)
		&& !bUseCustomRuntimeMaterialParameters)
	{
		UpdateParameters();
	}
}
#endif

void UMetaHumanCrowdGroomPipeline::PreSave(FObjectPreSaveContext ObjectSaveContext)
{
#if WITH_EDITOR
	UpdateParameters();
#endif

	Super::PreSave(ObjectSaveContext);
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

void UMetaHumanCrowdGroomPipeline::AssembleItem(const FAssembleItemParams& Params, const FOnAssemblyComplete& OnComplete) const
{
	const FInstancedStruct& BuildOutput = Params.ItemBuiltData[Params.BaseItemPath].BuildOutput;

	if (!BuildOutput.GetPtr<FMetaHumanCrowdGroomBuildOutput>())
	{
		UE_LOGFMT(LogMetaHumanCrowd, Error, "Build output not provided to Crowd Groom pipeline during assembly");
		
		OnComplete.ExecuteIfBound(FMetaHumanAssemblyOutput());
		return;
	}

	if (!Params.AssemblyInput.GetPtr<FMetaHumanCrowdGroomAssemblyInput>())
	{
		UE_LOGFMT(LogMetaHumanCrowd, Error, "Assembly input not provided to Crowd Groom pipeline during assembly");
		
		OnComplete.ExecuteIfBound(FMetaHumanAssemblyOutput());
		return;
	}

	const FMetaHumanCrowdGroomBuildOutput& GroomBuildOutput = BuildOutput.Get<FMetaHumanCrowdGroomBuildOutput>();
	const FMetaHumanCrowdGroomAssemblyInput& GroomAssemblyInput = Params.AssemblyInput.Get<FMetaHumanCrowdGroomAssemblyInput>();

	FMetaHumanAssemblyOutput AssemblyOutput;
	FMetaHumanCrowdGroomAssemblyOutput& GroomAssemblyOutput = AssemblyOutput.PipelineAssemblyOutput.InitializeAs<FMetaHumanCrowdGroomAssemblyOutput>();
	
	const FMetaHumanCrowdMeshGeometryBundle* GroomBundle = GroomBuildOutput.ItemToGroomGeometryMap.Find(GroomAssemblyInput.TargetItem);

	if (!GroomBundle)
	{
		UE_LOGFMT(LogMetaHumanCrowd, Error, "The requested item ({ItemKey}) was not found in the Groom pipeline's build output", GroomAssemblyInput.TargetItem.ToDebugString());
		OnComplete.ExecuteIfBound(FMetaHumanAssemblyOutput());
		return;
	}

	// Crowd pipelines rebuild material slots while generating meshes, so SlotIndices targeting is
	// unsupported. Drop any such parameters now (with a warning) and only use the filtered set.
	const FString ItemContext = GroomAssemblyInput.TargetItem.ToDebugString();
	const TArray<FMetaHumanMaterialParameter> FilteredRuntimeMaterialParameters =
		UE::MetaHuman::MaterialUtils::FilterToCrowdSupportedParameters(RuntimeMaterialParameters, /*bLogWarningOnFilter*/ true, ItemContext);

	if (!FilteredRuntimeMaterialParameters.IsEmpty())
	{
		const TArray<FSkeletalMaterial>& Materials = GroomBundle->Materials;
		FMetaHumanPostAssemblyParameterOutput PostAssemblyParamOutput;
		const UE::MetaHuman::MaterialUtils::FFetchSlotNameDelegate FetchSlotName = UE::MetaHuman::MaterialUtils::MakeFetchSlotNameDelegate(Materials);

		UE::MetaHuman::MaterialUtils::ProcessAssemblyParameters(
			{},
			FilteredRuntimeMaterialParameters,
			ItemContext,
			{},
			Materials.Num(),
			FetchSlotName,
			UE::MetaHuman::MaterialUtils::MakeFetchSlotMaterialDelegate(Materials),
			Params.OuterForGeneratedObjects,
			GroomAssemblyOutput.OverrideMaterials,
			PostAssemblyParamOutput.Parameters,
			AssemblyOutput.Metadata);

		if (PostAssemblyParamOutput.Parameters.IsValid())
		{
			if (const FInstancedPropertyBag* AssemblyParameters = Params.AssemblyParameters.Find(Params.BaseItemPath))
			{
				UE::MetaHuman::MaterialUtils::SetInstanceParameters(
					FilteredRuntimeMaterialParameters,
					UE::MetaHuman::MaterialUtils::CastMaterialMapToDynamic(GroomAssemblyOutput.OverrideMaterials),
					FetchSlotName,
					*AssemblyParameters);

				PostAssemblyParamOutput.Parameters.CopyMatchingValuesByName(*AssemblyParameters);
			}

			AssemblyOutput.PostAssemblyParameters.Edit().Add(Params.BaseItemPath, MoveTemp(PostAssemblyParamOutput));
		}
	}

	// Populate instanced mesh material data from the pipeline's InstancedComponentOverrideMaterials
	for (const TPair<FName, FMetaHumanCrowdOutfitInstancedMaterial>& Pair : InstancedComponentOverrideMaterials)
	{
		FMetaHumanCrowdInstancedMeshMaterialData& SlotData = GroomAssemblyOutput.InstancedMaterialData.Add(Pair.Key);
		SlotData.Material = Pair.Value.InstancedComponentMaterial;

		SlotData.CustomDataFloats.SetNumZeroed(
			UE::MetaHuman::MaterialUtils::ComputeCustomDataSize(Pair.Value.InstanceParameterNameToCustomDataFormat));

		// Populate initial values from assembly parameters
		if (const FInstancedPropertyBag* AssemblyParameters = Params.AssemblyParameters.Find(Params.BaseItemPath))
		{
			UE::MetaHuman::MaterialUtils::SetInstanceParametersOnCustomData(
				FilteredRuntimeMaterialParameters,
				InstancedComponentOverrideMaterials,
				*AssemblyParameters,
				SlotData.CustomDataFloats);
		}
	}

	OnComplete.ExecuteIfBound(MoveTemp(AssemblyOutput));
}

void UMetaHumanCrowdGroomPipeline::SetPostAssemblyParameters(const FSetPostAssemblyParametersParams& Params, FInstancedStruct& InOutItemAssemblyOutput) const
{
	check(Params.ModifiedPostAssemblyParameters.IsValid());

	FMetaHumanCrowdGroomAssemblyOutput* GroomAssemblyOutput = InOutItemAssemblyOutput.GetMutablePtr<FMetaHumanCrowdGroomAssemblyOutput>();
	if (!GroomAssemblyOutput)
	{
		return;
	}

	const TArray<FMetaHumanMaterialParameter> FilteredRuntimeMaterialParameters = UE::MetaHuman::MaterialUtils::FilterToCrowdSupportedParameters(RuntimeMaterialParameters);

	UE::MetaHuman::MaterialUtils::SetInstanceParameters(
		FilteredRuntimeMaterialParameters,
		UE::MetaHuman::MaterialUtils::CastMaterialMapToDynamic(GroomAssemblyOutput->OverrideMaterials),
		UE::MetaHuman::MaterialUtils::FFetchSlotNameDelegate(),
		Params.ModifiedPostAssemblyParameters);

	// Update instanced mesh custom data floats
	for (TPair<FName, FMetaHumanCrowdInstancedMeshMaterialData>& Pair : GroomAssemblyOutput->InstancedMaterialData)
	{
		UE::MetaHuman::MaterialUtils::SetInstanceParametersOnCustomData(
			FilteredRuntimeMaterialParameters,
			InstancedComponentOverrideMaterials,
			Params.ModifiedPostAssemblyParameters,
			Pair.Value.CustomDataFloats);
	}
}

TNotNull<const UMetaHumanCharacterPipelineSpecification*> UMetaHumanCrowdGroomPipeline::GetSpecification() const
{
	return Specification;
}

#if WITH_EDITOR
void UMetaHumanCrowdGroomPipeline::UpdateParameters()
{
	if (bUseCustomRuntimeMaterialParameters)
	{
		return;
	}

	auto AddRuntimeParameter = [this](TNotNull<FProperty*> InProperty, const FName& InMaterialParameterName)
	{
		using namespace UE::MetaHuman::MaterialUtils;

		FMetaHumanMaterialParameter& Param = RuntimeMaterialParameters.AddDefaulted_GetRef();
		Param.InstanceParameterName = InProperty->GetFName();
		// We assume that all groom material slots support the standard hair parameters
		Param.SlotTarget = EMetaHumanRuntimeMaterialParameterSlotTarget::AllSlots;
		Param.MaterialParameter.Name = InMaterialParameterName;
		Param.ParameterType = PropertyToParameterType(InProperty);
		Param.PropertyMetadata = CopyMetadataFromProperty(InProperty);
	};

	RuntimeMaterialParameters.Empty();

	for (TFieldIterator<FProperty> PropertyIterator(UMetaHumanCrowdGroomPipelineMaterialParameters::StaticClass()); PropertyIterator; ++PropertyIterator)
	{
		FProperty* Property = *PropertyIterator;

		if (!Property || Property->HasAnyPropertyFlags(CPF_Deprecated))
		{
			continue;
		}

		const FString MaterialParamName = Property->GetMetaData("MaterialParamName");

		if (MaterialParamName.IsEmpty())
		{
			continue;
		}

		AddRuntimeParameter(Property, FName(MaterialParamName));
	}
}
#endif // WITH_EDITOR
