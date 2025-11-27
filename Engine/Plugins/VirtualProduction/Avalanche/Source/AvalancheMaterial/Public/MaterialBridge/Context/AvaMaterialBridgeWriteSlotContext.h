// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AvaEnums.h"
#include "AvaDataView.h"

#define UE_API AVALANCHEMATERIAL_API

namespace UE::Ava
{
	class FMaterialBridgeRegistry;
	class FMaterialBridgeWriteSlotContext;

} // UE::Ava

namespace UE::Ava
{

/** Options used when accessing a slot for write */
struct FMaterialBridgeWriteSlotOptions
{
	UE_API FMaterialBridgeWriteSlotOptions();

	/** The registry to use to visit any materials of sub objects. Defaults to the global registry. */
	TNotNull<const FMaterialBridgeRegistry*> MaterialBridgeRegistry;

	/** Delegate called when a container is not yet complete and cannot access its materials. Only called when bTrySkipWaitOnContainerCompletion is true. */
	TDelegate<EControlFlow(const FMaterialBridgeWriteSlotContext&)> OnContainerPendingCompletion;

	/**
	 * Whether to try to skip wait for container completion to access its materials.
	 * 'Try' because there is no guarantee that all material containers have an API that determines whether accessing a material will cause a wait.
	 */
	bool bTrySkipWaitOnContainerCompletion = false;
};

/** Short-lived context information when accessing a material slot for write  */
class FMaterialBridgeWriteSlotContext
{
public:
	FMaterialBridgeWriteSlotContext() = default;

	explicit UE_API FMaterialBridgeWriteSlotContext(FDataView InMaterialContainer);
	explicit UE_API FMaterialBridgeWriteSlotContext(UObject* InMaterialContainer);
	explicit UE_API FMaterialBridgeWriteSlotContext(UObject* InMaterialContainer, TNotNull<const FMaterialBridgeWriteSlotContext*> InParentContext);

	/** Gets the first UObject container in the context chain */
	UE_API UObject* GetMaterialContainerObject() const;

	/** Container of the accessed material slot */
	FDataView MaterialContainer;

	/** Parent context. Non-null if in a nested call. Should always be valid checked */
	const FMaterialBridgeWriteSlotContext* ParentContext = nullptr;

private:
	/** Keeps track of whether pre change has been called for this context */
	mutable bool bPreChangeCalled = false;
};

} // UE::Ava

#undef UE_API
