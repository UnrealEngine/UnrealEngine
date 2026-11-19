// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Internationalization/Text.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescChildEntries.h"
#include "UObject/NameTypes.h"

class FProperty;
class FStructProperty;
class UScriptStruct;

#define UE_API UAFANIMNODEUNCOOKEDONLY_API

namespace UE::UAF::UncookedOnly::AnimTreeGraph
{
	// Aliases so the graph code can use the child entry API without qualification
	using EUAFChildNodeEntryKind = UE::UAF::EUAFChildNodeEntryKind;
	using FUAFChildNodeEntry = UE::UAF::FUAFChildNodeEntry;

	using UE::UAF::GetChildNodeEntries;
	using UE::UAF::IsChildNodeEntryProperty;
	using UE::UAF::GetUnsupportedChildArrays;

	/** Every FUAFAnimNodeDesc a user may place in the graph as a node. */
	UE_API TArray<const UScriptStruct*> GetInstantiableDescStructs();

	/** The category a descriptor type is listed under in the graph's add node menu. */
	FText GetDescStructCategory(const UScriptStruct* DescStruct);
}

#undef UE_API
