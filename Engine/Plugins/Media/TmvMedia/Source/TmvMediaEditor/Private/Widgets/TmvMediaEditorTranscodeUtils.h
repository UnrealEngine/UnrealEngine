// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Templates/SharedPointer.h"

class FNotifyHook;
class FTmvMediaMessageContext;
class IStructureDataProvider;
class IStructureDetailsView;
class UScriptStruct;
class UTmvMediaTranscodeJob;
struct FTmvMediaTranscodeListItem;

namespace UE::TmvMediaEditor::Transcode
{
	/** Enumerate all the derived struct. */
	TArray<const UScriptStruct*> GetAllDerivedStruct(const UScriptStruct* InBaseStruct);

	/** Helper function to create a struct detail view for transcode job details panel. */
	TSharedPtr<IStructureDetailsView> CreateStructureDetailView(const TSharedPtr<IStructureDataProvider>& InStructProvider, FNotifyHook* InNotifyHook);

	/**
	 * Build a job for the given item, including the editor-only tasks (making the output media source asset).
	 * Returns null if the job can't be built; the reasons are added to OutMessageContext.
	 */
	UTmvMediaTranscodeJob* MakeJob(const FTmvMediaTranscodeListItem* InJobItem, FTmvMediaMessageContext* OutMessageContext);
}
