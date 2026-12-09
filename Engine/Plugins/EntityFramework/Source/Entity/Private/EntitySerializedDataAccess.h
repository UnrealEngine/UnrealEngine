// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Iteration.h"
#include "UObject/Object.h"
#include "Entity.h"

namespace UE::EntitySerializedDataAccess::Private
{
	template<typename T>
	FORCEINLINE T* CastAndValidate(UObject* ObjectPtr, bool bSkipValidCheck)
	{
		// This matches the old behavior where no validation of class happens with checks disabled
		// This could be changed to be more consistent after fixing reinstancing issues
#if DO_CHECK
		if (!bSkipValidCheck)
		{
			checkf(ObjectPtr != nullptr, TEXT("Failed to cast nullptr"));
			// This explicitly lets through RF_MirroredGarbage components as they are considered valid for Verse access
			return CastChecked<T>(ObjectPtr); // This prints the full name if the class is wrong
		}
#endif
		return static_cast<T*>(ObjectPtr);
	}

	template<typename T, typename FunctorType>
	void ForEachSerializedObject(const TArray<TObjectPtr<UObject>>& SerializedObjects, FunctorType&& Functor, bool bSkipValidCheck)
	{
		for (UObject* ObjectPtr : SerializedObjects)
		{
			T* Object = CastAndValidate<T>(ObjectPtr, bSkipValidCheck);
			if (Functor(Object) == EIteration::Break)
			{
				break;
			}
		}
	}

	template<typename T, typename PredFunctionType>
	void RemoveSerializedObjectByPredicate(TArray<TObjectPtr<UObject>>& SerializedObjects, PredFunctionType&& PredFunction, bool bSkipValidCheck)
	{
		for (auto It = SerializedObjects.CreateIterator(); It; ++It)
		{
			T* Object = CastAndValidate<T>(*It, bSkipValidCheck);
			if (PredFunction(Object))
			{
				It.RemoveCurrent();
			}
		}
	}

}

/**
 * Internal utility API that provides an abstraction layer for an entity's serialized data.
 *
 * Currently, Verse types are not compatible with UHT, and therefore we cannot reflect those
 * types directly. As a result, references are serialized as UObject types. This means that
 * we need to cast those references to the appropriate type before exposing them through the
 * native entity API. This interface allows us to avoid the need to cast serialized object
 * reference values to the appropriate type(s) within the internal entity API implementation.
 */
struct FEntitySerializedDataAccess
{
	/**
	 * @param Entity Reference to the owning entity.
	 * @return Total count of serialized component object references.
	 *
	 * Note: Inclusive of any NULL and/or untyped entries.
	 */
	inline static int32 GetNumComponents(TNotNull<const verse::entity*> Entity)
	{
		return Entity->Components.Num();
	}

	/**
	 * @param Entity Reference to the owning entity.
	 * @return Total count of serialized owned (sub) entity references.
	 *
	 * Note: Inclusive of any NULL and/or untyped entries.
	 */
	inline static int32 GetNumOwnedEntities(TNotNull<const verse::entity*> Entity)
	{
		return Entity->OwnedEntities.Num();
	}

	/**
	 * @param Entity Reference to the owning entity.
	 * @param Component Reference to a component object (can be NULL).
	 * @return TRUE if the reference is found in the serialized components data.
	 */
	inline static bool ContainsComponent(TNotNull<const verse::entity*> Entity, const verse::component* Component)
	{
		return Entity->Components.Contains(Component);
	}

	/**
	 * @param Entity Reference to the owning entity.
	 * @param OwnedEntity Entity Reference to another entity object (can be NULL).
	 * @return TRUE if the reference is found in the serialized owned entities data.
	 */
	inline static bool ContainsOwnedEntity(TNotNull<const verse::entity*> Entity, const verse::entity* OwnedEntity)
	{
		return Entity->OwnedEntities.Contains(OwnedEntity);
	}

	/**
	 * Add the given component object reference to the serialized components data.
	 *
	 * @param Entity Reference to the owning entity.
	 * @param Component Reference to a component object. NULL references are not allowed.
	 */
	inline static void AddComponent(TNotNull<verse::entity*> Entity, TNotNull<verse::component*> Component)
	{
		Entity->Components.Emplace(Component);
	}

	/**
	 * Add the given entity object reference to the serialized owned entities data.
	 *
	 * @param Entity Reference to the owning entity.
	 * @param OwnedEntity Reference to an entity object.
	 */
	inline static void AddOwnedEntity(TNotNull<verse::entity*> Entity, TNotNull<verse::entity*> OwnedEntity)
	{
		Entity->OwnedEntities.Emplace(OwnedEntity);
	}

