// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityElementLevelEditorCommonActionsCustomization.h"

#include "Editor.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Entity.h"
#include "EntityTypedElementSupport.h"
#include "HAL/PlatformApplicationMisc.h"
#include "LevelEditorSubsystem.h"
#include "SceneGraphEditorUIUtil.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"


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
		TArray<const verse::entity*> FailedEntities;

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
					// At the time of writing this doesn't work because entities don't support ITypedElementHierarchyInterface,
					//  in part due to ambiguity of whether child elements should include components, or only child entities.
					//  Someday, however, we could potentially use this option.
					//.SetChildElementInclusionMethod(ETypedElementChildInclusionMethod::Recursive)
					;

				// Since we can't use SetChildElementInclusionMethod, and since the passed in handles might have been normalized
				//  to only include the top level elements, make sure that we remove items from selection whose owners were
				//  in FailedEntities.
				TArray<const verse::entity*> SelectedEntities;
				SelectionSet->ForEachSelectedObject<verse::entity>([&SelectedEntities](verse::entity* Entity)
				{ 
					SelectedEntities.Add(Entity);
					return true; 
				});

				TArray<const verse::entity*> EntitiesToDeselect;
				UE::SceneGraphEditorUIUtil::SplitByHasOwnerInList(SelectedEntities, FailedEntities, &EntitiesToDeselect, /*HasNoOwnerInSet*/ nullptr, /*bIncludeSelfAsOwner*/ true);
				TArray<FTypedElementHandle> HandlesToDeselect;
				for (const verse::entity* Entity : EntitiesToDeselect)
				{
					if (FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, /*bAllowCreate*/ false))
					{
						HandlesToDeselect.Add(Handle);
					}
				}

				SelectionSet->DeselectElements(HandlesToDeselect, SelectionOptions);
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
