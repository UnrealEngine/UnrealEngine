// Copyright Epic Games, Inc. All Rights Reserved.

#include "SSequencerMusicModeCombo.h"
#include "ISequencer.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Images/SImage.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Misc/CString.h"
#include "MovieSceneSequence.h"
#include "MovieScene.h"
#include "MovieSceneMusicalClock.h"
#include "MovieSceneCommonHelpers.h"
#include "Compilation/MovieSceneCompiledDataManager.h"
#include "ScopedTransaction.h"
#include "SSequencerMarkerImportDialog.h"
#include "Widgets/SFrameRateEntryBox.h"
#include "EditorFontGlyphs.h"
#include "Evaluation/IMovieSceneCustomClockSource.h"
#include "SceneOutlinerModule.h"
#include "SceneOutlinerPublicTypes.h"
#include "SequencerSettings.h"
#include "IContentBrowserSingleton.h"
#include "ContentBrowserModule.h"
#include "Misc/Timecode.h"
#include "Misc/AsciiSet.h"
#include "Styling/ToolBarStyle.h"
#include "ActorTreeItem.h"
#include "IMovieSceneRetimingInterface.h"

#define LOCTEXT_NAMESPACE "SSequencerMusicModeCombo"

struct FFrameBasedMusicMapRetimer : UE::MovieScene::IRetimingInterface
{
	const UFrameBasedMusicMap* OldMap;
	const UFrameBasedMusicMap* NewMap;

	FFrameBasedMusicMapRetimer(const UFrameBasedMusicMap* InOldMap, const UFrameBasedMusicMap* InNewMap)
		: OldMap(InOldMap)
		, NewMap(InNewMap)
	{}

	double GetScale() const override
	{
		return 1.0;
	}
	FFrameTime RemapTime(FFrameTime InTime) const override
	{
		return NewMap->RemapFrameTime(InTime, OldMap);
	}

	TUniquePtr<IRetimingInterface> RecurseInto(UMovieScene* InMovieScene) const override
	{
		// Not sure what we do here?
		return nullptr;
	}

	void Begin(UMovieScene* InMovieScene) const override
	{

	}
	void End(UMovieScene* InMovieScene) const override
	{

	}
};