	/**
	 * Clean the serialized owned components data for null entries, can happen when serializing transient components.
	 *
	 * @param Entity Reference to the owning entity.
	 */
	FORCEINLINE static void CleanOwnedComponents(TNotNull<verse::entity*> Entity)
	{
		UClass* ComponentClass = verse::component::StaticClass();
		Entity->Components.RemoveAll([ComponentClass](const TObjectPtr<UObject>& Component)
		{ 
			// Clear out null and misclassed objects, UObject serialization doesn't validate the class
			return (Component == nullptr || !Component->IsA(ComponentClass));
		});
	}

	/**
	 * Clean the serialized owned entities data for null entries, can happen when duplicating an entity for streaming.
	 *
	 * @param Entity Reference to the owning entity.
	 */
	FORCEINLINE static void CleanOwnedEntities(TNotNull<verse::entity*> Entity)
	{
		UClass* EntityClass = verse::entity::StaticClass();
		Entity->OwnedEntities.RemoveAll([EntityClass](const TObjectPtr<UObject>& Entity)
		{ 
			// Clear out null and misclassed objects, UObject serialization doesn't validate the class
			return (Entity == nullptr || !Entity->IsA(EntityClass));
		});
	}

	/**
	 * Remove a component object reference from the serialized components data.
	 *
	 * @param Entity Reference to the owning entity.
	 * @param ComponentToRemove Reference to the component object to be removed.
	 * @param bSkipNullCheck TRUE if NULL entry removal is desirable (e.g. fixup). Otherwise FALSE (default).
	 */
	inline static void RemoveComponent(TNotNull<verse::entity*> Entity, verse::component* ComponentToRemove, bool bSkipNullCheck = false)
	{
		check(bSkipNullCheck || ComponentToRemove);
		Entity->Components.Remove(ComponentToRemove);
	}

	/**
	 * Remove an entity object reference from the serialized owned entities data.
	 *
	 * @param Entity Reference to the owning entity.
	 * @param EntityToRemove Reference to the owned entity object to be removed.
	 * @param bSkipNullCheck TRUE if NULL entry removal is desirable (e.g. fixup). Otherwise FALSE (default).
	 */
	inline static void RemoveOwnedEntity(TNotNull<verse::entity*> Entity, verse::entity* EntityToRemove, bool bSkipNullCheck = false)
	{
		check(bSkipNullCheck || EntityToRemove);
		Entity->OwnedEntities.Remove(EntityToRemove);
	}

	/**
	 * Iterate over the serialized list of component object instances.
	 *
	 * @param Entity Reference to the owning entity.
	 * @param Functor - Callback invoked for each component instance.
	 * @param bSkipValidCheck - If TRUE, instances that are not valid (e.g. NULL/garbage) will be included. This may be desirable in some cases (e.g. fixup).
	 */
	template<typename FunctorType>
	static void ForEachComponent(TNotNull<const verse::entity*> Entity, FunctorType&& Functor, bool bSkipValidCheck = false)
	{
		UE::EntitySerializedDataAccess::Private::ForEachSerializedObject<verse::component>(Entity->Components, std::forward<FunctorType>(Functor), bSkipValidCheck);
	}

	/**
	 * Iterate over the serialized list of owned entity object instances.
	 *
	 * @param Entity Reference to the owning entity.
	 * @param Functor - Callback invoked for each owned entity instance.
	 * @param bSkipValidCheck - If TRUE, instances that are not valid (e.g. NULL/garbage) will be included. This may be desirable in some cases (e.g. fixup).
	 */
	template<typename FunctorType>
	static void ForEachOwnedEntity(TNotNull<const verse::entity*> Entity, FunctorType&& Functor, bool bSkipValidCheck = false)
	{
		UE::EntitySerializedDataAccess::Private::ForEachSerializedObject<verse::entity>(Entity->OwnedEntities, std::forward<FunctorType>(Functor), bSkipValidCheck);
	}

	/**
	 * Remove components where the predication returns true when iteration over serialized list of owned entity object instances.
	 *
	 * @param Entity Reference to the owning entity.
	 * @param PredFunction - Callback invoked for each component instance to know if it should be removed
	 * @param bSkipValidCheck - If TRUE, instances that are not valid (e.g. NULL/garbage) will be included. This may be desirable in some cases (e.g. fixup).
	 */
	template<typename PredFunctionType>
	static void RemoveComponentByPredicate(TNotNull<verse::entity*> Entity, PredFunctionType&& PredFunction, bool bSkipValidCheck = false)
	{
		UE::EntitySerializedDataAccess::Private::RemoveSerializedObjectByPredicate<verse::component>(Entity->Components, std::forward<PredFunctionType>(PredFunction), bSkipValidCheck);
	}

