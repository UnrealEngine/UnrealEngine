// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectMacros.h"

#include "AIAssistantToolAccessPreference.generated.h"

/**
 * The user's ceiling on unattended tool calls.
 *
 * The highest tool access mode allowed to run without asking first; anything above it
 * prompts.
 */
UENUM(BlueprintType)
enum class EAIAssistantToolAccessPreference : uint8
{
	/** Prompt before any tool call. */
	None UMETA(DisplayName = "Manual"),
	/** Allow read, prompt for write and execute. */
	Read UMETA(DisplayName = "Read only"),
	/** Allow read and write, prompt for execute. */
	Write UMETA(DisplayName = "Edit"),
	/** Allow all tool calls (read, write, and execute). */
	Execute UMETA(DisplayName = "Bypass permission"),
};
