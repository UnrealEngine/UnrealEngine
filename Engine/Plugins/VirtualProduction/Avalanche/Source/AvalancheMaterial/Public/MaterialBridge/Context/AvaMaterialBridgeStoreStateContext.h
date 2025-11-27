// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AvaDataView.h"

#define UE_API AVALANCHEMATERIAL_API

namespace UE::Ava
{
	class FMaterialBridgeRegistry;
	struct FMaterialBridgeStoreStateContext;
}

namespace UE::Ava
{

/** Additional options when applying/storing material container state  */
struct FMaterialBridgeStoreStateOptions
{
	UE_API FMaterialBridgeStoreStateOptions();

	/** The registry used to get material bridges. Defaults to the global registry. */
	TNotNull<const FMaterialBridgeRegistry*> MaterialBridgeRegistry;
};

/** Short-lived context information when storing the state of a material container */
struct FMaterialBridgeStoreStateContext
{
	FMaterialBridgeStoreStateContext() = default;

	explicit UE_API FMaterialBridgeStoreStateContext(const UObject* InMaterialContainer);
	explicit UE_API FMaterialBridgeStoreStateContext(const UObject* InMaterialContainer, TNotNull<const FMaterialBridgeStoreStateContext*> InParentContext);

	/** Gets the first material container that is a UObject */
	UE_API const UObject* GetMaterialContainerObject() const;

	/** The object containing the material */
	FConstDataView MaterialContainer;

	/** Parent context. Non-null if in a nested call. Should always be valid checked */
	const FMaterialBridgeStoreStateContext* ParentContext = nullptr;
};
	
} // UE::Ava

#undef UE_API
