// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AvaDataView.h"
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

	struct FVisitedContext
	{
		/** Owner of the visited material */
		FConstDataView Owner;
		/** The visited material */
		TObjectPtr<UMaterialInterface> Material;
	};
	struct FVisitOptions
	{
		UE_API FVisitOptions();
		/** The registry to use to visit any materials of sub objects. Defaults to the global registry. */
		TNotNull<const FMaterialBridgeRegistry*> MaterialBridgeRegistry;
		/** Callback when an owner is not yet complete and access its materials. Only called when bWaitOnOwnerCompletion is false. */
		TDelegate<void(const FVisitedContext&)> OnOwnerPendingCompletion;
		/** Whether to try to wait for owner completion to access its materials */
		bool bTryWaitOnOwnerCompletion = true;
		/** Whether to include debug materials */
		bool bVisitDebugMaterials = false;
	};
	/**
	 * Visits all the used materials in the given data view.
	 * @param InDataView the data view to find materials from.
	 * @param InFunc function to call for each material found.
	 * @param InOptions additional visit options.
	 */
	UE_API void VisitMaterials(FConstDataView InDataView, TFunctionRef<void(const FVisitedContext&)> InFunc, const FVisitOptions& InOptions = {}) const;

protected:
	/** Retrieves the type that this bridge supports. Only called once in Initialize() */
	virtual const UStruct* OnGetBridgedType() const = 0;

	/** Get all the used materials in the given data view. */
	virtual void OnVisitMaterials(FConstDataView InDataView, TFunctionRef<void(const FVisitedContext&)> InFunc, const FVisitOptions& InOptions) const = 0;

private:
	/** The type that this Material Bridge works on */
	TObjectPtr<const UStruct> BridgedType;
};

} // UE::Ava

#undef UE_API
