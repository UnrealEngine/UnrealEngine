// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosVDNavigationToolset.h"

#include "ChaosVDEngine.h"
#include "ChaosVDPlaybackController.h"
#include "ChaosVDRecording.h"
#include "ChaosVDScene.h"
#include "ChaosVDSceneParticle.h"
#include "ChaosVDSolverDataSelection.h"
#include "ChaosVDTabsIDs.h"
#include "ChaosVDToolset.h"
#include "ChaosVDToolsetShared.h"
#include "Dom/JsonObject.h"
#include "DataWrappers/ChaosVDCharacterGroundConstraintDataWrappers.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Framework/Docking/TabManager.h"
#include "Misc/ScopeRWLock.h"
#include "Navigation/ChaosVDEventSearch.h"
#include "Scripting/ChaosVDScriptingLibrary.h"
#include "TEDS/ChaosVDStructTypedElementData.h"
#include "ToolsetRegistry/UToolsetRegistry.h"
#include "TraceSessionsManager.h"
#include "ToolsetRegistry/ToolsetRegistrySubsystem.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SChaosVDMainTab.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosVDNavigationToolset)

namespace UE::ChaosVDToolset::NavigationTools
{
	/** A toolset recording with an optional particle resolved from its catalog. */
	struct FTarget
	{
		TSharedPtr<FLoadedRecording> Loaded;
		FChaosVDRecording* Recording = nullptr;
		TOptional<FParticleCatalogEntry> Particle;
	};

	bool ResolveTarget(int32 RecordingId, const FString& Particle, int32 SolverId, FTarget& Out, FString& OutError)
	{
		UChaosVDToolset* Toolset = GEditor ? GEditor->GetEditorSubsystem<UChaosVDToolset>() : nullptr;
		Out.Loaded = Toolset ? Toolset->FindRecordingShared(RecordingId) : nullptr;
		if (!Out.Loaded.IsValid())
		{
			OutError = FString::Printf(TEXT("Unknown RecordingId %d; call CvdLoadRecording first."), RecordingId);
			return false;
		}

		const FParticleCatalog* Catalog = Out.Loaded->ResolveCatalog();
		Out.Recording = Out.Loaded->ResolveRecording();
		if (!Catalog || !Out.Recording)
		{
			OutError = FString::Printf(TEXT("Recording %d has no CVD data yet."), RecordingId);
			return false;
		}

		if (!Particle.IsEmpty())
		{
			const FParticleCatalogEntry* Entry = Private::ResolveParticle(*Catalog, Particle, SolverId, OutError);
			if (!Entry)
			{
				return false;
			}
			Out.Particle = *Entry;
		}
		return true;
	}

	bool ParseEventKind(const FString& Text, Navigation::EEventKind& OutKind)
	{
		if (Text.IsEmpty() || Text.Equals(TEXT("Changes"), ESearchCase::IgnoreCase))
		{
			OutKind = Navigation::EEventKind::Changes;
			return true;
		}
		if (Text.Equals(TEXT("CrossesAbove"), ESearchCase::IgnoreCase))
		{
			OutKind = Navigation::EEventKind::CrossesAbove;
			return true;
		}
		if (Text.Equals(TEXT("CrossesBelow"), ESearchCase::IgnoreCase))
		{
			OutKind = Navigation::EEventKind::CrossesBelow;
			return true;
		}
		return false;
	}

	/** The CVD window's main tab, opening the window when it is closed. */
	TSharedPtr<SChaosVDMainTab> OpenViewerMainTab()
	{
		const TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->TryInvokeTab(FChaosVDTabID::ChaosVisualDebuggerTab);
		if (!Tab.IsValid())
		{
			return nullptr;
		}

		const TSharedRef<SWidget> Content = Tab->GetContent();
		static const FName MainTabType(TEXT("SChaosVDMainTab"));
		if (Content->GetType() != MainTabType)
		{
			return nullptr;
		}
		return StaticCastSharedRef<SChaosVDMainTab>(Content);
	}

