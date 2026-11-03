// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

namespace UE::ProvenanceC2PA
{
/** How the manifest states one action's prompt. Exactly one of the two is set. */
struct FPublishedPromptC2PA
{
	/** Written into the manifest as a resource. Empty for a sensitive prompt. */
	FString Text;

	/** The label of the external reference holding a sensitive prompt. Empty when Text is written. */
	FString ReferenceLabel;
};
}
