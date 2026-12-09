// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ConversationLinkNode.h"
#include "ConversationContext.h"
#include "ConversationRegistry.h"
#include "ConversationInstance.h"
#include "HAL/IConsoleManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ConversationLinkNode)

namespace ConversationLinkNodeCVars
{
	static bool bCheckRequirementsWhenGatheringChoices = true;
	static FAutoConsoleVariableRef CVarCheckRequirementsWhenGatheringChoices(
		TEXT("Conversation.LinkNode.CheckRequirementsWhenGatheringChoices"), bCheckRequirementsWhenGatheringChoices,
		TEXT("Honor a link node's own requirements before expanding its remote entry point when gathering choices."),
		ECVF_Default);
}

#define LOCTEXT_NAMESPACE "ConversationLinkNode"

UConversationLinkNode::UConversationLinkNode()
{
#if WITH_EDITORONLY_DATA
	bHasDynamicChoices = true;
#endif
}

FConversationTaskResult UConversationLinkNode::ExecuteTaskNode_Implementation(const FConversationContext& Context) const
{
	return FConversationTaskResult::AdvanceConversation();
}

void UConversationLinkNode::GatherChoices(FConversationBranchPointBuilder& BranchBuilder, const FConversationContext& Context) const
{
#if WITH_SERVER_CODE
	// Honor this link's own requirements before expanding the remote entry point. Without this, a link
	// reached as a direct child of a pausing node bypasses its requirements entirely, while the same link
	// reached through an entry point expansion is culled by DetermineBranches.
	if (ConversationLinkNodeCVars::bCheckRequirementsWhenGatheringChoices)
	{
		const EConversationRequirementResult RequirementResult = CheckRequirements(Context);
		if (RequirementResult >= EConversationRequirementResult::FailedAndHidden)
		{
			return;
		}
	}

	const TArray<FConversationEntryPointExpansion> EntryPointExpansions = Context.GetConversationRegistry().GetEntryPointExpansions(RemoteEntryTag);

	for (const FConversationEntryPointExpansion& Expansion : EntryPointExpansions)
	{
		if (Expansion.DestinationGUIDs.Num() == 0)
		{
			continue;
		}

		TArray<FGuid> LegalStartingPoints = Context.GetActiveConversation()->DetermineBranches(Expansion.DestinationGUIDs, EConversationRequirementResult::FailedButVisible);

		FConversationContext ReturnScopeContext = Context.CreateReturnScopeContext(GetNodeGuid());

#if USE_CONVERSATION_DEBUGGER
		ReturnScopeContext = ReturnScopeContext.CreateDebugTraversalContext(GetNodeGuid());
		ReturnScopeContext = ReturnScopeContext.CreateDebugTraversalContext(Expansion.EntryPointGUID);
#endif

		UConversationTaskNode::GenerateChoicesForDestinations(BranchBuilder, ReturnScopeContext, LegalStartingPoints);
	}
#endif
}

#undef LOCTEXT_NAMESPACE