	/** The CVD viewport camera as {"Location", "Rotation"}. */
	TSharedRef<FJsonObject> MakeCameraJson()
	{
		FVector Location = FVector::ZeroVector;
		FRotator Rotation = FRotator::ZeroRotator;
		UChaosVDScriptingLibrary::GetViewportCamera(Location, Rotation);

		const TSharedRef<FJsonObject> RotationJson = MakeShared<FJsonObject>();
		RotationJson->SetNumberField(TEXT("Pitch"), UE::ChaosVDToolset::Private::RoundToDecimals(Rotation.Pitch, 2));
		RotationJson->SetNumberField(TEXT("Yaw"), UE::ChaosVDToolset::Private::RoundToDecimals(Rotation.Yaw, 2));
		RotationJson->SetNumberField(TEXT("Roll"), UE::ChaosVDToolset::Private::RoundToDecimals(Rotation.Roll, 2));

		const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetField(TEXT("Location"), UE::ChaosVDToolset::Private::MakeVectorJson(Location, 2));
		Root->SetObjectField(TEXT("Rotation"), RotationJson);
		return Root;
	}

	/** The engine behind the CVD window, opening the window when it is closed. */
	TSharedPtr<FChaosVDEngine> OpenViewerEngine()
	{
		const TSharedPtr<SChaosVDMainTab> MainTab = OpenViewerMainTab();
		return MainTab.IsValid() ? TSharedPtr<FChaosVDEngine>(MainTab->GetChaosVDEngineInstance()) : nullptr;
	}

	/** World-space position of a particle at a solver frame, carried forward from its last write. */
	TOptional<FVector> GetParticlePosition(FChaosVDRecording& Recording, int32 SolverId, int32 ParticleIndex, int32 Frame)
	{
		Series::FWalkRequest Request;
		Request.SolverId = SolverId;
		Request.ParticleIndex = ParticleIndex;
		Request.FrameStart = Frame;
		Request.FrameEnd = Frame;
		Request.WantedSources = { TEXT("Particle") };

		TOptional<FVector> Position;
		TArray<Series::FUndecodedEntry> Undecoded;
		Series::WalkFrames(Recording, Request, [&Position](const Series::FSourceFrame& SourceFrame)
		{
			const TSharedRef<FJsonObject>* Particle = SourceFrame.Sources.Find(TEXT("Particle"));
			const TSharedPtr<FJsonObject>* Pos = nullptr;
			if (Particle && (*Particle)->TryGetObjectField(TEXT("Pos"), Pos))
			{
				Position = FVector((*Pos)->GetNumberField(TEXT("X")), (*Pos)->GetNumberField(TEXT("Y")), (*Pos)->GetNumberField(TEXT("Z")));
			}
		}, Undecoded);
		return Position;
	}

	/** Stage names of a solver frame in the toolset's copy of the recording, in solver order. */
	TArray<FString> GetStageNames(FChaosVDRecording& Recording, int32 SolverId, int32 Frame)
	{
		TArray<FString> Names;
		FReadScopeLock ReadLock(Recording.GetRecordingDataLock());
		const TArray<FChaosVDSolverFrameData>* SolverFrames = Recording.GetAvailableSolvers_AssumesLocked().Find(SolverId);
		if (SolverFrames && SolverFrames->IsValidIndex(Frame))
		{
			for (const FChaosVDFrameStageData& StageData : (*SolverFrames)[Frame].SolverSteps)
			{
				Names.Add(StageData.StepName);
			}
		}
		return Names;
	}
}

void UChaosVDNavigationToolset::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UToolsetRegistrySubsystem>();
	UToolsetRegistry::RegisterToolsetClass(UChaosVDNavigationToolset::StaticClass());
	bToolsetRegistered = UToolsetRegistry::IsToolsetClassRegistered(UChaosVDNavigationToolset::StaticClass());
}

void UChaosVDNavigationToolset::Deinitialize()
{
	if (bToolsetRegistered)
	{
		UToolsetRegistry::UnregisterToolsetClass(UChaosVDNavigationToolset::StaticClass());
		bToolsetRegistered = false;
	}
	Super::Deinitialize();
}

bool UChaosVDNavigationToolset::IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	return Provider->IsRestricted();
}

