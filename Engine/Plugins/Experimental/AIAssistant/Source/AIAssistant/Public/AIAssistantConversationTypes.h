// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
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

/** Kind of a single item within a multi-modal user message. */
UENUM(BlueprintType)
enum class EAIAssistantContentItemType : uint8
{
	Text,
	Image,
};

/**
 * One item of a multi-modal user message. Type selects which fields apply:
 * a Text item uses Text; an Image item uses MimeType and Data.
 */
USTRUCT(BlueprintType)
struct FAIAssistantContentItem
{
	GENERATED_BODY()

	/** Selects which of the fields below are meaningful. */
	UPROPERTY(BlueprintReadWrite, Category = "AIAssistant")
	EAIAssistantContentItemType Type = EAIAssistantContentItemType::Text;

	/** Visible text. Used when Type is Text. */
	UPROPERTY(BlueprintReadWrite, Category = "AIAssistant")
	FString Text;

	/** Image mime type, e.g. "image/png". Used when Type is Image. */
	UPROPERTY(BlueprintReadWrite, Category = "AIAssistant")
	FString MimeType;

	/** Raw base64 image bytes, no data-URI prefix. Used when Type is Image. */
	UPROPERTY(BlueprintReadWrite, Category = "AIAssistant")
	FString Data;

	/** Convenience factory for a text content item. */
	static FAIAssistantContentItem MakeText(const FString& InText)
	{
		FAIAssistantContentItem Item;
		Item.Type = EAIAssistantContentItemType::Text;
		Item.Text = InText;
		return Item;
	}
};
