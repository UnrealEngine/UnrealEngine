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

	struct FGetUsedMaterialOptions
	{
		/** Declare default ctor explicitly due to https://gcc.gnu.org/bugzilla/show_bug.cgi?id=88165 */
		FGetUsedMaterialOptions() {};
		/** Whether to include materials from attachments (e.g. whether to include from attached actors when the object is an actor) */
		bool bIncludeAttachedMaterials = false;
		/** Whether to include debug materials */
		bool bIncludeDebugMaterials = false;
	};
	/**
	 * Iterates all the used materials in the given data view.
	 * @param InDataView the data view to find materials from.
	 * @param InFunc function to call for each material found.
	 * @param InOptions additional options to get materials.
	 */
	UE_API void ForEachUsedMaterial(FConstDataView InDataView, TFunctionRef<void(UMaterialInterface*)> InFunc, const FGetUsedMaterialOptions& InOptions = {}) const;

protected:
	/** Retrieves the type that this bridge supports. Only called once in Initialize() */
	virtual const UStruct* OnGetBridgedType() const = 0;

	/** Get all the used materials in the given data view. */
	virtual void OnForEachUsedMaterial(FConstDataView InDataView, TFunctionRef<void(UMaterialInterface*)> InFunc, const FGetUsedMaterialOptions& InOptions) const = 0;

private:
	/** The type that this Material Bridge works on */
	TObjectPtr<const UStruct> BridgedType;
};

} // UE::Ava

#undef UE_API