UChaosVDNavigationToolset* UChaosVDNavigationToolset::Get()
{
	return GEditor ? GEditor->GetEditorSubsystem<UChaosVDNavigationToolset>() : nullptr;
}

FString UChaosVDNavigationToolset::CvdFindEvents(
	int32 RecordingId,
	const FString& Particle,
	const FString& Path,
	const FString& Kind,
	const FString& FromValue,
	const FString& ToValue,
	double Threshold,
	int32 SolverId,
	int32 FrameStart,
	int32 FrameEnd,
	bool bIncludeResim,
	int32 MaxEvents)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::NavigationTools;

	Navigation::FEventQuery Query;
	if (!ParseEventKind(Kind, Query.Kind))
	{
		return Private::MakeErrorJson(FString::Printf(TEXT("Unknown Kind '%s'; use Changes, CrossesAbove or CrossesBelow."), *Kind));
	}
	if (Particle.IsEmpty() || Path.IsEmpty())
	{
		return Private::MakeErrorJson(TEXT("Pass a Particle and a Path (see CvdListParticles and CvdDescribeData)."));
	}

	FTarget Target;
	FString Error;
	if (!ResolveTarget(RecordingId, Particle, SolverId, Target, Error))
	{
		return Private::MakeErrorJson(Error);
	}

	Query.Path = Path;
	Query.FromValue = FromValue;
	Query.ToValue = ToValue;
	Query.Threshold = Threshold;
	Query.bIncludeResim = bIncludeResim;
	Query.MaxEvents = MaxEvents;

	Series::FWalkRequest Request;
	Request.SolverId = Target.Particle->SolverId;
	Request.ParticleIndex = Target.Particle->ParticleIndex;
	Request.FrameStart = FrameStart;
	Request.FrameEnd = FrameEnd;

	const TSharedRef<FJsonObject> Result = Navigation::FindEvents(*Target.Recording, Request, Query, Target.Loaded->IsAnalysisComplete());
	Result->SetNumberField(TEXT("RecordingId"), RecordingId);
	Result->SetNumberField(TEXT("SolverId"), Request.SolverId);
	Result->SetObjectField(TEXT("Particle"), Private::MakeParticleJson(Target.Particle.GetValue()));
	return Private::SerializeJsonObject(Result);
}

