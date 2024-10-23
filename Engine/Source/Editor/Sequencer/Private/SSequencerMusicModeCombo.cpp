// Copyright Epic Games, Inc. All Rights Reserved.

#include "SSequencerMusicModeCombo.h"
#include "Sequencer.h"
#include "SSequencer.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Images/SImage.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Misc/CString.h"
#include "MovieSceneSequence.h"
#include "MovieScene.h"
#include "MovieSceneCommonHelpers.h"
#include "Compilation/MovieSceneCompiledDataManager.h"
#include "ScopedTransaction.h"
#include "Widgets/SFrameRateEntryBox.h"
#include "EditorFontGlyphs.h"
#include "Evaluation/IMovieSceneCustomClockSource.h"
#include "SceneOutlinerModule.h"
#include "SceneOutlinerPublicTypes.h"
#include "IContentBrowserSingleton.h"
#include "ContentBrowserModule.h"
#include "Misc/Timecode.h"
#include "Styling/ToolBarStyle.h"
#include "ActorTreeItem.h"

#define LOCTEXT_NAMESPACE "SSequencerMusicModeCombo"

void SSequencerMusicModeCombo::Construct(const FArguments& InArgs, TWeakPtr<FSequencer> InWeakSequencer, TWeakPtr<SSequencer> InWeakSequencerWidget)
{
	WeakSequencer = InWeakSequencer;
	WeakSequencerWidget = InWeakSequencerWidget;

	const FToolBarStyle& SequencerToolBarStyle = FAppStyle::Get().GetWidgetStyle<FToolBarStyle>(InArgs._StyleName);

	SetToolTipText(MakeAttributeSP(this, &SSequencerMusicModeCombo::GetToolTipText));

	ChildSlot
	.VAlign(VAlign_Fill)
	[
		SNew(SComboButton)
		.ContentPadding(FMargin(2.f, 1.0f))
		.VAlign(VAlign_Fill)
		.ComboButtonStyle(&SequencerToolBarStyle.ComboButtonStyle)
		.OnGetMenuContent(this, &SSequencerMusicModeCombo::OnCreateMenu)
		.ButtonContent()
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.AutoWidth()
			[
				SNew(STextBlock)
				.Text(this, &SSequencerMusicModeCombo::GetTempoTimeSignatureText)
				.TextStyle(&SequencerToolBarStyle.LabelStyle)
			]
		]
	];
}

bool SSequencerMusicModeCombo::GetIsSequenceReadOnly() const
{
	TSharedPtr<FSequencer> Sequencer = WeakSequencer.Pin();
	return !Sequencer.IsValid() || Sequencer->IsReadOnly();
}

TSharedRef<SWidget> SSequencerMusicModeCombo::OnCreateMenu()
{
	TSharedPtr<FSequencer> Sequencer         = WeakSequencer.Pin();
	TSharedPtr<SSequencer> SequencerWidget   = WeakSequencerWidget.Pin();
	UMovieSceneSequence*   FocusedSequence   = Sequencer.IsValid() ? Sequencer->GetFocusedMovieSceneSequence() : nullptr;
	UMovieScene*           FocusedMovieScene = FocusedSequence ? FocusedSequence->GetMovieScene() : nullptr;

	if (!Sequencer.IsValid() || !SequencerWidget.IsValid() || !FocusedSequence || !FocusedMovieScene)
	{
		return SNullWidget::NullWidget;
	}

	const UFrameBasedMusicMap* MusicMap = FocusedMovieScene->GetMusicMap();

	FMenuBuilder MenuBuilder(true, nullptr);

	PopulateSimpleMusicMapSection(MenuBuilder, MusicMap);
	PopulateImportMusicMapSection(MenuBuilder);

	if (FocusedMovieScene->HasMusicMap())
	{
		MenuBuilder.AddMenuSeparator();
		MenuBuilder.AddMenuEntry(
			LOCTEXT("CearMusicMap", "Remove Music Map"),
			LOCTEXT("ClearMusicMap_tooltip", "Removes any and all tempo and time signature information."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(this, &SSequencerMusicModeCombo::OnRemoveAllMusicMaps),
				FCanExecuteAction::CreateLambda([this] { return !GetIsSequenceReadOnly(); })
			)
		);
	}

 	return MenuBuilder.MakeWidget();
}

