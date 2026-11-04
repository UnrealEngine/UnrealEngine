// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RigMapperGraphScriptTypes.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "UObject/Object.h"

#include "RigMapperGraphService.generated.h"

#define UE_API RIGMAPPEREDITOR_API

class URigMapperDefinition;

/**
 * Edit a RigMapper definition's editor graph from Python or an AI assistant.
 *
 * Every write goes through FRigMapperGraphEditService: the same operations the Slate graph editor
 * uses, checked before any mutation, committed as one editor transaction, and refused while the
 * definition and an unapplied graph conflict. Changes stay unapplied until the definition is saved;
 * reads (GetDocument/ListNodes on RigMapperDefinitionService) still see them.
 *
 * Selection and Preview calls drive an open definition editor instead: they fail without one, and
 * never dirty the definition or enter undo.
 */
UCLASS(MinimalAPI)
class URigMapperGraphService : public UObject, public IToolsetProvider
{
	GENERATED_BODY()

public:
	/** Add a node. An empty Name generates a unique name; unset position uses the next free slot. */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "RigMapperGraph")
	static UE_API FRigMapperScriptGraphEditResult AddNode(URigMapperDefinition* Definition, const FRigMapperScriptNodeSpec& Spec);

	/** Remove a node and all of its links. */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "RigMapperGraph")
	static UE_API FRigMapperScriptGraphEditResult RemoveNode(URigMapperDefinition* Definition, const FString& Name);

	/**
	 * Rename a node and update every reference. The new name must be unique within the node's namespace
	 * (feature/input vs output), compared case-insensitively because the lookup maps are.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "RigMapperGraph")
	static UE_API FRigMapperScriptGraphEditResult RenameNode(URigMapperDefinition* Definition, const FString& OldName, const FString& NewName);

	/**
	 * Connect FromName's output into ToName. InputIndex -1 appends a new pin on
	 * WeightedSum/MathOp/Multiply; SDK/Output use their single existing pin. An occupied pin
	 * requires bReplaceExisting=true.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "RigMapperGraph")
	static UE_API FRigMapperScriptGraphEditResult Connect(URigMapperDefinition* Definition, const FRigMapperScriptLinkSpec& Link);

	/** Break every link on input pin InputIndex of the named node. */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "RigMapperGraph")
	static UE_API FRigMapperScriptGraphEditResult Disconnect(URigMapperDefinition* Definition, const FString& Name, int32 InputIndex);

	/** Move a node. Visual only; does not change the definition mapping. X and Y must be finite and within +/-16777216. */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "RigMapperGraph")
	static UE_API FRigMapperScriptGraphEditResult SetNodePosition(URigMapperDefinition* Definition, const FString& Name, double X, double Y);

	/** Replace a WeightedSum's ordered inputs (and optionally its range), relinking pins to match. */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "RigMapperGraph")
	static UE_API FRigMapperScriptGraphEditResult SetWeightedSum(URigMapperDefinition* Definition, const FString& Name,
		const TArray<FRigMapperScriptWeightedInput>& Inputs, bool bSetRange, const FRigMapperFeatureRange& Range);

	/** Replace an SDK's keys (at least two, finite, unique In values). */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "RigMapperGraph")
	static UE_API FRigMapperScriptGraphEditResult SetSdkKeys(URigMapperDefinition* Definition, const FString& Name,
		const TArray<FRigMapperSdkKey>& Keys);

	/** Replace a MathOp's operation and ordered operands. An empty operand name means a constant. */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "RigMapperGraph")
	static UE_API FRigMapperScriptGraphEditResult SetMathOp(URigMapperDefinition* Definition, const FString& Name,
		ERigMapperMathOperation Operation, const TArray<FRigMapperScriptMathOperand>& Operands);

	/**
	 * Select nodes in the open definition editor, framing the result. Fails without changing the
	 * live selection if the editor is not open or any name is missing. Empty Names clears the
	 * selection.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "RigMapperGraph")
	static UE_API FRigMapperScriptSelectionResult SelectNodes(URigMapperDefinition* Definition, const TArray<FString>& Names);

	/**
	 * Focus the named node and its connected chain in the open definition editor (the graph's
	 * Focus Connected Nodes command). Fails if the editor is not open.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "RigMapperGraph")
	static UE_API FRigMapperScriptSelectionResult FocusNode(URigMapperDefinition* Definition, const FString& Name);

	/**
	 * Names of the RigMapper nodes selected in the open definition editor; comment boxes are omitted.
	 * Does not change the selection. Fails if the editor is not open.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Read"), Category = "RigMapperGraph")
	static UE_API FRigMapperScriptSelectionResult GetSelectedNodes(URigMapperDefinition* Definition);

	/**
	 * Auto-arrange the graph, as one undo step. Visual only; does not change the definition mapping.
	 * Without an open editor, node sizes are estimated, so long names can sit closer than in the editor.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "RigMapperGraph")
	static UE_API FRigMapperScriptGraphEditResult LayoutNodes(URigMapperDefinition* Definition);

	/**
	 * Add a comment box, as one undo step. Visual only. With EncloseNames it is sized around those nodes;
	 * otherwise it is placed at (X, Y) with the default size. Returns the comment's GUID in AffectedNodeGuid.
	 *
	 * @param Definition The definition whose graph to annotate.
	 * @param Text Comment text; empty keeps the default.
	 * @param EncloseNames Exact names of nodes to surround. Unknown names reject the call.
	 * @param X Position when EncloseNames is empty; finite and within +/-16777216.
	 * @param Y Position when EncloseNames is empty; finite and within +/-16777216.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "RigMapperGraph")
	static UE_API FRigMapperScriptGraphEditResult AddComment(URigMapperDefinition* Definition, const FString& Text,
		const TArray<FString>& EncloseNames, double X = 0.0, double Y = 0.0);

	/** Playback, isolate, setup warning and last evaluation statistics of the open definition editor's live preview. */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Read"), Category = "RigMapperGraph")
	static UE_API FRigMapperScriptPreviewInfo GetPreviewState(URigMapperDefinition* Definition);

	/**
	 * Set the animation the open definition editor's preview plays on the source rig.
	 *
	 * @param Definition The definition whose editor preview to drive.
	 * @param Animation An Animation Sequence, or empty to clear it.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "RigMapperGraph")
	static UE_API FRigMapperScriptPreviewInfo SetPreviewAnimation(URigMapperDefinition* Definition, const FSoftObjectPath& Animation);

	/** Start or pause preview playback. Starting playback turns isolate off. */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "RigMapperGraph")
	static UE_API FRigMapperScriptPreviewInfo SetPreviewPlaying(URigMapperDefinition* Definition, bool bPlaying);

	/** Pause preview playback and scrub to TimeSeconds (clamped to the animation), evaluating immediately. */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "RigMapperGraph")
	static UE_API FRigMapperScriptPreviewInfo SetPreviewPosition(URigMapperDefinition* Definition, double TimeSeconds);

	/**
	 * Turn isolate on or off. Isolate pauses playback and drives the nodes currently selected in the graph
	 * (see SelectNodes) at a fixed value, so their effect on the target can be seen alone.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "RigMapperGraph")
	static UE_API FRigMapperScriptPreviewInfo SetPreviewIsolate(URigMapperDefinition* Definition, bool bEnabled);
};

#undef UE_API