void SSequencerMusicModeCombo::Construct(const FArguments& InArgs, TWeakPtr<ISequencer> InWeakSequencer)
{
	WeakSequencer = InWeakSequencer;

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

UMovieSceneMusicalClock* SSequencerMusicModeCombo::GetMusicalClock() const
{
	TSharedPtr<ISequencer>   Sequencer         = WeakSequencer.Pin();
	UMovieSceneSequence*     FocusedSequence   = Sequencer.IsValid() ? Sequencer->GetFocusedMovieSceneSequence() : nullptr;
	UMovieScene*             FocusedMovieScene = FocusedSequence ? FocusedSequence->GetMovieScene() : nullptr;

	return FocusedMovieScene ? FocusedMovieScene->GetCustomClockAs<UMovieSceneMusicalClock>() : nullptr;
}

bool SSequencerMusicModeCombo::GetIsSequenceReadOnly() const
{
	TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin();
	return !Sequencer.IsValid() || Sequencer->IsReadOnly();
}

TSharedRef<SWidget> SSequencerMusicModeCombo::OnCreateMenu()
{
	FMenuBuilder MenuBuilder(true, nullptr);

	UMovieSceneMusicalClock* MusicalClock = GetMusicalClock();

	PopulateSimpleMusicMapProperties(MenuBuilder, MusicalClock ? MusicalClock->MusicMap : nullptr);
	PopulateSimpleMusicMapSection(MenuBuilder, MusicalClock ? MusicalClock->MusicMap : nullptr);
	PopulateImportMusicMapSection(MenuBuilder);

	if (MusicalClock)
	{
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

void SSequencerMusicModeCombo::PopulateSimpleMusicMapProperties(FMenuBuilder& MenuBuilder, const UFrameBasedMusicMap* MusicMap)
{
	if (!MusicMap || !MusicMap->IsSimple())
	{
		return;
	}

	MenuBuilder.BeginSection(NAME_None, LOCTEXT("SimpleMapSectionOptions", "Options"));

	MenuBuilder.AddWidget(
		SNew(SBox)
		.HAlign(HAlign_Right)
		.MaxDesiredWidth(100.f)
		[
			SNew(SSequencerMusicModeTempoEntryBox, WeakSequencer)
			.IsEnabled(this, &SSequencerMusicModeCombo::SimpleMapEntryEnabled)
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
						UMovieSceneMusicalClock* MusicalClock = GetMusicalClock();
						if (MusicalClock && MusicalClock->MusicMap)
						{
							return FText::Format(LOCTEXT("TempoFormat", "{0}/{1}"),
								FText::AsNumber(MusicalClock->MusicMap->GetInitialTimeSignature().Numerator),
								FText::AsNumber(MusicalClock->MusicMap->GetInitialTimeSignature().Denominator));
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
		LOCTEXT("MusicModeSettings_TimeSignature_ToolTip", "The \"natural time signature\" this sequence is authored for.")
	);

	MenuBuilder.EndSection();
	MenuBuilder.AddSeparator();
}

void SSequencerMusicModeCombo::PopulateSimpleMusicMapSection(FMenuBuilder& MenuBuilder, const UFrameBasedMusicMap* MusicMap)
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
}

void SSequencerMusicModeCombo::PopulateImportMusicMapSection(FMenuBuilder& MenuBuilder)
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
				.IsEnabled(this, &SSequencerMusicModeCombo::GetIsSequenceReadOnly)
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

void SSequencerMusicModeCombo::PopulateMusicalClockSourceMenu(FMenuBuilder& MenuBuilder)
{
#if 0
    THIS IS THE CRIBBED CODE FOR SEARCHING FOR OBJECTS WITH A SEQUENCER CLOCK. IT WILL GET
    RESURRECTED WHEN WE GET TO THE POINT WHEN WE ARE LOOKING FOR A MUSICAL SEQUENCER CLOCK.
	auto ActorClockSourceMenu = [this](FMenuBuilder& ActorMenuBuilder)
	{
		auto IsActorValid = [](const AActor* Actor)
		{
			if (!Actor)
			{
				return false;
			}

			if (Actor->GetClass()->ImplementsInterface(UMovieSceneCustomClockSource::StaticClass()))
			{
				return true;
			}

			TArray<UActorComponent*> ComponentsWithClockSource = Actor->GetComponentsByInterface(UMovieSceneCustomClockSource::StaticClass());
			if (ComponentsWithClockSource.Num() > 0)
			{
				return true;
			}

			return false;
		};

		// Set up a menu entry to assign an actor to the object binding node
		FSceneOutlinerInitializationOptions InitOptions;

		// We hide the header row to keep the UI compact.
		InitOptions.bShowHeaderRow = false;
		InitOptions.bShowSearchBox = true;
		InitOptions.bShowCreateNewFolder = false;
		InitOptions.bFocusSearchBoxWhenOpened = true;
		// Only want the actor label column
		InitOptions.ColumnMap.Add(FSceneOutlinerBuiltInColumnTypes::Label(), FSceneOutlinerColumnInfo(ESceneOutlinerColumnVisibility::Visible, 0));

		// Only display actors that are not possessed already
		InitOptions.Filters->AddFilterPredicate<FActorTreeItem>(FActorTreeItem::FFilterPredicate::CreateLambda( IsActorValid ) );

		TSharedPtr<ISequencer> SequencerPtr = WeakSequencer.Pin();
		const float WidthOverride = SequencerPtr.IsValid() ? SequencerPtr->GetSequencerSettings()->GetAssetBrowserWidth() : 500.f;
		const float HeightOverride = SequencerPtr.IsValid() ? SequencerPtr->GetSequencerSettings()->GetAssetBrowserHeight() : 400.f;

		// actor selector to allow the user to choose an actor
		FSceneOutlinerModule& SceneOutlinerModule = FModuleManager::LoadModuleChecked<FSceneOutlinerModule>("SceneOutliner");
		ActorMenuBuilder.AddWidget(
			SNew(SBox)
			.WidthOverride(WidthOverride)
			.HeightOverride(HeightOverride)
			[
				SceneOutlinerModule.CreateActorPicker(InitOptions, FOnActorPicked::CreateLambda([this](AActor* In){ this->SetCustomClockSource(In); }))
			],
			FText(),
			true /*bNoIndent*/
		);
	};

	auto AssetClockSourceMenu = [this](FMenuBuilder& ActorMenuBuilder)
	{
		FAssetPickerConfig AssetPickerConfig;
		AssetPickerConfig.Filter.ClassPaths.Add(UMovieSceneCustomClockSource::StaticClass()->GetClassPathName());
		AssetPickerConfig.bAllowNullSelection = false;
		AssetPickerConfig.Filter.bRecursiveClasses = true;
		AssetPickerConfig.OnAssetSelected = FOnAssetSelected::CreateLambda([this](const FAssetData& In){ this->SetCustomClockSource(In.GetAsset()); });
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

	MenuBuilder.AddSubMenu(LOCTEXT("ActorClockSource", "Actors"), FText(), FNewMenuDelegate::CreateLambda(ActorClockSourceMenu));
	MenuBuilder.AddSubMenu(LOCTEXT("AssetClockSource", "Assets"), FText(), FNewMenuDelegate::CreateLambda(AssetClockSourceMenu));
#endif
}

FText SSequencerMusicModeCombo::GetTempoTimeSignatureText() const
{
	TSharedPtr<ISequencer>   Sequencer    = WeakSequencer.Pin();
	UMovieSceneMusicalClock* MusicalClock = GetMusicalClock();

	if (MusicalClock && MusicalClock->MusicMap)
	{
		FNumberFormattingOptions Formatting;
		Formatting.MaximumFractionalDigits = 3;
		if (MusicalClock->MusicMap->IsSimple())
		{
			float Tempo = MusicalClock->MusicMap->GetInitialTempo();
			FFrameBasedTimeSignature TimeSignature = MusicalClock->MusicMap->GetInitialTimeSignature();
			return FText::Format(LOCTEXT("TempoTimeSigDisplay_Simple", "{0} bpm {1}/{2}"),
				FText::AsNumber(Tempo, &Formatting),
				FText::AsNumber(TimeSignature.Numerator, &Formatting),
				FText::AsNumber(TimeSignature.Denominator, &Formatting));
		}
		else
		{
			FQualifiedFrameTime CursorTime = Sequencer->GetLocalTime();
			float Tempo = MusicalClock->MusicMap->GetTempoForFrameTime(CursorTime.Time);
			FFrameBasedTimeSignature TimeSignature = MusicalClock->MusicMap->GetTimeSignatureForFrameTime(CursorTime.Time);
			return FText::Format(LOCTEXT("TempoTimeSigDisplay_Complex", "Current: {0} bpm {1}/{2}"),
				FText::AsNumber(Tempo, &Formatting),
				FText::AsNumber(TimeSignature.Numerator, &Formatting),
				FText::AsNumber(TimeSignature.Denominator, &Formatting));
		}
	}

	return LOCTEXT("MusicModeNotEnabled", "Music Mode...");
}

FText SSequencerMusicModeCombo::GetToolTipText() const
{
	UMovieSceneMusicalClock* MusicalClock = GetMusicalClock();
	if (MusicalClock && MusicalClock->MusicMap && !MusicalClock->MusicMap->IsSimple())
	{
		return FText::Format(LOCTEXT("MusicModeMenuToolTip", "{0} tempos & {1} time signatures"), MusicalClock->MusicMap->TempoMap.Num(), MusicalClock->MusicMap->BarMap.Num());
	}
	return FText();
}

void SSequencerMusicModeCombo::OnRemoveAllMusicMaps()
{
	TSharedPtr<ISequencer>   Sequencer       = WeakSequencer.Pin();
	UMovieSceneSequence*     FocusedSequence = Sequencer.IsValid() ? Sequencer->GetFocusedMovieSceneSequence() : nullptr;

	if (FocusedSequence)
	{
		FScopedTransaction ScopedTransaction(FText(LOCTEXT("SetMusicMode_Off", "Turning music mode off for sequence")));
		FocusedSequence->GetMovieScene()->Modify();
		FocusedSequence->GetMovieScene()->SetClockSource(EUpdateClockSource::Audio);

		if (Sequencer->GetSequencerSettings()->GetTimeDisplayFormat() == EFrameNumberDisplayFormats::Custom)
		{
			Sequencer->GetSequencerSettings()->SetTimeDisplayFormat(EFrameNumberDisplayFormats::Frames);
		}
	}
}

void SSequencerMusicModeCombo::OnCreateSimpleMusicMap()
{
	TSharedPtr<ISequencer>   Sequencer         = WeakSequencer.Pin();
	UMovieSceneSequence*     FocusedSequence   = Sequencer.IsValid() ? Sequencer->GetFocusedMovieSceneSequence() : nullptr;
	UMovieScene*             FocusedMovieScene = FocusedSequence ? FocusedSequence->GetMovieScene() : nullptr;
	
	if (!FocusedMovieScene)
	{
		return;
	}
	
	UMovieSceneMusicalClock* MusicalClock = FocusedMovieScene->GetCustomClockAs<UMovieSceneMusicalClock>();

	FScopedTransaction ScopedTransaction(FText(LOCTEXT("SetMusicMode_On", "Turning music mode on for sequence")));
	if (!MusicalClock)
	{
		FocusedMovieScene->Modify();
		MusicalClock = NewObject<UMovieSceneMusicalClock>(FocusedMovieScene, NAME_None, RF_Transactional);
	}

	if (MusicalClock->MusicMap && !MusicalClock->MusicMap->IsSimple())
	{
		// WARN THE USER HERE! Make sure they want to blow away the existing music map!
	}
	
	MusicalClock->Modify();

	UFrameBasedMusicMap* NewSimpleMusicMap = NewObject<UFrameBasedMusicMap>(MusicalClock, NAME_None, RF_Transactional);
	NewSimpleMusicMap->SetFrameResolution(MusicalClock->GetTypedOuter<UMovieScene>()->GetTickResolution());
	NewSimpleMusicMap->Init(120.0f, { 4, 4 });
	if (MusicalClock->MusicMap && !MusicalClock->MusicMap->IsEmpty())
	{
		// This will remap from the old to the new map
		UE::MovieScene::TimeHelpers::MigrateFrameTimes(FFrameBasedMusicMapRetimer(MusicalClock->MusicMap, NewSimpleMusicMap), FocusedMovieScene);
		MusicalClock->MusicMap = NewSimpleMusicMap;

	}
	else
	{
		MusicalClock->MusicMap = NewSimpleMusicMap;
	}

	Sequencer->GetSequencerSettings()->SetTimeDisplayFormat(EFrameNumberDisplayFormats::Custom);
	MusicalClock->bDisplayFramesAsBarsBeats = true;
	FocusedMovieScene->SetCustomClock(MusicalClock);
}

void SSequencerMusicModeCombo::OnImportMusicMap(UObject* Object)
{
	TSharedPtr<ISequencer>   Sequencer         = WeakSequencer.Pin();
	UMovieSceneSequence*     FocusedSequence   = Sequencer.IsValid() ? Sequencer->GetFocusedMovieSceneSequence() : nullptr;
	UMovieScene*             FocusedMovieScene = FocusedSequence ? FocusedSequence->GetMovieScene() : nullptr;
	
	if (!FocusedMovieScene)
	{
		return;
	}
	
	UMovieSceneMusicalClock* MusicalClock = FocusedMovieScene->GetCustomClockAs<UMovieSceneMusicalClock>();
	
	FScopedTransaction ScopedTransaction(LOCTEXT("RemapSequence", "Remap Sequence to a new music map"));
	if (!MusicalClock)
	{
		FocusedMovieScene->Modify();
		MusicalClock = NewObject<UMovieSceneMusicalClock>(FocusedMovieScene, NAME_None, RF_Transactional);
		FocusedMovieScene->SetCustomClock(MusicalClock);
	}


	IMusicMapSource* MapSource = Cast<IMusicMapSource>(Object);
	check(MapSource);

	UFrameBasedMusicMap* NewMusicMap = NewObject<UFrameBasedMusicMap>(MusicalClock);
	NewMusicMap->SetFrameResolution(FocusedMovieScene->GetTickResolution());
	MapSource->CreateFrameBasedMusicMap(NewMusicMap);

	FMarkerProviderResults Markers = MapSource->GatherMarkers(NewMusicMap);

	MusicalClock->Modify();

	// This will remap from the old to the new map
	UE::MovieScene::TimeHelpers::MigrateFrameTimes(FFrameBasedMusicMapRetimer(MusicalClock->MusicMap, NewMusicMap), FocusedMovieScene);
	MusicalClock->MusicMap = NewMusicMap;

	if (!Markers.IsEmpty())
	{
		PromptForMarkerImport(Markers);
	}
}

void SSequencerMusicModeCombo::OnTimeSignatureTextCommitted(const FText& NewValue, ETextCommit::Type)
{
	UMovieSceneMusicalClock* MusicalClock = GetMusicalClock();

	if (MusicalClock && MusicalClock->MusicMap)
	{
		FString NumeratorString;
		FString DenominatorString;
		if (ensure(NewValue.ToString().Split("/", &NumeratorString, &DenominatorString)))
		{
			FFrameBasedTimeSignature OriginalTimeSignature = MusicalClock->MusicMap->GetInitialTimeSignature();
			FFrameBasedTimeSignature NewTimeSignature;
			NewTimeSignature.Numerator = FCString::Atoi(*NumeratorString);
			NewTimeSignature.Denominator = FCString::Atoi(*DenominatorString);
			if (OriginalTimeSignature != NewTimeSignature)
			{
				MusicalClock->Modify();
				MusicalClock->MusicMap->Modify();
				MusicalClock->MusicMap->SetInitialTimeSignature(NewTimeSignature);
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
		UMovieSceneMusicalClock* MusicalClock = GetMusicalClock();
		return MusicalClock && MusicalClock->MusicMap && MusicalClock->MusicMap->IsSimple();
	}
	return false;
}


bool SSequencerMusicModeCombo::PromptForMarkerImport(const FMarkerProviderResults& Markers)
{
	TSharedPtr<ISequencer> Sequencer         = WeakSequencer.Pin();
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


void SSequencerMusicModeTempoEntryBox::Construct(const FArguments& InArgs, TWeakPtr<ISequencer> InWeakSequencer)
{
	WeakSequencer = InWeakSequencer;

	struct FNumericInterfaceBPM : INumericTypeInterface<float>
	{
		int32 GetMinFractionalDigits() const override { return 0; }
		int32 GetMaxFractionalDigits() const override { return 3; }

		void SetMinFractionalDigits(const TAttribute<TOptional<int32>>& NewValue) override {}
		void SetMaxFractionalDigits(const TAttribute<TOptional<int32>>& NewValue) override {}

		FString ToString(const float& Value) const override
		{
			return FText::Format(LOCTEXT("MusicModeSettings_Bpm", "{0} bpm"), Value).ToString();
		}
		TOptional<float> FromString(const FString& InString, const float& ExistingValue)
		{
			float Value = FCString::Atof(*InString);
			if (Value > 0.f && Value <= 999.f)
			{
				return Value;
			}
			return TOptional<float>();
		}
		bool IsCharacterValid(TCHAR InChar) const override
		{
			static const FAsciiSet ValidChars = TEXT("0123456789 bpmBPM/");
			return ValidChars.Contains(InChar);
		}
	};

	bAuditionTempo = InArgs._AuditionTempo;

	if (InArgs._UseSpinBoxStyle)
	{
		ChildSlot
		[
			SNew(SSpinBox<float>)
			.Style(&FAppStyle::GetWidgetStyle<FSpinBoxStyle>("Sequencer.HyperlinkSpinBox"))
			.TypeInterface(MakeShared<FNumericInterfaceBPM>())
			.OnValueCommitted_Lambda([this](float Value, ETextCommit::Type) { this->SetValue(Value); })
			.OnValueChanged(this, &SSequencerMusicModeTempoEntryBox::SetValue)
			.MinValue(1.0)
			.MaxValue(999.0)
			.Value(this, &SSequencerMusicModeTempoEntryBox::GetValue)
			.ToolTipText(LOCTEXT("AuditionTempoSpinBoxToolTip", "Right Click For Authored Tempo"))
		];
	}
	else
	{
		ChildSlot
		[
			SNew(SSpinBox<float>)
			//.Style(&FAppStyle::GetWidgetStyle<FSpinBoxStyle>("Sequencer.HyperlinkSpinBox"))
			.TypeInterface(MakeShared<FNumericInterfaceBPM>())
			.OnValueCommitted_Lambda([this](float Value, ETextCommit::Type) { this->SetValue(Value); })
			.OnValueChanged(this, &SSequencerMusicModeTempoEntryBox::SetValue)
			.MinValue(1.0)
			.MaxValue(999.0)
			.Value(this, &SSequencerMusicModeTempoEntryBox::GetValue)
		];
	}
}

FReply SSequencerMusicModeTempoEntryBox::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (!bAuditionTempo || MouseEvent.GetEffectingButton() != EKeys::RightMouseButton)
	{
		return SCompoundWidget::OnMouseButtonDown(MyGeometry, MouseEvent);
	}
	else
	{
		TSharedPtr<ISequencer>   Sequencer         = WeakSequencer.Pin();
		UMovieScene*             FocusedMovieScene = Sequencer.IsValid() ? Sequencer->GetFocusedMovieSceneSequence()->GetMovieScene() : nullptr;
		UMovieSceneMusicalClock* MusicalClock      = FocusedMovieScene ? FocusedMovieScene->GetCustomClockAs<UMovieSceneMusicalClock>() : nullptr;
		if (MusicalClock)
		{
			MusicalClock->SetAuditionTempo(MusicalClock->MusicMap->GetInitialTempo());
			return FReply::Handled();
		}
		return FReply::Unhandled();
	}
}

void SSequencerMusicModeTempoEntryBox::OnTempoTextCommitted(const FText& NewValue, ETextCommit::Type)
{
	float NewTempo = FCString::Atof(*(NewValue.ToString()));
	SetValue(NewTempo);
}

float SSequencerMusicModeTempoEntryBox::GetValue() const
{
	TSharedPtr<ISequencer>   Sequencer         = WeakSequencer.Pin();
	UMovieScene*             FocusedMovieScene = Sequencer.IsValid() ? Sequencer->GetFocusedMovieSceneSequence()->GetMovieScene() : nullptr;
	UMovieSceneMusicalClock* MusicalClock      = FocusedMovieScene ? FocusedMovieScene->GetCustomClockAs<UMovieSceneMusicalClock>() : nullptr;

	if (!MusicalClock)
	{
		return 0.0;
	}
	else if (bAuditionTempo)
	{
		return MusicalClock->GetAuditionTempo();
	}
	else if (MusicalClock->MusicMap)
	{
		return MusicalClock->MusicMap->TempoMap[0].Bpm();
	}
	return 0.0;
}

void SSequencerMusicModeTempoEntryBox::SetValue(float NewTempo)
{
	if (NewTempo <= 0.0f || NewTempo > 999.0f)
	{
		return;
	}

	TSharedPtr<ISequencer>   Sequencer         = WeakSequencer.Pin();
	UMovieScene*             FocusedMovieScene = Sequencer.IsValid() ? Sequencer->GetFocusedMovieSceneSequence()->GetMovieScene() : nullptr;
	UMovieSceneMusicalClock* MusicalClock      = FocusedMovieScene ? FocusedMovieScene->GetCustomClockAs<UMovieSceneMusicalClock>() : nullptr;

	if (!MusicalClock)
	{
		return;
	}

	if (bAuditionTempo)
	{
		if (MusicalClock->GetAuditionTempo() != NewTempo)
		{
			FScopedTransaction ScopedTransaction(FText(LOCTEXT("SetAuditionTempo", "Set Audition Tempo")));

			MusicalClock->Modify();
			MusicalClock->SetAuditionTempo(NewTempo);
		}
	}
	else if (!MusicalClock->MusicMap || MusicalClock->MusicMap->IsEmpty() || MusicalClock->MusicMap->TempoMap[0].Bpm() != NewTempo)
	{
		FScopedTransaction ScopedTransaction(FText(LOCTEXT("SetMusicModeTempo", "Set tempo")));

		MusicalClock->Modify();

		UFrameBasedMusicMap* NewMusicMap = NewObject<UFrameBasedMusicMap>(MusicalClock, NAME_None, RF_Transactional);
		NewMusicMap->SetFrameResolution(FocusedMovieScene->GetTickResolution());
		NewMusicMap->Init(NewTempo, MusicalClock->MusicMap->GetInitialTimeSignature());

		// This will remap from the old to the new map
		UE::MovieScene::TimeHelpers::MigrateFrameTimes(FFrameBasedMusicMapRetimer(MusicalClock->MusicMap, NewMusicMap), FocusedMovieScene);
		MusicalClock->MusicMap = NewMusicMap;
	}
}


#undef LOCTEXT_NAMESPACE