// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AvaMaterialBridgeVisitContext.h"
#include "Containers/ContainersFwd.h"
#include "StructUtils/StructUtilsTypes.h"
#include "UObject/ObjectPtr.h"

#define UE_API AVALANCHEMATERIAL_API

class UMaterialInterface;

namespace UE::Ava
{
	class FMaterialBridgeRegistry;

} // UE::Ava

namespace UE::Ava
{

/** Indicates how iteration should be handled */
enum class EVisitFlow : uint8
{
	/** Continue iteration */
	Continue,
	/** Break iteration */
	Break,
};

/**
 * Base class that allows interacting with materials from any type of data view (Actors, ActorComponents, etc).
 */
class FMaterialBridge
{
public:
	virtual ~FMaterialBridge() = default;

	/** Initializes the bridge for use */
	void Initialize();

	/** Retrieves the type that this bridge supports */
	UE_API const UStruct* GetBridgedType() const;

	struct FVisitOptions
	{
		UE_API FVisitOptions();
		/** The registry to use to visit any materials of sub objects. Defaults to the global registry. */
		TNotNull<const FMaterialBridgeRegistry*> MaterialBridgeRegistry;
		/** Callback when a container is not yet complete and cannot access its materials. Only called when bTryWaitOnContainerCompletion is false. */
		TDelegate<EVisitFlow(const FMaterialBridgeVisitContext&)> OnContainerPendingCompletion;
		/** Whether to try to wait for container completion to access its materials */
		bool bTryWaitOnContainerCompletion = true;
		/** Whether to include debug materials */
		bool bVisitDebugMaterials = false;
	};
	/**
	 * Visits all the used materials in the given context.
	 * @param InContext the current context to find materials from.
	 * @param InFunc function to call for each material found.
	 * @param InOptions visit options. see FVisitOptions
	 * @return the iteration result of VisitMaterials.
	 */
	UE_API EVisitFlow VisitMaterials(const FMaterialBridgeVisitContext& InContext, TFunctionRef<EVisitFlow(const FMaterialBridgeVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions = {}) const;

protected:
	/** Retrieves the type that this bridge supports. Only called once in Initialize() */
	virtual const UStruct* OnGetBridgedType() const = 0;

	/** Get all the used materials in the given context. */
	virtual EVisitFlow OnVisitMaterials(const FMaterialBridgeVisitContext& InContext, TFunctionRef<EVisitFlow(const FMaterialBridgeVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions) const = 0;

private:
	/** The type that this Material Bridge works on */
	TObjectPtr<const UStruct> BridgedType;
};

} // UE::Ava

#undef UE_API
