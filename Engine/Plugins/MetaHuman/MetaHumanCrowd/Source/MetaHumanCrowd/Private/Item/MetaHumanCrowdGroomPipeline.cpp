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
		Specification = CreateDefaultSubobject<UMetaHumanCharacterPipelineSpecification>("Specification", /*bTransient*/ true);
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
