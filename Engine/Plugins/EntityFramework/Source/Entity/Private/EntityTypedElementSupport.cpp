// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityTypedElementSupport.h"

#include "Entity.h"
#include "Elements/Framework/EngineElementsLibrary.h"
#include "Elements/Framework/TypedElementHandle.h"
#include "Elements/Framework/TypedElementOwnerStore.h"
#include "Elements/Framework/TypedElementRegistry.h"

#if WITH_EDITOR

UE_DEFINE_TYPED_ELEMENT_DATA_RTTI(UE::EntityTypedElementSupport::FEntityElementData);
UE_DEFINE_TYPED_ELEMENT_DATA_RTTI(UE::EntityTypedElementSupport::FEntityComponentElementData);
UE_DEFINE_TYPED_ELEMENT_DATA_RTTI(UE::EntityTypedElementSupport::FRemovedRowElementData);

namespace EntityTypedElementSupportLocals
{
	using namespace UE::EntityTypedElementSupport;

	// The global store that we'll use
	TTypedElementOwnerStore<FEntityElementData, const verse::entity*> GEntityElementOwnerStore;
	TTypedElementOwnerStore<FEntityComponentElementData, const verse::component*> GEntityComponentElementOwnerStore;
	TTypedElementOwnerStore<FRemovedRowElementData, UE::Editor::DataStorage::RowHandle> GRemovedRowElementOwnerStore;

	TTypedElementOwner<FEntityElementData> CreateEntityElement(const verse::entity* Entity)
	{
		// First we create the element like we do in CreateTypedElement in EngineElementsLibrary.cpp
		UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance();

		TTypedElementOwner<FEntityElementData> TypedElement;
		if (ensureMsgf(Registry, TEXT("Typed element was requested for '%s' before the registry was available! This usually means that NewObject was used instead of CreateDefaultSubobject during CDO construction."), *Entity->GetPathName()))
		{
			ensureMsgf(!Entity->HasAnyFlags(RF_BeginDestroyed), TEXT("Typed element was requested for an object that is being destroyed!"));
			TypedElement = Registry->CreateElement<FEntityElementData>(NAME_Entity);
		}

		// Update the data inside the element (corresponds to UEngineElementsLibrary::CreateActorElement)
		if (TypedElement)
		{
			TypedElement.GetDataChecked().Entity = const_cast<verse::entity*>(Entity);
		}

		// The TEDS registration (corresponding to UEngineElementsLibrary::RegisterActorElement) is done in entities in their Initialize() method,
		// so no need for that here.

		return TypedElement;
	}

	TTypedElementOwner<FEntityComponentElementData> CreateComponentElement(const verse::component* Component)
	{
		// First we create the element like we do in CreateTypedElement in EngineElementsLibrary.cpp
		UTypedElementRegistry* const Registry = UTypedElementRegistry::GetInstance();

		TTypedElementOwner<FEntityComponentElementData> TypedElement;
		if (ensureMsgf(Registry, TEXT("Typed element was requested for '%s' before the registry was available! This usually means that NewObject was used instead of CreateDefaultSubobject during CDO construction."), *Component->GetPathName()))
		{
			ensureMsgf(!Component->HasAnyFlags(RF_BeginDestroyed), TEXT("Typed element was requested for an object that is being destroyed!"));
			TypedElement = Registry->CreateElement<FEntityComponentElementData>(NAME_Component);
		}

		// Update the data inside the element (corresponds to UEngineElementsLibrary::CreateActorElement)
		if (TypedElement)
		{
			TypedElement.GetDataChecked().Component = const_cast<verse::component*>(Component);
		}

		// The TEDS registration (corresponding to UEngineElementsLibrary::RegisterActorElement) is done in entities in their Initialize() method,
		// so no need for that here.

		return TypedElement;
	}

