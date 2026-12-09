// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h" // RowHandle
#include "Elements/Framework/TypedElementData.h" // UE_DECLARE_TYPED_ELEMENT_DATA_RTTI
#include "Elements/Framework/TypedElementHandle.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define UE_API ENTITY_API

namespace verse 
{ 
	class entity;
	class component;
}

/**
 * Typed element v1 support for scene graph entities. Long term, we would like to move away from using that typed
 * element system, but for now it lets us insert custom code to handle entities through typed element interfaces.
 */
namespace UE::EntityTypedElementSupport
{
// The below functions largely work at runtime, and they need to be in a runtime module so that cleanup can happen
// inside Entity. However we shouldn't need to use TEv1 at runtime, so the WITH_EDITOR block is here to catch
// any accidental uses.
#if WITH_EDITOR

	// Payload data held in the typed element handles.
	struct FEntityElementData
	{
		UE_DECLARE_TYPED_ELEMENT_DATA_RTTI(FEntityElementData, UE_API);

		TWeakObjectPtr<verse::entity> Entity = nullptr;
	};

	struct FEntityComponentElementData
	{
		UE_DECLARE_TYPED_ELEMENT_DATA_RTTI(FEntityComponentElementData, UE_API);

		TWeakObjectPtr<verse::component> Component = nullptr;
	};

	// Payload for a removed-item ghost row. The row has no live UObject, so the handle carries the TEDS row itself.
	struct FRemovedRowElementData
	{
		UE_DECLARE_TYPED_ELEMENT_DATA_RTTI(FRemovedRowElementData, UE_API);

		UE::Editor::DataStorage::RowHandle Row = UE::Editor::DataStorage::InvalidRowHandle;
	};

	ENTITY_API void CleanUpTypedElementStore();

	/**
	 * Gets a typed element handle for the entity from a global store.
	 */ 
	ENTITY_API FTypedElementHandle AcquireTypedElementHandle(const verse::entity* Entity, const bool bAllowCreate);

	/**
	 * Gets a typed element handle for the component from a global store.
	 */
	ENTITY_API FTypedElementHandle AcquireTypedElementHandle(const verse::component* Component, const bool bAllowCreate);

	/**
	 * Cleans up TEv1 handle for an entity, if one exists. This should be called in the entity BeginDestroy, 
	 * and any places where the handle is stored should throw away the handle before the next frame, else the TEv1
	 * reference counting will justifiably complain.
	 */
	ENTITY_API void DestroyTypedElementHandleForEntity(const verse::entity* Entity);

	ENTITY_API FTypedElementHandle CreateTypedElementHandle(const verse::component* Component);

	ENTITY_API void DestroyTypedElementHandleForComponent(const verse::component* Component);

	/**
	 * Helper method to determines whether the TEv1 handle refers to an entity, and GetEntity() would be safe to call on it.
	 */
	inline bool IsEntityHandle(const FTypedElementHandle& InElementSelectionHandle)
	{
		return InElementSelectionHandle.IsDataOfType<FEntityElementData>();
	}

	/**
	 * Gets the entity from a TEv1 handle (by unpacking the weak pointer to the entity). 
	 * 
	 * Assumes that IsEntityHandle() would return true, i.e. this is a handle used for entity tracking. This is a fair assumption
	 * inside a TEv1 interface implementation since those branch on type, but outside of an interface implementation, you should 
	 * first check IsEntityHandle().
	 */ 
	ENTITY_API verse::entity* GetEntity(const FTypedElementHandle& InElementSelectionHandle);
	ENTITY_API verse::component* GetComponent(const FTypedElementHandle& InElementHandle);

	/**
	 * Gets a typed element handle for a removed-item ghost row from a global store. Pass bAllowCreate to register the
	 * owner if absent.
	 */
	ENTITY_API FTypedElementHandle AcquireRemovedRowTypedElementHandle(UE::Editor::DataStorage::RowHandle Row, const bool bAllowCreate);

	/**
	 * Cleans up the TEv1 handle for a removed-item ghost row, if one exists. Must be called when the row is removed, else
	 * the owner store leaks and a later row reusing the handle value would resolve to the stale element.
	 */
	ENTITY_API void DestroyRemovedRowTypedElementHandle(UE::Editor::DataStorage::RowHandle Row);

	/**
	 * Gets the row from a removed-item ghost row handle. Returns InvalidRowHandle if FRemovedRowElementData is not found.
	 */
	ENTITY_API UE::Editor::DataStorage::RowHandle GetRemovedRow(const FTypedElementHandle& InElementHandle);

	// Name associated with the element, which can be used to register interfaces
	const FName NAME_Entity(TEXT("EntityTypedElementName"));
	const FName NAME_Component(TEXT("EntityComponentTypedElementName"));

	const FName NAME_EntityProxyActor(TEXT("EntityProxyActorTypedElementName"));

	// Element-type name the removed-item ghost rows register their TEv1 interfaces against
	const FName NAME_RemovedRow(TEXT("RemovedRowTypedElementName"));

	/**
	 * This is a (hopefully temporarily) helper that, depening on whether AEntityProxyActor proxies are
	 *  used, will either give a handle to that proxy, or a handle to the entity itself. I.e. it will
	 *  give a handle to AEntityProxyActor if UE::SceneGraph::AreEntityProxyActorsEnabled() is true,
	 *  and is equivalent to AcquireTypedElementHandle when it is false.
	 * A stand-in bridge/hack actor for a component can store its associated entity, and use this
	 *  function when clicked to give the appropriate selection handle for that entity in its
	 *  IForwardsSelectionToTypedElement::GetSelectionElement implementation.
	 */
	ENTITY_API FTypedElementHandle GetEntitySelectionElement(const verse::entity* SelectionEntity);

	namespace Private
	{
		/**
		 * This is necessary to allow GetEntitySelectionElement to be in this module without depending
		 *  on the module that holds AEntityProxyActor.
		 */
		ENTITY_API void RegisterEntitySelectionElementGetter(TFunction<FTypedElementHandle(const verse::entity*)> SelectionElementGetter);
		
		ENTITY_API void ReplaceEntityElementHandles(const TMap<UObject*, UObject*>& ReplacementObjects);
	}
#endif // WITH_EDITOR
}

#undef UE_API
