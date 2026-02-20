// Copyright Epic Games, Inc. All Rights Reserved.

#include "STmvMediaTranscoderJobDetails.h"

#include "Customizations/TmvMediaDirectoryPathCustomization.h"
#include "Customizations/TmvMediaFilePathCustomization.h"
#include "Editor.h"
#include "Encoder/TmvMediaEncoderOptions.h"
#include "IStructureDetailsView.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "SlateOptMacros.h"
#include "TmvMediaEditorLog.h"
#include "TmvMediaEditorTranscodeUtils.h"
#include "TmvMediaTranscodeListHandle.h"
#include "Transcoder/ITmvMediaTranscodeJobManager.h"
#include "Transcoder/TmvMediaTranscodeJob.h"
#include "Transcoder/TmvMediaTranscodeList.h"
#include "Widgets/Input/STextComboBox.h"
#include "Widgets/Layout/SBox.h"

#define LOCTEXT_NAMESPACE "STmvMediaTranscoderJobDetails"

STmvMediaTranscoderJobDetails::~STmvMediaTranscoderJobDetails()
{
	if (ListHandle)
	{
		if (UTmvMediaTranscodeList* List = ListHandle->Get())
		{
			List->GetOnItemEvent().RemoveAll(this);
		}
		ListHandle->GetOnTranscodeListChanged().RemoveAll(this);
		ListHandle->GetOnSelectionChanged().RemoveAll(this);
	}
}

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
void STmvMediaTranscoderJobDetails::Construct(const FArguments& InArgs, const TSharedPtr<FTmvMediaTranscodeListHandle>& InListHandle)
{
	ListHandle = InListHandle;
	SelectedJobItemIndex = INDEX_NONE; // nothing selected on construction.

	if (ListHandle)
	{
		if (UTmvMediaTranscodeList* List = ListHandle->Get())
		{
			List->GetOnItemEvent().AddSP(this, &STmvMediaTranscoderJobDetails::OnTranscodeListItemEvent);
		}
		ListHandle->GetOnSelectionChanged().AddSP(this, &STmvMediaTranscoderJobDetails::OnJobItemSelectionChanged);
		ListHandle->GetOnTranscodeListChanged().AddSP(this, &STmvMediaTranscoderJobDetails::OnTranscodeListChanged);
	}
	
	// Set up widgets.
	TSharedPtr<SBox> JobDetailsViewBox;
	TSharedPtr<SBox> EncoderDetailsViewBox;

	SetupEncoderOptionsSelection();
	
	ChildSlot
	[
		SNew(SVerticalBox)
		.IsEnabled(this, &STmvMediaTranscoderJobDetails::IsDetailsEnabled)

		// Add details view.
		+ SVerticalBox::Slot()
		.AutoHeight()
			[
				SAssignNew(JobDetailsViewBox, SBox)
			]
		+ SVerticalBox::Slot()
		.AutoHeight()
			[
				// Encoder selector
				SNew(SHorizontalBox)
				+SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.0f, 3.0f, 0.0f, 0.0f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("TmvMediaEncoderSelectionLabel", "Encoder"))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(5.0f, 0.0f, 0.0f, 0.0f)
				[
					SAssignNew(EncoderOptionsComboBox, STextComboBox)
					.OptionsSource(&EncoderOptionsNames)
					.InitiallySelectedItem(GetCurrentEncoderOptionsItem())
					.OnSelectionChanged(this, &STmvMediaTranscoderJobDetails::OnEncoderOptionsSelectionChanged)
				]
			]
		+ SVerticalBox::Slot()
		.AutoHeight()
			[
				SAssignNew(EncoderDetailsViewBox, SBox)
			]
	];

	RefreshJobSettingsDetailsView();
	if (JobDetailsView && JobDetailsViewBox)
	{
		JobDetailsViewBox->SetContent(JobDetailsView->GetWidget().ToSharedRef());
	}
	
	RefreshEncoderOptionsDetailsView();
	if (EncoderDetailsView && EncoderDetailsViewBox)
	{
		EncoderDetailsViewBox->SetContent(EncoderDetailsView->GetWidget().ToSharedRef());
	}
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION

bool STmvMediaTranscoderJobDetails::IsDetailsEnabled() const
{
	// The whole details panel is disabled if the job is either queued or running.
	UTmvMediaTranscodeList* List = ListHandle ? ListHandle->Get() : nullptr;
	if (List && SelectedJobItemIndex != INDEX_NONE)
	{
		const FTmvMediaTranscodeListItem& Item = List->GetItem(SelectedJobItemIndex);
		if (const ITmvMediaTranscodeJobManager* TranscodeJobManager = ITmvMediaTranscodeJobManager::Get())
		{
			if (TranscodeJobManager->GetTranscodeJob(Item.Id))
			{
				// If a job is already queued, it won't be editable anymore (settings are copied in the queued job).
				return false;
			}
		}
	}
	return true;
}

void STmvMediaTranscoderJobDetails::OnJobItemSelectionChanged(const UTmvMediaTranscodeList* InList, TConstArrayView<int32> InSelectedItems)
{
	SelectedJobItemIndex = !InSelectedItems.IsEmpty() ? InSelectedItems[0] : INDEX_NONE;
	RefreshJobSettingsDetailsView();
	RefreshEncoderOptionsDetailsView();
	RefreshEncoderOptionsCombo();
}

void STmvMediaTranscoderJobDetails::OnTranscodeListItemEvent(const UTmvMediaTranscodeList* InList, const FTmvMediaTranscodeListItemEventArgs& InArgs)
{
	if (InArgs.Type == ETmvMediaTranscodeListItemEventType::ItemsModified && bIgnoreModifiedItemEvents)
	{
		return;
	}
	
	// Note: when items are added, it may reallocate the array and the memory pointed to by
	// the detail views will become dangling. Views must be refreshed.
	RefreshJobSettingsDetailsView();
	RefreshEncoderOptionsDetailsView();
	RefreshEncoderOptionsCombo();
}

void STmvMediaTranscoderJobDetails::OnTranscodeListChanged(UTmvMediaTranscodeList* InPreviousList, UTmvMediaTranscodeList* InNewList)
{
	if (InPreviousList)
	{
		InPreviousList->GetOnItemEvent().RemoveAll(this);
	}
	if (InNewList)
	{
		InNewList->GetOnItemEvent().AddSP(this, &STmvMediaTranscoderJobDetails::OnTranscodeListItemEvent);
	}

	RefreshJobSettingsDetailsView();
	RefreshEncoderOptionsDetailsView();
	RefreshEncoderOptionsCombo();
}

void STmvMediaTranscoderJobDetails::OnFinishedChangingProperties(const FPropertyChangedEvent& InChangedEvent)
{
	UTmvMediaTranscodeList* List = ListHandle ? ListHandle->Get() : nullptr;
	if (List && SelectedJobItemIndex != INDEX_NONE)
	{
		TGuardValue TickGuard(bIgnoreModifiedItemEvents, true);	// Ignore events coming from self.
		List->GetOnItemEvent().Broadcast(List, {ETmvMediaTranscodeListItemEventType::ItemsModified, {SelectedJobItemIndex}});
	}
}

FTmvMediaTranscodeListItem* STmvMediaTranscoderJobDetails::GetSelectedJobItem() const
{
	UTmvMediaTranscodeList* List = ListHandle ? ListHandle->Get() : nullptr;
	if (SelectedJobItemIndex == INDEX_NONE || !List)
	{
		return nullptr;
	}
	return List->GetItemMutable(SelectedJobItemIndex);
}

void STmvMediaTranscoderJobDetails::RefreshJobSettingsDetailsView()
{
	FTmvMediaTranscodeListItem* JobItem = GetSelectedJobItem();
	TSharedPtr<FStructOnScope> JobOptionsWrap = JobItem ? 
		MakeShared<FStructOnScope>(FTmvMediaTranscodeJobSettings::StaticStruct(), (uint8*)&JobItem->Settings) : MakeShared<FStructOnScope>();
	
	if (!JobDetailsView)
	{
		JobDetailsView = UE::TmvMediaEditor::Transcode::CreateStructureDetailView(JobOptionsWrap);
		if (JobDetailsView && JobDetailsView->GetDetailsView())
		{
			// Add our filepath and directory path customizations that supports drag and drop and path resolving.
			JobDetailsView->GetDetailsView()->RegisterInstancedCustomPropertyTypeLayout(FName(TEXT("FilePath")),
				FOnGetPropertyTypeCustomizationInstance::CreateStatic(FTmvMediaFilePathCustomization::MakeInstance));
			JobDetailsView->GetDetailsView()->RegisterInstancedCustomPropertyTypeLayout(FName(TEXT("DirectoryPath")),
				FOnGetPropertyTypeCustomizationInstance::CreateStatic(FTmvMediaDirectoryPathCustomization::MakeInstance));
			
			JobDetailsView->GetDetailsView()->OnFinishedChangingProperties().AddSP(this, &STmvMediaTranscoderJobDetails::OnFinishedChangingProperties);
		}

		if (!JobDetailsView)
		{
			UE_LOG(LogTmvMediaEditor, Error, TEXT("Failed to create job options detail view."));
		}
	}
	else
	{
		JobDetailsView->SetStructureData(JobOptionsWrap);
	}
}