void SSequencerMusicModeCombo::PopulateSimpleMusicMapSection(FMenuBuilder& MenuBuilder, const UFrameBasedMusicMap* MusicMap)
{
	MenuBuilder.BeginSection(NAME_None, LOCTEXT("SimpleMapSection", "Simple Music Map"));
	{
		if (!MusicMap)
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("MakeSimpleMusicMap", "Add Simple Music Map"),
				LOCTEXT("MakeSimpleMusicMap_Description", "Creates a simple, one tempo, one time signature music map for the sequence."),
				FSlateIcon(),
				FUIAction( FExecuteAction::CreateSP(this, &SSequencerMusicModeCombo::OnCreateSimpleMusicMap),
					       FCanExecuteAction::CreateLambda([this] { return !GetIsSequenceReadOnly(); }))
				);
		}
		else if (!MusicMap->IsSimple())
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("ClearMusicMapAndMakeSimple", "Clear Imported Music Map And Make Simple"),
				LOCTEXT("ClearMusicMapAndMakeSimple_Description", "Clears all imported tempo and time signature changes and creates a simple, one tempo, one time signature music map for the sequence."),
				FSlateIcon(),
				FUIAction(FExecuteAction::CreateSP(this, &SSequencerMusicModeCombo::OnCreateSimpleMusicMap),
					FCanExecuteAction::CreateLambda([this] { return !GetIsSequenceReadOnly(); }))
			);
		}
		else
		{
			MenuBuilder.AddWidget(
				SNew(SBox)
				.HAlign(HAlign_Right)
				.MaxDesiredWidth(100.f)
				[
					SNew(SEditableTextBox)
						.Text_Lambda([this]()
							{
								TSharedPtr<FSequencer> Sequencer = WeakSequencer.Pin();
								UMovieSceneSequence* FocusedSequence = Sequencer.IsValid() ? Sequencer->GetFocusedMovieSceneSequence() : nullptr;
								UMovieScene* FocusedMovieScene = FocusedSequence ? FocusedSequence->GetMovieScene() : nullptr;
								const UFrameBasedMusicMap* MusicMap = FocusedMovieScene ? FocusedMovieScene->GetMusicMap() : nullptr;
								if (MusicMap)
								{
									return FText::Format(LOCTEXT("MusicModeSettings_Bpm", "{0} bpm"), MusicMap->GetTempoForSeconds(0.0));
								}
								return FText();
							})
						.OnTextCommitted(this, &SSequencerMusicModeCombo::OnTempoTextCommitted)
						.OnVerifyTextChanged_Lambda([](const FText& InText, FText& OutErrorMessage)
							{
								float NewTempo = FCString::Atof(*(InText.ToString()));
								bool Valid = NewTempo > 0.0f && NewTempo < 999.0f;
								if (!Valid)
								{
									OutErrorMessage = LOCTEXT("MusicModeSettings_Error_Bpm", "Tempo must be greater than 0 and less than 999.");
								}
								return Valid;
							})
						.IsEnabled(this, &SSequencerMusicModeCombo::SimpleMapEntryEnabled)
						.SelectAllTextWhenFocused(true)
				],
				LOCTEXT("MusicModeSettings_Tempo", "Tempo"),
				/*InNoIndent*/ true, /*bInSearchable*/ true,
				LOCTEXT("MusicModeSettings_Tempo_ToolTip", "This is the \"natural tempo\" this sequence will play at when not being driven by an external musical clock source.")
			);
			MenuBuilder.AddWidget(
				SNew(SBox)
				.HAlign(HAlign_Right)
				.MaxDesiredWidth(100.f)
				[
					SNew(SEditableTextBox)
						.Text_Lambda([this]()
							{
								TSharedPtr<FSequencer> Sequencer = WeakSequencer.Pin();
								UMovieSceneSequence* FocusedSequence = Sequencer.IsValid() ? Sequencer->GetFocusedMovieSceneSequence() : nullptr;
								UMovieScene* FocusedMovieScene = FocusedSequence ? FocusedSequence->GetMovieScene() : nullptr;
								const UFrameBasedMusicMap* MusicMap = FocusedMovieScene ? FocusedMovieScene->GetMusicMap() : nullptr;
								if (MusicMap)
								{
									return FText::Format(LOCTEXT("TempoFormat", "{0}/{1}"),
										FText::AsNumber(MusicMap->GetInitialTimeSignature().Numerator),
										FText::AsNumber(MusicMap->GetInitialTimeSignature().Denominator));
								}
								return FText();
							})
						.OnTextCommitted(this, &SSequencerMusicModeCombo::OnTimeSignatureTextCommitted)
						.OnVerifyTextChanged(this, &SSequencerMusicModeCombo::ValidateTimeSignatureString)
						.IsEnabled(this, &SSequencerMusicModeCombo::SimpleMapEntryEnabled)
						.SelectAllTextWhenFocused(true)
				],
				LOCTEXT("MusicModeSettings_TimeSignature", "Time Signature"),
				/*InNoIndent*/ true, /*bInSearchable*/ true,
				LOCTEXT("MusicModeSettings_Tempo_ToolTip", "The \"natural time signature\" this sequence is authored for.")
			);


		}
	}
	MenuBuilder.EndSection();
}

