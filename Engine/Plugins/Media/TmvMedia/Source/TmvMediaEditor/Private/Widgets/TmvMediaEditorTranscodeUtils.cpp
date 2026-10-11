// Copyright Epic Games, Inc. All Rights Reserved.

#include "TmvMediaEditorTranscodeUtils.h"

#include "IStructureDetailsView.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "TmvMediaTranscodeTaskMakeMediaSource.h"
#include "Transcoder/TmvMediaTranscodeJobBuilder.h"
#include "UObject/UObjectIterator.h"

namespace UE::TmvMediaEditor::Transcode
{
	TArray<const UScriptStruct*> GetAllDerivedStruct(const UScriptStruct* InBaseStruct)
	{
		TArray<const UScriptStruct*> OutStructs;

		if (InBaseStruct == nullptr)
		{
			return OutStructs;
		}

		OutStructs.Reserve(2);

		for (const UScriptStruct* CurrentStruct : TObjectRange<UScriptStruct>())
		{
			if (CurrentStruct != InBaseStruct && CurrentStruct->IsChildOf(InBaseStruct))
			{
				OutStructs.Add(CurrentStruct);
			}
		}
		return OutStructs;
	}

	TSharedPtr<IStructureDetailsView> CreateStructureDetailView(const TSharedPtr<IStructureDataProvider>& InStructProvider, FNotifyHook* InNotifyHook)
	{
		FStructureDetailsViewArgs StructureViewArgs;
		StructureViewArgs.bShowObjects = true;
		StructureViewArgs.bShowAssets = true;
		StructureViewArgs.bShowClasses = true;
		StructureViewArgs.bShowInterfaces = true;

		FDetailsViewArgs ViewArgs;
		ViewArgs.bAllowSearch = false;
		ViewArgs.bHideSelectionTip = false;
		ViewArgs.bShowObjectLabel = false;
		ViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
		ViewArgs.NotifyHook = InNotifyHook;

		FPropertyEditorModule& PropertyEditor = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
		return PropertyEditor.CreateStructureProviderDetailView(ViewArgs, StructureViewArgs, InStructProvider);
	}

	UTmvMediaTranscodeJob* MakeJob(const FTmvMediaTranscodeListItem* InJobItem, FTmvMediaMessageContext* OutMessageContext)
	{
		// Editor-only extension tasks get attached via the post-build hook.
		return FTmvMediaTranscodeJobBuilder(*InJobItem)
			.OnPostBuild(FOnTranscodeJobBuilt::CreateStatic(&UE::TmvMediaEditor::TranscodeTask::AddMakeOrUpdateMediaSourceTask))
			.Build(OutMessageContext);
	}
}