	TTypedElementOwner<FRemovedRowElementData> CreateRemovedRowElement(UE::Editor::DataStorage::RowHandle Row)
	{
		UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance();

		TTypedElementOwner<FRemovedRowElementData> TypedElement;
		if (ensureMsgf(Registry, TEXT("Typed element was requested before the registry was available.")))
		{
			TypedElement = Registry->CreateElement<FRemovedRowElementData>(NAME_RemovedRow);
		}

		if (TypedElement)
		{
			TypedElement.GetDataChecked().Row = Row;
		}

		return TypedElement;
	}

	TFunction<FTypedElementHandle(const verse::entity*)> ProxySelectionElementGetter;
}

void UE::EntityTypedElementSupport::CleanUpTypedElementStore()
{
	UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance();
	auto DestroyElement = [Registry](auto&& Element)
	{
		if (Registry)
		{
			Registry->DestroyElement(Element);
		}
		else
		{
			Element.Private_DestroyNoRef();
		}
	};

	EntityTypedElementSupportLocals::GEntityElementOwnerStore.UnregisterElementOwners([](const TTypedElementOwner<FEntityElementData>& EditorElementDestroyElement)
	{
		return true;
	}, DestroyElement);

	EntityTypedElementSupportLocals::GEntityComponentElementOwnerStore.UnregisterElementOwners([](const TTypedElementOwner<FEntityComponentElementData>& EditorElementDestroyElement)
	{
		return true;
	}, DestroyElement);

	EntityTypedElementSupportLocals::GRemovedRowElementOwnerStore.UnregisterElementOwners([](const TTypedElementOwner<FRemovedRowElementData>& EditorElementDestroyElement)
	{
		return true;
	}, DestroyElement);
}

// Same as AcquireEditorTypedElementHandle in EngineElementsLibrary.cpp
FTypedElementHandle UE::EntityTypedElementSupport::AcquireTypedElementHandle(const verse::entity* Entity, const bool bAllowCreate)
{
	using namespace EntityTypedElementSupportLocals;

	if (!Entity || !GIsEditor)
	{
		return FTypedElementHandle();
	}

	TTypedElementOwnerScopedAccess<FEntityElementData> EditorElement = bAllowCreate
		? GEntityElementOwnerStore.FindOrRegisterElementOwner(Entity, [Entity]() { return CreateEntityElement(Entity); })
		: GEntityElementOwnerStore.FindElementOwner(Entity);
		
	if (EditorElement)
	{
		return EditorElement->AcquireHandle();
	}

	return FTypedElementHandle();
}

FTypedElementHandle UE::EntityTypedElementSupport::AcquireTypedElementHandle(const verse::component* Component, const bool bAllowCreate)
{
	using namespace EntityTypedElementSupportLocals;

	if (!Component || !GIsEditor)
	{
		return FTypedElementHandle();
	}

	const TTypedElementOwnerScopedAccess<FEntityComponentElementData> EditorElement = bAllowCreate
		? GEntityComponentElementOwnerStore.FindOrRegisterElementOwner(Component, [Component]() { return CreateComponentElement(Component); })
		: GEntityComponentElementOwnerStore.FindElementOwner(Component);

	if (EditorElement)
	{
		return EditorElement->AcquireHandle();
	}

	return FTypedElementHandle();
}


void UE::EntityTypedElementSupport::DestroyTypedElementHandleForEntity(const verse::entity* Entity)
{
	using namespace EntityTypedElementSupportLocals;

	// Pull out the entry from our store. Corresponds to UEngineElementsLibrary::DestroyEditorActorElement and DestroyEditorTypedElement
	TTypedElementOwner<FEntityElementData> EditorElement = GEntityElementOwnerStore.UnregisterElementOwner(Entity);
	if (!EditorElement)
	{
		return;
	}

	// NOTE: On shutdown, the engine will purge all UObjects before modules are shutdown
	// This means that the registry is destroyed but the handles still remain.
	// It is still important to destroy the element though so if the Registry is gone,
	// the data is still purged
	UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance();
	if (Registry)
	{
		Registry->DestroyElement(EditorElement);
	}
	else
	{
		EditorElement.Private_DestroyNoRef();
	}
}