void SSequencerMusicModeCombo::PopulateImportMusicMapSection(FMenuBuilder& MenuBuilder)
{
	if (GetIsSequenceReadOnly())
	{
		return;
	}

	MenuBuilder.BeginSection(NAME_None, LOCTEXT("ImportMapSection", "Import Music Map"));
	{
		auto MusicMapAssetsMenu = [this](FMenuBuilder& ActorMenuBuilder)
			{
				FAssetPickerConfig AssetPickerConfig;
				AssetPickerConfig.Filter.ClassPaths.Add(UMusicMapSource::StaticClass()->GetClassPathName());
				AssetPickerConfig.bAllowNullSelection = false;
				AssetPickerConfig.Filter.bRecursiveClasses = true;
				AssetPickerConfig.OnAssetSelected = FOnAssetSelected::CreateLambda([this](const FAssetData& In) { this->OnImportMusicMap(In.GetAsset()); });
				AssetPickerConfig.InitialAssetViewType = EAssetViewType::List;
				AssetPickerConfig.bAllowDragging = false;

				FContentBrowserModule& ContentBrowserModule = FModuleManager::Get().LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));

				ActorMenuBuilder.AddWidget(
					SNew(SBox)
					.WidthOverride(300)
					.HeightOverride(300)
					[
						ContentBrowserModule.Get().CreateAssetPicker(AssetPickerConfig)
					],
					FText(),
					true /*bNoIndent*/
				);
			};

		MenuBuilder.AddSubMenu(
			LOCTEXT("ImportMusicMap", "Import Music Map..."),
			LOCTEXT("ImportMusicMap_tooltip", "Imports tempo and time signature changes from the selected asset. NOTE: This will remove any existing tempo and time signature changes!"),
			FNewMenuDelegate::CreateLambda(MusicMapAssetsMenu)
		);
	}
	MenuBuilder.EndSection();
}

FText SSequencerMusicModeCombo::GetTempoTimeSignatureText() const
{
	TSharedPtr<FSequencer>     Sequencer         = WeakSequencer.Pin();
	UMovieSceneSequence*       FocusedSequence   = Sequencer.IsValid() ? Sequencer->GetFocusedMovieSceneSequence() : nullptr;
	UMovieScene*               FocusedMovieScene = FocusedSequence ? FocusedSequence->GetMovieScene() : nullptr;
	const UFrameBasedMusicMap* MusicMap          = FocusedMovieScene ? FocusedMovieScene->GetMusicMap() : nullptr;

	if (MusicMap)
	{
		FNumberFormattingOptions Formatting;
		Formatting.MaximumFractionalDigits = 3;
		if (MusicMap->IsSimple())
		{
			float Tempo = MusicMap->GetInitialTempo();
			FFrameBasedTimeSignature TimeSignature = MusicMap->GetInitialTimeSignature();
			return FText::Format(LOCTEXT("TempoTimeSigDisplay", "{0} bpm {1}/{2}"),
				FText::AsNumber(Tempo, &Formatting),
				FText::AsNumber(TimeSignature.Numerator, &Formatting),
				FText::AsNumber(TimeSignature.Denominator, &Formatting));
		}
		else
		{
			FQualifiedFrameTime CursorTime = Sequencer->GetLocalTime();
			float Tempo = MusicMap->GetTempoForFrameTime(CursorTime.Time);
			FFrameBasedTimeSignature TimeSignature = MusicMap->GetTimeSignatureForFrameTime(CursorTime.Time);
			return FText::Format(LOCTEXT("TempoTimeSigDisplay", "Current: {0} bpm {1}/{2}"),
				FText::AsNumber(Tempo, &Formatting),
				FText::AsNumber(TimeSignature.Numerator, &Formatting),
				FText::AsNumber(TimeSignature.Denominator, &Formatting));
		}
	}

	return LOCTEXT("MusicModeNotEnabled", "Music Mode...");
}

