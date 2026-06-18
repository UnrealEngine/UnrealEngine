// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectMacros.h"

#include "AIAssistantConversationTypes.generated.h"

// Type of update delivered by OnConversationUpdate callbacks.
UENUM(BlueprintType)
enum class EAIAssistantConversationUpdateType : uint8
{
	Unknown,         // Default; update types not recognized by this build.
	MessagesUpdated, // New messages are available for the conversation.
	Stopped,         // The user requested that generation be stopped.
	Complete,        // Generation has finished on the frontend.
	Started,         // Generation started on the frontend.
};
