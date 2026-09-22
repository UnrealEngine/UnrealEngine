// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterTestPipeline.h"

#if WITH_TESTS

#include "MetaHumanCollectionEditorPipeline.h"
#include "MetaHumanCharacterPipelineSpecification.h"

UMetaHumanCharacterTestItemPipeline::UMetaHumanCharacterTestItemPipeline()
{
	Specification = CreateDefaultSubobject<UMetaHumanCharacterPipelineSpecification>(TEXT("Specification"));
	Specification->BuildOutputStruct = FMetaHumanCharacterTestBuildOutput::StaticStruct();
	Specification->AssemblyOutputStruct = FMetaHumanCharacterTestItemAssemblyOutput::StaticStruct();
}

#if WITH_EDITOR
void UMetaHumanCharacterTestItemPipeline::SetDefaultEditorPipeline()
{
	// The collection test fixture supplies built data without an item editor pipeline.
}

const UMetaHumanItemEditorPipeline* UMetaHumanCharacterTestItemPipeline::GetEditorPipeline() const
{
	return nullptr;
}
#endif // WITH_EDITOR

TNotNull<const UMetaHumanCharacterPipelineSpecification*> UMetaHumanCharacterTestItemPipeline::GetSpecification() const
{
	return Specification;
}

void UMetaHumanCharacterTestItemPipeline::AssembleItem(const FAssembleItemParams& Params, const FOnAssemblyComplete& OnComplete) const
{
	unimplemented();
}

void UMetaHumanCharacterTestItemPipeline::SetPostAssemblyParameters(const FSetPostAssemblyParametersParams& Params, FInstancedStruct& InOutItemAssemblyOutput) const
{
	FMetaHumanCharacterTestItemAssemblyOutput& Output = InOutItemAssemblyOutput.GetMutable<FMetaHumanCharacterTestItemAssemblyOutput>();
	Output.Parameters.CopyMatchingValuesByName(Params.ModifiedPostAssemblyParameters);
}

void UMetaHumanCharacterTestPipeline::SetSpecification(UMetaHumanCharacterPipelineSpecification* InSpecification)
{
	Specification = InSpecification;
}

#if WITH_EDITOR
void UMetaHumanCharacterTestPipeline::SetDefaultEditorPipeline()
{
	EditorPipeline = nullptr;

	const TSoftClassPtr<UMetaHumanCollectionEditorPipeline> SoftEditorPipelineClass(FSoftObjectPath(TEXT("/Script/MetaHumanCharacterPaletteEditor.MetaHumanCharacterTestEditorPipeline")));
	const TSubclassOf<UMetaHumanCollectionEditorPipeline> EditorPipelineClass(SoftEditorPipelineClass.Get());
	if (EditorPipelineClass)
	{
		EditorPipeline = NewObject<UMetaHumanCollectionEditorPipeline>(this, EditorPipelineClass);
	}
}

const UMetaHumanCollectionEditorPipeline* UMetaHumanCharacterTestPipeline::GetEditorPipeline() const
{
	return EditorPipeline;
}

UMetaHumanCollectionEditorPipeline* UMetaHumanCharacterTestPipeline::GetMutableEditorPipeline()
{
	return EditorPipeline;
}

#endif // WITH_EDITOR

TNotNull<const UMetaHumanCharacterPipelineSpecification*> UMetaHumanCharacterTestPipeline::GetSpecification() const
{
	return Specification;
}

void UMetaHumanCharacterTestPipeline::AssembleCollection(const FAssembleCollectionParams& Params, const FOnAssemblyComplete& OnComplete) const
{
	unimplemented();
}

FStructView UMetaHumanCharacterTestPipeline::GetItemAssemblyOutputReference(
	TNotNull<const UMetaHumanCollection*> Collection,
	const FMetaHumanPostAssemblyParameterOutputCollectionView& AllPostAssemblyParameters,
	const FMetaHumanPaletteItemPath& TargetItemPath,
	const FInstancedPropertyBag& ModifiedPostAssemblyParameters,
	FInstancedStruct& InCollectionAssemblyOutput) const
{
	return FStructView::Make(InCollectionAssemblyOutput.GetMutable<FMetaHumanCharacterTestAssemblyOutput>().DirectItem);
}

FInstancedStruct UMetaHumanCharacterTestPipeline::GetItemAssemblyOutputValue(
	TNotNull<const UMetaHumanCollection*> Collection,
	const FMetaHumanPostAssemblyParameterOutputCollectionView& AllPostAssemblyParameters,
	const FMetaHumanPaletteItemPath& TargetItemPath,
	const FInstancedPropertyBag& ModifiedPostAssemblyParameters,
	const FInstancedStruct& InCollectionAssemblyOutput) const
{
	return FInstancedStruct::Make(InCollectionAssemblyOutput.Get<FMetaHumanCharacterTestAssemblyOutput>().DirectItem);
}

void UMetaHumanCharacterTestPipeline::SetItemAssemblyOutputValue(
	TNotNull<const UMetaHumanCollection*> Collection,
	const FMetaHumanPostAssemblyParameterOutputCollectionView& AllPostAssemblyParameters,
	const FMetaHumanPaletteItemPath& TargetItemPath,
	const FInstancedPropertyBag& ModifiedPostAssemblyParameters,
	FInstancedStruct&& ItemAssemblyOutput,
	FInstancedStruct& InOutCollectionAssemblyOutput) const
{
	InOutCollectionAssemblyOutput.GetMutable<FMetaHumanCharacterTestAssemblyOutput>().DirectItem =
		MoveTemp(ItemAssemblyOutput.GetMutable<FMetaHumanCharacterTestItemAssemblyOutput>());
}

TSubclassOf<AActor> UMetaHumanCharacterTestPipeline::GetActorClass() const
{
	unimplemented();
	return nullptr;
}

#endif // WITH_TESTS
