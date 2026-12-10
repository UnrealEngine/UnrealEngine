// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckInputDisplay.h"
#include "PlayCheckBurstManager.h"
#include "PlayCheckDriveManager.h"
#include "PlayCheckModule.h"
#include "PlayCheckOverlayRegistry.h"
#include "PlayCheckPlayers.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/PackageName.h"
#include "Slate/SGameLayerManager.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SDPIScaler.h"

namespace PlayCheckInputDisplay
{
	TAutoConsoleVariable<int32> CVarInputDisplay(
		TEXT("capture.InputDisplay"),
		1,
		TEXT("PlayCheck's live input display, the one global switch (Python: SetInputDisplay). 1 (default): while PlayCheck ")
		TEXT("drives a player, that player's own window shows every input it can trigger, lit as PlayCheck drives them. 0: off, ")
		TEXT("except during a capture that films it with input_burn_in, which shows it in every filmed window PlayCheck drives, ")
		TEXT("listing only the inputs that capture has used."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarAfterEffectFrames(
		TEXT("capture.InputDisplay.AfterEffectFrames"),
		5,
		TEXT("How many frames of footage the faint after-effect of an input change lasts in the input display (0..30, default 5). ")
		TEXT("Live, a frame is one the Realtime recorder filming that window fed, for a change it recorded, else 1/capture.InputDisplay.NominalFps."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarNominalFps(
		TEXT("capture.InputDisplay.NominalFps"),
		30,
		TEXT("The frame rate the live input display times strikes and after-effects at when no Realtime capture films that ")
		TEXT("window (1..240, default 30)."),
		ECVF_Default);

	TAutoConsoleVariable<float> CVarHoldSeconds(
		TEXT("capture.InputDisplay.HoldSeconds"),
		2.0f,
		TEXT("How long the live input display stays up once PlayCheck stops driving a player and the last after-effect has played ")
		TEXT("out (0..10 seconds, default 2), so a short drive does not flash it on and off. A new drive within it keeps the same display."),
		ECVF_Default);

	TAutoConsoleVariable<float> CVarFadeSeconds(
		TEXT("capture.InputDisplay.FadeSeconds"),
		0.25f,
		TEXT("How long the live input display takes to fade out once capture.InputDisplay.HoldSeconds has passed (0..2 seconds, ")
		TEXT("default 0.25). A new input makes it fully opaque again at once."),
		ECVF_Default);

	// Above anything a project adds to the viewport, so no game widget covers the display.
	constexpr int32 InputDisplayZOrder = 10000;

	// Ticks between polls of a shown player's mapped actions: a game can apply a mapping context after its pawn spawns.
	constexpr int32 ActionPollTicks = 30;

	// One input the display could show, from the player's drivable inputs or its record.
	struct FInputCandidate
	{
		FPlayCheckRecordedInputDesc Desc;
		// The record's index of the input; INDEX_NONE for a polled one.
		int32 RecordIndex = INDEX_NONE;
	};
}

struct FPlayCheckInputDisplay::FLastEvent
{
	EPlayCheckInputEventKind Kind = EPlayCheckInputEventKind::Press;
	FVector Value = FVector::ZeroVector;
	double WallSeconds = 0.0;

	// The frames a Realtime recorder filming the window had fed when the display first saw the event, and the run that
	// recorder belongs to; INDEX_NONE when none was filming it.
	int32 RecordedFrame = INDEX_NONE;
	uint64 RecordedRunToken = 0;
};

// One per record entry. DisplayIndex is the control the entry is drawn on, INDEX_NONE for a driven key folded into the
// actions it reaches; ReachingKey is set for a game reading.
struct FPlayCheckInputDisplay::FRecordedInputView
{
	int32 DisplayIndex = INDEX_NONE;
	FString ReachingKey;

	// The entry's latest event, and its latest press or change.
	TOptional<FLastEvent> LastEvent;
	TOptional<FLastEvent> LastStrikeEvent;

	// The latest event's strike and after-effect have played out. They stay out until the entry's next event, however its
	// timing changes meanwhile (a capture starting or ending switches the clock it is counted on).
	bool bEffectEnded = false;
};

struct FPlayCheckInputDisplay::FDisplayedInput
{
	// Its label is filled in when the Deck's content is built.
	FPlayCheckDeckControl Control;
	FString Path;

	// A driven key with a control of its own, since it reaches no action.
	bool bKey = false;
};

struct FPlayCheckInputDisplay::FPlayerDisplay
{
	int32 PlayerNumber = INDEX_NONE;
	TWeakObjectPtr<UGameViewportClient> ViewportClient;
	TWeakObjectPtr<UWorld> World;

	// The registered overlay: an SDPIScaler undoing the game's UI scale, holding the anchoring SBox, holding the Deck.
	TSharedPtr<SWidget> Overlay;
	TSharedPtr<SBox> AnchorBox;
	TSharedPtr<SPlayCheckInputDeck> Deck;

	// In the order they were first seen. Nothing is removed or reordered while the overlay lives, but that a capture starting
	// to film it with input_burn_in empties the list.
	TArray<FDisplayedInput> Inputs;

	// The run filming the player with input_burn_in, whose used inputs are the only ones listed; 0 when none does.
	uint64 FilmingRunToken = 0;

	// What the Deck was last given, to rebuild its content only when something changed.
	bool bContentSet = false;
	TArray<FPlayCheckDeckControl> ShownControls;
	FPlayCheckDeckSettings ShownSettings;
	FVector2f ShownAvailableSize = FVector2f::ZeroVector;
	// The view state the Deck was last given, parallel to ShownControls.
	FPlayCheckDeckViewState ShownViewState;

	TSet<int32> SeenDriveIds;
	int32 TicksSincePoll = 0;

	// The record as the display last read it: its world, how many drives it held when its entries were last merged (each
	// entry it gains comes with a drive), a view of each of its entries, and the Sequence of the newest event read.
	FString RecordWorld;
	int32 MergedRecordDriveCount = INDEX_NONE;
	TArray<FRecordedInputView> RecordedViews;
	uint64 ReadEventSequence = 0;

	// A strike or after-effect was drawn on the last update: the overlay's tail once no drive runs.
	bool bEffectsShown = false;

	// When the overlay last went idle (no drive running, no effect drawn and no Realtime capture filming the player); unset
	// while busy. Once it has been idle for capture.InputDisplay.HoldSeconds it fades out over
	// capture.InputDisplay.FadeSeconds, then goes.
	TOptional<double> IdleSinceSeconds;

	// The engine frame the overlay last became fully opaque on: shown, or a fade cut short.
	uint64 OpaqueSinceFrame = 0;

	// Makes the overlay fully opaque at once, cutting short a fade it was in.
	void MakeOpaque()
	{
		if (Overlay->GetRenderOpacity() < 1.0f)
		{
			Overlay->SetRenderOpacity(1.0f);
			OpaqueSinceFrame = GFrameCounter;
			UE_LOGF(LogPlayCheck, Verbose, "input display on player %d: opaque again, its fade cut short", PlayerNumber);
		}
	}
};

FPlayCheckInputDisplay::FPlayCheckInputDisplay() = default;

FPlayCheckInputDisplay::~FPlayCheckInputDisplay()
{
	ensureMsgf(Displays.IsEmpty(), TEXT("FPlayCheckInputDisplay destroyed with %d overlay(s) still shown -- Reset was not called"), Displays.Num());
}

void FPlayCheckInputDisplay::Tick()
{
	using namespace PlayCheckInputDisplay;
	const FPlayCheckDriveManager& DriveManager = FPlayCheckModule::GetDriveManager();
	const FPlayCheckInputRecorder& Recorder = DriveManager.GetInputRecorder();

	TMap<int32, TArray<int32>> DriveIdsByPlayer;
	for (const FPlayCheckActiveDriveInfo& Drive : DriveManager.GetActiveDrives())
	{
		DriveIdsByPlayer.FindOrAdd(Drive.Player.Number).Add(Drive.DriveId);
	}
	// A player whose record changed since the last tick was driven on it, even by a drive that has already ended: a one-tick
	// press begins and finishes before this tick sees it running.
	for (const int32 PlayerNumber : Recorder.GetRecordedPlayers())
	{
		const uint32 Revision = Recorder.GetRevision(PlayerNumber);
		const uint32* const SeenRevision = SeenRecordRevisions.Find(PlayerNumber);
		if (SeenRevision == nullptr || *SeenRevision != Revision)
		{
			SeenRecordRevisions.Add(PlayerNumber, Revision);
			DriveIdsByPlayer.FindOrAdd(PlayerNumber);
		}
	}
	// A player whose drives have all ended is told again why its display is not shown when it is next driven.
	for (TMap<int32, FString>::TIterator It = NotShownReasons.CreateIterator(); It; ++It)
	{
		if (!DriveIdsByPlayer.Contains(It.Key()))
		{
			It.RemoveCurrent();
		}
	}
	if (DriveIdsByPlayer.IsEmpty() && Displays.IsEmpty())
	{
		return;
	}

	const FPlayCheckLiveInputDisplayDemand Demand = FPlayCheckModule::Get().GetLiveInputDisplayDemand();
	const FPlayCheckDeckSettings Settings = FPlayCheckDeckSettings::FromConsoleVariables();
	const bool bSwitchedOn = CVarInputDisplay.GetValueOnGameThread() != 0;
	const double HoldSeconds = FMath::Clamp(CVarHoldSeconds.GetValueOnGameThread(), 0.0f, 10.0f);
	const double FadeSeconds = FMath::Clamp(CVarFadeSeconds.GetValueOnGameThread(), 0.0f, 2.0f);
	const double NowSeconds = FPlatformTime::Seconds();

	TArray<int32> PlayerNumbers;
	DriveIdsByPlayer.GetKeys(PlayerNumbers);
	for (const TPair<int32, TUniquePtr<FPlayerDisplay>>& Pair : Displays)
	{
		PlayerNumbers.AddUnique(Pair.Key);
	}
	PlayerNumbers.Sort();

	for (const int32 PlayerNumber : PlayerNumbers)
	{
		const TArray<int32>* const DriveIds = DriveIdsByPlayer.Find(PlayerNumber);
		const FPlayCheckPlayerInputRecord* const Record = Recorder.FindRecord(PlayerNumber);
		if (!bSwitchedOn && !Demand.ForcedPlayers.Contains(PlayerNumber))
		{
			if (Displays.Contains(PlayerNumber))
			{
				Hide(PlayerNumber, TEXT("switched off"));
			}
			if (DriveIds != nullptr)
			{
				NoteNotShown(PlayerNumber, TEXT("switched off (capture.InputDisplay is 0 and no Realtime capture with input_burn_in films it)"));
			}
			continue;
		}

		if (DriveIds == nullptr)
		{
			// Not driven any more: the overlay stays until the last change's after-effect has played out, the drive's final
			// release included, and no Realtime capture films the player, so a clip never loses it partway; then for the hold.
			FPlayerDisplay& Display = *Displays.FindChecked(PlayerNumber);
			if (!Display.ViewportClient.IsValid())
			{
				Hide(PlayerNumber, TEXT("its viewport went away"));
				continue;
			}
			FPlayCheckPlayer Player;
			FString Error;
			if (!UE::PlayCheck::ResolvePlayer(PlayerNumber, Player, Error))
			{
				Hide(PlayerNumber, TEXT("it is not a live player"));
				continue;
			}
			if (Player.ViewportClient != Display.ViewportClient)
			{
				Hide(PlayerNumber, TEXT("its viewport changed"));
				continue;
			}
			if (Player.RenderMode == EPlayCheckRenderMode::Headless)
			{
				Hide(PlayerNumber, TEXT("its render mode is Headless"));
				continue;
			}
			const bool bInputsChanged = RefreshInputs(Display, &Player, false, Record, Demand);
			UpdateContent(Display, Settings, bInputsChanged);
			UpdateViewState(Display, Record, Demand, NowSeconds);
			if (Display.bEffectsShown || Demand.RecordedFramesByPlayer.Contains(PlayerNumber))
			{
				Display.IdleSinceSeconds.Reset();
				Display.MakeOpaque();
				continue;
			}
			if (!Display.IdleSinceSeconds.IsSet())
			{
				Display.IdleSinceSeconds = NowSeconds;
			}
			const double IdleSeconds = NowSeconds - Display.IdleSinceSeconds.GetValue();
			if (IdleSeconds >= HoldSeconds + FadeSeconds)
			{
				Hide(PlayerNumber, TEXT("no drive running"));
				continue;
			}
			if (IdleSeconds <= HoldSeconds)
			{
				// Opaque again when the hold was lengthened mid-fade.
				Display.MakeOpaque();
				continue;
			}
			if (Display.Overlay->GetRenderOpacity() == 1.0f)
			{
				UE_LOGF(LogPlayCheck, Verbose, "input display on player %d: idle for %.2fs, fading out over %.2fs", PlayerNumber, IdleSeconds, FadeSeconds);
			}
			Display.Overlay->SetRenderOpacity(static_cast<float>(1.0 - (IdleSeconds - HoldSeconds) / FadeSeconds));
			continue;
		}

		FPlayCheckPlayer Player;
		FString Error;
		const bool bResolved = UE::PlayCheck::ResolvePlayer(PlayerNumber, Player, Error);
		const TCHAR* NotShownReason = nullptr;
		if (!bResolved)
		{
			NotShownReason = TEXT("it is not a live player");
		}
		else if (!Player.HasViewport())
		{
			NotShownReason = TEXT("it has no viewport");
		}
		else if (Player.RenderMode == EPlayCheckRenderMode::Headless)
		{
			NotShownReason = TEXT("its render mode is Headless");
		}
		if (NotShownReason != nullptr)
		{
			if (Displays.Contains(PlayerNumber))
			{
				Hide(PlayerNumber, NotShownReason);
			}
			NoteNotShown(PlayerNumber, bResolved ? FString(NotShownReason) : FString::Printf(TEXT("%s (%s)"), NotShownReason, *Error));
			continue;
		}

		if (const TUniquePtr<FPlayerDisplay>* const Existing = Displays.Find(PlayerNumber);
			Existing != nullptr && (*Existing)->ViewportClient != Player.ViewportClient)
		{
			Hide(PlayerNumber, TEXT("its viewport changed"));
		}
		const bool bNewDisplay = !Displays.Contains(PlayerNumber);
		FPlayerDisplay& Display = bNewDisplay ? Show(Player) : *Displays.FindChecked(PlayerNumber);
		bool bNewDrive = false;
		for (const int32 DriveId : *DriveIds)
		{
			bool bAlreadySeen = false;
			Display.SeenDriveIds.Add(DriveId, &bAlreadySeen);
			bNewDrive |= !bAlreadySeen;
		}
		const bool bPollActions = bNewDisplay || bNewDrive || ++Display.TicksSincePoll >= ActionPollTicks;
		if (bPollActions)
		{
			Display.TicksSincePoll = 0;
		}
		const bool bInputsChanged = RefreshInputs(Display, &Player, bPollActions, Record, Demand);
		UpdateContent(Display, Settings, bInputsChanged);
		UpdateViewState(Display, Record, Demand, NowSeconds);
		Display.IdleSinceSeconds.Reset();
		Display.MakeOpaque();
		NotShownReasons.Remove(PlayerNumber);
		if (bNewDisplay)
		{
			const FString ShownLabels = FString::JoinBy(Display.ShownControls, TEXT(", "), [](const FPlayCheckDeckControl& Control) { return Control.Label; });
			UE_LOGF(LogPlayCheck, Log, "input display shown on player %d: %d control(s) (%ls)%ls", PlayerNumber, Display.Inputs.Num(), *ShownLabels,
				bSwitchedOn ? TEXT("") : TEXT(" (forced on by a Realtime capture with input_burn_in)"));
		}
	}
}

FPlayCheckInputDisplay::FPlayerDisplay& FPlayCheckInputDisplay::Show(const FPlayCheckPlayer& Player)
{
	using namespace PlayCheckInputDisplay;
	UGameViewportClient* const ViewportClient = Player.ViewportClient.Get();
	check(ViewportClient);
	const TSharedPtr<SGameLayerManager> GameLayerManager = StaticCastSharedPtr<SGameLayerManager>(ViewportClient->GetGameLayerManager());
	check(GameLayerManager.IsValid());
	const TWeakPtr<SGameLayerManager> WeakGameLayerManager = GameLayerManager;

	TUniquePtr<FPlayerDisplay> Display = MakeUnique<FPlayerDisplay>();
	Display->PlayerNumber = Player.Number;
	Display->ViewportClient = ViewportClient;
	Display->World = Player.World;
	Display->Deck = SNew(SPlayCheckInputDeck);
	Display->AnchorBox = SNew(SBox)
		[
			Display->Deck.ToSharedRef()
		];
	// The scaler undoes the game layer's resolution-based UI scale, so the Deck is laid out in the viewport's own pixels.
	const TSharedRef<SWidget> Overlay = SNew(SDPIScaler)
		.DPIScale_Lambda([WeakGameLayerManager]()
		{
			// The overlay lives in the game layer's own hierarchy, so the layer outlives every paint of it.
			const TSharedPtr<SGameLayerManager> PinnedGameLayerManager = WeakGameLayerManager.Pin();
			check(PinnedGameLayerManager.IsValid());
			return 1.0f / PinnedGameLayerManager->GetGameViewportUIScale();
		})
		[
			Display->AnchorBox.ToSharedRef()
		];
	// Set once and never bound: the overlay registry hides it while a show-UI frame is painted and puts this value back.
	Overlay->SetVisibility(EVisibility::HitTestInvisible);
	ViewportClient->AddViewportWidgetContent(Overlay, InputDisplayZOrder);
	FPlayCheckModule::GetOverlayRegistry().RegisterOverlay(*ViewportClient, Overlay);
	Display->Overlay = Overlay;
	Display->OpaqueSinceFrame = GFrameCounter;
	return *Displays.Add(Player.Number, MoveTemp(Display));
}

void FPlayCheckInputDisplay::Hide(const int32 PlayerNumber, const TCHAR* const Reason)
{
	TUniquePtr<FPlayerDisplay> Display;
	const bool bRemoved = Displays.RemoveAndCopyValue(PlayerNumber, Display);
	check(bRemoved);
	const TSharedRef<SWidget> Overlay = Display->Overlay.ToSharedRef();
	// A viewport client that has gone took the overlay with it, and the registry drops its dead entry itself.
	UGameViewportClient* const ViewportClient = Display->ViewportClient.Get();
	if (ViewportClient != nullptr)
	{
		FPlayCheckModule::GetOverlayRegistry().UnregisterOverlay(Overlay);
		ViewportClient->RemoveViewportWidgetContent(Overlay);
	}
	UE_LOGF(LogPlayCheck, Log, "input display hidden on player %d: %ls (%d control(s))", PlayerNumber, Reason, Display->Inputs.Num());
}

void FPlayCheckInputDisplay::NoteNotShown(const int32 PlayerNumber, const FString& Reason)
{
	const FString* const Previous = NotShownReasons.Find(PlayerNumber);
	if (Previous != nullptr && *Previous == Reason)
	{
		return;
	}
	NotShownReasons.Add(PlayerNumber, Reason);
	UE_LOGF(LogPlayCheck, Log, "input display not shown on player %d: %ls", PlayerNumber, *Reason);
}

bool FPlayCheckInputDisplay::RefreshInputs(FPlayerDisplay& Display, const FPlayCheckPlayer* const Player, const bool bPollActions,
	const FPlayCheckPlayerInputRecord* const Record, const FPlayCheckLiveInputDisplayDemand& Demand)
{
	using namespace PlayCheckInputDisplay;
	const uint64 FilmingRunToken = Demand.ForcedPlayers.Contains(Display.PlayerNumber) ? Demand.RunToken : 0;
	const bool bFilmed = FilmingRunToken != 0;
	const bool bFilmingChanged = FilmingRunToken != Display.FilmingRunToken;
	if (bFilmingChanged)
	{
		Display.FilmingRunToken = FilmingRunToken;
		Display.MergedRecordDriveCount = INDEX_NONE;
		if (bFilmed)
		{
			Display.Inputs.Reset();
			for (FRecordedInputView& View : Display.RecordedViews)
			{
				View.DisplayIndex = INDEX_NONE;
			}
		}
	}

	TArray<FInputCandidate> Candidates;
	if ((bPollActions || bFilmingChanged) && !bFilmed && Player != nullptr)
	{
		if (const APlayerController* const Controller = Player->Controller.Get())
		{
			const TArray<FPlayCheckInputAction> Actions = FPlayCheckDriveManager::GetActiveInputActions(*Controller);
			for (FPlayCheckRecordedInputDesc& Desc : FPlayCheckDriveManager::DescribeDrivableInputs(*Controller, Actions))
			{
				Candidates.Add({ MoveTemp(Desc), INDEX_NONE });
			}
		}
	}

	// The record starts again for a new world under the same player number: nothing read from the old one applies.
	if (Record != nullptr && (Record->PlayerWorld != Display.RecordWorld || Record->LastEventSequence < Display.ReadEventSequence))
	{
		Display.RecordWorld = Record->PlayerWorld;
		Display.MergedRecordDriveCount = INDEX_NONE;
		Display.ReadEventSequence = 0;
		Display.RecordedViews.Reset();
	}
	// A filmed display gains an entry with the entry's first event of the run, which no new drive need bring.
	const bool bMergeRecord = Record != nullptr
		&& (Record->Drives.Num() != Display.MergedRecordDriveCount || Record->Inputs.Num() != Display.RecordedViews.Num()
			|| (bFilmed && Record->LastEventSequence > Display.ReadEventSequence));
	const int32 PreviousViewCount = Display.RecordedViews.Num();
	if (bMergeRecord)
	{
		Display.MergedRecordDriveCount = Record->Drives.Num();
		// The events already read stay with their entries; an entry only ever gains a place.
		Display.RecordedViews.SetNum(Record->Inputs.Num());
		if (bFilmed && bFilmingChanged)
		{
			// Held when the run's input window opened, or changed since: the inputs its manifest lists.
			const int64 InputWindow[] = { Demand.FirstEngineFrame, TNumericLimits<int64>::Max() };
			for (const int32 RecordIndex : UE::PlayCheck::DeriveInputFrames(*Record, InputWindow, 0).UsedInputs)
			{
				Candidates.Add({ Record->Inputs[RecordIndex], RecordIndex });
			}
		}
		else if (bFilmed)
		{
			// From then on, the inputs of the events not read yet: the newest by Sequence, found from the end back.
			TBitArray<> Unread(false, Record->Inputs.Num());
			uint64 UnreadCount = FMath::Min<uint64>(Record->LastEventSequence - Display.ReadEventSequence, Record->Events.Num());
			for (int32 EventIndex = Record->Events.Num() - 1; EventIndex >= 0 && UnreadCount > 0; --EventIndex)
			{
				if (Record->Events[EventIndex].Sequence > Display.ReadEventSequence)
				{
					Unread[Record->Events[EventIndex].InputIndex] = true;
					--UnreadCount;
				}
			}
			for (TConstSetBitIterator<> UnreadInput(Unread); UnreadInput; ++UnreadInput)
			{
				Candidates.Add({ Record->Inputs[UnreadInput.GetIndex()], UnreadInput.GetIndex() });
			}
		}
		else
		{
			for (int32 RecordIndex = 0; RecordIndex < Record->Inputs.Num(); ++RecordIndex)
			{
				Candidates.Add({ Record->Inputs[RecordIndex], RecordIndex });
			}
		}
	}

	// The first build keeps every input's own declaration order; an input seen later goes after every input already
	// placed, so within its group it lands last and nothing placed moves.
	const bool bFirstBuild = Display.Inputs.IsEmpty();
	int32 NextDeclarationIndex = 0;
	for (const FDisplayedInput& Input : Display.Inputs)
	{
		NextDeclarationIndex = FMath::Max(NextDeclarationIndex, Input.Control.DeclarationIndex + 1);
	}
	TArray<FString> AppendedNames;
	for (const FInputCandidate& Candidate : Candidates)
	{
		const FPlayCheckRecordedInputDesc& Desc = Candidate.Desc;
		// By path, so a game reading meets its action's control, and an injected action and its reading share one.
		int32 DisplayIndex = Display.Inputs.IndexOfByPredicate([&Desc](const FDisplayedInput& Input)
		{
			return UE::PlayCheck::IsSameRecordedInput(Input.Control.InputName, Input.Path, Desc.Name, Desc.Path);
		});
		// A driven key that reaches an action is drawn on that action's control, captioning it, and never on a control of its
		// own, even one the same key took while it reached nothing. Its reach is known when its drive begins, so a key never
		// has to be taken back off the panel.
		if (Candidate.RecordIndex != INDEX_NONE && UE::PlayCheck::IsFoldedKey(Desc))
		{
			Display.RecordedViews[Candidate.RecordIndex].DisplayIndex = INDEX_NONE;
			if (Candidate.RecordIndex >= PreviousViewCount)
			{
				const FString ReachedNames = FString::JoinBy(Desc.ReachedActionPaths, TEXT(", "),
					[](const FString& Path) { return FPackageName::ObjectPathToObjectName(Path); });
				UE_LOGF(LogPlayCheck, Log, "input display on player %d: %ls drives %ls, so it captions them rather than taking a control",
					Display.PlayerNumber, *Desc.Name, *ReachedNames);
			}
			continue;
		}
		if (DisplayIndex == INDEX_NONE)
		{
			DisplayIndex = Display.Inputs.AddDefaulted();
			FDisplayedInput& Added = Display.Inputs[DisplayIndex];
			Added.Control.InputName = Desc.Name;
			Added.Control.ValueType = Desc.ValueType;
			Added.Control.bTriggerAxis = Desc.bTriggerAxis;
			Added.Control.DeclarationIndex = bFirstBuild ? Desc.DeclarationIndex : NextDeclarationIndex++;
			Added.Path = Desc.Path;
			Added.bKey = Desc.Source == UE::PlayCheck::KeySource;
			AppendedNames.Add(Desc.Name);
		}
		if (Candidate.RecordIndex != INDEX_NONE)
		{
			FRecordedInputView& View = Display.RecordedViews[Candidate.RecordIndex];
			View.DisplayIndex = DisplayIndex;
			View.ReachingKey = Desc.ReachingKey;
		}
	}
	if (!bFirstBuild && !AppendedNames.IsEmpty())
	{
		UE_LOGF(LogPlayCheck, Log, "input display on player %d: %d control(s) appended (%ls), %d now", Display.PlayerNumber, AppendedNames.Num(),
			*FString::Join(AppendedNames, TEXT(", ")), Display.Inputs.Num());
	}
	if (bFilmingChanged && bFilmed)
	{
		UE_LOGF(LogPlayCheck, Log, "input display on player %d: a capture films it with input_burn_in, so it lists only the inputs that capture uses (%d so far: %ls)",
			Display.PlayerNumber, AppendedNames.Num(), *FString::Join(AppendedNames, TEXT(", ")));
		return true;
	}
	return !AppendedNames.IsEmpty();
}

void FPlayCheckInputDisplay::UpdateContent(FPlayerDisplay& Display, const FPlayCheckDeckSettings& Settings, const bool bInputsChanged)
{
	UGameViewportClient* const ViewportClient = Display.ViewportClient.Get();
	check(ViewportClient);
	FVector2D ViewportSize = FVector2D::ZeroVector;
	ViewportClient->GetViewportSize(ViewportSize);
	const FVector2f AvailableSize(ViewportSize);
	if (Display.bContentSet && !bInputsChanged && Settings == Display.ShownSettings && AvailableSize == Display.ShownAvailableSize)
	{
		return;
	}

	TArray<FPlayCheckDeckControl> Controls;
	Controls.Reserve(Display.Inputs.Num());
	for (const FDisplayedInput& Input : Display.Inputs)
	{
		FPlayCheckDeckControl& Control = Controls.Add_GetRef(Input.Control);
		Control.Label = UE::PlayCheck::MakeInputLabel(Input.Control.InputName, Input.bKey, Settings.LabelStyle);
	}
	if (Display.bContentSet && Controls == Display.ShownControls && Settings == Display.ShownSettings && AvailableSize == Display.ShownAvailableSize)
	{
		return;
	}
	const FPlayCheckDeckLayout Layout = UE::PlayCheck::BuildDeckLayout(Controls, AvailableSize, Settings);
	Display.Deck->SetContent(Layout, Controls, Settings);
	// A filmed display whose capture has used no input yet draws nothing.
	Display.Deck->SetVisibility(Controls.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible);
	if (!Display.bContentSet || Settings.Anchor != Display.ShownSettings.Anchor || Settings.Offset != Display.ShownSettings.Offset)
	{
		const FPlayCheckDeckAlignment Alignment = UE::PlayCheck::GetDeckAlignment(Settings.Anchor, Settings.Offset);
		Display.AnchorBox->SetHAlign(Alignment.Horizontal);
		Display.AnchorBox->SetVAlign(Alignment.Vertical);
		Display.AnchorBox->SetPadding(Alignment.Padding);
	}
	UE_LOGF(LogPlayCheck, Verbose, "input display on player %d: %d control(s) laid out at %.0fx%.0f in a %.0fx%.0f viewport, %d chip row(s)",
		Display.PlayerNumber, Controls.Num(), Layout.Size.X, Layout.Size.Y, AvailableSize.X, AvailableSize.Y, Layout.ChipRows);
	Display.bContentSet = true;
	Display.ShownControls = MoveTemp(Controls);
	Display.ShownSettings = Settings;
	Display.ShownAvailableSize = AvailableSize;
}

void FPlayCheckInputDisplay::UpdateViewState(FPlayerDisplay& Display, const FPlayCheckPlayerInputRecord* const Record,
	const FPlayCheckLiveInputDisplayDemand& Demand, const double NowSeconds)
{
	using namespace PlayCheckInputDisplay;
	const int32* const RecordedFrames = Demand.RecordedFramesByPlayer.Find(Display.PlayerNumber);
	if (Record != nullptr && Record->LastEventSequence > Display.ReadEventSequence)
	{
		// The events received since the last read are the newest by Sequence, near the end but not always last: one that
		// lands a frame behind another is inserted before it. They are found from the end back, then read in frame order,
		// which is each input's own order.
		const int32 UnreadCount = static_cast<int32>(FMath::Min<uint64>(Record->LastEventSequence - Display.ReadEventSequence, Record->Events.Num()));
		TArray<int32, TInlineAllocator<16>> UnreadIndices;
		for (int32 EventIndex = Record->Events.Num() - 1; EventIndex >= 0 && UnreadIndices.Num() < UnreadCount; --EventIndex)
		{
			if (Record->Events[EventIndex].Sequence > Display.ReadEventSequence)
			{
				UnreadIndices.Add(EventIndex);
			}
		}
		for (int32 UnreadIndex = UnreadIndices.Num() - 1; UnreadIndex >= 0; --UnreadIndex)
		{
			const FPlayCheckInputEvent& Event = Record->Events[UnreadIndices[UnreadIndex]];
			// RefreshInputs merged every entry of the record before its events are read.
			check(Display.RecordedViews.IsValidIndex(Event.InputIndex));
			FRecordedInputView& View = Display.RecordedViews[Event.InputIndex];
			// Only an event recorded on this tick (a release lands a frame ahead) is placed on the recorder's frames; one read
			// later, by a display shown after it, is aged on the wall clock.
			const bool bRecordedThisTick = Event.Frame >= static_cast<int64>(GFrameCounter) - 1;
			const bool bOnRecordedFrames = RecordedFrames != nullptr && bRecordedThisTick;
			const FLastEvent LastEvent{ Event.Kind, Event.Value, Event.WallSeconds, bOnRecordedFrames ? *RecordedFrames : INDEX_NONE,
				bOnRecordedFrames ? Demand.RunToken : 0 };
			View.LastEvent = LastEvent;
			View.bEffectEnded = false;
			if (Event.Kind != EPlayCheckInputEventKind::Release)
			{
				View.LastStrikeEvent = LastEvent;
			}
		}
		Display.ReadEventSequence = Record->LastEventSequence;
	}

	// Strikes and after-effects are counted in frames of footage. A change a Realtime capture filming this window recorded is
	// timed in the frames its recorder actually fed, and its strike lasts one recorded frame plus the
	// draw-to-present lag, so the mp4 catches every change however unevenly frames arrive. Any other change -- none
	// films the window, it came before the capture, or it was placed on another run's recorder (a hold that spans two
	// captures) -- keeps a one-frame strike in nominal frames of wall time, so a capture starting never relights a change
	// whose effect had already played out.
	const double NominalFps = static_cast<double>(FMath::Clamp(CVarNominalFps.GetValueOnGameThread(), 1, 240));
	const double RecordedStrikeFrames = static_cast<double>(1 + UE::PlayCheck::InputDisplayRecordedFrameLag);
	const double AfterEffectFrames = static_cast<double>(UE::PlayCheck::GetInputAfterEffectFrames());
	const auto IsOnRecordedFrames = [RecordedFrames, &Demand](const FLastEvent& Event)
	{
		return RecordedFrames != nullptr && Event.RecordedFrame != INDEX_NONE && Event.RecordedRunToken == Demand.RunToken;
	};
	const auto FramesSince = [&IsOnRecordedFrames, RecordedFrames, NominalFps, NowSeconds](const FLastEvent& Event)
	{
		return IsOnRecordedFrames(Event) ? static_cast<double>(*RecordedFrames - Event.RecordedFrame) : (NowSeconds - Event.WallSeconds) * NominalFps;
	};
	const auto StrikeFramesOf = [&IsOnRecordedFrames, RecordedStrikeFrames](const FLastEvent& Event)
	{
		return IsOnRecordedFrames(Event) ? RecordedStrikeFrames : 1.0;
	};

	// One entry's state, as its own events give it.
	const auto MakeEntryState = [&IsOnRecordedFrames, &FramesSince, &StrikeFramesOf, AfterEffectFrames](const FRecordedInputView& View) -> FPlayCheckDeckControlState
	{
		FPlayCheckDeckControlState State;
		const FLastEvent& LastEvent = View.LastEvent.GetValue();
		State.bHeld = LastEvent.Kind != EPlayCheckInputEventKind::Release;
		State.Value = State.bHeld ? LastEvent.Value : FVector::ZeroVector;
		const double SinceStrikeEnd = View.LastStrikeEvent.IsSet()
			? FramesSince(View.LastStrikeEvent.GetValue()) - StrikeFramesOf(View.LastStrikeEvent.GetValue()) : TNumericLimits<double>::Max();
		// A release timed apart from its strike (a tap across a capture's start) ends the strike and takes over, since the two
		// counts cannot be compared.
		const bool bReleaseTakesOver = LastEvent.Kind == EPlayCheckInputEventKind::Release && View.LastStrikeEvent.IsSet()
			&& IsOnRecordedFrames(LastEvent) != IsOnRecordedFrames(View.LastStrikeEvent.GetValue());
		if (SinceStrikeEnd < 0.0 && !bReleaseTakesOver)
		{
			// A press or change strikes, through a tap's release inside the strike.
			State.Strike = 1.0f;
		}
		else
		{
			// A strike's after-effect follows it. A release has no strike: its after-effect starts on the frame it happened
			// on and lasts the strike's frames too, so it is caught as surely as a strike.
			double Since = SinceStrikeEnd;
			double Length = AfterEffectFrames;
			if (LastEvent.Kind == EPlayCheckInputEventKind::Release && (bReleaseTakesOver || FramesSince(LastEvent) < SinceStrikeEnd))
			{
				Since = FramesSince(LastEvent);
				Length = StrikeFramesOf(LastEvent) + AfterEffectFrames;
			}
			if (Length > 0.0 && Since < Length)
			{
				State.AfterEffect = static_cast<float>(1.0 - Since / Length);
			}
		}
		return State;
	};

	// Each entry is folded into the control it is drawn on: a game reading's value wins, since it is what the game combined,
	// and the keys whose readings are held caption the control.
	FPlayCheckDeckViewState ViewState;
	ViewState.Controls.SetNum(Display.Inputs.Num());
	TArray<bool> ControlHoldsReading;
	ControlHoldsReading.Init(false, Display.Inputs.Num());
	TArray<TArray<FString>> CaptionKeys;
	CaptionKeys.SetNum(Display.Inputs.Num());
	bool bEffectsShown = false;
	for (FRecordedInputView& View : Display.RecordedViews)
	{
		if (View.DisplayIndex == INDEX_NONE || !View.LastEvent.IsSet())
		{
			continue;
		}
		FPlayCheckDeckControlState EntryState = MakeEntryState(View);
		if (View.bEffectEnded)
		{
			EntryState.Strike = 0.0f;
			EntryState.AfterEffect = 0.0f;
		}
		else if (EntryState.Strike == 0.0f && EntryState.AfterEffect == 0.0f)
		{
			View.bEffectEnded = true;
		}
		const bool bGameReading = !View.ReachingKey.IsEmpty();
		bool& bControlHoldsReading = ControlHoldsReading[View.DisplayIndex];
		UE::PlayCheck::FoldDeckControlState(ViewState.Controls[View.DisplayIndex], bControlHoldsReading, EntryState, bGameReading);
		if (bGameReading && EntryState.bHeld)
		{
			CaptionKeys[View.DisplayIndex].Add(View.ReachingKey);
		}
		bEffectsShown |= EntryState.Strike > 0.0f || EntryState.AfterEffect > 0.0f;
	}
	for (int32 ControlIndex = 0; ControlIndex < ViewState.Controls.Num(); ++ControlIndex)
	{
		ViewState.Controls[ControlIndex].KeyCaption = UE::PlayCheck::MakeKeyCaption(CaptionKeys[ControlIndex]);
	}

	if (Record != nullptr && !Record->Unregistered.IsEmpty())
	{
		// An input is unregistered now while its latest range reaches the last tick. Ranges are read from the newest back, and
		// the read stops once every input's latest range has been seen.
		const int64 CurrentFrame = static_cast<int64>(GFrameCounter);
		TBitArray<> Decided(false, Record->Inputs.Num());
		int32 Undecided = Record->Inputs.Num();
		for (int32 RangeIndex = Record->Unregistered.Num() - 1; RangeIndex >= 0 && Undecided > 0; --RangeIndex)
		{
			const FPlayCheckInputRange& Range = Record->Unregistered[RangeIndex];
			if (Decided[Range.InputIndex])
			{
				continue;
			}
			Decided[Range.InputIndex] = true;
			--Undecided;
			const int32 DisplayIndex = Display.RecordedViews[Range.InputIndex].DisplayIndex;
			if (Range.LastFrame >= CurrentFrame - 1 && DisplayIndex != INDEX_NONE)
			{
				ViewState.Controls[DisplayIndex].bUnregistered = true;
			}
		}
	}
	Display.bEffectsShown = bEffectsShown;
	Display.Deck->SetViewState(ViewState);
	Display.ShownViewState = MoveTemp(ViewState);
}

TOptional<uint64> FPlayCheckInputDisplay::FindFirstOpaqueFrame(const int32 PlayerNumber) const
{
	const TUniquePtr<FPlayerDisplay>* const Found = Displays.Find(PlayerNumber);
	if (Found == nullptr || (*Found)->Overlay->GetRenderOpacity() < 1.0f)
	{
		return {};
	}
	return (*Found)->OpaqueSinceFrame + UE::PlayCheck::InputDisplayRecordedFrameLag;
}

TOptional<FPlayCheckShownDeck> FPlayCheckInputDisplay::FindShownDeck(const int32 PlayerNumber) const
{
	const TUniquePtr<FPlayerDisplay>* const Found = Displays.Find(PlayerNumber);
	if (Found == nullptr || !(*Found)->bContentSet || (*Found)->ShownControls.IsEmpty())
	{
		return {};
	}
	const FPlayerDisplay& Display = **Found;
	return FPlayCheckShownDeck{ Display.ShownControls, Display.ShownSettings, Display.ShownViewState };
}

int32 UE::PlayCheck::GetInputAfterEffectFrames()
{
	return FMath::Clamp(PlayCheckInputDisplay::CVarAfterEffectFrames.GetValueOnGameThread(), 0, 30);
}

void FPlayCheckInputDisplay::OnWorldBeginTearDown(const UWorld& World)
{
	TArray<int32> TornDown;
	for (const TPair<int32, TUniquePtr<FPlayerDisplay>>& Pair : Displays)
	{
		if (Pair.Value->World.Get() == &World || !Pair.Value->World.IsValid())
		{
			TornDown.Add(Pair.Key);
		}
	}
	for (const int32 PlayerNumber : TornDown)
	{
		Hide(PlayerNumber, TEXT("its world is tearing down"));
	}
}

void FPlayCheckInputDisplay::Reset()
{
	TArray<int32> PlayerNumbers;
	Displays.GetKeys(PlayerNumbers);
	for (const int32 PlayerNumber : PlayerNumbers)
	{
		Hide(PlayerNumber, TEXT("module shutdown"));
	}
	NotShownReasons.Reset();
	SeenRecordRevisions.Reset();
}
