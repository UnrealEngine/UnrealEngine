// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "UObject/NameTypes.h"

class FProperty;
class FStructProperty;
class UScriptStruct;

#define UE_API UAFANIMNODEUNCOOKEDONLY_API

namespace UE::UAF::UncookedOnly::AnimTreeGraph
{
	/**  Kind of property used to reference child node. */
	enum class EUAFChildNodeEntryKind : uint8
	{
		// FUAFAnimNodeDescEx member (used by non-modifiers)
		DescEx,

		// TInstancedStruct<FUAFAnimNodeDesc> property (used by modifiers)
		InstancedStruct,
	};

	/** A single child node reference on an FUAFAnimNodeDesc, as discovered by reflection. */
	struct FUAFChildNodeEntry
	{
		const FStructProperty* Property = nullptr;

		// The property's name and input pin name
		FName Name;

		EUAFChildNodeEntryKind Kind = EUAFChildNodeEntryKind::DescEx;
	};

	/**
	 * Get all child node entries from a FUAFAnimNodeDesc type and its bases, base-most struct first and in declaration order
	 * Computed from reflection on first call and cached.
	 */
	UE_API TConstArrayView<FUAFChildNodeEntry> GetChildNodeEntries(const UScriptStruct* DescStruct);

	/** returns true if Property is a child node reference. Use this when inspecting a property in isolation - for instance */
	UE_API bool IsChildNodeEntryProperty(const FProperty* Property);

	/** Child Node arrays are not supported as pins yet, they throw a warning on compile if found (No descriptor declares one yet) */
	UE_API TConstArrayView<const FProperty*> GetUnsupportedChildArrays(const UScriptStruct* DescStruct);

	/** Every FUAFAnimNodeDesc a user may place in the graph as a node. */
	UE_API TArray<const UScriptStruct*> GetInstantiableDescStructs();
}

#undef UE_API