FString UChaosVDNavigationToolset::CvdShowFrame(int32 RecordingId, int32 Frame, const FString& Particle, int32 SolverId, const FString& Stage, bool bFocusCamera)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::NavigationTools;

	UChaosVDNavigationToolset* Self = Get();
	if (!Self)
	{
		return Private::MakeErrorJson(TEXT("ChaosVDNavigationToolset subsystem is not available."));
	}

	FTarget Target;
	FString Error;
	if (!ResolveTarget(RecordingId, Particle, SolverId, Target, Error))
	{
		return Private::MakeErrorJson(Error);
	}

	const int32 TargetSolverId = SolverId >= 0 ? SolverId : (Target.Particle.IsSet() ? Target.Particle->SolverId : INDEX_NONE);
	if (TargetSolverId == INDEX_NONE)
	{
		return Private::MakeErrorJson(TEXT("Pass a SolverId or a Particle."));
	}

	const TArray<FString> StageNames = GetStageNames(*Target.Recording, TargetSolverId, Frame);
	if (StageNames.IsEmpty())
	{
		return Private::MakeErrorJson(FString::Printf(TEXT("Solver %d has no recorded stages at frame %d."), TargetSolverId, Frame));
	}

	int32 StageIndex = StageNames.Num() - 1;
	if (!Stage.IsEmpty())
	{
		StageIndex = StageNames.IndexOfByKey(Stage);
		if (StageIndex == INDEX_NONE)
		{
			return Private::MakeErrorJson(FString::Printf(TEXT("Frame %d has no stage '%s'. Stages: %s."), Frame, *Stage, *FString::Join(StageNames, TEXT(", "))));
		}
	}

	if (Navigation::RecordingCannotShowInViewer(Target.Recording->GetAvailableGameFramesNumber(), Target.Loaded->IsAnalysisComplete()))
	{
		return Private::MakeErrorJson(FString::Printf(TEXT("Recording %d has no game frames, and the CVD window shows solver data only through them; inspect it with CvdQuerySeries instead."), RecordingId));
	}

	const TSharedPtr<FChaosVDEngine> Engine = OpenViewerEngine();
	if (!Engine.IsValid())
	{
		return Private::MakeErrorJson(TEXT("Could not open the Chaos Visual Debugger window."));
	}

	const TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetNumberField(TEXT("RecordingId"), RecordingId);
	Result->SetNumberField(TEXT("SolverId"), TargetSolverId);
	Result->SetNumberField(TEXT("Frame"), Frame);
	Result->SetStringField(TEXT("Stage"), StageNames[StageIndex]);

	if (!Navigation::SessionsShowFile(Engine->GetTraceSessionDescriptors(), Target.Loaded->FilePath))
	{
		// SingleSource replaces whatever the window shows; the default MultiSource would merge the file into it.
		Engine->LoadRecording(Target.Loaded->FilePath, EChaosVDLoadRecordedDataMode::SingleSource);
		if (!Navigation::SessionsShowFile(Engine->GetTraceSessionDescriptors(), Target.Loaded->FilePath))
		{
			return Private::MakeErrorJson(FString::Printf(TEXT("The CVD window could not open '%s'."), *Target.Loaded->FilePath));
		}
		Result->SetBoolField(TEXT("bReady"), false);
		Result->SetStringField(TEXT("Status"), TEXT("Loading the recording in the CVD window; call CvdShowFrame again in a few seconds."));
		return Private::SerializeJsonObject(Result);
	}

	const TSharedPtr<FChaosVDPlaybackController>& Controller = Engine->GetPlaybackController();
	const TSharedPtr<const FChaosVDTrackInfo> Track = Controller.IsValid() && Controller->IsRecordingLoaded()
		? Controller->GetTrackInfo(EChaosVDTrackType::Solver, TargetSolverId)
		: nullptr;
	const TSharedPtr<const FChaosVDTrackInfo> LoadedGameTrack = Track.IsValid()
		? Controller->GetTrackInfo(EChaosVDTrackType::Game, FChaosVDPlaybackController::GameTrackID)
		: nullptr;
	if (!Navigation::IsViewerReadyForFrame(Track.IsValid() ? Track->MaxFrames : INDEX_NONE, Frame, LoadedGameTrack.IsValid() ? LoadedGameTrack->MaxFrames : INDEX_NONE))
	{
		Result->SetBoolField(TEXT("bReady"), false);
		Result->SetStringField(TEXT("Status"), TEXT("The CVD window has not loaded that frame yet; call CvdShowFrame again in a few seconds."));
		return Private::SerializeJsonObject(Result);
	}

	// The synced seek moves the other solver tracks. The game track is then set to the first game frame that starts at or
	// after this solver frame, which is the one CVD pairs with it, because the timestamp sync can leave it elsewhere
	// when the game thread ran far slower than physics.
	Controller->GoToTrackFrameAndSync(Self->PlaybackInstigatorId, EChaosVDTrackType::Solver, TargetSolverId, Frame, StageIndex);
	const TSharedPtr<const FChaosVDTrackInfo> GameTrack = Controller->GetTrackInfo(EChaosVDTrackType::Game, FChaosVDPlaybackController::GameTrackID);
	const int32 SyncedGameFrame = GameTrack.IsValid() ? GameTrack->CurrentFrame : INDEX_NONE;
	const int32 LowestGameFrame = Target.Recording->GetLowestGameFrameAtSolverFrameNumber(TargetSolverId, Frame);
	const int32 GameFrame = GameTrack.IsValid() && LowestGameFrame >= 0 && LowestGameFrame < GameTrack->MaxFrames ? LowestGameFrame : INDEX_NONE;
	if (GameTrack.IsValid() && GameFrame != INDEX_NONE && GameFrame != SyncedGameFrame)
	{
		Controller->GoToTrackFrame(Self->PlaybackInstigatorId, EChaosVDTrackType::Game, FChaosVDPlaybackController::GameTrackID, GameFrame, 0);
		Controller->GoToTrackFrame(Self->PlaybackInstigatorId, EChaosVDTrackType::Solver, TargetSolverId, Frame, StageIndex);
	}

	bool bFocused = false;
	if (bFocusCamera && Target.Particle.IsSet())
	{
		if (const TOptional<FVector> Position = GetParticlePosition(*Target.Recording, TargetSolverId, Target.Particle->ParticleIndex, Frame))
		{
			if (const TSharedPtr<FChaosVDScene>& Scene = Engine->GetCurrentScene())
			{
				constexpr double FocusHalfExtentCm = 250.0;
				Scene->OnFocusRequest().Broadcast(FBox(Position.GetValue() - FVector(FocusHalfExtentCm), Position.GetValue() + FVector(FocusHalfExtentCm)));
				bFocused = true;
			}
		}
	}

	bool bSelected = false;
	if (Target.Particle.IsSet())
	{
		if (const TSharedPtr<FChaosVDScene>& Scene = Engine->GetCurrentScene())
		{
			if (const TSharedPtr<FChaosVDSceneParticle> SceneParticle = Scene->GetParticleInstance(TargetSolverId, Target.Particle->ParticleIndex))
			{
				Scene->SetSelected(Chaos::VD::TypedElementDataUtil::AcquireTypedElementHandleForStruct(SceneParticle.Get(), /* bAllowCreate = */ true));
				bSelected = true;
			}
		}
		Result->SetObjectField(TEXT("Particle"), Private::MakeParticleJson(Target.Particle.GetValue()));
	}

	const TSharedRef<FJsonObject> Shown = MakeShared<FJsonObject>();
	Shown->SetNumberField(TEXT("CurrentFrame"), Track->CurrentFrame);
	Shown->SetNumberField(TEXT("CurrentStage"), Track->CurrentStage);
	Shown->SetNumberField(TEXT("MaxFrames"), Track->MaxFrames);
	TArray<FString> ShownStages;
	for (const FStringView StageName : Track->CurrentStageNames)
	{
		ShownStages.Emplace(StageName);
	}
	Shown->SetArrayField(TEXT("Stages"), Private::MakeStringArrayJson(ShownStages));
	if (const TSharedPtr<const FChaosVDTrackInfo> GameTrackAfter = Controller->GetTrackInfo(EChaosVDTrackType::Game, FChaosVDPlaybackController::GameTrackID))
	{
		Shown->SetNumberField(TEXT("GameFrame"), GameTrackAfter->CurrentFrame);
		Shown->SetNumberField(TEXT("GameMaxFrames"), GameTrackAfter->MaxFrames);
	}
	Shown->SetNumberField(TEXT("SyncedGameFrame"), SyncedGameFrame);
	Shown->SetNumberField(TEXT("ExpectedGameFrame"), GameFrame);

	Result->SetBoolField(TEXT("bReady"), true);
	Result->SetBoolField(TEXT("bSelected"), bSelected);
	Result->SetBoolField(TEXT("bFocused"), bFocused);
	Result->SetStringField(TEXT("Status"), bSelected || !Target.Particle.IsSet()
		? TEXT("Shown in the CVD window.")
		: TEXT("Shown; the particle is not in the CVD scene at this frame yet, call again to select it."));
	Result->SetObjectField(TEXT("Shown"), Shown);
	return Private::SerializeJsonObject(Result);
}

