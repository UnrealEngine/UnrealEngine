// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Params/PVExportParams.h"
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

/** A warning or error a node reported while a graph executed through UProceduralVegetationEditorSubsystem::ExecuteGraph. */
USTRUCT(meta = (PythonType))
struct FPVEExecutionMessage
{
	GENERATED_BODY()

	/** Name of the node that reported it; empty for messages about the execution as a whole. */
	UPROPERTY(meta = (PythonReadOnly))
	FString NodeName;

	/** "Error" or "Warning". */
	UPROPERTY(meta = (PythonReadOnly))
	FString Severity;

	UPROPERTY(meta = (PythonReadOnly))
	FString Message;
};

/** How a finished execution (run) of a graph went. */
USTRUCT(meta = (PythonType))
struct FPVEExecutionResult
{
	GENERATED_BODY()

	/** True when the execution finished with no node errors and the graph didn't change while it ran. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bSucceeded = false;

	/** True when the graph changed while it was executing, so its outputs don't match the graph. Execute it again. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsOutOfDate = false;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FPVEExecutionMessage> Messages;
};

/** Where a graph's latest execution stands, returned by UProceduralVegetationEditorSubsystem::GetExecutionState. */
USTRUCT(meta = (PythonType))
struct FPVEExecutionState
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	bool bIsRunning = false;

	/**
	 * True when a finished execution is kept. Its node outputs stay in memory until the graph is executed
	 * again, the asset is reloaded, a delete of the asset starts (even if it's then cancelled), or the
	 * editor closes.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bHasResult = false;

	/** True when the graph changed after the kept execution started. Execute it again for an up-to-date result. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsOutOfDate = false;
};

/**
 * Completes when an execution started by UProceduralVegetationEditorSubsystem::ExecuteGraph finishes.
 * Completes with an error when the execution can't start, is cancelled, or stops before finishing.
 */
UCLASS(MinimalAPI)
class UPVEExecutionAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	/** The finished execution. Meaningful only after successful completion with no Error. */
	UPROPERTY(meta = (PythonReadOnly))
	FPVEExecutionResult Value;

	bool SetValue(FPVEExecutionResult InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
	}
};

/** One Export node and its settings, returned by UProceduralVegetationEditorSubsystem::GetExportSettings. */
USTRUCT(meta = (PythonType))
struct FPVEExportNodeSettings
{
	GENERATED_BODY()

	/** The Export node's name in the graph. */
	UPROPERTY(meta = (PythonReadOnly))
	FString NodeName;

	/** The settings set on the node. Values fed through the node's override pins aren't included. WindSettings is the shared wind asset, not a copy. In Python, read and change its fields with get_editor_property and set_editor_property. */
	UPROPERTY(meta = (PythonReadOnly))
	FPVExportParams Settings;
};

/** Which Nanite features exports can use in this project, returned by UProceduralVegetationEditorSubsystem::GetExportSupport. */
USTRUCT(meta = (PythonType))
struct FPVEExportSupport
{
	GENERATED_BODY()

	/** True when the project's default RHI supports Nanite. Otherwise exports that ask for Nanite are written without it. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bNaniteSupported = false;

	/**
	 * True when Nanite is supported and Nanite Foliage is enabled in Project Settings. Otherwise exports that ask for
	 * Nanite foliage merge the foliage into the mesh.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bNaniteFoliageSupported = false;
};
