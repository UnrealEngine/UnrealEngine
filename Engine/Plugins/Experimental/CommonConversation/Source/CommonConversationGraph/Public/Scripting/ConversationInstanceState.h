// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "ConversationTypes.h"
#include "Misc/Guid.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "ConversationInstanceState.generated.h"

class UConversationDatabase;
class UConversationInstance;
class UConversationNode;

/**
 * What a running conversation is doing, read from its server-side instance by UConversationEditingSubsystem::GetConversationState.
 * A snapshot to read and let go: its object references are Transient (never saved), and a reflected or Python holder
 * keeps the objects alive only for as long as it holds the struct.
 */
USTRUCT()
struct FConversationInstanceState
{
	GENERATED_BODY()

	/** The instance the state was read from; null when the read was refused. */
	UPROPERTY(Transient, meta = (PythonReadOnly))
	TObjectPtr<UConversationInstance> Instance;

	/**
	 * The database the current node belongs to. When the node cannot be resolved: the database a started conversation
	 * was started from, or null for one started by tag alone. Null before the conversation started and after it ended.
	 */
	UPROPERTY(Transient, meta = (PythonReadOnly))
	TObjectPtr<const UConversationDatabase> Database;

	/** UConversationInstance::HasConversationStarted at the time of the read: true from the start until the conversation ends or aborts. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bStarted = false;

	/** The node the conversation stands on; invalid before it started and after it ended. */
	UPROPERTY(meta = (PythonReadOnly))
	FGuid CurrentNodeGuid;

	/** The compiled node behind CurrentNodeGuid; null when it cannot be resolved. */
	UPROPERTY(Transient, meta = (PythonReadOnly))
	TObjectPtr<const UConversationNode> CurrentNode;

	/** The participants with their tags, as the instance lists them. */
	UPROPERTY(Transient, meta = (PythonReadOnly))
	TArray<FConversationParticipantEntry> Participants;

	/** The choices offered to the participants right now; empty while the conversation is not waiting on one. */
	UPROPERTY(Transient, meta = (PythonReadOnly))
	TArray<FClientConversationOptionEntry> CurrentChoices;
};
