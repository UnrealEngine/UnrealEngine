// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Commands/ECACommand.h"

class UBTNode;
class UBTCompositeNode;
class UBlackboardData;

/**
 * Get full node hierarchy of a Behavior Tree asset
 */
class FECACommand_GetBehaviorTreeInfo : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("get_behavior_tree_info"); }
	virtual FString GetDescription() const override
	{
		return TEXT("Get the full node hierarchy of a Behavior Tree asset including composites "
			"(selector/sequence/parallel), tasks, decorators, services, and the associated "
			"blackboard keys. Returns structured JSON tree.");
	}
	virtual FString GetCategory() const override { return TEXT("AI"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("asset_path"), TEXT("string"), TEXT("Content path to the Behavior Tree asset (e.g., /Game/AI/BT_MyTree)"), true },
			{ TEXT("max_depth"), TEXT("number"), TEXT("Maximum recursion depth for the node tree (-1 for unlimited, default)"), false, TEXT("-1") },
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;

private:
	TSharedPtr<FJsonObject> SerializeNode(UBTNode* Node) const;
	TSharedPtr<FJsonObject> SerializeCompositeNode(UBTCompositeNode* CompositeNode, int32 MaxDepth, int32 CurrentDepth) const;
};

/**
 * Get key definitions of a Blackboard asset independently of a Behavior Tree
 */
class FECACommand_GetBlackboardInfo : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("get_blackboard_info"); }
	virtual FString GetDescription() const override
	{
		return TEXT("Get the key definitions of a Blackboard asset including key names, "
			"types, categories, descriptions, instance sync status, and parent chain.");
	}
	virtual FString GetCategory() const override { return TEXT("AI"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("asset_path"), TEXT("string"), TEXT("Content path to the Blackboard asset (e.g., /Game/AI/BB_MyBlackboard)"), true },
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;
};