FTypedElementHandle UE::EntityTypedElementSupport::CreateTypedElementHandle(const verse::component* Component)
{
	using namespace EntityTypedElementSupportLocals;

	if (!Component || !GIsEditor)
	{
		return FTypedElementHandle();
	}

	// First we create the element like we do in CreateTypedElement in EngineElementsLibrary.cpp
	UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance();
	
	if (ensureMsgf(Registry,
		TEXT("Typed element was requested for '%s' before the registry was available! This usually means that NewObject was used instead of CreateDefaultSubobject during CDO construction."), *Component->GetPathName()))
	{
		ensureMsgf(!Component->HasAnyFlags(RF_BeginDestroyed), TEXT("Typed element was requested for an object that is being destroyed!"));

		TTypedElementOwnerScopedAccess<FEntityComponentElementData> Element = 
			GEntityComponentElementOwnerStore.FindOrRegisterElementOwner(Component,
				[Component, Registry]()
					{
						TTypedElementOwner<FEntityComponentElementData> TypedElement = Registry->CreateElement<FEntityComponentElementData>(NAME_Component);
						if (TypedElement)
						{
							TypedElement.GetDataChecked().Component = const_cast<verse::component*>(Component);
						}
						return TypedElement;
					});

		// Update the data inside the element (corresponds to UEngineElementsLibrary::CreateActorElement)
		if (Element)
		{
			return Element->AcquireHandle();
		}
	}

	return FTypedElementHandle();
}

void UE::EntityTypedElementSupport::DestroyTypedElementHandleForComponent(const verse::component* Component)
{
	using namespace EntityTypedElementSupportLocals;

	// Pull out the entry from our store. Corresponds to UEngineElementsLibrary::DestroyEditorActorElement and DestroyEditorTypedElement
	TTypedElementOwner<FEntityComponentElementData> EditorElement = GEntityComponentElementOwnerStore.UnregisterElementOwner(Component);
	if (!EditorElement)
	{
		return;
	}

	UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance();
	if (Registry)
	{
		Registry->DestroyElement(EditorElement);
	}
	else
	{
		EditorElement.Private_DestroyNoRef();
	}
}

verse::entity* UE::EntityTypedElementSupport::GetEntity(const FTypedElementHandle& InElementHandle)
{
	return InElementHandle.GetDataChecked<UE::EntityTypedElementSupport::FEntityElementData>().Entity.Get();
}

verse::component* UE::EntityTypedElementSupport::GetComponent(const FTypedElementHandle& InElementHandle)
{
	return InElementHandle.GetDataChecked<UE::EntityTypedElementSupport::FEntityComponentElementData>().Component.Get();
}

FTypedElementHandle UE::EntityTypedElementSupport::AcquireRemovedRowTypedElementHandle(UE::Editor::DataStorage::RowHandle Row, const bool bAllowCreate)
{
	using namespace EntityTypedElementSupportLocals;

	if (Row == UE::Editor::DataStorage::InvalidRowHandle || !GIsEditor)
	{
		return FTypedElementHandle();
	}

	TTypedElementOwnerScopedAccess<FRemovedRowElementData> EditorElement = bAllowCreate
		? GRemovedRowElementOwnerStore.FindOrRegisterElementOwner(Row, [Row]() { return CreateRemovedRowElement(Row); })
		: GRemovedRowElementOwnerStore.FindElementOwner(Row);

	if (EditorElement)
	{
		return EditorElement->AcquireHandle();
	}

	return FTypedElementHandle();
}

void UE::EntityTypedElementSupport::DestroyRemovedRowTypedElementHandle(UE::Editor::DataStorage::RowHandle Row)
{
	using namespace EntityTypedElementSupportLocals;

	TTypedElementOwner<FRemovedRowElementData> EditorElement = GRemovedRowElementOwnerStore.UnregisterElementOwner(Row);
	if (!EditorElement)
	{
		return;
	}

	UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance();
	if (Registry)
	{
		Registry->DestroyElement(EditorElement);
	}
	else
	{
		EditorElement.Private_DestroyNoRef();
	}
}

