// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/DerivedFrom.h"
#include "Containers/Array.h"
#include "EditorModeManager.h"
#include "Selection.h"
#include "Templates/SharedPointer.h"

#include <type_traits>

class AActor;
class FEditorModeTools;
class UActorComponent;
class UObject;

namespace UE::SequenceNavigator
{

enum class ENavigationToolSelectionSource
{
	/** Only consider one USelection Object, closest to the Object Type. E.g. AActor will use SelectedActors */
	Single,
	/** Consider all USelection Objects in Editor Mode Tools (i.e. SelectedActors, SelectedComponents and SelectedObjects) */
	All,
};

class FNavigationToolEditorSelection
{
public:
	FNavigationToolEditorSelection(FEditorModeTools& InModeTools, UObject* InChangedSelection = nullptr)
		: ModeTools(InModeTools)
		, ChangedSelectionWeak(InChangedSelection)
	{}

	/**
	 * Determines this Selection valid either if there's either no Changed Selection (i.e. just handling Mode Tools)
	 * or the given Selection Object is one of the 3 in the given Editor Mode Tools
	 */
	bool IsValid() const
	{
		return !ChangedSelectionWeak.IsValid()
			|| ChangedSelectionWeak == ModeTools.GetSelectedActors()
			|| ChangedSelectionWeak == ModeTools.GetSelectedComponents()
			|| ChangedSelectionWeak == ModeTools.GetSelectedObjects();
	}

	UObject* GetChangedSelection() const { return ChangedSelectionWeak.Get(); }

	/** Retrieves the USelection object closest to Object Type */
	template<UE::CDerivedFrom<UObject> InObjectType = UObject>
	USelection* GetSelection() const
	{
		if constexpr (std::is_base_of_v<AActor, InObjectType>)
		{
			return ModeTools.GetSelectedActors();
		}
		else if constexpr (std::is_base_of_v<UActorComponent, InObjectType>)
		{
			return ModeTools.GetSelectedComponents();
		}
		else
		{
			return ModeTools.GetSelectedObjects();
		}
	}

	template<UE::CDerivedFrom<UObject> InObjectType = UObject, ENavigationToolSelectionSource InSource = ENavigationToolSelectionSource::All
		, typename InObjectReturnType = InObjectType>
		requires (UE::CDerivedFrom<InObjectType, InObjectReturnType>)
	TArray<InObjectReturnType*> GetSelectedObjects() const
	{
		TArray<InObjectReturnType*> OutSelectedObjects;

		if constexpr (InSource == ENavigationToolSelectionSource::Single)
		{
			OutSelectedObjects = GetSelectedObjects<InObjectReturnType*>(GetSelection<InObjectType>());
		}
		else
		{
			static_assert(InSource == ENavigationToolSelectionSource::All);
			OutSelectedObjects.Append(GetSelectedObjects<InObjectReturnType*>(GetSelection<AActor>()));
			OutSelectedObjects.Append(GetSelectedObjects<InObjectReturnType*>(GetSelection<UActorComponent>()));
			OutSelectedObjects.Append(GetSelectedObjects<InObjectReturnType*>(GetSelection<UObject>()));
		}
		return OutSelectedObjects;
	}

private:
	template<typename InElementType>
	TArray<InElementType> GetSelectedObjects(USelection* InSelection) const
	{
		if (!ensure(InSelection))
		{
			return TArray<InElementType>();
		}
		TArray<InElementType> OutSelectedObjects;
		InSelection->GetSelectedObjects(OutSelectedObjects);
		return OutSelectedObjects;
	}

	/** The Mode Tools used to get the USelection instances */
	FEditorModeTools& ModeTools;

	/** The Selection that changed that triggered this FNavigationToolEditorSelection to be instanced. Can be null if nothing changed. */
	TWeakObjectPtr<UObject> ChangedSelectionWeak;
};

} // namespace UE::SequenceNavigator
