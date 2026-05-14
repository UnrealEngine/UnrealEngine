// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"

class FJsonValue;
class FProperty;

namespace UE::ToolsetRegistry::Internal
{

/**
 * Accumulated context passed down through recursive property import calls.
 * Each recursive frame receives its own copy so inner frames can extend the chain
 * and element-index map without affecting sibling calls.
 */
struct FPropertyImportContext
{
	/** Property chain, outermost-to-innermost. Chain[0] is always a direct UObject member. */
	TArray<FProperty*> Chain;
	/** Element indices accumulated as we descend into containers. */
	TMap<FString, int32> ElementIndices;
	UObject* Object = nullptr;
	/** When true, ImportPropertyWithNotify skips container-diff logic and always emits ValueSet. */
	bool bBypassContainerChecking = false;
};

/**
 * Imports NewJson into the property at PropertyMemory, emitting the correct Pre/Post change
 * notifications (ArrayAdd/ArrayRemove/ArrayClear/ValueSet) based on the detected change type.
 * Recurses into structs and same-size containers to find nested container changes.
 * FObjectProperty and special struct types (FInstancedStruct, IJsonObjectStructConverter
 * implementors) fall through to ValueSet.
 * TODO: Update JsonObjectConverter to track property and subobject chains and pass
 * this information to its ImportCb. We can then move this logic to the JsonObjectConverter
 * and our ImportCb overrides, making it more tractable to handle notifies within FObjectProperty, 
 * for example (UE-379502)
 */
bool ImportPropertyWithNotify(
	const TSharedPtr<FJsonValue>& NewJson,
	FProperty* Property,
	void* PropertyMemory,
	FPropertyImportContext Ctx);

}  // namespace UE::ToolsetRegistry::Internal
