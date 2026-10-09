// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "UObject/ObjectPtr.h"

#include "ProceduralVegetationEditorTypes.generated.h"

class UPCGNode;

/** Title and tooltip of one PVE node type, returned by UProceduralVegetationEditorSubsystem::DescribeNode. */
USTRUCT(BlueprintType)
struct FPVENodeDescription
{
	GENERATED_BODY()

	/** Node type name, as returned by ListNodeTypes. */
	UPROPERTY(BlueprintReadOnly, Category = "PVE")
	FString TypeName;

	/** Title shown in the editor's node palette and node header (e.g. "Grower"). */
	UPROPERTY(BlueprintReadOnly, Category = "PVE")
	FString DefaultTitle;

	UPROPERTY(BlueprintReadOnly, Category = "PVE")
	FString Tooltip;
};

/** One PVE data asset (grower preset, growth data or plant profile) found in the project. */
USTRUCT(BlueprintType)
struct FPVEDataAssetSummary
{
	GENERATED_BODY()

	/** Object path of the asset. */
	UPROPERTY(BlueprintReadOnly, Category = "PVE")
	FString Path;

	/** Asset class name, e.g. "ProceduralVegetationGrowerPreset". */
	UPROPERTY(BlueprintReadOnly, Category = "PVE")
	FString ClassName;

	UPROPERTY(BlueprintReadOnly, Category = "PVE")
	FString DisplayName;
};

/** One pin of a PVE node type. Label is the exact, case-sensitive string to use when connecting. */
USTRUCT(BlueprintType)
struct FPVEPinSchema
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PVE")
	FString Label;

	/** Data types the pin accepts or produces. */
	UPROPERTY(BlueprintReadOnly, Category = "PVE")
	FString TypeIdentifier;

	UPROPERTY(BlueprintReadOnly, Category = "PVE")
	bool bRequired = false;

	UPROPERTY(BlueprintReadOnly, Category = "PVE")
	bool bAllowMultipleConnections = false;

	UPROPERTY(BlueprintReadOnly, Category = "PVE")
	FString Tooltip;
};

/** Input and output pins of one PVE node type, returned by UProceduralVegetationEditorSubsystem::GetNodeSchema. */
USTRUCT(BlueprintType)
struct FPVENodeSchema
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PVE")
	FString TypeName;

	UPROPERTY(BlueprintReadOnly, Category = "PVE")
	TArray<FPVEPinSchema> InputPins;

	UPROPERTY(BlueprintReadOnly, Category = "PVE")
	TArray<FPVEPinSchema> OutputPins;
};

/** One output pin to input pin pairing that PCG's type check accepts, from SuggestPinConnections. */
USTRUCT(BlueprintType)
struct FPVEPinConnectionHint
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PVE")
	FString FromPinLabel;

	UPROPERTY(BlueprintReadOnly, Category = "PVE")
	FString ToPinLabel;

	/** False when connecting needs an implicit conversion or filter node; Note says which. */
	UPROPERTY(BlueprintReadOnly, Category = "PVE")
	bool bDirectMatch = true;

	UPROPERTY(BlueprintReadOnly, Category = "PVE")
	FString Note;
};

/** The node created by UProceduralVegetationEditorSubsystem::AddNode, with the name it actually got. */
USTRUCT(BlueprintType)
struct FPVEAddNodeResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PVE")
	TObjectPtr<UPCGNode> Node = nullptr;

	/** The node's name in the graph. Use this (or Node) in later calls. */
	UPROPERTY(BlueprintReadOnly, Category = "PVE")
	FString Name;

	/** True when no name was requested and the editor generated one. */
	UPROPERTY(BlueprintReadOnly, Category = "PVE")
	bool bNameGenerated = false;

	UPROPERTY(BlueprintReadOnly, Category = "PVE")
	FString TypeName;

	UPROPERTY(BlueprintReadOnly, Category = "PVE")
	FString Title;
};
