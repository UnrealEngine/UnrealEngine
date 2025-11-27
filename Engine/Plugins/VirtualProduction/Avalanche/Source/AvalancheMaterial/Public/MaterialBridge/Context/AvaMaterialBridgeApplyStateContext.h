// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AvaDataView.h"

#define UE_API AVALANCHEMATERIAL_API

namespace UE::Ava
{
	class FMaterialBridgeRegistry;
	struct FMaterialBridgeApplyStateContext;
}

namespace UE::Ava
{

/** Additional options when applying state to a material container  */
struct FMaterialBridgeApplyStateOptions
{
	UE_API FMaterialBridgeApplyStateOptions();

	/** The registry used to get material bridges. Defaults to the global registry. */
	TNotNull<const FMaterialBridgeRegistry*> MaterialBridgeRegistry;
};

/** Short-lived context information when applying state to a material container */
struct FMaterialBridgeApplyStateContext
{
	FMaterialBridgeApplyStateContext() = default;

	explicit UE_API FMaterialBridgeApplyStateContext(UObject* InMaterialContainer);
	explicit UE_API FMaterialBridgeApplyStateContext(UObject* InMaterialContainer, TNotNull<const FMaterialBridgeApplyStateContext*> InParentContext);

	/** Gets the first material container that is a UObject, or null if the data is not nested inside a UObject */
	UE_API UObject* GetMaterialContainerObject() const;

	/** The object/struct containing the material */
	FDataView MaterialContainer;

	/** Parent context. Non-null if in a nested call. Should always be valid checked */
	const FMaterialBridgeApplyStateContext* ParentContext = nullptr;

private:
	friend struct FMaterialBridgeApplyStateChangeScope;
};

} // UE::Ava

#undef UE_API
