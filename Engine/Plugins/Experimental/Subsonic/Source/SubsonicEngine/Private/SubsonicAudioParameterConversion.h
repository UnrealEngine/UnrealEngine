// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Set.h"
#include "UObject/NameTypes.h"


// Forward Declarations
class USoundBase;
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

	// The names of the float parameters Sound consumes while it plays, unsanitized as FSourceParameterInfo::ParameterName holds
	// them: the MetaSound inputs its parameter transmitter sets, which are transmittable and read by reference, of a type
	// that parses a float; none for any other sound. They come from the asset, so they hold before a MetaSound's graph is
	// built. A MetaSound reports its inputs only once its runtime resources are, so this builds those first.
	TSet<FName> GetConsumedFloatInputNames(USoundBase* Sound);
} // namespace UE::Subsonic
