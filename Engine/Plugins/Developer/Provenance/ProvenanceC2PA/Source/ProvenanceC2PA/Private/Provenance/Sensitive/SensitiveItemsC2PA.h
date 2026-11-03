// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Provenance/Sensitive/SensitiveItem_ActionCustomDataC2PA.h"
#include "Provenance/Sensitive/SensitiveItem_IngredientCustomDataC2PA.h"
#include "Provenance/Sensitive/SensitiveItem_PromptC2PA.h"

namespace UE::ProvenanceC2PA
{
/** Every prompt and custom data value of a working History, any of which may be sensitive. @see SensitiveItemUtils::Walk, ForEachItem */
struct FSensitiveItemsC2PA
{
	/** In action order. */
	TArray<FSensitiveItem_PromptC2PA> Prompts;

	/** In action order, then in key order. */
	TArray<FSensitiveItem_ActionCustomDataC2PA> ActionCustomData;

	/** In ingredient order, then in key order. */
	TArray<FSensitiveItem_IngredientCustomDataC2PA> IngredientCustomData;
};
}
