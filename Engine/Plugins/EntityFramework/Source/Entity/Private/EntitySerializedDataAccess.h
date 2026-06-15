// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Iteration.h"
#include "UObject/Object.h"
#include "Entity.h"

#if WITH_EDITOR
#include "UObject/PropertyBagRepository.h"
#endif

namespace UE::EntitySerializedDataAccess::Private
{
	template<typename T>
	FORCEINLINE T* CastAndValidate(UObject* ObjectPtr, bool bSkipValidCheck)
	{
		// This matches the old behavior where no validation of class or garbage flags happens with checks disabled
		// This could be changed to be more consistent after fixing reinstancing issues
#if DO_CHECK
		if (!bSkipValidCheck)
		{
			checkf(ObjectPtr != nullptr, TEXT("Failed to cast nullptr"));
			checkf(IsValid(ObjectPtr), TEXT("Failed to cast garbage object %s"), *GetFullNameSafe(ObjectPtr));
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
 *
 * Additionally, since it's possible for the serialized data to contain "placeholder-typed"
 * object references (e.g. if a non-native type is missing on load), we need to also account
 * for this, since such references cannot be cast to any native base type other than UObject.
 */
struct FEntitySerializedDataAccess
{
	/**
	 * @param Entity Reference to the owning entity.
	 * @return Total count of serialized component object references.
	 *
	 * Note: Inclusive of any NULL and/or untyped entries (e.g. placeholders).
	 */
	inline static int32 GetNumComponents(TNotNull<const verse::entity*> Entity)
	{
		return Entity->Components.Num();
	}

	/**
	 * @param Entity Reference to the owning entity.
	 * @return Total count of serialized owned (sub) entity references.
	 *
	 * Note: Inclusive of any NULL and/or untyped entries (e.g. placeholders).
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

#if WITH_EDITOR

	/**
	 * Remove a component object reference from the serialized components data.
	 * This version is used for placeholders only - We can't use RemoveComponent because placeholder components don't inherit from verse::component
	 * So casting would be unsafe if the implementation of RemoveComponent ever decides it needs to do anything with the component other than remove it from the array
	 *
	 * @param Entity Reference to the owning entity.
	 * @param ComponentToRemove Reference to the component object to be removed.
	 * @param bSkipNullCheck TRUE if NULL entry removal is desirable (e.g. fixup). Otherwise FALSE (default).
	 */
	inline static void RemovePlaceholderComponent(TNotNull<verse::entity*> Entity, UObject* ComponentToRemove, bool bSkipNullCheck = false)
	{
		check(bSkipNullCheck || ComponentToRemove);
		Entity->Components.Remove(ComponentToRemove);
	}

	/**
	 * Remove an entity object reference from the serialized owned entities data.
	 * This version is used for placeholders only - We can't use RemoveOwnedEntity because placeholder entities don't inherit from verse::entity
	 * So casting would be unsafe if the implementation of RemoveOwnedEntity ever decides it needs to do anything with the entity other than remove it from the array
	 *
	 * @param Entity Reference to the owning entity.
	 * @param EntityToRemove Reference to the owned entity object to be removed.
	 * @param bSkipNullCheck TRUE if NULL entry removal is desirable (e.g. fixup). Otherwise FALSE (default).
	 */
	inline static void RemoveOwnedPlaceholderEntity(TNotNull<verse::entity*> Entity, UObject* EntityToRemove, bool bSkipNullCheck = false)
	{
		check(bSkipNullCheck || EntityToRemove);
		Entity->OwnedEntities.Remove(EntityToRemove);
	}

#endif

	/**
	 * Iterate over the serialized list of component object instances.
	 * Note: Does not include any NULL or untyped entries (e.g. placeholders).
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
	 * Note: Does not include any NULL or untyped entries (e.g. placeholders).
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
	 * Note: Does not include any NULL or untyped entries (e.g. placeholders).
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
	 * Note: Does not include any NULL or untyped entries (e.g. placeholders).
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
		const TObjectPtr<UObject>* ComponentPtr = Entity->Components.FindByPredicate([&PredFunction](UObject* ItComponent)
		{
			if (verse::component* Component = Cast<verse::component>(ItComponent))
			{
				return PredFunction(Component);
			}

			return false;
		});

		if (ComponentPtr)
		{
			return CastChecked<verse::component>(*ComponentPtr);
		}

		return nullptr;
	}

	/**
	 * Copy out the current list of serialized component object references.
	 * Note: The output array will not include any untyped entries (e.g. placeholders).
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
	 * Note: The output array will not include any untyped entries (e.g. placeholders).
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

#if WITH_EDITOR
	/**
	 * Iterate over the serialized list of object references whose type is unknown (i.e. placeholders).
	 * Note: Does not include any NULL entries. Includes both entity and component reference containers.
	 * Also includes subobject placeholders (may be nested) for each non-placeholder component, but does
	 * not descend into subobject entities.
	 * The callback includes an inferred base type, determined by the serialized data container context.
	 * Note: Objects cannot be cast to the inferred base type; it's included only for contextual purposes.
	 *
	 * @param Entity Reference to the owning entity.
	 * @param Functor Callback invoked for each serialized reference to an object with a placeholder type.
	 */
	template<typename FunctorType>
	static void ForEachObjectWithPlaceholderType(TNotNull<const verse::entity*> Entity, FunctorType&& Functor)
	{
		for (UObject* ObjectPtr : Entity->Components)
		{
			if (UE::FPropertyBagRepository::IsPropertyBagPlaceholderObject(ObjectPtr))
			{
				Functor(ObjectPtr, verse::component::StaticClass());
			}
			else if (IsValid(ObjectPtr))
			{
				// Visit subobjects of the component and call functor on any placeholders.
				// A subobject entity is treated as an opaque boundary,
				// it will call ForEachObjectWithPlaceholderType during its own entity::Initialize
				auto VisitSubobjects = [&Functor](auto&& Self, UObject* Outer) -> void
				{
					TArray<UObject*> DirectSubobjects;
					GetObjectsWithOuter(Outer, DirectSubobjects, EGetObjectsFlags::None, RF_NoFlags, EInternalObjectFlags::Garbage);

					for (UObject* SubobjectPtr : DirectSubobjects)
					{
						if (UE::FPropertyBagRepository::IsPropertyBagPlaceholderObject(SubobjectPtr))
						{
							Functor(SubobjectPtr, SubobjectPtr->GetClass()->GetSuperClass());
						}
						// Descend only if the subobject is not a placeholder and not an entity.
						else if (!SubobjectPtr->IsA<verse::entity>())
						{
							Self(Self, SubobjectPtr);
						}
					}
				};

				VisitSubobjects(VisitSubobjects, ObjectPtr);
			}
		}

		for (UObject* ObjectPtr : Entity->OwnedEntities)
		{
			if (UE::FPropertyBagRepository::IsPropertyBagPlaceholderObject(ObjectPtr))
			{
				Functor(ObjectPtr, verse::entity::StaticClass());
			}
		}
	}
#endif
};
