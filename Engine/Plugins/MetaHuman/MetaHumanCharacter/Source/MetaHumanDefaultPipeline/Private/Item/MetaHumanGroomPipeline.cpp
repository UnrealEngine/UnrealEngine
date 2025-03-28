// Copyright Epic Games, Inc. All Rights Reserved.

#include "Item/MetaHumanGroomPipeline.h"

#include "MetaHumanDefaultPipelineLog.h"
#include "MetaHumanItemEditorPipeline.h"

#include "GroomAsset.h"
#include "GroomBindingAsset.h"
#include "Logging/StructuredLog.h"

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

	const TSoftClassPtr<UMetaHumanItemEditorPipeline> SoftEditorPipelineClass(FSoftObjectPath(TEXT("/Script/MetaHumanDefaultEditorPipeline.MetaHumanGroomEditorPipeline")));
	const TSubclassOf<UMetaHumanItemEditorPipeline> EditorPipelineClass(SoftEditorPipelineClass.Get());
	if (EditorPipelineClass)
	{
		EditorPipeline = NewObject<UMetaHumanItemEditorPipeline>(this, EditorPipelineClass);
	}
}

const UMetaHumanItemEditorPipeline* UMetaHumanGroomPipeline::GetEditorPipeline() const
{
	return EditorPipeline;
}
#endif

void UMetaHumanGroomPipeline::AssembleItem(
	const FMetaHumanPaletteItemPath& BaseItemPath,
	const TArray<FMetaHumanPipelineSlotSelectionData>& SlotSelections,
	const FInstancedStruct& BuildOutput,
	const FInstancedStruct& AssemblyInput,
	const FOnAssemblyComplete& OnComplete) const
{
	if (!BuildOutput.GetPtr<FMetaHumanGroomPipelineBuildOutput>())
	{
		UE_LOGFMT(LogMetaHumanDefaultPipeline, Error, "Build output not provided to Groom pipeline during assembly");
		
		OnComplete.ExecuteIfBound(FInstancedStruct(), TArray<FMetaHumanGeneratedAssetMetadata>());
		return;
	}

	if (!AssemblyInput.GetPtr<FMetaHumanGroomPipelineAssemblyInput>())
	{
		UE_LOGFMT(LogMetaHumanDefaultPipeline, Error, "Assembly input not provided to Groom pipeline during assembly");
		
		OnComplete.ExecuteIfBound(FInstancedStruct(), TArray<FMetaHumanGeneratedAssetMetadata>());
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
		OnComplete.ExecuteIfBound(FInstancedStruct(), TArray<FMetaHumanGeneratedAssetMetadata>());
		return;
	}

	FInstancedStruct AssemblyOutput;

	FMetaHumanGroomPipelineAssemblyOutput& GroomAssemblyOutput = AssemblyOutput.InitializeAs<FMetaHumanGroomPipelineAssemblyOutput>();
	GroomAssemblyOutput.Binding = *GroomBindingPtr;

	// TODO: Should the binding be added to this?
	TArray<FMetaHumanGeneratedAssetMetadata> Metadata;

	OnComplete.ExecuteIfBound(MoveTemp(AssemblyOutput), MoveTemp(Metadata));
}

TNotNull<const UMetaHumanCharacterPipelineSpecification*> UMetaHumanGroomPipeline::GetSpecification() const
{
	return Specification;
}
