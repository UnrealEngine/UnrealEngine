// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AvaDataView.h"
#include "AvaEnums.h"

#define UE_API AVALANCHEMATERIAL_API

namespace UE::Ava
{
	class FMaterialBridgeRegistry;
	class FMaterialBridgeReadSlotContext;

} // UE::Ava

namespace UE::Ava
{

/** Options to how read access should take place */
struct FMaterialBridgeReadSlotOptions
{
	UE_API FMaterialBridgeReadSlotOptions();

	/** The registry to use to visit any materials of sub objects. Defaults to the global registry. */
	TNotNull<const FMaterialBridgeRegistry*> MaterialBridgeRegistry;

	/** Callback when a container is not yet complete and cannot access its materials. Only called when bTryWaitOnContainerCompletion is false. */
	TDelegate<EControlFlow(const FMaterialBridgeReadSlotContext&)> OnContainerPendingCompletion;

	/** Whether to try to wait for container completion to access its materials */
	bool bTryWaitOnContainerCompletion = true;
};

/** Short-lived context information when accessing a material slot for read  */
class FMaterialBridgeReadSlotContext
{
public:
	FMaterialBridgeReadSlotContext() = default;

	explicit UE_API FMaterialBridgeReadSlotContext(const UObject* InContainer);
	explicit UE_API FMaterialBridgeReadSlotContext(const UObject* InContainer, TNotNull<const FMaterialBridgeReadSlotContext*> InParentContext);

	/** Container of the visited material */
	FConstDataView MaterialContainer;

	/** Parent of this context for additional information (e.g. container of the container) */
	const FMaterialBridgeReadSlotContext* ParentContext = nullptr;
};

} // UE::Ava

#undef UE_API