FText SSequencerMusicModeCombo::GetToolTipText() const
{
	TSharedPtr<FSequencer>     Sequencer         = WeakSequencer.Pin();
	UMovieSceneSequence*       FocusedSequence   = Sequencer.IsValid() ? Sequencer->GetFocusedMovieSceneSequence() : nullptr;
	UMovieScene*               FocusedMovieScene = FocusedSequence ? FocusedSequence->GetMovieScene() : nullptr;
	const UFrameBasedMusicMap* MusicMap          = FocusedMovieScene ? FocusedMovieScene->GetMusicMap() : nullptr;

	if (MusicMap && !MusicMap->IsSimple())
	{
		return FText::Format(LOCTEXT("MusicModeMenuToolTip", "{0} tempos & {1} time signatures"), MusicMap->TempoMap.Num(), MusicMap->BarMap.Num());
	}
	return FText();
}

void SSequencerMusicModeCombo::OnRemoveAllMusicMaps()
{
	TSharedPtr<FSequencer>     Sequencer         = WeakSequencer.Pin();
	UMovieSceneSequence*       FocusedSequence   = Sequencer.IsValid() ? Sequencer->GetFocusedMovieSceneSequence() : nullptr;
	UMovieScene*               FocusedMovieScene = FocusedSequence ? FocusedSequence->GetMovieScene() : nullptr;
	const UFrameBasedMusicMap* MusicMap          = FocusedMovieScene ? FocusedMovieScene->GetMusicMap() : nullptr;

	if (MusicMap)
	{
		FScopedTransaction ScopedTransaction(FText(LOCTEXT("SetMusicMode", "Turning music mode off for sequence")));
		FocusedMovieScene->Modify();
		FocusedMovieScene->RemoveMusicMap();
	}
}

void SSequencerMusicModeCombo::OnCreateSimpleMusicMap()
{
	TSharedPtr<FSequencer> Sequencer         = WeakSequencer.Pin();
	UMovieSceneSequence*   FocusedSequence   = Sequencer.IsValid() ? Sequencer->GetFocusedMovieSceneSequence() : nullptr;
	UMovieScene*           FocusedMovieScene = FocusedSequence ? FocusedSequence->GetMovieScene() : nullptr;

	if (FocusedMovieScene)
	{
		if (FocusedMovieScene->HasMusicMap() && !FocusedMovieScene->GetMusicMap()->IsSimple())
		{
			// WARN THE USER HERE! Make sure they want to blow away the existing music map!
		}

		FScopedTransaction ScopedTransaction(FText::Format(LOCTEXT("SetMusicMode", "Turning music mode {0} for sequence"), FocusedMovieScene->HasMusicMap() ? FText::FromString(TEXT("On")) : FText::FromString(TEXT("Off"))));
		FocusedMovieScene->Modify();

		UFrameBasedMusicMap* NewSimpleMusicMap = NewObject<UFrameBasedMusicMap>(FocusedMovieScene);
		NewSimpleMusicMap->SetFrameResolution(FocusedMovieScene->GetTickResolution());
		NewSimpleMusicMap->Init(120.0f, { 4, 4 });
		if (FocusedMovieScene->HasMusicMap())
		{
			// This will remap from the old to the new map AND set the movie scene's tempo map to the new map...
			UE::MovieScene::TimeHelpers::RemapMusicalFrameTimes(FocusedMovieScene, NewSimpleMusicMap);
		}
		else
		{
			FocusedMovieScene->SetMusicMapDirectly(NewSimpleMusicMap);
		}
	}
}

