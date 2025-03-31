// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCharacterPaletteItem.h"
#include "MetaHumanCharacterPipelineSpecification.h"
#include "MetaHumanParameterMappingTable.h"
#include "MetaHumanPipelineSlotSelectionData.h"

#include "Misc/NotNull.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/SubclassOf.h"
#include "UObject/Interface.h"

#include "MetaHumanCharacterPipeline.generated.h"

UINTERFACE(MinimalAPI, meta = (CannotImplementInterfaceInBlueprint))
class UMetaHumanPipelineUEFNInterface : public UInterface
{
	GENERATED_BODY()
};

/**
 * Interface used for UEFN pipelines.
 */
class METAHUMANCHARACTERPALETTE_API IMetaHumanPipelineUEFNInterface
{
	GENERATED_BODY()
public:
	/**
	 * Sets a UEFN project to be used for this pipeline.
	 */
	virtual void SetUEFNProjectFile(const FString&) = 0;

	/**
	 * Returns a path to the UEFN project used by this pipeline.
	 */
	virtual FString GetUEFNProjectFile() const = 0;
};

class AActor;
class UMetaHumanCharacterEditorPipeline;
class UMetaHumanCharacterInstance;
class UMetaHumanCharacterPipelineSpecification;
class UScriptStruct;

/**
 * Metadata about a generated asset, usually one that is not in its own package.
 * 
 * This is used when unpacking assets into their own packages, to give them friendly names and
 * helpful paths chosen by the system that generated them.
 */
USTRUCT()
struct METAHUMANCHARACTERPALETTE_API FMetaHumanGeneratedAssetMetadata
{
	GENERATED_BODY()

	FMetaHumanGeneratedAssetMetadata() = default;

	FMetaHumanGeneratedAssetMetadata(TObjectPtr<UObject> InObject, const FString& InPreferredSubfolderPath, const FString& InPreferredName, bool bInSubfolderIsAbsolute = false)
		: Object(InObject)
		, PreferredSubfolderPath(InPreferredSubfolderPath)
		, bSubfolderIsAbsolute(bInSubfolderIsAbsolute)
		, PreferredName(InPreferredName)
	{
	}

	UPROPERTY()
	TObjectPtr<UObject> Object;

	/**
	 * A hint providing a useful subfolder path that this asset could be unpacked to.
	 *
	 * May contain multiple path elements, e.g. "Face/Textures".
	 */
	UPROPERTY()
	FString PreferredSubfolderPath;

	/** If true, treat PreferedSubfolderPath as an absolute package path */
	UPROPERTY()
	bool bSubfolderIsAbsolute = false;

	/** A hint providing a useful name that this asset could be given when it's unpacked. */
	UPROPERTY()
	FString PreferredName;
};

/**
 * A Pipeline contains the functionality for building a Palette and assembling Character Instances
 * from it.
 * 
 * Each Pipeline owns an Editor Pipeline that provides its editor-only functionality, such as 
 * building the Palette.
 * 
 * The Pipeline itself is responsible for assembling Character Instances, so this can be done
 * either in editor or in a cooked build.
 */
UCLASS(Abstract, MinimalAPI)
class UMetaHumanCharacterPipeline : public UObject
{
	GENERATED_BODY()

public:
	/** If the parameter is invalid, the evaluation failed */
	DECLARE_DELEGATE_TwoParams(FOnAssemblyComplete, FInstancedStruct&& /* AssemblyOutput */, TArray<FMetaHumanGeneratedAssetMetadata>&& /* Metadata */);

#if WITH_EDITOR
	/** 
	 * Create an instance of this pipeline's corresponding Editor Pipeline class and use it as 
	 * this pipeline's editor-only component, i.e. GetEditorPipeline should return this new 
	 * instance.
	 */
	virtual void SetDefaultEditorPipeline()
		PURE_VIRTUAL(UMetaHumanCharacterPipeline::SetDefaultEditorPipeline,);
#endif

	/**
	 * Returns the specification implemented by this pipeline.
	 * 
	 * Should always returns a valid pointer.
	 */
	virtual TNotNull<const UMetaHumanCharacterPipelineSpecification*> GetSpecification() const
		PURE_VIRTUAL(UMetaHumanCharacterPipeline::GetSpecification, return NewObject<UMetaHumanCharacterPipelineSpecification>(););

};