FString UChaosVDNavigationToolset::CvdShowProperty(const FString& Property, bool bExpand, const FString& Panel)
{
	using namespace UE::ChaosVDToolset;

	const bool bConstraintPanel = Panel.Equals(TEXT("Constraint"), ESearchCase::IgnoreCase) || Panel.Equals(TEXT("Constraints"), ESearchCase::IgnoreCase);
	if (!bConstraintPanel && !Panel.IsEmpty() && !Panel.Equals(TEXT("Details"), ESearchCase::IgnoreCase))
	{
		return Private::MakeErrorJson(FString::Printf(TEXT("Unknown Panel '%s'; use \"Details\" or \"Constraint\"."), *Panel));
	}
	if (!FGlobalTabmanager::Get()->FindExistingLiveTab(FChaosVDTabID::ChaosVisualDebuggerTab).IsValid())
	{
		return Private::MakeErrorJson(TEXT("No CVD window is open; show a frame with CvdShowFrame first."));
	}

	auto ShowRow = [bConstraintPanel](const FString& InProperty, bool bInExpand, FChaosVDScriptingDetailsRow& OutRow)
	{
		return bConstraintPanel
			? UChaosVDScriptingLibrary::ShowConstraintDetailsProperty(InProperty, bInExpand, OutRow)
			: UChaosVDScriptingLibrary::ShowDetailsProperty(InProperty, bInExpand, OutRow);
	};

	if (Property.IsEmpty())
	{
		FChaosVDScriptingDetailsRow Cleared;
		const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetBoolField(TEXT("bCleared"), ShowRow(FString(), /* bInExpand = */ false, Cleared));
		return Private::SerializeJsonObject(Root);
	}

	const TArray<FChaosVDScriptingDetailsRow> Rows = bConstraintPanel ? UChaosVDScriptingLibrary::GetConstraintDetailsRows() : UChaosVDScriptingLibrary::GetDetailsRows();
	if (Rows.IsEmpty())
	{
		return Private::MakeErrorJson(bConstraintPanel
			? TEXT("The Constraint Inspector shows nothing; select a constraint with CvdSelectGroundConstraint first.")
			: TEXT("The CVD details panel shows nothing; select a particle with CvdShowFrame first."));
	}

	FChaosVDScriptingDetailsRow Shown;
	if (ShowRow(Property, bExpand, Shown))
	{
		const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetStringField(TEXT("Path"), Shown.Path);
		Root->SetStringField(TEXT("Value"), Shown.Value);
		return Private::SerializeJsonObject(Root);
	}

	// Suggest rows whose path contains the last name asked for, or the first rows when none does.
	constexpr int32 MaxSuggestions = 60;
	FString LastName = Property;
	Property.Split(TEXT("."), nullptr, &LastName, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	TArray<FString> Suggestions;
	for (const FChaosVDScriptingDetailsRow& Row : Rows)
	{
		if (Suggestions.Num() < MaxSuggestions && Row.Path.Contains(LastName))
		{
			Suggestions.Add(Row.Path);
		}
	}
	if (Suggestions.IsEmpty())
	{
		for (int32 Index = 0; Index < Rows.Num() && Index < MaxSuggestions; ++Index)
		{
			Suggestions.Add(Rows[Index].Path);
		}
	}

	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("Error"), FString::Printf(TEXT("No details row matches '%s' (%d rows)."), *Property, Rows.Num()));
	Root->SetArrayField(TEXT("Rows"), Private::MakeStringArrayJson(Suggestions));
	return Private::SerializeJsonObject(Root);
}