void SSequencerMusicModeCombo::OnImportMusicMap(UObject* Object)
{
	TSharedPtr<FSequencer> Sequencer         = WeakSequencer.Pin();
	UMovieSceneSequence*   FocusedSequence   = Sequencer.IsValid() ? Sequencer->GetFocusedMovieSceneSequence() : nullptr;
	UMovieScene*           FocusedMovieScene = FocusedSequence ? FocusedSequence->GetMovieScene() : nullptr;

	if (FocusedMovieScene)
	{
		IMusicMapSource* MapSource = Cast<IMusicMapSource>(Object);
		check(MapSource);

		UFrameBasedMusicMap* NewMusicMap = NewObject<UFrameBasedMusicMap>(FocusedMovieScene);
		NewMusicMap->SetFrameResolution(FocusedMovieScene->GetTickResolution());
		MapSource->CreateFrameBasedMusicMap(NewMusicMap);

		FMarkerProviderResults Markers = MapSource->GatherMarkers(NewMusicMap);

		FScopedTransaction ScopedTransaction(LOCTEXT("RemapSequence", "Remap Sequence to a new music map"));
		FocusedMovieScene->Modify();

		// This will remap from the old to the new map AND set the movie scene's tempo map to the new map...
		UE::MovieScene::TimeHelpers::RemapMusicalFrameTimes(FocusedMovieScene, NewMusicMap);

		if (!Markers.IsEmpty())
		{
			PromptForMarkerImport(Markers);
		}
	}
}

void SSequencerMusicModeCombo::OnTempoTextCommitted(const FText& NewValue, ETextCommit::Type)
{
	TSharedPtr<FSequencer> Sequencer         = WeakSequencer.Pin();
	UMovieSceneSequence*   FocusedSequence   = Sequencer.IsValid() ? Sequencer->GetFocusedMovieSceneSequence() : nullptr;
	UMovieScene*           FocusedMovieScene = FocusedSequence ? FocusedSequence->GetMovieScene() : nullptr;
	UFrameBasedMusicMap*   MusicMap          = FocusedMovieScene ? FocusedMovieScene->GetMusicMap() : nullptr;

	if (MusicMap)
	{
		float NewTempo = FCString::Atof(*(NewValue.ToString()));
		if (NewTempo > 0.0f && NewTempo < 999.0f)
		{
			if (MusicMap->TempoMap[0].Bpm() != NewTempo)
			{
				UFrameBasedMusicMap* NewMusicMap = NewObject<UFrameBasedMusicMap>(FocusedMovieScene);
				NewMusicMap->SetFrameResolution(FocusedMovieScene->GetTickResolution());
				NewMusicMap->Init(NewTempo, MusicMap->GetInitialTimeSignature());

				// This will remap from the old to the new map AND set the movie scene's tempo map to the new map...
				UE::MovieScene::TimeHelpers::RemapMusicalFrameTimes(FocusedMovieScene, NewMusicMap);
			}
		}
	}
}

void SSequencerMusicModeCombo::OnTimeSignatureTextCommitted(const FText& NewValue, ETextCommit::Type)
{
	TSharedPtr<FSequencer> Sequencer         = WeakSequencer.Pin();
	UMovieSceneSequence*   FocusedSequence   = Sequencer.IsValid() ? Sequencer->GetFocusedMovieSceneSequence() : nullptr;
	UMovieScene*           FocusedMovieScene = FocusedSequence ? FocusedSequence->GetMovieScene() : nullptr;
	UFrameBasedMusicMap*   MusicMap          = FocusedMovieScene ? FocusedMovieScene->GetMusicMap() : nullptr;

	if (MusicMap)
	{
		FString NumeratorString;
		FString DenominatorString;
		if (ensure(NewValue.ToString().Split("/", &NumeratorString, &DenominatorString)))
		{
			FFrameBasedTimeSignature OriginalTimeSignature = MusicMap->GetInitialTimeSignature();
			FFrameBasedTimeSignature NewTimeSignature;
			NewTimeSignature.Numerator = FCString::Atoi(*NumeratorString);
			NewTimeSignature.Denominator = FCString::Atoi(*DenominatorString);
			if (OriginalTimeSignature != NewTimeSignature)
			{
				FocusedMovieScene->Modify();
				FocusedMovieScene->GetMusicMap()->SetInitialTimeSignature(NewTimeSignature);
			}
		}
	}
}