	/**
	 * Remove entities where the predication returns true when iteration over serialized list of owned entity object instances.
	 *
	 * @param Entity Reference to the owning entity.
	 * @param PredFunction - Callback invoked for each owned entity instance to know if it should be removed
	 * @param bSkipValidCheck - If TRUE, instances that are not valid (e.g. NULL/garbage) will be included. This may be desirable in some cases (e.g. fixup).
	 */
	template<typename PredFunctionType>
	static void RemoveOwnedEntityByPredicate(TNotNull<verse::entity*> Entity, PredFunctionType&& PredFunction, bool bSkipValidCheck = false)
	{
		UE::EntitySerializedDataAccess::Private::RemoveSerializedObjectByPredicate<verse::entity>(Entity->OwnedEntities, std::forward<PredFunctionType>(PredFunction), bSkipValidCheck);
	}

	/**
	 * Find a serialized component object reference that matches a given predicate.
	 *
	 * @param Entity Reference to the owning entity.
	 * @param PredFunction Callable reference to the predicate function.
	 * @return NULL if no matching component object reference was found in the data.
	 */
	template<typename PredFunctionType>
	static verse::component* FindComponentByPredicate(TNotNull<const verse::entity*> Entity, PredFunctionType&& PredFunction)
	{
		for (const TObjectPtr<UObject>& ComponentPtr : Entity->Components)
		{
			if (verse::component* Component = Cast<verse::component>(ComponentPtr.Get()))
			{
				if (PredFunction(Component))
				{
					return Component;
				}
			}
		}
		return nullptr;
	}

	/**
	 * Find a serialized component object reference that has a matching class, faster because it avoids redundant class lookups
	 *
 	 * @param Entity Reference to the owning entity.
	 * @param ComponentClass Class that must be a child of component.
	 * @param InOutIndexHint Optional. The slot the component was last found in: tried first, and updated when the component is found elsewhere.
	 * @return NULL if no matching component object reference was found in the data.
	 */
	static verse::component* FindComponentByClass(TNotNull<const verse::entity*> Entity, const UClass* ComponentClass, uint8* InOutIndexHint = nullptr)
	{
		check(ComponentClass && ComponentClass->IsChildOf(verse::component::StaticClass()));

		const TArray<TObjectPtr<UObject>>& Components = Entity->Components;
		if (InOutIndexHint != nullptr && Components.IsValidIndex(*InOutIndexHint))
		{
			UObject* HintedObject = Components[*InOutIndexHint].Get();
			if (HintedObject != nullptr && HintedObject->IsA(ComponentClass))
			{
				return static_cast<verse::component*>(HintedObject);
			}
		}

		for (int32 Index = 0; Index < Components.Num(); ++Index)
		{
			UObject* ObjectPtr = Components[Index].Get();
			if (ObjectPtr != nullptr && ObjectPtr->IsA(ComponentClass))
			{
				if (InOutIndexHint != nullptr)
				{
					*InOutIndexHint = static_cast<uint8>(FMath::Min(Index, static_cast<int32>(MAX_uint8)));
				}
				return static_cast<verse::component*>(ObjectPtr);
			}
		}
		return nullptr;
	}

	/**
	 * Copy out the current list of serialized component object references.
	 *
	 * @param Entity Reference to the owning entity.
	 * @param OutArray - An array that will receive the current list. It will be reset and preallocated before copying.
	 * @param bSkipValidCheck - If TRUE, instances that are not valid (e.g. NULL/garbage) will be included. This may be desirable in some cases (e.g. fixup).
	 */
	static void CopyComponentsToArray(TNotNull<const verse::entity*> Entity, TArray<TObjectPtr<verse::component>>& OutArray, bool bSkipValidCheck = false)
	{
		OutArray.Reset(Entity->Components.Num());
		ForEachComponent(Entity, [&OutArray](verse::component* Component)
		{
			OutArray.Emplace(Component);
			return EIteration::Continue;
		}
		, bSkipValidCheck);
	}

	/**
	 * Copy out the current list of serialized owned entity object references.
	 *
	 * @param Entity Reference to the owning entity.
	 * @param OutArray - An array that will receive the current list. It will be reset and preallocated before copying.
	 * @param bSkipValidCheck - If TRUE, instances that are not valid (e.g. NULL/garbage) will be included. This may be desirable in some cases (e.g. fixup).
	 */
	static void CopyOwnedEntitiesToArray(TNotNull<const verse::entity*> Entity, TArray<TObjectPtr<verse::entity>>& OutArray, bool bSkipValidCheck = false)
	{
		OutArray.Reset(Entity->OwnedEntities.Num());
		ForEachOwnedEntity(Entity, [&OutArray](verse::entity* OwnedEntity)
		{
			OutArray.Emplace(OwnedEntity);
			return EIteration::Continue;
		}
		, bSkipValidCheck);
	}
};
