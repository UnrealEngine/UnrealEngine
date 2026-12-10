// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ConversationContext.h"
#include "ConversationRequirementNode.h"
#include "ConversationSideEffectNode.h"
#include "ConversationTaskNode.h"
#include "UObject/ObjectMacros.h"

#include "ConversationScriptingTestTypes.generated.h"

/**
 * A concrete task with a settable property, for the editing and diff tests. It exists only while the CommonConversationTests
 * plugin is enabled: a node of this class placed in a real database has no class in a cooked game.
 */
UCLASS(Hidden, meta = (DisplayName = "Scripting Test Task"))
class UConversationScriptingTestTask : public UConversationTaskNode
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = Test)
	int32 Weight = 0;
};

/**
 * A task class the editor flags as deprecated on load; once the class-error refresh of RecompileDatabase has run, a node of
 * it compiles as unreachable.
 */
UCLASS(Hidden, meta = (DeprecatedNode, DeprecationMessage = "Scripting test deprecated task"))
class UConversationScriptingTestDeprecatedTask : public UConversationTaskNode
{
	GENERATED_BODY()
};

/** A task that pauses the conversation on itself and offers its choices, so a test can read a conversation standing on a node. */
UCLASS(Hidden, meta = (DisplayName = "Scripting Test Pausing Task"))
class UConversationScriptingTestPausingTask : public UConversationTaskNode
{
	GENERATED_BODY()

protected:
	virtual FConversationTaskResult ExecuteTaskNode_Implementation(const FConversationContext& Context) const override
	{
		return FConversationTaskResult::PauseConversationAndSendClientChoices(FClientConversationMessage());
	}
};

/** The engine ships no concrete requirement; tests attach this one. */
UCLASS(Hidden, meta = (DisplayName = "Scripting Test Requirement"))
class UConversationScriptingTestRequirement : public UConversationRequirementNode
{
	GENERATED_BODY()
};

/** The engine ships no concrete side effect; tests attach this one. */
UCLASS(Hidden, meta = (DisplayName = "Scripting Test Side Effect"))
class UConversationScriptingTestSideEffect : public UConversationSideEffectNode
{
	GENERATED_BODY()
};