bool SSequencerMusicModeCombo::ValidateTimeSignatureString(const FText& InText, FText& OutErrorMessage) const
{
	FString NumeratorString;
	FString DenominatorString;
	bool Success = InText.ToString().Split("/", &NumeratorString, &DenominatorString);
	if (Success)
	{
		int32 NewNumerator = FCString::Atoi(*NumeratorString);
		bool Valid = NewNumerator > 0 && NewNumerator < 100;
		if (!Valid)
		{
			OutErrorMessage = LOCTEXT("MusicModeSettings_Error_Numerator", "Time signature numerator must be from 1 to 99.");
			return false;
		}
		int32 NewDenominator = FCString::Atoi(*DenominatorString);
		Valid = NewDenominator > 0 && NewDenominator < 100 && FMath::IsPowerOfTwo(NewDenominator);
		if (!Valid)
		{
			OutErrorMessage = LOCTEXT("MusicModeSettings_Error_Denominator", "Time signature denominator must be from 1 to 64 and be a power of 2.");
			return false;
		}
		return true;
	}
	OutErrorMessage = LOCTEXT("MusicModeSettings_Error_TimeSignature", "No '/' detected. Time signature must be in the form '4/4', '7/8', etc.");
	return false;
}

bool SSequencerMusicModeCombo::SimpleMapEntryEnabled() const
{
	if (!GetIsSequenceReadOnly())
	{
		TSharedPtr<FSequencer> Sequencer         = WeakSequencer.Pin();
		UMovieSceneSequence*   FocusedSequence   = Sequencer.IsValid() ? Sequencer->GetFocusedMovieSceneSequence() : nullptr;
		UMovieScene*           FocusedMovieScene = FocusedSequence ? FocusedSequence->GetMovieScene() : nullptr;
		UFrameBasedMusicMap*   MusicMap          = FocusedMovieScene ? FocusedMovieScene->GetMusicMap() : nullptr;

		if (MusicMap)
		{
			return MusicMap->IsSimple();
		}
	}
	return false;
}


bool SSequencerMusicModeCombo::PromptForMarkerImport(const FMarkerProviderResults& Markers)
{
	TSharedPtr<FSequencer> Sequencer         = WeakSequencer.Pin();
	UMovieSceneSequence*   FocusedSequence   = Sequencer.IsValid() ? Sequencer->GetFocusedMovieSceneSequence() : nullptr;
	UMovieScene*           FocusedMovieScene = FocusedSequence ? FocusedSequence->GetMovieScene() : nullptr;

	if (!FocusedMovieScene || Markers.IsEmpty())
	{
		return false;
	}

	FSequencerMarkerImportConfig Results = SSequencerMarkerImportDialog::GetMarkerImportOptions(Markers.Channels[0].Markers);
	if (!Results.bImport)
	{
		return false;
	}

	if (Results.bClearPreviouslyImported)
	{
		const TArray<FMovieSceneMarkedFrame>& ExistingMarkedFrames = FocusedMovieScene->GetMarkedFrames();
		for (int32 Index = ExistingMarkedFrames.Num() - 1; Index >= 0; --Index)
		{
			if (ExistingMarkedFrames[Index].Comment.Compare(TEXT("From Imported Music Map")) == 0)
			{
				FocusedMovieScene->DeleteMarkedFrame(Index);
			}
		}
	}

	int32 ImportCount = 0;
	FocusedMovieScene->Modify();
	for (const FMarkerProviderEntry& Entry : Markers.Channels[0].Markers)
	{
		const TArray<FMovieSceneMarkedFrame>& ExistingMarkedFrames = FocusedMovieScene->GetMarkedFrames();
		bool bAddIt = true;
		if (!Results.bClearPreviouslyImported)
		{
			for (int32 Index = 0; Index < ExistingMarkedFrames.Num(); ++Index)
			{
				if (ExistingMarkedFrames[Index].Label == Entry.Label && ExistingMarkedFrames[Index].Comment.Compare(TEXT("From Imported Music Map")) == 0)
				{
					// Label already exists. 
					// If it is already in the correct place move on...
					if (ExistingMarkedFrames[Index].FrameNumber == Entry.FrameNumber)
					{
						bAddIt = false;
						break;
					}
					// Otherwise delete the old one...
					FocusedMovieScene->DeleteMarkedFrame(Index);
					break;
				}
			}
		}
		if (!bAddIt)
		{
			continue;
		}

		FMovieSceneMarkedFrame MarkedFrame(Entry.FrameNumber);
		MarkedFrame.Label = Entry.Label;
		MarkedFrame.Comment = TEXT("From Imported Music Map");
		FocusedMovieScene->AddMarkedFrame(MarkedFrame);
		++ImportCount;
	}
	return ImportCount > 0;
}

#undef LOCTEXT_NAMESPACE