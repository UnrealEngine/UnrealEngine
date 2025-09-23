// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioControlBusTrackEditor.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AudioDevice.h"
#include "ContentBrowserModule.h"
#include "Editor.h"
#include "Engine/World.h"
#include "IContentBrowserSingleton.h"
#include "ISequencer.h"
#include "ISequencerTrackEditor.h"
#include "MVVM/Extensions/ITrackExtension.h"
#include "MVVM/ViewModels/OutlinerColumns/OutlinerColumnTypes.h"
#include "MVVM/Views/ViewUtilities.h"
#include "SequencerSettings.h"
#include "MovieSceneAudioControlBusTrack.h"

#define LOCTEXT_NAMESPACE "FAudioControlBusTrackEditor"

FAudioControlBusTrackEditor::FAudioControlBusTrackEditor(TSharedRef<ISequencer> InSequencer)
	: FMovieSceneTrackEditor(InSequencer)
{
}

FAudioControlBusTrackEditor::~FAudioControlBusTrackEditor()
{
}

TSharedRef<ISequencerTrackEditor> FAudioControlBusTrackEditor::CreateTrackEditor(TSharedRef<ISequencer> OwningSequencer)
{
	return MakeShareable(new FAudioControlBusTrackEditor(OwningSequencer));
}

FText FAudioControlBusTrackEditor::GetDisplayName() const
{
	return LOCTEXT("AudioControlBusTrackEditor_DisplayName", "Control Bus");
}

void FAudioControlBusTrackEditor::BuildAddTrackMenu(FMenuBuilder& MenuBuilder)
{
	MenuBuilder.AddMenuEntry(
		LOCTEXT("AddTrack", "Control Bus Track"),
		LOCTEXT("AddTooltip", "Adds a new control track that can be used for mixing"),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Sequencer.Tracks.Audio"),
		FUIAction(
			FExecuteAction::CreateRaw(this, &FAudioControlBusTrackEditor::HandleAddAudioControlBusTrackMenuEntryExecute)
		)
	);
}

TSharedPtr<SWidget> FAudioControlBusTrackEditor::BuildOutlinerColumnWidget(const FBuildColumnWidgetParams& Params, const FName& ColumnName)
{
	using namespace UE::Sequencer;

	UMovieSceneTrack* Track = Params.TrackModel->GetTrack();
	if (!Track)
	{
		return SNullWidget::NullWidget;
	}

	if (ColumnName == FCommonOutlinerNames::Add)
	{
		return UE::Sequencer::MakeAddButton(
			LOCTEXT("AudioControlBusText", "Control Bus"),
			FOnGetContent::CreateSP(
				this, &FAudioControlBusTrackEditor::BuildAudioControlBusSubMenu,
				FOnAssetSelected::CreateRaw(this, &FAudioControlBusTrackEditor::OnAudioControlBusAssetSelected, Track),
				FOnAssetEnterPressed::CreateRaw(this, &FAudioControlBusTrackEditor::OnAudioControlBusAssetEnterPressed, Track)
			),
			Params.ViewModel
		);
	}

	return FMovieSceneTrackEditor::BuildOutlinerColumnWidget(Params, ColumnName);
}

bool FAudioControlBusTrackEditor::SupportsType(TSubclassOf<UMovieSceneTrack> Type) const
{
	return Type == UMovieSceneAudioControlBusTrack::StaticClass();
}

bool FAudioControlBusTrackEditor::SupportsSequence(UMovieSceneSequence* InSequence) const
{
	return true;
}

bool FAudioControlBusTrackEditor::IsResizable(UMovieSceneTrack* InTrack) const
{
	return true;
}

void FAudioControlBusTrackEditor::HandleAddAudioControlBusTrackMenuEntryExecute()
{
	if (!IsModulationEnabled())
	{
		return;
	}

	UMovieScene* FocusedMovieScene = GetFocusedMovieScene();

	if (FocusedMovieScene == nullptr)
	{
		return;
	}

	// If movie scene is readonly we cannot add to it, user will have to make it writable and select the add control bus track option again
	if (FocusedMovieScene->IsReadOnly())
	{
		return;
	}

	const FScopedTransaction Transaction(NSLOCTEXT("Sequencer", "AddAudioControlBusTrack_Transaction", "Add Control Bus Track"));
	FocusedMovieScene->Modify();

	UMovieSceneAudioControlBusTrack* NewTrack = FocusedMovieScene->AddTrack<UMovieSceneAudioControlBusTrack>();
	ensure(NewTrack);

	NewTrack->SetDisplayName(LOCTEXT("AudioControlBusTrackName", "Control Bus"));

	if (GetSequencer().IsValid())
	{
		GetSequencer()->OnAddTrack(NewTrack, FGuid());
	}
}