void STmvMediaTranscoderJobDetails::RefreshEncoderOptionsDetailsView()
{
	FTmvMediaTranscodeListItem* JobItem = GetSelectedJobItem();
	TSharedPtr<FStructOnScope> EncoderOptionsWrap = JobItem && JobItem->EncoderOptions.IsValid() ? 
		MakeShared<FStructOnScope>(JobItem->EncoderOptions.GetScriptStruct(), JobItem->EncoderOptions.GetMutableMemory()) : MakeShared<FStructOnScope>();
	
	if (!EncoderDetailsView)
	{
		EncoderDetailsView = UE::TmvMediaEditor::Transcode::CreateStructureDetailView(EncoderOptionsWrap);
		if (!EncoderDetailsView)
		{
			UE_LOG(LogTmvMediaEditor, Error, TEXT("Failed to create encoder options detail view."));
		}
	}
	else
	{
		EncoderDetailsView->SetStructureData(EncoderOptionsWrap);
	}
}

void STmvMediaTranscoderJobDetails::RefreshEncoderOptionsCombo()
{
	FTmvMediaTranscodeListItem* JobItem = GetSelectedJobItem();
	
	const FString SelectedEncoderName = JobItem && JobItem->EncoderOptions.IsValid() ? JobItem->EncoderOptions.GetScriptStruct()->GetDisplayNameText().ToString() : TEXT("None");
	
	const int32 NewSelectedEncoderIndex = EncoderOptionsNames.IndexOfByPredicate([&SelectedEncoderName](const TSharedPtr<FString>& InEncoderName)
	{
		return *InEncoderName == SelectedEncoderName;
	});

	if (NewSelectedEncoderIndex != INDEX_NONE)
	{
		EncoderOptionsIndex = NewSelectedEncoderIndex;
		if (EncoderOptionsComboBox)
		{
			EncoderOptionsComboBox->SetSelectedItem(GetCurrentEncoderOptionsItem());
		}
	}
	else
	{
		UE_LOG(LogTmvMediaEditor, Error, TEXT("Could not find encoder option struct type: %s"), *SelectedEncoderName);
	}
}

void STmvMediaTranscoderJobDetails::SetupEncoderOptionsSelection()
{
	EncoderOptionsStructs = UE::TmvMediaEditor::Transcode::GetAllDerivedStruct(FTmvMediaEncoderOptions::StaticStruct());
	EncoderOptionsNames.Reset(EncoderOptionsStructs.Num() + 1);

	for (const UScriptStruct* Struct : EncoderOptionsStructs)
	{
		EncoderOptionsNames.Add(MakeShared<FString>(Struct->GetDisplayNameText().ToString()));
	}

	// Initialize current selection index to the first element.
	EncoderOptionsIndex = 0;
}

void STmvMediaTranscoderJobDetails::OnEncoderOptionsSelectionChanged(TSharedPtr<FString> InNewSelection, ESelectInfo::Type InSelectInfo)
{
	FTmvMediaTranscodeListItem* SelectedJobItem = GetSelectedJobItem();
	if (!SelectedJobItem)
	{
		UE_LOG(LogTmvMediaEditor, Error, TEXT("No Job item selected. Select a job item in the list first."));
		return;
	}
	
	int32 NewSelectionIndex;
	if (EncoderOptionsNames.Find(InNewSelection, NewSelectionIndex))
	{
		if (EncoderOptionsIndex != NewSelectionIndex)
		{
			EncoderOptionsIndex = NewSelectionIndex;

			if (EncoderDetailsView)
			{
				EncoderDetailsView->SetStructureData(MakeShared<FStructOnScope>());	// Clear to avoid dangling.
			}
		
			const UScriptStruct* EncoderOptionsStruct = GetCurrentEncoderOptionsStruct();
			if (EncoderOptionsStruct && SelectedJobItem->EncoderOptions.GetScriptStruct() != EncoderOptionsStruct)
			{
				SelectedJobItem->EncoderOptions.InitializeAsScriptStruct(EncoderOptionsStruct);
			}

			RefreshEncoderOptionsDetailsView();
		}
	}
}

#undef LOCTEXT_NAMESPACE