FString UChaosVDNavigationToolset::CvdSelectGroundConstraint(int32 RecordingId, const FString& Character, int32 SolverId)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::NavigationTools;

	if (Character.IsEmpty())
	{
		return Private::MakeErrorJson(TEXT("Character is required."));
	}
	FTarget Target;
	FString Error;
	if (!ResolveTarget(RecordingId, Character, SolverId, Target, Error))
	{
		return Private::MakeErrorJson(Error);
	}
	const int32 TargetSolverId = Target.Particle->SolverId;

	if (!FGlobalTabmanager::Get()->FindExistingLiveTab(FChaosVDTabID::ChaosVisualDebuggerTab).IsValid())
	{
		return Private::MakeErrorJson(TEXT("No CVD window is open; show a frame with CvdShowFrame first."));
	}
	const TSharedPtr<SChaosVDMainTab> MainTab = OpenViewerMainTab();
	const TSharedPtr<FChaosVDEngine> Engine = MainTab.IsValid() ? TSharedPtr<FChaosVDEngine>(MainTab->GetChaosVDEngineInstance()) : nullptr;
	if (Engine.IsValid() && !Navigation::SessionsShowFile(Engine->GetTraceSessionDescriptors(), Target.Loaded->FilePath))
	{
		return Private::MakeErrorJson(FString::Printf(TEXT("The CVD window does not show recording %d; show a frame with CvdShowFrame first."), RecordingId));
	}
	const TSharedPtr<FChaosVDPlaybackController> Controller = Engine.IsValid() ? Engine->GetPlaybackController() : nullptr;
	const TSharedPtr<const FChaosVDTrackInfo> Track = Controller.IsValid() && Controller->IsRecordingLoaded()
		? Controller->GetTrackInfo(EChaosVDTrackType::Solver, TargetSolverId)
		: nullptr;
	const TSharedPtr<FChaosVDRecording> ViewerRecording = Controller.IsValid() ? Controller->GetCurrentRecording().Pin() : nullptr;
	const TSharedPtr<FChaosVDScene> Scene = Engine.IsValid() ? Engine->GetCurrentScene() : nullptr;
	const TSharedPtr<FChaosVDSolverDataSelection> SelectionObject = Scene.IsValid() ? Scene->GetSolverDataSelectionObject().Pin() : nullptr;
	if (!Track.IsValid() || !ViewerRecording.IsValid() || !SelectionObject.IsValid())
	{
		return Private::MakeErrorJson(FString::Printf(TEXT("The CVD window does not show solver %d; show a frame with CvdShowFrame first."), TargetSolverId));
	}

	const int32 Frame = Track->CurrentFrame;
	TSharedPtr<FChaosVDCharacterGroundConstraint> Constraint;
	{
		FReadScopeLock ReadLock(ViewerRecording->GetRecordingDataLock());
		const TArray<FChaosVDSolverFrameData>* SolverFrames = ViewerRecording->GetAvailableSolvers_AssumesLocked().Find(TargetSolverId);
		if (SolverFrames && SolverFrames->IsValidIndex(Frame))
		{
			Constraint = Navigation::FindCharacterGroundConstraint((*SolverFrames)[Frame], Target.Particle->ParticleIndex);
		}
	}
	if (!Constraint.IsValid())
	{
		return Private::MakeErrorJson(FString::Printf(TEXT("Particle %d has no ground constraint at solver %d frame %d."), Target.Particle->ParticleIndex, TargetSolverId, Frame));
	}

	// The inspector only learns of selection changes, so it is opened before selecting.
	if (const TSharedPtr<FTabManager> TabManager = MainTab->GetTabManager())
	{
		TabManager->TryInvokeTab(FChaosVDTabID::ConstraintsInspector);
	}
	SelectionObject->SelectData(SelectionObject->MakeSelectionHandle(Constraint));

	const TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetNumberField(TEXT("Frame"), Frame);
	Result->SetNumberField(TEXT("SolverId"), TargetSolverId);
	Result->SetNumberField(TEXT("ConstraintIndex"), Constraint->ConstraintIndex);
	Result->SetObjectField(TEXT("Character"), Private::MakeParticleJson(Target.Particle.GetValue()));
	FString GroundError;
	const FParticleCatalog* Catalog = Target.Loaded->ResolveCatalog();
	const FParticleCatalogEntry* Ground = Catalog ? Private::ResolveParticle(*Catalog, FString::FromInt(Constraint->GroundParticleIndex), TargetSolverId, GroundError) : nullptr;
	if (Ground)
	{
		Result->SetObjectField(TEXT("Ground"), Private::MakeParticleJson(*Ground));
	}
	else
	{
		Result->SetNumberField(TEXT("Ground"), Constraint->GroundParticleIndex);
	}
	return Private::SerializeJsonObject(Result);
}