void FAudioControlBusTrackEditor::OnAudioControlBusAssetSelected(const FAssetData& AssetData, UMovieSceneTrack* Track)
{
	FSlateApplication::Get().DismissAllMenus();

	if (!IsModulationEnabled())
	{
		return;
	}

	UObject* SelectedObject = AssetData.GetAsset();

	if (SelectedObject)
	{
		USoundModulatorBase* NewBus = CastChecked<USoundModulatorBase>(AssetData.GetAsset());
		if (NewBus != nullptr)
		{
			const FScopedTransaction Transaction(NSLOCTEXT("Sequencer", "AddAudioControlBus_Transaction", "Add Control Bus"));

			UMovieSceneAudioControlBusTrack* AudioControlBusTrack = Cast<UMovieSceneAudioControlBusTrack>(Track);
			check(AudioControlBusTrack);

			AudioControlBusTrack->Modify();

			check(GetSequencer().IsValid());
			
			FFrameTime KeyTime = GetSequencer()->GetLocalTime().Time;

			UMovieSceneSection* NewSection = AudioControlBusTrack->AddNewControlBus(NewBus, KeyTime.FrameNumber, INDEX_NONE);

			GetSequencer()->EmptySelection();
			GetSequencer()->SelectSection(NewSection);
			GetSequencer()->ThrobSectionSelection();

			GetSequencer()->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::MovieSceneStructureItemAdded);
		}
	}
}

void FAudioControlBusTrackEditor::OnAudioControlBusAssetEnterPressed(const TArray<FAssetData>& AssetData, UMovieSceneTrack* Track)
{
	// By default enter will select the first list element if there is at least 1 element
	if (AssetData.Num() > 0)
	{
		OnAudioControlBusAssetSelected(AssetData[0].GetAsset(), Track);
	}
}

TSharedRef<SWidget> FAudioControlBusTrackEditor::BuildAudioControlBusSubMenu(FOnAssetSelected OnAssetSelected, FOnAssetEnterPressed OnAssetEnterPressed)
{
	FMenuBuilder MenuBuilder(true, nullptr);

	if (!IsModulationEnabled())
	{
		return MenuBuilder.MakeWidget();
	}

	const TSharedPtr<ISequencer> SequencerPtr = GetSequencer();
	const UMovieSceneSequence* Sequence = SequencerPtr.IsValid() ? SequencerPtr->GetFocusedMovieSceneSequence() : nullptr;

	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
	TArray<FTopLevelAssetPath> ClassNames;

	// Due to the plugin storing the USoundControlBus class we have to request the plugin to fetch all the control bus assets since several asset types inherit from USoundModulatorBase
	if (GEditor)
	{
		if (UWorld* World = GEditor->GetEditorWorldContext().World())
		{
			FAudioDeviceHandle AudioDeviceHandle = World->GetAudioDevice();
			if (AudioDeviceHandle.IsValid() && AudioDeviceHandle->IsModulationPluginEnabled())
			{
				if (IAudioModulationManager* Modulation = AudioDeviceHandle->ModulationInterface.Get())
				{
					Modulation->GetControlBusAssetPath(ClassNames);
				}
			}
		}
	}

	TSet<FTopLevelAssetPath> DerivedClassNames;
	AssetRegistryModule.Get().GetDerivedClassNames(ClassNames, TSet<FTopLevelAssetPath>(), DerivedClassNames);

	FAssetPickerConfig AssetPickerConfig;
	{
		AssetPickerConfig.OnAssetSelected = OnAssetSelected;
		AssetPickerConfig.OnAssetEnterPressed = OnAssetEnterPressed;
		AssetPickerConfig.bAllowNullSelection = false;
		AssetPickerConfig.bAddFilterUI = true;
		AssetPickerConfig.bShowTypeInColumnView = false;
		AssetPickerConfig.InitialAssetViewType = EAssetViewType::List;
		for (FTopLevelAssetPath ClassName : DerivedClassNames)
		{
			AssetPickerConfig.Filter.ClassPaths.Add(ClassName);
		}
		AssetPickerConfig.SaveSettingsName = TEXT("SequencerAssetPicker");
		AssetPickerConfig.AdditionalReferencingAssets.Add(FAssetData(Sequence));
	}

	FContentBrowserModule& ContentBrowserModule = FModuleManager::Get().LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));

	const float WidthOverride = SequencerPtr.IsValid() ? SequencerPtr->GetSequencerSettings()->GetAssetBrowserWidth() : 500.f;
	const float HeightOverride = SequencerPtr.IsValid() ? SequencerPtr->GetSequencerSettings()->GetAssetBrowserHeight() : 400.f;

	TSharedPtr<SBox> MenuEntry = SNew(SBox)
		.WidthOverride(WidthOverride)
		.HeightOverride(HeightOverride)
		[
			ContentBrowserModule.Get().CreateAssetPicker(AssetPickerConfig)
		];

	MenuBuilder.AddWidget(MenuEntry.ToSharedRef(), FText::GetEmpty(), true);

	return MenuBuilder.MakeWidget();
}

bool FAudioControlBusTrackEditor::IsModulationEnabled()
{
	if (GEditor)
	{
		if (UWorld* World = GEditor->GetEditorWorldContext().World())
		{
			FAudioDeviceHandle AudioDeviceHandle = World->GetAudioDevice();
			if (AudioDeviceHandle.IsValid())
			{
				return AudioDeviceHandle->IsModulationPluginEnabled();
			}
		}
	}

	return false;
}

#undef LOCTEXT_NAMESPACE