UE::Editor::DataStorage::RowHandle UE::EntityTypedElementSupport::GetRemovedRow(const FTypedElementHandle& InElementHandle)
{
	const FRemovedRowElementData* Data = InElementHandle.GetData<FRemovedRowElementData>(/*bSilent=*/ true);
	return Data ? Data->Row : UE::Editor::DataStorage::InvalidRowHandle;
}

FTypedElementHandle UE::EntityTypedElementSupport::GetEntitySelectionElement(const verse::entity* SelectionEntity)
{
	// The handling for this requires knowledge of proxy actors if they are still used,
	//  so it is registered when setting up the EntityLevel module.
	using namespace EntityTypedElementSupportLocals;
	if (ensure(ProxySelectionElementGetter))
	{
		return ProxySelectionElementGetter(SelectionEntity);
	}

	// Fall back to just giving the handle of this entity
	return AcquireTypedElementHandle(SelectionEntity, /*bAllowCreate*/ true);
}

void UE::EntityTypedElementSupport::Private::RegisterEntitySelectionElementGetter(TFunction<FTypedElementHandle(const verse::entity*)> GetterIn)
{
	EntityTypedElementSupportLocals::ProxySelectionElementGetter = GetterIn;
}

namespace ReplaceEntityElementHandlesImpl
{
	// ============================================================================
	// Type traits for dispatching to the correct element type handler
	// ============================================================================

	// Base template that provides common type aliases inferred from template arguments
	template <typename ObjectType, typename ElementDataType>
	struct TElementTypeTraitsBase
	{
		using ObjectClass = ObjectType;
		using ElementType = ElementDataType;
	};

	// Forward declaration
	template <typename ObjectType, typename ElementDataType>
	struct TElementTypeTraits;

	// Specialization for Entity elements
	template <>
	struct TElementTypeTraits<verse::entity, UE::EntityTypedElementSupport::FEntityElementData>
		: TElementTypeTraitsBase<verse::entity, UE::EntityTypedElementSupport::FEntityElementData>
	{
		static TTypedElementOwnerStore<ElementType, const ObjectClass*>& GetOwnerStore()
		{
			return EntityTypedElementSupportLocals::GEntityElementOwnerStore;
		}

		static void UpdateElement(ObjectClass* InObject, TTypedElementOwner<ElementType>& InOutElement)
		{
			InOutElement.GetDataChecked().Entity = InObject;
		}
	};

	// Specialization for Component elements
	template <>
	struct TElementTypeTraits<verse::component, UE::EntityTypedElementSupport::FEntityComponentElementData>
		: TElementTypeTraitsBase<verse::component, UE::EntityTypedElementSupport::FEntityComponentElementData>
	{
		static TTypedElementOwnerStore<ElementType, const ObjectClass*>& GetOwnerStore()
		{
			return EntityTypedElementSupportLocals::GEntityComponentElementOwnerStore;
		}

		static void UpdateElement(ObjectClass* InObject, TTypedElementOwner<ElementType>& InOutElement)
		{
			InOutElement.GetDataChecked().Component = InObject;
		}
	};

	// ============================================================================
	// Per-type replacement handler
	// ============================================================================

	template <typename ObjectType, typename ElementDataType>
	struct TElementReplacementHandler
	{
		using Traits = TElementTypeTraits<ObjectType, ElementDataType>;
		using ObjectClass = typename Traits::ObjectClass;
		using ElementType = typename Traits::ElementType;

		TArray<FTypedElementHandle>& OutUpdatedElements;

		explicit TElementReplacementHandler(TArray<FTypedElementHandle>& InOutUpdatedElements)
			: OutUpdatedElements(InOutUpdatedElements)
		{
		}

		// Try to handle this replacement pair, returns true if it was applicable
		bool TryHandleReplacement(UObject* OldObjectRaw, UObject* NewObjectRaw)
		{
			ObjectClass* OldObject = Cast<ObjectClass>(OldObjectRaw);
			if (!OldObject)
			{
				return false;
			}

			ObjectClass* NewObject = Cast<ObjectClass>(NewObjectRaw);
			HandleTypedReplacement(OldObject, NewObject);
			return true;
		}

