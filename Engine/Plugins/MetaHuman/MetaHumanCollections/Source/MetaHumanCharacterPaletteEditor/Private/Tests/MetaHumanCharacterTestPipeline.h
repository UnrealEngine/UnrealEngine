// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCollectionPipeline.h"
#include "MetaHumanItemPipeline.h"

#include "MetaHumanCharacterTestPipeline.generated.h"

#if WITH_TESTS

class UMetaHumanCharacterPipelineSpecification;
class UMetaHumanCollectionEditorPipeline;

USTRUCT()
struct FMetaHumanCharacterTestBuildOutput
{
	GENERATED_BODY()
};

USTRUCT()
struct FMetaHumanCharacterTestItemAssemblyOutput
{
	GENERATED_BODY()

	UPROPERTY()
	FInstancedPropertyBag Parameters;
};

USTRUCT()
struct FMetaHumanCharacterTestAssemblyOutput
{
	GENERATED_BODY()

	UPROPERTY()
	FMetaHumanCharacterTestItemAssemblyOutput DirectItem;

	UPROPERTY()
	TArray<FMetaHumanCharacterTestItemAssemblyOutput> Items;
};

/** An asset-independent item pipeline that accumulates sparse post-assembly parameter edits. */
UCLASS()
class UMetaHumanCharacterTestItemPipeline : public UMetaHumanItemPipeline
{
	GENERATED_BODY()

public:
	UMetaHumanCharacterTestItemPipeline();

#if WITH_EDITOR
	virtual void SetDefaultEditorPipeline() override;
	virtual const UMetaHumanItemEditorPipeline* GetEditorPipeline() const override;
#endif

	virtual TNotNull<const UMetaHumanCharacterPipelineSpecification*> GetSpecification() const override;
	virtual void AssembleItem(const FAssembleItemParams& Params, const FOnAssemblyComplete& OnComplete) const override;
	virtual void SetPostAssemblyParameters(const FSetPostAssemblyParametersParams& Params, FInstancedStruct& InOutItemAssemblyOutput) const override;

private:
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterPipelineSpecification> Specification;
};

/**
 * Runtime counterpart of UMetaHumanCharacterTestPipeline
 */
UCLASS()
class UMetaHumanCharacterTestPipeline : public UMetaHumanCollectionPipeline
{
	GENERATED_BODY()

public:
	void SetSpecification(UMetaHumanCharacterPipelineSpecification* InSpecification);

	// Begin UMetaHumanCollectionPipeline interface
#if WITH_EDITOR
	virtual void SetDefaultEditorPipeline() override;
	virtual const UMetaHumanCollectionEditorPipeline* GetEditorPipeline() const override;
	virtual UMetaHumanCollectionEditorPipeline* GetMutableEditorPipeline() override;
#endif

	virtual TNotNull<const UMetaHumanCharacterPipelineSpecification*> GetSpecification() const override;

	virtual void AssembleCollection(const FAssembleCollectionParams& Params, const FOnAssemblyComplete& OnComplete) const override;

	virtual TSubclassOf<AActor> GetActorClass() const override;
	// End UMetaHumanCollectionPipeline interface

#if WITH_EDITORONLY_DATA
	UPROPERTY(EditAnywhere, NoClear, Instanced, Category = "Character", meta = (FullyExpand, AllowedClasses = "/Script/MetaHumanCharacterPaletteEditor.MetaHumanCharacterTestEditorPipeline"))
	TObjectPtr<UMetaHumanCollectionEditorPipeline> EditorPipeline;
#endif

protected:
	virtual FStructView GetItemAssemblyOutputReference(
		TNotNull<const UMetaHumanCollection*> Collection,
		const FMetaHumanPostAssemblyParameterOutputCollectionView& AllPostAssemblyParameters,
		const FMetaHumanPaletteItemPath& TargetItemPath,
		const FInstancedPropertyBag& ModifiedPostAssemblyParameters,
		FInstancedStruct& InCollectionAssemblyOutput) const override;

	virtual FInstancedStruct GetItemAssemblyOutputValue(
		TNotNull<const UMetaHumanCollection*> Collection,
		const FMetaHumanPostAssemblyParameterOutputCollectionView& AllPostAssemblyParameters,
		const FMetaHumanPaletteItemPath& TargetItemPath,
		const FInstancedPropertyBag& ModifiedPostAssemblyParameters,
		const FInstancedStruct& InCollectionAssemblyOutput) const override;

	virtual void SetItemAssemblyOutputValue(
		TNotNull<const UMetaHumanCollection*> Collection,
		const FMetaHumanPostAssemblyParameterOutputCollectionView& AllPostAssemblyParameters,
		const FMetaHumanPaletteItemPath& TargetItemPath,
		const FInstancedPropertyBag& ModifiedPostAssemblyParameters,
		FInstancedStruct&& ItemAssemblyOutput,
		FInstancedStruct& InOutCollectionAssemblyOutput) const override;

private:
	UPROPERTY(Transient)
	TObjectPtr<UMetaHumanCharacterPipelineSpecification> Specification;
};

#endif // WITH_TESTS
