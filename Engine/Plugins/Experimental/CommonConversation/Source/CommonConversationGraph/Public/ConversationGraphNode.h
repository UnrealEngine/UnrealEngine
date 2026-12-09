// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AIGraphNode.h"
#include "ConversationRequirementNode.h"
#include "ConversationGraphNode.generated.h"

#define UE_API COMMONCONVERSATIONGRAPH_API

namespace ENodeTitleType { enum Type : int; }

class UConversationGraphNode_Knot;
class UConversationInstance;

UCLASS(MinimalAPI)
class UConversationGraphNode : public UAIGraphNode
{
	GENERATED_UCLASS_BODY()

public:
	
	//~ Begin UEdGraphNode Interface
	UE_API virtual bool CanCreateUnderSpecifiedSchema(const UEdGraphSchema* DesiredSchema) const override;
	UE_API virtual void FindDiffs(UEdGraphNode* OtherNode, FDiffResults& Results) override;
	UE_API virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	UE_API virtual FLinearColor GetNodeBodyTintColor() const override;
	UE_API virtual UObject* GetJumpTargetForDoubleClick() const override;
	UE_API virtual bool CanJumpToDefinition() const override;
	UE_API virtual void JumpToDefinition() const override;
	UE_API virtual TSharedPtr<SGraphNode> CreateVisualWidget() override;
	//~ End UEdGraphNode Interface

	UE_API virtual FText GetDescription() const override;

	/** check if node can accept breakpoints; only nodes the conversation actually executes (tasks) should say yes */
	virtual bool CanPlaceBreakpoints() const { return false; }

	/** gets icon resource name for title bar */
	UE_API virtual FName GetNameIcon() const;

	UE_API bool IsOutBoundConnectionAllowed(const UConversationGraphNode* OtherNode, FText& OutErrorMessage) const;
	UE_API bool IsOutBoundConnectionAllowed(const UConversationGraphNode_Knot* KnotNode, FText& OutErrorMessage) const;

	template<class T>
	T* GetRuntimeNode() const
	{
		return Cast<T>(NodeInstance);
	}
	
	/** Debugger flag: breakpoint exists */
	uint32 bHasBreakpoint : 1;

	/** Debugger flag: breakpoint is enabled */
	uint32 bIsBreakpointEnabled : 1;

	/** Debugger flag: node is the current execution point of the debugged conversation */
	uint32 bDebuggerMarkCurrentlyActive : 1;

	/** Debugger flag: node is somewhere on the debugged conversation's execution path */
	uint32 bDebuggerMarkPathActive : 1;

	/** Debugger flag: a breakpoint on this node is what paused the debugged conversation */
	uint32 bDebuggerMarkBreakpointTrigger : 1;

	/** Debugger flag: this requirement subnode has an evaluated result to display */
	uint32 bDebuggerHasRequirementResult : 1;

	/** Debugger: the last evaluated result of this requirement subnode */
	EConversationRequirementResult DebuggerRequirementResult;
	
	/** Debugger: the conversation a breakpoint on this node suspended. Only set when bDebuggerMarkBreakpointTrigger is true. */
	TWeakObjectPtr<UConversationInstance> DebuggerSuspendedInstance;

protected:
	UE_API void RequestRebuildConversation();
};

#undef UE_API
