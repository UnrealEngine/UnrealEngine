// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"

enum class ERigMapperFeatureType : uint8;
enum class ERigMapperMathOperation : uint8;
class URigMapperDefinition;
class URigMapperDefinitionEditorGraph;
class URigMapperDefinitionEditorGraphNode;
struct FRigMapperFeatureRange;
struct FRigMapperSdkKey;
struct FRigMapperScriptLinkSpec;
struct FRigMapperScriptMathOperand;
struct FRigMapperScriptNodeSpec;
struct FRigMapperScriptWeightedInput;

/**
 * Shared graph mutations for the Slate editor, Python and EDA.
 *
 * Each call is fully checked before anything changes, then committed as one FScopedTransaction
 * on the live graph objects. FScopedTransaction::Cancel is never used as rollback. The editor
 * graph is created if the definition has none; that alone does not dirty the package, so a
 * rejected edit leaves it clean. Writes refuse HasSyncConflictWithDefinition.
 */
class FRigMapperGraphEditService
{
public:
	struct FResult
	{
		bool bSucceeded = false;
		FString Error;
		FString NodeName;
		FGuid NodeGuid;
	};

	static FResult AddNode(URigMapperDefinition* InDefinition, const FRigMapperScriptNodeSpec& InSpec);
	static FResult RemoveNode(URigMapperDefinition* InDefinition, const FString& InName);
	static FResult RenameNode(URigMapperDefinition* InDefinition, const FString& InOldName, const FString& InNewName);
	static FResult Connect(URigMapperDefinition* InDefinition, const FRigMapperScriptLinkSpec& InLink);
	static FResult Disconnect(URigMapperDefinition* InDefinition, const FString& InToName, int32 InInputIndex);
	static FResult SetNodePosition(URigMapperDefinition* InDefinition, const FString& InName, double InX, double InY);
	static FResult SetWeightedSum(URigMapperDefinition* InDefinition, const FString& InName,
		const TArray<FRigMapperScriptWeightedInput>& InInputs, bool bSetRange, const FRigMapperFeatureRange& InRange);
	static FResult SetSdkKeys(URigMapperDefinition* InDefinition, const FString& InName, const TArray<FRigMapperSdkKey>& InKeys);
	static FResult SetMathOp(URigMapperDefinition* InDefinition, const FString& InName,
		ERigMapperMathOperation InOperation, const TArray<FRigMapperScriptMathOperand>& InOperands);
	/** Auto-arrange every node. Visual only: the definition mapping is unchanged and stays in sync. */
	static FResult LayoutNodes(URigMapperDefinition* InDefinition);
	/**
	 * Add a comment box. With InEncloseNames it is sized around those nodes; otherwise it is placed at
	 * (InX, InY) with the default size. Visual only, like LayoutNodes.
	 */
	static FResult AddComment(URigMapperDefinition* InDefinition, const FString& InText,
		const TArray<FString>& InEncloseNames, double InX, double InY);

	/** True when linking InFrom's output into InTo would make InFrom depend on itself. Shared with the graph schema. */
	static bool WouldCreateCycle(const URigMapperDefinitionEditorGraphNode& InFrom,
		const URigMapperDefinitionEditorGraphNode& InTo);

private:
	static FResult Fail(const FString& InError);
	static FResult Ok(URigMapperDefinitionEditorGraphNode* InNode, const FString& InStatus);
	static URigMapperDefinitionEditorGraph* PrepareWrite(URigMapperDefinition* InDefinition, FResult& OutFailure);
	static URigMapperDefinitionEditorGraphNode* FindNodeExact(URigMapperDefinitionEditorGraph& InGraph,
		const FString& InName, FString& OutError);
	/** Connection sources: feature/input namespace only (outputs have no output pin). */
	static URigMapperDefinitionEditorGraphNode* FindSourceNode(URigMapperDefinitionEditorGraph& InGraph,
		const FString& InName, FString& OutError);
	/** Connection destinations: feature or output; an input of the same name resolves to the output. */
	static URigMapperDefinitionEditorGraphNode* FindDestinationNode(URigMapperDefinitionEditorGraph& InGraph,
		const FString& InName, FString& OutError);
	static void Notify(URigMapperDefinitionEditorGraph& InGraph);
};
