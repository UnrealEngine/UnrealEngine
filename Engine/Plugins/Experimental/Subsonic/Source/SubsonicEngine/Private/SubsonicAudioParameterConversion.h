// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "UObject/NameTypes.h"


// Forward Declarations
struct FAudioParameter;
struct FInstancedPropertyBag;
struct FPropertyBagPropertyDesc;


namespace UE::Subsonic
{
	// Reconstructs an FAudioParameter from a property-bag descriptor and its value. UnsanitizedName
	// is the name the audio/MetaSound side expects; bag descriptors hold sanitized names, so the
	// caller recovers and passes the original name through. Handles both scalar entries and array
	// entries (float/int/bool/string/object element types). Returns false when the descriptor's
	// value type has no FAudioParameter representation.
	bool BagEntryToAudioParameter(const FInstancedPropertyBag& Bag, const FPropertyBagPropertyDesc& Desc, FName UnsanitizedName, FAudioParameter& OutParam);
} // namespace UE::Subsonic
