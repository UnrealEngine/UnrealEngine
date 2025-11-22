// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AvaDataView.h"

#define UE_API AVALANCHEMATERIAL_API

namespace UE::Ava
{
	class FMaterialBridgeRegistry;

} // UE::Ava

namespace UE::Ava
{

/** Indicates how iteration should be handled */
enum class EMaterialBridgeVisitFlow : uint8
{
	/** Continue iteration */
	Continue,
	/** Break iteration */
	Break,
};

/** Short-lived context information of a visited material */
class FMaterialBridgeVisitContext
{
public:
	FMaterialBridgeVisitContext() = default;

	explicit UE_API FMaterialBridgeVisitContext(UObject* InContainer);
	explicit UE_API FMaterialBridgeVisitContext(UObject* InContainer, TNotNull<const FMaterialBridgeVisitContext*> InParentContext);

	/** Container of the visited material */
	FDataView Container;

	/** Parent of this context for additional information (e.g. container of the container) */
	const FMaterialBridgeVisitContext* ParentContext = nullptr;
};

/** Options to how visit should take place */
struct FMaterialBridgeVisitOptions
{
	UE_API FMaterialBridgeVisitOptions();

	/** The registry to use to visit any materials of sub objects. Defaults to the global registry. */
	TNotNull<const FMaterialBridgeRegistry*> MaterialBridgeRegistry;

	/** Callback when a container is not yet complete and cannot access its materials. Only called when bTryWaitOnContainerCompletion is false. */
	TDelegate<EMaterialBridgeVisitFlow(const FMaterialBridgeVisitContext&)> OnContainerPendingCompletion;

	/** Whether to try to wait for container completion to access its materials */
	bool bTryWaitOnContainerCompletion = true;

	/** Whether to include debug materials */
	bool bVisitDebugMaterials = false;
};

} // UE::Ava

#undef UE_API
