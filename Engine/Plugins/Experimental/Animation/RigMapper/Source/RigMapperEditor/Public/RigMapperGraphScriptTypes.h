// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Guid.h"
#include "RigMapperDefinition.h"
#include "RigMapperDefinitionScriptTypes.h"

#include "RigMapperGraphScriptTypes.generated.h"

/** How to create a new graph node. Empty Name generates a unique one. */
USTRUCT(MinimalAPI, BlueprintType)
struct FRigMapperScriptNodeSpec
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "RigMapperGraph")
	ERigMapperFeatureType NodeType = ERigMapperFeatureType::Input;

	UPROPERTY(BlueprintReadWrite, Category = "RigMapperGraph")
	FString Name;

	/** When false, the graph places the node in the next free slot. */
	UPROPERTY(BlueprintReadWrite, Category = "RigMapperGraph")
	bool bHasPosition = false;

	UPROPERTY(BlueprintReadWrite, Category = "RigMapperGraph")
	double PositionX = 0.0;

	UPROPERTY(BlueprintReadWrite, Category = "RigMapperGraph")
	double PositionY = 0.0;
};

/** One directed connection: FromName's output into ToName's input. */
USTRUCT(MinimalAPI, BlueprintType)
struct FRigMapperScriptLinkSpec
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "RigMapperGraph")
	FString FromName;

	UPROPERTY(BlueprintReadWrite, Category = "RigMapperGraph")
	FString ToName;

	/** INDEX_NONE (-1) appends a pin on WeightedSum/MathOp/Multiply; otherwise the existing pin index. */
	UPROPERTY(BlueprintReadWrite, Category = "RigMapperGraph")
	int32 InputIndex = INDEX_NONE;

	/** Required when the destination pin already has a different driver. */
	UPROPERTY(BlueprintReadWrite, Category = "RigMapperGraph")
	bool bReplaceExisting = false;
};

USTRUCT(MinimalAPI, BlueprintType)
struct FRigMapperScriptWeightedInput
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "RigMapperGraph")
	FString Name;

	UPROPERTY(BlueprintReadWrite, Category = "RigMapperGraph")
	double Weight = 0.0;
};

USTRUCT(MinimalAPI, BlueprintType)
struct FRigMapperScriptMathOperand
{
	GENERATED_BODY()

	/** Empty means a constant operand, not a vacant slot. */
	UPROPERTY(BlueprintReadWrite, Category = "RigMapperGraph")
	FString NodeName;

	UPROPERTY(BlueprintReadWrite, Category = "RigMapperGraph")
	double ConstantValue = 0.0;
};

/** Result of a graph mutation. On failure nothing was committed. */
USTRUCT(MinimalAPI, BlueprintType)
struct FRigMapperScriptGraphEditResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "RigMapperGraph")
	bool bSucceeded = false;

	UPROPERTY(BlueprintReadOnly, Category = "RigMapperGraph")
	FString Status;

	UPROPERTY(BlueprintReadOnly, Category = "RigMapperGraph")
	FRigMapperScriptDocumentInfo Document;

	UPROPERTY(BlueprintReadOnly, Category = "RigMapperGraph")
	FGuid AffectedNodeGuid;

	UPROPERTY(BlueprintReadOnly, Category = "RigMapperGraph")
	FString AffectedNodeName;
};

/** Graph selection/focus result. On failure the live selection is unchanged. */
USTRUCT(MinimalAPI, BlueprintType)
struct FRigMapperScriptSelectionResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "RigMapperGraph")
	bool bSucceeded = false;

	UPROPERTY(BlueprintReadOnly, Category = "RigMapperGraph")
	FString Status;

	UPROPERTY(BlueprintReadOnly, Category = "RigMapperGraph")
	TArray<FString> SelectedNames;

	UPROPERTY(BlueprintReadOnly, Category = "RigMapperGraph")
	FRigMapperScriptDocumentInfo Document;
};