FString UChaosVDNavigationToolset::CvdSetCamera(const FVector& Location, const FVector& LookAt, int32 RecordingId, const FString& Particles, int32 SolverId)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::NavigationTools;

	if ((LookAt - Location).IsNearlyZero())
	{
		return Private::MakeErrorJson(TEXT("LookAt must differ from Location."));
	}
	if (!FGlobalTabmanager::Get()->FindExistingLiveTab(FChaosVDTabID::ChaosVisualDebuggerTab).IsValid())
	{
		return Private::MakeErrorJson(TEXT("No CVD window is open; show a frame with CvdShowFrame first."));
	}

	TArray<FString> ParticleSpecs;
	Particles.ParseIntoArray(ParticleSpecs, TEXT(","));
	for (FString& Spec : ParticleSpecs)
	{
		Spec.TrimStartAndEndInline();
	}
	ParticleSpecs.RemoveAll([](const FString& Spec) { return Spec.IsEmpty(); });

	if (ParticleSpecs.IsEmpty())
	{
		if (!UChaosVDScriptingLibrary::SetViewportCamera(Location, LookAt))
		{
			return Private::MakeErrorJson(TEXT("The CVD window has no playback viewport."));
		}
		return CvdGetCamera();
	}

	const TSharedPtr<FChaosVDEngine> Engine = OpenViewerEngine();
	const TSharedPtr<FChaosVDScene> Scene = Engine.IsValid() ? Engine->GetCurrentScene() : nullptr;
	if (!Scene.IsValid())
	{
		return Private::MakeErrorJson(TEXT("The CVD window has no scene; show a frame with CvdShowFrame first."));
	}
	{
		FTarget ShownTarget;
		FString Error;
		if (!ResolveTarget(RecordingId, FString(), SolverId, ShownTarget, Error))
		{
			return Private::MakeErrorJson(Error);
		}
		if (!Navigation::SessionsShowFile(Engine->GetTraceSessionDescriptors(), ShownTarget.Loaded->FilePath))
		{
			return Private::MakeErrorJson(FString::Printf(TEXT("The CVD window does not show recording %d; show a frame with CvdShowFrame first."), RecordingId));
		}
	}

	FBox Bounds(ForceInit);
	TArray<FString> Framed;
	TArray<FString> NotInScene;
	for (const FString& Spec : ParticleSpecs)
	{
		FTarget Target;
		FString Error;
		if (!ResolveTarget(RecordingId, Spec, SolverId, Target, Error))
		{
			return Private::MakeErrorJson(Error);
		}
		const TSharedPtr<FChaosVDSceneParticle> SceneParticle = Scene->GetParticleInstance(Target.Particle->SolverId, Target.Particle->ParticleIndex);
		const FBox ParticleBounds = SceneParticle.IsValid() ? SceneParticle->GetBoundingBox() : FBox(ForceInit);
		if (ParticleBounds.IsValid)
		{
			Bounds += ParticleBounds;
			Framed.Add(Target.Particle->DebugName);
		}
		else
		{
			NotInScene.Add(Spec);
		}
	}
	if (!Bounds.IsValid)
	{
		return Private::MakeErrorJson(TEXT("None of the particles is in the CVD scene at the shown frame."));
	}

	// The CVD viewport has a 90 degree horizontal field of view and is much wider than tall, so frame for the
	// narrower vertical one.
	constexpr double ViewportFovDegrees = 40.0;
	const FVector FramingLocation = Navigation::ComputeFramingLocation(Bounds, LookAt - Location, ViewportFovDegrees);
	if (!UChaosVDScriptingLibrary::SetViewportCamera(FramingLocation, Bounds.GetCenter()))
	{
		return Private::MakeErrorJson(TEXT("The CVD window has no playback viewport."));
	}

	const TSharedRef<FJsonObject> Root = NavigationTools::MakeCameraJson();
	Root->SetArrayField(TEXT("Framed"), Private::MakeStringArrayJson(Framed));
	if (!NotInScene.IsEmpty())
	{
		Root->SetArrayField(TEXT("NotInScene"), Private::MakeStringArrayJson(NotInScene));
	}
	return Private::SerializeJsonObject(Root);
}

FString UChaosVDNavigationToolset::CvdGetCamera()
{
	using namespace UE::ChaosVDToolset;

	FVector Location = FVector::ZeroVector;
	FRotator Rotation = FRotator::ZeroRotator;
	if (!FGlobalTabmanager::Get()->FindExistingLiveTab(FChaosVDTabID::ChaosVisualDebuggerTab).IsValid() || !UChaosVDScriptingLibrary::GetViewportCamera(Location, Rotation))
	{
		return Private::MakeErrorJson(TEXT("No CVD viewport; show a frame with CvdShowFrame first."));
	}
	return Private::SerializeJsonObject(NavigationTools::MakeCameraJson());
}