	private:
		static void DestroyElementSafe(UTypedElementRegistry* Registry, TTypedElementOwner<ElementType>& Element)
		{
			if (Registry)
			{
				Registry->DestroyElement(Element);
			}
			else
			{
				Element.Private_DestroyNoRef();
			}
		}

		void HandleTypedReplacement(ObjectClass* OldObject, ObjectClass* NewObject)
		{
			TTypedElementOwnerStore<ElementType, const ObjectClass*>& ElementOwnerStore = Traits::GetOwnerStore();

			TTypedElementOwner<ElementType> OldElement = ElementOwnerStore.UnregisterElementOwner(OldObject);
			if (!OldElement)
			{
				return;
			}

			// NOTE: The registry can be null during shutdown (UObjects destroyed before modules).
			// Use the null-safe DestroyElementSafe helper throughout.
			UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance();

			if (OldElement.Private_GetInternalData()->GetRefCount() > 1)
			{
				if (NewObject)
				{
					// The old element has external references, so we're going to destroy the new element (if any)
					// and re-point the old element to the new object...
					if (TTypedElementOwner<ElementType> NewElement = ElementOwnerStore.UnregisterElementOwner(NewObject))
					{
						if (NewElement.Private_GetInternalData()->GetRefCount() > 1 && Registry)
						{
							// Both elements currently have external references, so try and update anything
							// referencing the new element so that it references the old one instead...
							TTuple<FTypedElementHandle, FTypedElementHandle> ElementRedirect = MakeTuple(
								NewElement.AcquireHandle(),
								OldElement.AcquireHandle()
							);
							Registry->OnElementReplaced().Broadcast(MakeArrayView(&ElementRedirect, 1));
						}

						checkf(NewElement.Private_GetInternalData()->GetRefCount() <= 1,
							TEXT("The old and new element both have external references! Replacing these will require support for redirection at the element level!"));

						DestroyElementSafe(Registry, NewElement);
					}

					// Update the element with the new object - type-specific via traits
					Traits::UpdateElement(NewObject, OldElement);
					OutUpdatedElements.Emplace(OldElement.AcquireHandle());
					ElementOwnerStore.RegisterElementOwner(NewObject, MoveTemp(OldElement));
				}
				else
				{
					// The object has been redirected to null, so try and clear any external references to the old element...
					if (Registry)
					{
						TTuple<FTypedElementHandle, FTypedElementHandle> ElementRedirect = MakeTuple(
							OldElement.AcquireHandle(),
							FTypedElementHandle()
						);
						Registry->OnElementReplaced().Broadcast(MakeArrayView(&ElementRedirect, 1));
					}
					DestroyElementSafe(Registry, OldElement);
				}
			}
			else
			{
				// The old element has no external references, so we can just destroy it...
				DestroyElementSafe(Registry, OldElement);
			}
		}
	};
}

void UE::EntityTypedElementSupport::Private::ReplaceEntityElementHandles(const TMap<UObject*, UObject*>& ReplacementObjects)
{
	TArray<FTypedElementHandle> UpdatedElements;

	// Create handlers for each element type we support
	using namespace ReplaceEntityElementHandlesImpl;
	TElementReplacementHandler<verse::entity, FEntityElementData> EntityHandler(UpdatedElements);
	TElementReplacementHandler<verse::component, FEntityComponentElementData> ComponentHandler(UpdatedElements);

	// Single iteration through all replacement objects - dispatch to the correct handler
	for (const TTuple<UObject*, UObject*>& ReplacementElement : ReplacementObjects)
	{
		UObject* OldObject = ReplacementElement.Key;
		UObject* NewObject = ReplacementElement.Value;

		// Try each handler - only one will match per object
		if (EntityHandler.TryHandleReplacement(OldObject, NewObject))
		{
			// Handled as entity
		}
		else if (ComponentHandler.TryHandleReplacement(OldObject, NewObject))
		{
			// Handled as component
		}
	}

	if (UpdatedElements.Num() > 0)
	{
		if (UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance())
		{
			Registry->OnElementUpdated().Broadcast(UpdatedElements);
		}
	}
}

#endif // WITH_EDITOR

