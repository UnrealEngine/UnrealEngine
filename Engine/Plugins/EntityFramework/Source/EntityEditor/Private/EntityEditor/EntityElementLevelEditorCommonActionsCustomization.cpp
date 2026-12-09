// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityElementLevelEditorCommonActionsCustomization.h"

#include "Editor.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Entity.h"
#include "EntityTypedElementSupport.h"
#include "HAL/PlatformApplicationMisc.h"
#include "LevelEditorSubsystem.h"
#include "LevelEntity.h"
#include "SceneGraphEditorUIUtil.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "UObject/WeakObjectPtrTemplates.h"


#define LOCTEXT_NAMESPACE "EntityElementLevelEditorCommonActionsCustomization"

namespace UE::EntityElementLevelEditorCommonActionsCustomizationLocals
{
	/**
	 * Return entities that pass CanExportEntity.
	 * @param OperationNameForNotify If not null, also issue a notification for failures.
	 * @param bDeselect If true, also deselect the failures
	 */
	TArray<FTypedElementHandle> FilterOutExportFailures(
		TArrayView<const FTypedElementHandle> InElementHandles, 
		const FText* OperationNameForNotify = nullptr,
		bool bDeselect = true)
	{
		TArray<FTypedElementHandle> SurvivingHandles;
		SurvivingHandles.Reserve(InElementHandles.Num());
		TArray<TNotNull<const verse::entity*>> FailedEntities;

		for (const FTypedElementHandle& Handle : InElementHandles)
		{
			if (verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(Handle))
			{
				if (!UE::SceneGraphUtil::CanExportEntity(Entity))
				{
					FailedEntities.Add(Entity);
					continue;
				}
			}
			SurvivingHandles.Add(Handle);
		}

		if (FailedEntities.IsEmpty())
		{
			return SurvivingHandles;
		}

		// Notify of failures if desired
		if (OperationNameForNotify)
		{
			UE::SceneGraphEditorUIUtil::NotifyOfFailedExport(FailedEntities, *OperationNameForNotify);
		}

		if (bDeselect)
		{
			ULevelEditorSubsystem* LevelEditorSubsystem = ensure(GEditor) ? GEditor->GetEditorSubsystem<ULevelEditorSubsystem>() : nullptr;
			UTypedElementSelectionSet* SelectionSet = ensure(LevelEditorSubsystem) ? LevelEditorSubsystem->GetSelectionSet() : nullptr;
			
			if (SelectionSet)
			{
				const FTypedElementSelectionOptions SelectionOptions = FTypedElementSelectionOptions()
					.SetAllowHidden(true)
					.SetAllowGroups(false)
					.SetWarnIfLocked(false)
					// At the time of writing this is insufficient because entities do not support ITypedElementHierarchyInterface
					//  and may only include components (not child entities) even when they do. Hence we use the helper below.
					.SetChildElementInclusionMethod(ETypedElementChildInclusionMethod::Recursive);
				UE::SceneGraphEditorUtil::DeselectIncludingChildren(*SelectionSet, FailedEntities, SelectionOptions);
			}
		}
		return SurvivingHandles;
	}
}

FEntityElementLevelEditorCommonActionsCustomization::FEntityElementLevelEditorCommonActionsCustomization()
{
}

FEntityElementLevelEditorCommonActionsCustomization::~FEntityElementLevelEditorCommonActionsCustomization()
{
}

bool FEntityElementLevelEditorCommonActionsCustomization::IsCopyCapable() const
{
	return true;
}

void FEntityElementLevelEditorCommonActionsCustomization::CopyElements(ITypedElementWorldInterface* InWorldInterface,
	TArrayView<const FTypedElementHandle> InElementHandles, FOutputDevice& Out)
{
	using namespace UE::EntityElementLevelEditorCommonActionsCustomizationLocals;
	FText OperationText = LOCTEXT("CopyOperation", "copied");
	TArray<FTypedElementHandle> Survivors = FilterOutExportFailures(InElementHandles, &OperationText);
	if (Survivors.IsEmpty() && !InElementHandles.IsEmpty())
	{
		// Every input was filtered out. Clear the clipboard so the user doesn't paste stale content.
		FPlatformApplicationMisc::ClipboardCopy(TEXT(""));
	}
	Super::CopyElements(InWorldInterface, Survivors, Out);
}

