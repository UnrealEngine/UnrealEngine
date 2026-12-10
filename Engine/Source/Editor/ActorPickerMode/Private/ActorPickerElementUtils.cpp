// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ActorPickerElementUtils.h"

#include "Components/ActorComponent.h"
#include "EditorModeManager.h"
#include "EditorWidgetsModule.h"
#include "Elements/Framework/TypedElementHandle.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Elements/Interfaces/TypedElementDetailsInterface.h"
#include "Elements/Interfaces/TypedElementObjectInterface.h"
#include "Elements/Interfaces/TypedElementSelectionInterface.h"
#include "Elements/SMInstance/SMInstanceElementData.h"
#include "GameFramework/Actor.h"
#include "Internationalization/Text.h"
#include "Modules/ModuleManager.h"
#include "ObjectNameEditSinkRegistry.h"
#include "Templates/UniquePtr.h"

#define LOCTEXT_NAMESPACE "PropertyPicker"

namespace UE::ActorPicker
{
/** The object an element stands for, or nullptr. */
static UObject* GetElementObject(const UTypedElementRegistry& Registry, const FTypedElementHandle& InElementHandle)
{
	const TTypedElement<ITypedElementObjectInterface> ObjectElement = Registry.GetElement<ITypedElementObjectInterface>(InElementHandle);
	return ObjectElement ? ObjectElement.GetObject() : nullptr;
}

/** The object the Details panel edits for an element, which maps a legacy entity proxy actor to its entity, or nullptr. */
static UObject* GetElementDetailsObject(const UTypedElementRegistry& Registry, const FTypedElementHandle& InElementHandle)
{
	if (const TTypedElement<ITypedElementDetailsInterface> DetailsElement = Registry.GetElement<ITypedElementDetailsInterface>(InElementHandle))
	{
		const TUniquePtr<ITypedElementDetailsObject> DetailsObject = DetailsElement.GetDetailsObject();
		return DetailsObject ? DetailsObject->GetObject() : nullptr;
	}
	return nullptr;
}

/** @return The actor InObject is or belongs to as a component, or nullptr. */
static AActor* GetOwningActor(UObject* InObject)
{
	if (UActorComponent* Component = Cast<UActorComponent>(InObject))
	{
		return Component->GetOwner();
	}
	return Cast<AActor>(InObject);
}

UObject* GetPickedObject(const FTypedElementHandle& InElementHandle)
{
	const UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance();
	if (Registry == nullptr || !InElementHandle)
	{
		return nullptr;
	}

	// Instance elements are not object picks. Reject them before selection remapping can promote them to their owner.
	if (InElementHandle.GetId().GetTypeId() == FSMInstanceElementData::StaticTypeId())
	{
		return nullptr;
	}

	FTypedElementHandle ElementHandle = InElementHandle;
	if (const UTypedElementSelectionSet* SelectionSet = GLevelEditorModeTools().GetEditorSelectionSet())
	{
		// A viewport click on an element the selection set maps to nothing selects nothing, so it is not a pick either.
		ElementHandle = SelectionSet->GetSelectionElement(InElementHandle, ETypedElementSelectionMethod::Primary);
		if (!ElementHandle)
		{
			return nullptr;
		}
	}

	// Elements that stand for no object, other than the instances rejected above, are not expected and are not picks.
	UObject* Object = GetElementObject(*Registry, ElementHandle);
	if (AActor* Actor = GetOwningActor(Object))
	{
		// GetSelectionElement does not perform the root redirection done by SelectActorElement, notably for level instances.
		// Climbed before the Details mapping below, so a legacy entity proxy actor in a level instance picks the level instance too.
		if (AActor* SelectionParent = Actor->GetRootSelectionParent())
		{
			return SelectionParent;
		}
		Object = Actor;
	}

	// The entity a legacy entity proxy actor stands for; the Details object of an actor or component is the actor resolved above.
	UObject* DetailsObject = GetElementDetailsObject(*Registry, ElementHandle);
	if (DetailsObject != nullptr && GetOwningActor(DetailsObject) == nullptr)
	{
		return DetailsObject;
	}
	return Object;
}

FText GetPickedObjectDisplayName(UObject* InPickedObject)
{
	if (InPickedObject == nullptr)
	{
		return LOCTEXT("PickElement_Element", "Element");
	}

	const FEditorWidgetsModule& EditorWidgetsModule = FModuleManager::LoadModuleChecked<FEditorWidgetsModule>("EditorWidgets");
	if (const TSharedPtr<UE::EditorWidgets::IObjectNameEditSink> NameEditSink = EditorWidgetsModule.GetObjectNameEditSinkRegistry()->GetObjectNameEditSinkForClass(InPickedObject->GetClass()))
	{
		return NameEditSink->GetObjectDisplayName(InPickedObject);
	}
	return FText::FromString(InPickedObject->GetName());
}
} // UE::ActorPicker

#undef LOCTEXT_NAMESPACE
