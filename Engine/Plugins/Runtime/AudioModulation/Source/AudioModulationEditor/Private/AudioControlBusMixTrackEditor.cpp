// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioControlBusMixTrackEditor.h"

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
#include "MovieSceneAudioControlBusMixTrack.h"

#define LOCTEXT_NAMESPACE "FAudioControlBusMixTrackEditor"

FAudioControlBusMixTrackEditor::FAudioControlBusMixTrackEditor(TSharedRef<ISequencer> InSequencer)
	: FMovieSceneTrackEditor(InSequencer)
{
}

FAudioControlBusMixTrackEditor::~FAudioControlBusMixTrackEditor()
{
}

TSharedRef<ISequencerTrackEditor> FAudioControlBusMixTrackEditor::CreateTrackEditor(TSharedRef<ISequencer> OwningSequencer)
{
	return MakeShareable(new FAudioControlBusMixTrackEditor(OwningSequencer));
}

FText FAudioControlBusMixTrackEditor::GetDisplayName() const
{
	return LOCTEXT("AudioControlBusMixTrackEditor_DisplayName", "Control Bus Mix");
}

void FAudioControlBusMixTrackEditor::BuildAddTrackMenu(FMenuBuilder& MenuBuilder)
{
	MenuBuilder.AddMenuEntry(
		LOCTEXT("AddTrack", "Control Bus Mix Track"),
		LOCTEXT("AddTooltip", "Adds a new control bus mix track that can toggle a mix on or off"),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Sequencer.Tracks.Audio"),
		FUIAction(
			FExecuteAction::CreateRaw(this, &FAudioControlBusMixTrackEditor::HandleAddAudioControlBusMixTrackMenuEntryExecute)
		)
	);
}

TSharedPtr<SWidget> FAudioControlBusMixTrackEditor::BuildOutlinerColumnWidget(const FBuildColumnWidgetParams& Params, const FName& ColumnName)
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
			LOCTEXT("AudioControlBusMixText", "Control Bus Mix"),
			FOnGetContent::CreateSP(
				this, &FAudioControlBusMixTrackEditor::BuildAudioControlBusMixSubMenu,
				FOnAssetSelected::CreateRaw(this, &FAudioControlBusMixTrackEditor::OnAudioControlBusMixAssetSelected, Track),
				FOnAssetEnterPressed::CreateRaw(this, &FAudioControlBusMixTrackEditor::OnAudioControlBusMixAssetEnterPressed, Track)
			),
			Params.ViewModel
		);
	}

	return FMovieSceneTrackEditor::BuildOutlinerColumnWidget(Params, ColumnName);
}

bool FAudioControlBusMixTrackEditor::SupportsType(TSubclassOf<UMovieSceneTrack> Type) const
{
	return Type == UMovieSceneAudioControlBusMixTrack::StaticClass();
}

bool FAudioControlBusMixTrackEditor::SupportsSequence(UMovieSceneSequence* InSequence) const
{
	return true;
}

bool FAudioControlBusMixTrackEditor::IsResizable(UMovieSceneTrack* InTrack) const
{
	return true;
}

void FAudioControlBusMixTrackEditor::HandleAddAudioControlBusMixTrackMenuEntryExecute()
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

	const FScopedTransaction Transaction(NSLOCTEXT("Sequencer", "AddAudioControlBusMixTrack_Transaction", "Add Control Bus Mix Track"));
	FocusedMovieScene->Modify();

	UMovieSceneAudioControlBusMixTrack* NewTrack = FocusedMovieScene->AddTrack<UMovieSceneAudioControlBusMixTrack>();
	ensure(NewTrack);

	if (NewTrack == nullptr)
	{
		return;
	}

	NewTrack->SetDisplayName(LOCTEXT("AudioControlBusMixTrackName", "Control Bus Mix"));

	if (GetSequencer().IsValid())
	{
		GetSequencer()->OnAddTrack(NewTrack, FGuid());
	}
}

void FAudioControlBusMixTrackEditor::OnAudioControlBusMixAssetSelected(const FAssetData& AssetData, UMovieSceneTrack* Track)
{
	FSlateApplication::Get().DismissAllMenus();

	if (!IsModulationEnabled())
	{
		return;
	}

	UObject* SelectedObject = AssetData.GetAsset();

	if (SelectedObject)
	{
		USoundControlBusMix* NewBusMix = CastChecked<USoundControlBusMix>(AssetData.GetAsset());
		if (NewBusMix != nullptr)
		{
			const FScopedTransaction Transaction(NSLOCTEXT("Sequencer", "AddAudioControlBusMix_Transaction", "Add Control Bus Mix"));

			UMovieSceneAudioControlBusMixTrack* AudioControlBusMixTrack = Cast<UMovieSceneAudioControlBusMixTrack>(Track);
			check(AudioControlBusMixTrack);

			AudioControlBusMixTrack->Modify();

			check(GetSequencer().IsValid());

			FFrameTime KeyTime = GetSequencer()->GetLocalTime().Time;

			UMovieSceneSection* NewSection = AudioControlBusMixTrack->AddNewControlBusMix(NewBusMix, KeyTime.FrameNumber, INDEX_NONE);

			GetSequencer()->EmptySelection();
			GetSequencer()->SelectSection(NewSection);
			GetSequencer()->ThrobSectionSelection();

			GetSequencer()->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::MovieSceneStructureItemAdded);
		}
	}
}

void FAudioControlBusMixTrackEditor::OnAudioControlBusMixAssetEnterPressed(const TArray<FAssetData>& AssetData, UMovieSceneTrack* Track)
{
	// By default enter will select the first list element if there is at least 1 element
	if (AssetData.Num() > 0)
	{
		OnAudioControlBusMixAssetSelected(AssetData[0].GetAsset(), Track);
	}
}

TSharedRef<SWidget> FAudioControlBusMixTrackEditor::BuildAudioControlBusMixSubMenu(FOnAssetSelected OnAssetSelected, FOnAssetEnterPressed OnAssetEnterPressed)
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
	ClassNames.Add(USoundControlBusMix::StaticClass()->GetClassPathName());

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

bool FAudioControlBusMixTrackEditor::IsModulationEnabled()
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