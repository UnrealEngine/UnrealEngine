// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Commands/ECACommand.h"

class UStateTreeState;
struct FStateTreeEditorNode;
struct FStateTreeTransition;

/**
 * Get full hierarchy of a State Tree asset
 */
class FECACommand_GetStateTreeInfo : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("get_state_tree_info"); }
	virtual FString GetDescription() const override
	{
		return TEXT("Get the full hierarchy of a State Tree asset including states, tasks, "
			"enter conditions, considerations, transitions, evaluators, and global tasks. "
			"Returns structured JSON tree matching the editor representation.");
	}
	virtual FString GetCategory() const override { return TEXT("AI"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("asset_path"), TEXT("string"), TEXT("Content path to the State Tree asset (e.g., /Game/AI/ST_MyStateTree)"), true },
			{ TEXT("max_depth"), TEXT("number"), TEXT("Maximum recursion depth for the state hierarchy (-1 for unlimited, default)"), false, TEXT("-1") },
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;

private:
	TSharedPtr<FJsonObject> SerializeState(const UStateTreeState* State, int32 MaxDepth, int32 CurrentDepth) const;
	TSharedPtr<FJsonObject> SerializeEditorNode(const FStateTreeEditorNode& EditorNode) const;
	TSharedPtr<FJsonObject> SerializeTransition(const FStateTreeTransition& Transition) const;
};