void FEntityElementLevelEditorCommonActionsCustomization::CutElements(ITypedElementWorldInterface* InWorldInterface,
	TArrayView<const FTypedElementHandle> InElementHandles, UWorld* InWorld, UTypedElementSelectionSet* InSelectionSet,
	const FTypedElementDeletionOptions& InDeletionOptions, FOutputDevice& Out)
{
	using namespace UE::EntityElementLevelEditorCommonActionsCustomizationLocals;
	
	// Currently, the element cut operation still triggers OnEditCutActorsBegin, to which we already have an error notification 
	//  bound in EntityEditorModule.cpp for actor proxies. So we avoid issuing a notification here to avoid double notifying.
	//FText OperationText = LOCTEXT("CutOperation", "cut");

	TArray<FTypedElementHandle> Survivors = FilterOutExportFailures(InElementHandles);
	if (Survivors.IsEmpty() && !InElementHandles.IsEmpty())
	{
		// Every input was filtered out. Clear the clipboard so the user doesn't paste stale content.
		FPlatformApplicationMisc::ClipboardCopy(TEXT(""));
	}

	Super::CutElements(InWorldInterface, Survivors, InWorld, InSelectionSet, InDeletionOptions, Out);
}

bool FEntityElementLevelEditorCommonActionsCustomization::DeleteElements(ITypedElementWorldInterface* InWorldInterface,
	TArrayView<const FTypedElementHandle> InElementHandles, UWorld* InWorld, UTypedElementSelectionSet* InSelectionSet,
	const FTypedElementDeletionOptions& InDeletionOptions)
{
	TArray<TWeakObjectPtr<const verse::entity>> Parents;
	for (const FTypedElementHandle& Handle : InElementHandles)
	{
		const verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(Handle);
		const verse::entity* Parent = Entity ? Entity->GetParentNative() : nullptr;
		if (Parent && InSelectionSet && InSelectionSet->IsElementSelected(Handle, FTypedElementIsSelectedOptions()))
		{
			Parents.AddUnique(Parent);
		}
	}

	const bool bDeleted = Super::DeleteElements(InWorldInterface, InElementHandles, InWorld, InSelectionSet, InDeletionOptions);
	if (bDeleted)
	{
		// Select the surviving parents, like the prefab editor does. Skipping the level entity leaves nothing
		// selected after a top-level delete, like actors.
		for (const TWeakObjectPtr<const verse::entity>& Parent : Parents)
		{
			if (Parent.IsValid() && !Parent->IsA<verse::level_entity>())
			{
				InSelectionSet->SelectElement(UE::EntityTypedElementSupport::GetEntitySelectionElement(Parent.Get()), FTypedElementSelectionOptions());
			}
		}
	}
	return bDeleted;
}

void FEntityElementLevelEditorCommonActionsCustomization::DuplicateElements(ITypedElementWorldInterface* InWorldInterface,
	TArrayView<const FTypedElementHandle> InElementHandles, UWorld* InWorld, const FVector& InLocationOffset,
	TArray<FTypedElementHandle>& OutNewElements)
{
	using namespace UE::EntityElementLevelEditorCommonActionsCustomizationLocals;
	FText OperationText = LOCTEXT("DuplicateOperation", "duplicated");
	TArray<FTypedElementHandle> Survivors = FilterOutExportFailures(InElementHandles, &OperationText);
	Super::DuplicateElements(InWorldInterface, Survivors, InWorld, InLocationOffset, OutNewElements);
}

#undef LOCTEXT_NAMESPACE
