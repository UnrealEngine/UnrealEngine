// Copyright Epic Games, Inc. All Rights Reserved.

#include "FrameBasedMusicMap.h"
#include "FrameNumberDisplayFormat.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IKeyArea.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "MovieScene.h"
#include "MovieSceneMusicalClock.h"
#include "MusicalModeClockExtension.h"
#include "MVVM/Selection/Selection.h"
#include "MVVM/ViewModels/SequenceModel.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "ScopedTransaction.h"
#include "SequencerSettings.h"
#include "SequencerToolMenuContext.h"
#include "SSequencerMusicModeCombo.h"
#include "ToolMenus.h"


UE_SEQUENCER_DEFINE_VIEW_MODEL_TYPE_ID(UE::Sequencer::FMusicalModeClockFactoryExtension)
UE_SEQUENCER_DEFINE_VIEW_MODEL_TYPE_ID(UE::Sequencer::FMusicalModeClockExtension)

class FMusicalModelEditorModule
	: public IModuleInterface
{
public:

	virtual void StartupModule() override
	{
		using namespace UE::Sequencer;

		ExtendSequencerToolbar();
		ExtendClockSourceMenu();
		ExtendTimeDisplayFormatMenu();
		ExtendKeyMenus();
		ExtendTransportControls();

		FSequenceModel::CreateExtensionsEvent.AddRaw(this, &FMusicalModelEditorModule::ExtendSequenceModel);
	}


	void ExtendSequenceModel(TSharedPtr<UE::Sequencer::FEditorViewModel>, TSharedPtr<UE::Sequencer::FSequenceModel> SequenceModel)
	{
		using namespace UE::Sequencer;
		SequenceModel->AddDynamicExtension(FMusicalModeClockFactoryExtension::ID);
	}

	void ExtendSequencerToolbar()
	{
		FToolMenuOwnerScoped OwnerScoped(this);

		UToolMenu* ToolMenu = UToolMenus::Get()->ExtendMenu("Sequencer.MainToolBar");

		ToolMenu->AddDynamicSection("MusicModeTempo", FNewToolMenuDelegate::CreateLambda([this](UToolMenu* InMenu)
		{
			USequencerToolMenuContext* ContextObject = InMenu->FindContext<USequencerToolMenuContext>();
			TWeakPtr<ISequencer>       WeakSequencer = ContextObject ? ContextObject->WeakSequencer : nullptr;
			TSharedPtr<ISequencer>     Sequencer     = WeakSequencer.Pin();
			if (!Sequencer)
			{
				return;
			}
			
			FToolMenuEntry MusicModeEntry = FToolMenuEntry::InitWidget(
			   "MusicMode",
			   SNew(SSequencerMusicModeCombo, Sequencer)
				.Visibility_Lambda([=]()
				{
					TSharedPtr<ISequencer>   Sequencer    = WeakSequencer.Pin();
					UMovieScene*             MovieScene   = Sequencer ? Sequencer->GetFocusedMovieSceneSequence()->GetMovieScene() : nullptr;
					UMovieSceneMusicalClock* MusicalClock = MovieScene ? MovieScene->GetCustomClockAs<UMovieSceneMusicalClock>() : nullptr;
					return MusicalClock == nullptr ? EVisibility::Collapsed : EVisibility::Visible; 
				}),
			   NSLOCTEXT("MusicMode", "MusicMode", "MusicMode")
			);
			MusicModeEntry.StyleNameOverride = "SequencerToolbar";
			FToolMenuSection& Section = InMenu->AddSection("Snapping");
			Section.AddEntry(MusicModeEntry);
			Section.AddSeparator(NAME_None);
		}), FToolMenuInsert("Snapping", EToolMenuInsertType::Before));
	}

	void ExtendClockSourceMenu()
	{
		FToolMenuOwnerScoped OwnerScoped(this);

		UToolMenu* ToolMenu = UToolMenus::Get()->ExtendMenu("Sequencer.PlayRateCombo.ClockSource");
		ToolMenu->AddDynamicSection("MusicModeTempo", FNewToolMenuDelegate::CreateLambda([this](UToolMenu* InMenu)
			{
				USequencerClockSourceMenuContext* ContextObject = InMenu->FindContext<USequencerClockSourceMenuContext>();
				TWeakPtr<ISequencer>              WeakSequencer = ContextObject ? ContextObject->WeakSequencer : nullptr;
				TSharedPtr<ISequencer>            Sequencer     = WeakSequencer.Pin();
				if (!Sequencer)
				{
					return;
				}
				FToolUIActionChoice SetMusicClockAction(FUIAction(FExecuteAction::CreateLambda([=]()
					{
						TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin();
						UMovieSceneSequence* MovieSceneSequence = Sequencer ? Sequencer->GetFocusedMovieSceneSequence() : nullptr;
						UMovieScene* MovieScene = MovieSceneSequence ? MovieSceneSequence->GetMovieScene() : nullptr;
						if (!MovieScene)
						{
							return;
						}
						UMovieSceneMusicalClock* MusicalClock = NewObject<UMovieSceneMusicalClock>(MovieScene, NAME_None, RF_Transactional);
						MusicalClock->CreateSimpleMusicMap(120.0f, { 4, 4 });
						FScopedTransaction ScopedTransaction(FText(NSLOCTEXT("MusicMode", "EnableMusicMode", "Set Sequence Clock To Musical")));
						MovieScene->Modify();
						MovieScene->SetCustomClock(MusicalClock);
						Sequencer->GetSequencerSettings()->SetFlags(RF_Transactional);
						Sequencer->GetSequencerSettings()->Modify();
						Sequencer->GetSequencerSettings()->SetTimeDisplayFormat(EFrameNumberDisplayFormats::Custom);
					})));
				FToolMenuEntry SetMusicClock = FToolMenuEntry::InitMenuEntry(
					"MusicClockWidget",
					NSLOCTEXT("MusicMode", "MusicClockMenuItem", "Musical Clock"),
					NSLOCTEXT("MusicMode", "MusicClockMenuItem_ToolTip", "Puts the sequence in 'music mode'"),
					FSlateIcon(),
					SetMusicClockAction,
					EUserInterfaceActionType::RadioButton);
				InMenu->AddMenuEntry("ClockSourceMusicalClock", SetMusicClock);
			}));
	}

	void ExtendKeyMenus()
	{
		FToolMenuOwnerScoped OwnerScoped(this);

		UToolMenu* ToolMenu = UToolMenus::Get()->ExtendMenu("Sequencer.KeyContextMenu");

		ToolMenu->AddDynamicSection(NAME_None, FNewToolMenuDelegate::CreateLambda([this](UToolMenu* InMenu)
		{
			USequencerToolMenuContext* ContextObject     = InMenu->FindContext<USequencerToolMenuContext>();
			TWeakPtr<ISequencer>       WeakSequencer     = ContextObject ? ContextObject->WeakSequencer : nullptr;
			TSharedPtr<ISequencer>     Sequencer         = WeakSequencer.Pin();
			UMovieScene*               FocusedMovieScene = Sequencer ? Sequencer->GetFocusedMovieSceneSequence()->GetMovieScene() : nullptr;
			UMovieSceneMusicalClock*   MusicalClock      = FocusedMovieScene ? FocusedMovieScene->GetCustomClockAs<UMovieSceneMusicalClock>() : nullptr;

			if (MusicalClock && MusicalClock->MusicMap && !MusicalClock->MusicMap->IsEmpty() && Sequencer->GetViewModel()->GetSelection()->KeySelection.Num() > 0)
			{
				FToolMenuSection& QuantizeDivisionsSection = InMenu->AddSection(TEXT("Quantize"));
				FToolMenuEntry& SubMenu = QuantizeDivisionsSection.AddSubMenu(
					TEXT("Divisions"),
					NSLOCTEXT("MusicMode", "KeyQuantizeTime", "Quantize Key Time"),
					NSLOCTEXT("MusicMode", "KeyQuantizeTimeTooltip", "Quantize the key time to a musical subdivision"),
					FNewToolMenuDelegate::CreateLambda([this, WeakSequencer](UToolMenu* InSubMenu)
						{
							FName Name = TEXT("Entry");
							for (TSharedPtr<int32>& Item : FrameBasedMusicMap::QuantizationOptionsSource)
							{
								const int32 QunatizationInterval = *Item;
								Name.SetNumber(QunatizationInterval);
						
								FToolMenuEntry MenuEntry = FToolMenuEntry::InitMenuEntry(Name,
									FrameBasedMusicMap::GetQuantizationName(*Item),
									FText(),
									FSlateIcon(),
									FToolUIActionChoice(FUIAction(FExecuteAction::CreateRaw(this, &FMusicalModelEditorModule::QuantizeSelectedKeyTimes, WeakSequencer, QunatizationInterval))));
								InSubMenu->AddMenuEntry(NAME_None, MenuEntry);
							}
						})
				);
			}
		}), FToolMenuInsert("Keys", EToolMenuInsertType::After));
	}

	void ExtendTimeDisplayFormatMenu()
	{
		UToolMenu* ToolMenu = UToolMenus::Get()->ExtendMenu("Sequencer.TimeDisplayMenu");

		ToolMenu->AddDynamicSection(NAME_None, FNewToolMenuDelegate::CreateLambda([](UToolMenu* InMenu)
		{
			USequencerToolMenuContext* ContextObject = InMenu->FindContext<USequencerToolMenuContext>();
			TWeakPtr<ISequencer>       WeakSequencer = ContextObject ? ContextObject->WeakSequencer : nullptr;
			TSharedPtr<ISequencer>     Sequencer     = WeakSequencer.Pin();
			if (!Sequencer)
			{
				return;
			}

			UMovieSceneSequence*     FocusedSequence   = Sequencer->GetFocusedMovieSceneSequence();
			UMovieScene*             FocusedMovieScene = FocusedSequence ? FocusedSequence->GetMovieScene() : nullptr;
			UMovieSceneMusicalClock* MusicalClock      = FocusedMovieScene ? FocusedMovieScene->GetCustomClockAs<UMovieSceneMusicalClock>() : nullptr;

			USequencerSettings* Settings = Sequencer->GetSequencerSettings();

			if (MusicalClock)
			{
				FToolMenuEntry Entry = FToolMenuEntry::InitMenuEntry(
					"BarseAndBeats",
					NSLOCTEXT("MusicMode", "BarsBeatsText", "Bars : Beats"),
					NSLOCTEXT("MusicMode", "BarsBeatsText_ToolTip", "Show time as Bars : Beats at the current tempo"),
					FSlateIcon(),
					FToolUIActionChoice(
						FUIAction(
							FExecuteAction::CreateLambda([MusicalClock, Settings]{ MusicalClock->bDisplayFramesAsBarsBeats = true; Settings->SetTimeDisplayFormat(EFrameNumberDisplayFormats::Custom); }),
							FCanExecuteAction(),
							FIsActionChecked::CreateLambda([MusicalClock, Settings] { return MusicalClock->bDisplayFramesAsBarsBeats && Settings->GetTimeDisplayFormat() == EFrameNumberDisplayFormats::Custom; })
						)
					),
					EUserInterfaceActionType::RadioButton
				);
				InMenu->AddMenuEntry(NAME_None, Entry);
			}
		}), FToolMenuInsert("DefaultFormats", EToolMenuInsertType::After));
	}

	void ExtendTransportControls()
	{
		FToolMenuOwnerScoped OwnerScoped(this);
		UToolMenu* TransportControlsRight = UToolMenus::Get()->ExtendMenu("Sequencer.TransportControls.Right");

		TransportControlsRight->AddDynamicSection("MusicModeTempo", FNewToolMenuDelegate::CreateStatic([](UToolMenu* InMenu)
		{
			USequencerToolMenuContext* ContextObject = InMenu->FindContext<USequencerToolMenuContext>();
			TWeakPtr<ISequencer>       WeakSequencer = ContextObject ? ContextObject->WeakSequencer : nullptr;
			TSharedPtr<ISequencer>     Sequencer     = WeakSequencer.Pin();
			if (Sequencer)
			{
				TSharedRef<SWidget> Widget = SNew(SSequencerMusicModeTempoEntryBox, WeakSequencer)
					.UseSpinBoxStyle(true)
					.AuditionTempo(true)
					.Visibility_Lambda([WeakSequencer]()
					{
						TSharedPtr<ISequencer> Sequencer          = WeakSequencer.Pin();
						UMovieSceneSequence*   MovieSceneSequence = Sequencer ? Sequencer->GetRootMovieSceneSequence() : nullptr;
						UMovieScene*           MovieScene         = MovieSceneSequence ? MovieSceneSequence->GetMovieScene() : nullptr;
						if (!MovieScene || MovieScene->GetCustomClockAs<UMovieSceneMusicalClock>() == nullptr)
						{
							return EVisibility::Hidden;
						}
						return EVisibility::Visible;
					});
				InMenu->AddMenuEntry(NAME_None, FToolMenuEntry::InitWidget("MusicModeTempo", Widget, FText()));
			}
		}));
	}

	virtual void ShutdownModule() override
	{
	}

	void QuantizeSelectedKeyTimes(TWeakPtr<ISequencer> WeakSequencer, int32 QuantizationInterval)
	{
		using namespace UE::Sequencer;

		TSharedPtr<ISequencer>   Sequencer         = WeakSequencer.Pin();
		UMovieScene*             FocusedMovieScene = Sequencer ? Sequencer->GetFocusedMovieSceneSequence()->GetMovieScene() : nullptr;
		UMovieSceneMusicalClock* MusicalClock      = FocusedMovieScene ? FocusedMovieScene->GetCustomClockAs<UMovieSceneMusicalClock>() : nullptr;

		if (!MusicalClock || !MusicalClock->MusicMap)
		{
			return;
		}

		bool bAnythingChanged = false;

		FScopedTransaction SetKeyTimeTransaction(NSLOCTEXT("Sequencer", "SetKeyTime_Transaction", "Set Key Time"));
		const FKeySelection& KeySelection = Sequencer->GetViewModel()->GetSelection()->KeySelection;
		for (FKeyHandle Key : KeySelection)
		{
			TSharedPtr<FChannelModel> Channel = KeySelection.GetModelForKey(Key);
			UMovieSceneSection* Section = Channel ? Channel->GetSection() : nullptr;
			if (Channel && Section)
			{
				if (Section->TryModify())
				{
					FFrameTime FrameTime = Channel->GetKeyArea()->GetKeyTime(Key);
					FMusicalTime MusicalTime = MusicalClock->MusicMap->GetMusicalTime(FrameTime);
					FMusicalTime QuantizedMusicalTime = MusicalClock->MusicMap->Quantize(MusicalTime, QuantizationInterval);
					FrameTime = MusicalClock->MusicMap->GetFrameTime(QuantizedMusicalTime);
					Channel->GetKeyArea()->SetKeyTime(Key, FrameTime.GetFrame());
					bAnythingChanged = true;
					Section->ExpandToFrame(FrameTime.GetFrame());
				}
			}
		}

		if (bAnythingChanged)
		{
			Sequencer->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::TrackValueChanged);
		}
	}
};


IMPLEMENT_MODULE(FMusicalModelEditorModule, MusicalModeEditor);

