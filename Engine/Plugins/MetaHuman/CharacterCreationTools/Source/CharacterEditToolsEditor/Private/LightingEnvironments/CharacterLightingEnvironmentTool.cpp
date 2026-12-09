// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LightingEnvironments/CharacterLightingEnvironmentTool.h"

// Core
#include "Algo/Contains.h"
#include "CoreGlobals.h"
#include "Logging/TokenizedMessage.h"
#include "Misc/ITransaction.h"
#include "Misc/NotNull.h"
#include "Misc/PackageName.h"
#include "Templates/UnrealTemplate.h"

// CoreUObject
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"

// Engine
#include "Components/SceneComponent.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Kismet/KismetSystemLibrary.h"

// Transactions
#include "ScopedTransaction.h"

// UnrealEd
#include "LevelInstance/LevelInstanceInterface.h"

// CharacterEditTools
#include "CharacterEditToolsSettings.h"
#include "CharacterEditToolsLog.h"

// CharacterEditToolsEditor
#include "LightingEnvironments/ICharacterLightingEnvironmentBackground.h"
#include "LightingEnvironments/ICharacterEnvironmentLightRig.h"
#include "LightingEnvironments/ICharacterLightingCameraProvider.h"
#include "Tools/CharacterEditAssetLock.h"
#include "Tools/LightingEnvironments/CharacterLightingEnvironmentConfig.h"

#define LOCTEXT_NAMESPACE "CharacterLightingEnvironmentTool"

namespace
{
	// Unloads a temp-package streaming level, clearing RF_Standalone on the inner world/package/nested objects
	// (the editor GC helper skips that, so the inner UWorld would otherwise leak).
	static void RequestStreamingLevelUnload(ULevelStreaming* Level)
	{
		if (!IsValid(Level))
		{
			return;
		}

		if (ULevel* LoadedLevel = Level->GetLoadedLevel())
		{
			if (UWorld* InnerWorld = LoadedLevel->GetTypedOuter<UWorld>())
			{
				InnerWorld->ClearFlags(RF_Standalone | RF_Public);
				if (UPackage* InnerPackage = InnerWorld->GetPackage())
				{
					InnerPackage->ClearFlags(RF_Standalone);
					ForEachObjectWithPackage(InnerPackage, [](UObject* Obj)
						{
							Obj->ClearFlags(RF_Standalone);
							return true;
						}, EGetObjectsFlags::IncludeNestedObjects);
				}
			}
		}

		Level->SetShouldBeLoaded(false);
		Level->SetShouldBeVisibleInEditor(false);
		Level->SetIsRequestingUnloadAndRemoval(true);
	}

	// Drops an unloaded streaming level from the preview world and discards it, its inner world and its actors.
	static void DiscardUnloadedLevel(TNotNull<UWorld*> InPreviewWorld, TNotNull<ULevel*> InLevel)
	{
		// Nothing done to the discarded level may be recorded: an enclosing transaction would keep the level alive, and
		// destroying a child actor component's child modifies the child and its level even when the component isn't.
		TGuardValue<ITransaction*> SuppressTransaction(GUndo, nullptr);

		InPreviewWorld->RemoveLevel(InLevel);

		// Tear down the inner world before GC (matches UEditorLevelUtils::PrivateDestroyLevel).
		if (UWorld* InnerWorld = InLevel->GetTypedOuter<UWorld>())
		{
			if (InnerWorld != InPreviewWorld)
			{
				InnerWorld->CleanupWorld();
				InnerWorld->MarkAsGarbage();
			}
		}

		// Unloading destroys none of the level's actors, so editor systems that track actors until they are destroyed
		// or collected, such as the editor data storage, would otherwise keep querying them, and through them this
		// discarded level, until the next garbage collection.
		for (AActor* Actor : InLevel->Actors)
		{
			if (IsValid(Actor))
			{
				Actor->MarkComponentsAsGarbage(/*bModify*/ false);
				Actor->MarkAsGarbage();
			}
		}
		InLevel->MarkAsGarbage();
	}
}

void UCharacterLightingEnvironmentTool::Initialize(const FInitParams& InParams)
{
	// Seed the working copy from the host's persisted value.
	State = InParams.InitialState;

	// Store the scenario set + storage provider; streaming is deferred until SetPreviewWorld().
	EnvironmentSet = InParams.Config;
	LightingEnvironmentStorageProvider = InParams.Provider;

	ToolName = InParams.ToolName;

	// No active environment seeded: fall back to the provider's default scenario so the tool reports a valid
	// default immediately (the host can then persist it). Only the State name is seeded; streaming happens later
	// in SetPreviewWorld() via RestorePersistedEnvironment().
	if (!State.IsValid())
	{
		if (const UCharacterLightingEnvironmentConfig* Set = GetEnvironmentSet())
		{
			State.ActiveEnvironmentName = Set->DefaultScenario;
		}
	}
}

//////////////////////////////////////////////////////////////////////////
// Preview world

void UCharacterLightingEnvironmentTool::SetPreviewWorld(UWorld* InWorld)
{
	if (PreviewWorld.Get() == InWorld)
	{
		return;
	}

	// Detach from any current world: unstream everything the tool added.
	if (PreviewWorld.IsValid())
	{
		TearDownPreview();
	}

	PreviewWorld = InWorld;

	// Attach: stream the set, show State's environment, re-apply rotation/colour. Suppress commit so restoring
	// persisted state isn't treated as a new edit.
	if (IsValid(InWorld))
	{
		TGuardValue<bool> SuppressCommitGuard(bSuppressCommit, true);
		LoadEnvironmentSet(EnvironmentSet);
	}

	// Repaint observers for the attach/detach.
	NotifyChanged();

	UE_LOGF(LogCharacterEditTools, Display, "Lighting tool: %ls preview world",
		IsValid(InWorld) ? TEXT("attached") : TEXT("detached"));
}

UWorld* UCharacterLightingEnvironmentTool::GetPreviewWorld() const
{
	return PreviewWorld.Get();
}

bool UCharacterLightingEnvironmentTool::HasPreviewWorld() const
{
	return PreviewWorld.IsValid();
}

void UCharacterLightingEnvironmentTool::TearDownPreview()
{
	UWorld* World = PreviewWorld.Get();
	if (IsValid(World))
	{
		// Unstream every streaming level (the tool is the only streamer into the host's preview world). Capture
		// loaded ULevel*s before the flush to drop them from World->Levels[] afterwards (UWorld::RemoveFromWorld
		// only does that for game worlds).
		TArray<ULevel*> LoadedLevelsToRemove;
		for (ULevelStreaming* StreamingLevel : World->GetStreamingLevels())
		{
			if (!IsValid(StreamingLevel))
			{
				continue;
			}

			if (ULevel* LoadedLevel = StreamingLevel->GetLoadedLevel())
			{
				LoadedLevelsToRemove.Add(LoadedLevel);
			}
			RequestStreamingLevelUnload(StreamingLevel);
		}

		World->FlushLevelStreaming(EFlushLevelStreamingType::Full);

		for (ULevel* LoadedLevel : LoadedLevelsToRemove)
		{
			if (IsValid(LoadedLevel))
			{
				DiscardUnloadedLevel(World, LoadedLevel);
			}
		}
	}

	// Clear streaming bookkeeping; state is left untouched.
	SelectedCustomLightingEnvStreamingLevels.Empty();
	PostProcessLevels.Empty();
	ResidentLevelPaths.Empty();
	StreamedEnvironmentName = NAME_None;

	// The tracked rig parent belonged to the detached world; drop tracking so the next attach re-baselines.
	ResetCameraRelativeLightingTracking();
}

//////////////////////////////////////////////////////////////////////////
// Environment set / scenarios

void UCharacterLightingEnvironmentTool::LoadEnvironmentSet(UCharacterLightingEnvironmentConfig* InSet)
{
	if (!IsValid(InSet))
	{
		return;
	}

	if (!InSet->PostProcessBaseLevel.IsNull())
	{
		const FSoftObjectPath BasePath = InSet->PostProcessBaseLevel.ToSoftObjectPath();
		AddResidentLevels(MakeArrayView(&BasePath, 1));
		LoadPostProcessScenario(BasePath);
	}

	TArray<FSoftObjectPath> ScenarioPaths;
	ScenarioPaths.Reserve(InSet->Scenarios.Num());
	for (const FCharacterLightingScenario& Scenario : InSet->Scenarios)
	{
		if (!Scenario.Level.IsNull())
		{
			ScenarioPaths.Add(Scenario.Level.ToSoftObjectPath());
		}
	}

	AddResidentLevels(ScenarioPaths);
	LoadLightingScenarios(ScenarioPaths);

	// Show the persisted environment (custom or scenario), else the default.
	RestorePersistedEnvironment();
}

UCharacterLightingEnvironmentConfig* UCharacterLightingEnvironmentTool::GetEnvironmentSet() const
{
	return EnvironmentSet;
}

bool UCharacterLightingEnvironmentTool::SetActiveScenario(FName ScenarioName)
{
	const FString LevelAssetName = ResolveScenarioLevelAssetName(ScenarioName);
	if (LevelAssetName.IsEmpty())
	{
		return false;
	}

	// Transact ONLY State, in a scope that closes before streaming runs. Streaming destroys temp-package actors
	// whose Modify() (via UWorld::DestroyActor) would, inside the transaction, pin their inner worlds forever
	// (a leak per switch). The preview is re-streamed from State on undo. bSuppressCommit opens no transaction.
	{
		FScopedTransaction Transaction(LOCTEXT("SetActiveScenario", "Set Lighting Scenario"), !bSuppressCommit);
		Modify();

		// Record the active environment in State (world or not).
		State.ActiveEnvironmentName = ScenarioName;
	}

	// Genuine user edits only (reconcile paths set bSuppressCommit).
	if (!bSuppressCommit)
	{
		bIsShowingFallbackScenario = false;
		UE_LOGF(LogCharacterEditTools, Display, "Lighting tool: set active scenario '%ls'", *ScenarioName.ToString());
	}

	// Reconcile the preview only when a world is attached.
	if (HasPreviewWorld())
	{
		// Capture the rig parent's rotation before the swap so the camera-relative angle carries onto the new rig
		// (otherwise the glow no longer lines up with the camera).
		const TOptional<FRotator> PreSwapParentRotation = CaptureLightRigParentRotation();

		// Leaving a custom environment: unload it, restore the post-process base.
		if (IsCustomEnvironmentActive())
		{
			UnloadCustomEnvironmentLevels();
			SetPostProcessVisible(true);
		}

		ShowOnlyScenarioLevel(LevelAssetName);
		StreamedEnvironmentName = ScenarioName;

		Flush();
		ReapplyActiveActorState();

		// Re-align the new rig parent to the captured angle, then drop tracking so the next tick re-baselines there.
		if (PreSwapParentRotation.IsSet())
		{
			SetLightRigParentRotation(PreSwapParentRotation.GetValue());
		}
		ResetCameraRelativeLightingTracking();
	}

	NotifyCommitted();

	return true;
}

FName UCharacterLightingEnvironmentTool::GetActiveScenario() const
{
	// The active name is a scenario only when not a custom preset.
	return IsActiveEnvironmentCustom() ? NAME_None : State.ActiveEnvironmentName;
}

TArray<FName> UCharacterLightingEnvironmentTool::GetScenarioNames() const
{
	TArray<FName> Names;
	const UCharacterLightingEnvironmentConfig* ScenarioSet = GetEnvironmentSet();
	const bool bIsAttached = CheckScriptAttached(TEXT("GetScenarioNames"));
	if (!bIsAttached || !ScenarioSet)
	{
		return Names;
	}

	const TConstArrayView<FCharacterLightingScenario> CustomEnvironments = GetCustomLightingEnvironments();
	for (const FCharacterLightingScenario& Scenario : ScenarioSet->Scenarios)
	{
		const bool bIsHidden = Algo::ContainsBy(CustomEnvironments, Scenario.Name, &FCharacterLightingScenario::Name);
		// None is the unset selection, so an unnamed scenario cannot be selected.
		if (!Scenario.Name.IsNone() && !bIsHidden && !ResolveScenarioLevelAssetName(Scenario.Name).IsEmpty())
		{
			Names.Add(Scenario.Name);
		}
	}
	return Names;
}

void UCharacterLightingEnvironmentTool::ScriptSetActiveScenario(const FName ScenarioName)
{
	const FCharacterEditOperation Operation = BeginScriptOperation(TEXT("SetActiveScenario"));
	if (!Operation.IsAcquired())
	{
		return;
	}

	const TArray<FName> Names = GetScenarioNames();
	if (!Names.Contains(ScenarioName))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetActiveScenario: no lighting scenario named '%s'; valid scenarios: %s."),
			*ScenarioName.ToString(), *FString::JoinBy(Names, TEXT(", "), [](const FName Name) { return Name.ToString(); })));
		return;
	}

	// Unchanged: selecting again would record and dirty the asset for nothing. A scenario the tool fell back to is
	// still selected, since the asset holds the name it fell back from.
	if (GetActiveScenario() == ScenarioName && !bIsShowingFallbackScenario)
	{
		return;
	}

	const bool bIsShown = SetActiveScenario(ScenarioName);
	if (!bIsShown)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetActiveScenario: the scenario '%s' could not be shown; see the output log."), *ScenarioName.ToString()));
	}
}

FName UCharacterLightingEnvironmentTool::ScriptGetActiveScenario() const
{
	const bool bIsAttached = CheckScriptAttached(TEXT("GetActiveScenario"));
	return bIsAttached ? GetActiveScenario() : NAME_None;
}

//////////////////////////////////////////////////////////////////////////
// Custom environment

void UCharacterLightingEnvironmentTool::RestorePersistedEnvironment()
{
	// Runs during Initialize/SetState: reconcile without firing OnCommitted (don't re-persist a restored value).
	TGuardValue<bool> SuppressCommitGuard(bSuppressCommit, true);

	const FName PersistedName = State.ActiveEnvironmentName;

	if (!PersistedName.IsNone())
	{
		// Prefer a custom preset matching the persisted name.
		TConstArrayView<FCharacterLightingScenario> CustomEnvironments = GetCustomLightingEnvironments();

		const bool bIsCustom = Algo::ContainsBy(CustomEnvironments, PersistedName, &FCharacterLightingScenario::Name);

		if (bIsCustom && SetActiveCustomEnvironmentByName(PersistedName))
		{
			return;
		}

		// Otherwise a scenario matching it.
		if (SetActiveScenario(PersistedName))
		{
			return;
		}
	}

	// Nothing resolvable: show the default scenario. This path does not commit, so the host keeps the persisted name.
	if (const UCharacterLightingEnvironmentConfig* Set = GetEnvironmentSet())
	{
		const bool bIsDefaultShown = SetActiveScenario(Set->DefaultScenario);
		bIsShowingFallbackScenario = bIsDefaultShown && PersistedName != Set->DefaultScenario;
	}
}

void UCharacterLightingEnvironmentTool::SetCustomEnvironment(FName InName, const FSoftObjectPath& EnvironmentPath)
{
	if (InName.IsNone() || EnvironmentPath.IsNull())
	{
		return;
	}

	// Transact ONLY State, closing before streaming (temp-package actor Modify() must stay out of the undo
	// buffer or their inner worlds leak per switch; see SetActiveScenario).
	{
		FScopedTransaction Transaction(LOCTEXT("SetCustomEnvironment", "Set Custom Lighting Environment"), !bSuppressCommit);
		Modify();

		// Record the active environment in State (world or not).
		State.ActiveEnvironmentName = InName;
	}

	if (!bSuppressCommit)
	{
		bIsShowingFallbackScenario = false;
		UE_LOGF(LogCharacterEditTools, Display, "Lighting tool: set custom environment '%ls'", *InName.ToString());
	}

	if (HasPreviewWorld())
	{
		// Capture the current light-rig parent rotation before the swap so the camera-relative angle carries
		// onto the new environment's rig (otherwise the background glow no longer lines up with the camera).
		const TOptional<FRotator> PreSwapParentRotation = CaptureLightRigParentRotation();

		// Replace any previous custom environment, then hide the scenarios + post-process base.
		UnloadCustomEnvironmentLevels();
		HideAllScenarioLevels();
		SetPostProcessVisible(false);

		LoadCustomEnvironmentLevels(EnvironmentPath);
		StreamedEnvironmentName = InName;

		Flush();
		ReapplyActiveActorState();

		// Re-align the new rig parent to the captured angle, then drop tracking so the next tick re-baselines there.
		if (PreSwapParentRotation.IsSet())
		{
			SetLightRigParentRotation(PreSwapParentRotation.GetValue());
		}
		ResetCameraRelativeLightingTracking();
	}

	NotifyCommitted();
}

void UCharacterLightingEnvironmentTool::ClearCustomEnvironment()
{
	// Nothing to do when the active environment isn't a custom preset.
	if (!IsActiveEnvironmentCustom())
	{
		return;
	}

	// Return to the default scenario (recorded in State, world or not).
	FName ScenarioToShow = NAME_None;
	if (const UCharacterLightingEnvironmentConfig* Set = GetEnvironmentSet())
	{
		ScenarioToShow = Set->DefaultScenario;
	}

	// Transact ONLY State, closing before the unload (temp-package actor Modify() must stay out of the undo
	// buffer; see SetActiveScenario).
	{
		FScopedTransaction Transaction(LOCTEXT("ClearCustomEnvironment", "Clear Custom Lighting Environment"), !bSuppressCommit);
		Modify();
		State.ActiveEnvironmentName = ScenarioToShow;
	}

	if (!bSuppressCommit)
	{
		bIsShowingFallbackScenario = false;
		UE_LOGF(LogCharacterEditTools, Display, "Lighting tool: cleared custom environment (now scenario '%ls')", *ScenarioToShow.ToString());
	}

	if (HasPreviewWorld())
	{
		// Capture the current light-rig parent rotation before the swap so the camera-relative angle carries
		// onto the restored scenario's rig (otherwise the background glow no longer lines up with the camera).
		const TOptional<FRotator> PreSwapParentRotation = CaptureLightRigParentRotation();

		UnloadCustomEnvironmentLevels();
		SetPostProcessVisible(true);

		const FString LevelAssetName = ResolveScenarioLevelAssetName(ScenarioToShow);
		if (!LevelAssetName.IsEmpty() && ShowOnlyScenarioLevel(LevelAssetName))
		{
			StreamedEnvironmentName = ScenarioToShow;
		}

		Flush();
		ReapplyActiveActorState();

		// Re-align the new rig parent to the captured angle, then drop tracking so the next tick re-baselines there.
		if (PreSwapParentRotation.IsSet())
		{
			SetLightRigParentRotation(PreSwapParentRotation.GetValue());
		}
		ResetCameraRelativeLightingTracking();
	}

	NotifyCommitted();
}

bool UCharacterLightingEnvironmentTool::IsCustomEnvironmentActive() const
{
	// Active exactly when its levels are currently streamed.
	return !SelectedCustomLightingEnvStreamingLevels.IsEmpty();
}

bool UCharacterLightingEnvironmentTool::IsActiveEnvironmentCustom() const
{
	// Custom when the name matches a provider custom entry; custom wins over a same-named scenario.
	if (State.ActiveEnvironmentName.IsNone())
	{
		return false;
	}

	return Algo::ContainsBy(GetCustomLightingEnvironments(), State.ActiveEnvironmentName, &FCharacterLightingScenario::Name);
}

FSoftObjectPath UCharacterLightingEnvironmentTool::GetActiveEnvironmentLevel() const
{
	if (IsActiveEnvironmentCustom())
	{
		const TConstArrayView<FCharacterLightingScenario> CustomEnvironments = GetCustomLightingEnvironments();
		const FCharacterLightingScenario* Found = CustomEnvironments.FindByPredicate(
			[this](const FCharacterLightingScenario& Candidate) { return Candidate.Name == State.ActiveEnvironmentName; });

		return Found ? Found->Level.ToSoftObjectPath() : FSoftObjectPath();
	}

	if (const UCharacterLightingEnvironmentConfig* Set = GetEnvironmentSet())
	{
		if (const FCharacterLightingScenario* Scenario = Set->FindScenarioByName(State.ActiveEnvironmentName))
		{
			return Scenario->Level.ToSoftObjectPath();
		}
	}

	return FSoftObjectPath();
}

bool UCharacterLightingEnvironmentTool::IsCustomEnvironmentPackage(FName PackageName) const
{
	return SelectedCustomLightingEnvStreamingLevels.ContainsByPredicate(
		[PackageName](const TWeakObjectPtr<ULevelStreaming>& Level)
		{
			return Level.IsValid() && Level->PackageNameToLoad == PackageName;
		});
}

TConstArrayView<FCharacterLightingScenario> UCharacterLightingEnvironmentTool::GetCustomLightingEnvironments() const
{
	if (LightingEnvironmentStorageProvider)
	{
		return LightingEnvironmentStorageProvider->GetCustomLightingEnvironments();
	}

	return {};
}

bool UCharacterLightingEnvironmentTool::SetActiveCustomEnvironmentByName(FName InName)
{
	const TConstArrayView<FCharacterLightingScenario> CustomEnvironments = GetCustomLightingEnvironments();
	const FCharacterLightingScenario* Found = CustomEnvironments.FindByPredicate(
		[InName](const FCharacterLightingScenario& Candidate) { return Candidate.Name == InName; });

	if (Found && !Found->Level.IsNull())
	{
		SetCustomEnvironment(InName, Found->Level.ToSoftObjectPath());
		return true;
	}

	return false;
}

FName UCharacterLightingEnvironmentTool::GetActiveCustomEnvironmentName() const
{
	// The active name is custom only when it resolves to a provider preset.
	return IsActiveEnvironmentCustom() ? State.ActiveEnvironmentName : NAME_None;
}

void UCharacterLightingEnvironmentTool::AddCustomLightingEnvironment(const FCharacterLightingScenario& InEnvironment)
{
	if (LightingEnvironmentStorageProvider)
	{
		LightingEnvironmentStorageProvider->AddCustomLightingEnvironment(InEnvironment);
		UE_LOGF(LogCharacterEditTools, Display, "Lighting tool: added custom environment '%ls'", *InEnvironment.Name.ToString());
		NotifyChanged();
	}
}

void UCharacterLightingEnvironmentTool::RemoveCustomLightingEnvironment(FName InName)
{
	if (!LightingEnvironmentStorageProvider)
	{
		return;
	}

	// If removing the active environment, return to a scenario first.
	if (GetActiveCustomEnvironmentName() == InName)
	{
		ClearCustomEnvironment();
	}

	LightingEnvironmentStorageProvider->RemoveCustomLightingEnvironment(InName);
	UE_LOGF(LogCharacterEditTools, Display, "Lighting tool: removed custom environment '%ls'", *InName.ToString());
	NotifyChanged();
}

//////////////////////////////////////////////////////////////////////////
// Actor ops

void UCharacterLightingEnvironmentTool::SetLightRigRotation(float InRotation)
{
	if (State.LightRotation == InRotation)
	{
		return;
	}

	// One undoable edit (the live drag calls PreviewLightRigRotation per frame, this once on commit).
	// Transact ONLY State, then apply to actors AFTER the transaction closes: recording the temp-package
	// light-rig actors' Modify() in the undo buffer would pin their inner world (leak on env switch).
	{
		FScopedTransaction Transaction(LOCTEXT("SetLightRigRotation", "Set Light Rig Rotation"), !bSuppressCommit);
		Modify();
		State.LightRotation = InRotation;
	}

	if (!bSuppressCommit)
	{
		UE_LOGF(LogCharacterEditTools, Display, "Lighting tool: set light rig rotation to %.2f", InRotation);
	}

	ApplyLightRotationToActors(InRotation);

	NotifyCommitted();
}

void UCharacterLightingEnvironmentTool::SetBackgroundColor(const FLinearColor& InBackgroundColor)
{
	if (State.BackgroundColor == InBackgroundColor)
	{
		return;
	}

	// One undoable edit (live drag calls PreviewBackgroundColor per frame, this once on commit).
	// Transact ONLY State, then apply after it closes (see SetLightRigRotation: recording the temp-package
	// background actors would leak their inner world on env switch).
	{
		FScopedTransaction Transaction(LOCTEXT("SetBackgroundColor", "Set Background Color"), !bSuppressCommit);
		Modify();
		State.BackgroundColor = InBackgroundColor;
	}

	if (!bSuppressCommit)
	{
		UE_LOGF(LogCharacterEditTools, Display, "Lighting tool: set background color to %ls", *InBackgroundColor.ToString());
	}

	ApplyBackgroundColorToActors(InBackgroundColor);

	NotifyCommitted();
}

void UCharacterLightingEnvironmentTool::PreviewLightRigRotation(float InRotation)
{
	// Live feedback only: apply + repaint, no State write/commit. SetLightRigRotation commits at drag end.
	ApplyLightRotationToActors(InRotation);

	NotifyChanged();
}

void UCharacterLightingEnvironmentTool::PreviewBackgroundColor(const FLinearColor& InBackgroundColor)
{
	// Live feedback only: apply + repaint, no State write/commit. SetBackgroundColor commits at drag end.
	ApplyBackgroundColorToActors(InBackgroundColor);

	NotifyChanged();
}

const FCharacterLightingEnvironmentState& UCharacterLightingEnvironmentTool::GetState() const
{
	return State;
}

void UCharacterLightingEnvironmentTool::SetState(const FCharacterLightingEnvironmentState& InState)
{
	// Seed/restore a value the host already holds. Undo/redo bypass this (the engine calls PostEditUndo()).
	// Overwrite the working copy, then reconcile without a transaction or OnCommitted.
	State = InState;
	bIsShowingFallbackScenario = false;

	TGuardValue<bool> SuppressCommitGuard(bSuppressCommit, true);
	ReconcilePreviewToState();
}

void UCharacterLightingEnvironmentTool::ReconcileAfterUndo()
{
	// Base wraps us in the suppress guard and fires OnCommitted afterwards (the asset mirror is stale). Bring
	// the preview in line with the restored State; ReconcilePreviewToState() broadcasts OnChanged.
	ReconcilePreviewToState();
}

void UCharacterLightingEnvironmentTool::ReconcilePreviewToState()
{
	// State is already the desired value; bring the preview in line. StreamedEnvironmentName tracks what's
	// actually streamed (undo didn't rewind it), so re-stream only when it differs from the restored State.
	if (State.ActiveEnvironmentName == StreamedEnvironmentName)
	{
		// Same environment streamed: only rotation/colour can differ, re-apply them.
		ReapplyActiveActorState();
		NotifyChanged();
		return;
	}

	// Environment changed: RestorePersistedEnvironment re-streams it and re-applies rotation/colour (broadcasts OnChanged).
	RestorePersistedEnvironment();
}

void UCharacterLightingEnvironmentTool::ApplyLightRotationToActors(float InRotation)
{
	if (!PreviewWorld.IsValid())
	{
		return;
	}

	for (FActorIterator It(PreviewWorld.Get()); It; ++It)
	{
		AActor* Actor = *It;
		if (IsValid(Actor) && Actor->GetClass()->ImplementsInterface(UCharacterEnvironmentLightRig::StaticClass()))
		{
			ICharacterEnvironmentLightRig::Execute_SetRotation(Actor, InRotation);
		}
	}
}

void UCharacterLightingEnvironmentTool::ApplyBackgroundColorToActors(const FLinearColor& InBackgroundColor)
{
	if (!PreviewWorld.IsValid())
	{
		return;
	}

	for (FActorIterator It(PreviewWorld.Get()); It; ++It)
	{
		AActor* Actor = *It;
		if (IsValid(Actor) && Actor->GetClass()->ImplementsInterface(UCharacterLightingEnvironmentBackground::StaticClass()))
		{
			ICharacterLightingEnvironmentBackground::Execute_SetBackgroundColor(Actor, InBackgroundColor);
		}
	}
}

AActor* UCharacterLightingEnvironmentTool::FindLightRigParentActor() const
{
	if (!PreviewWorld.IsValid())
	{
		return nullptr;
	}

	// Parent of the first light-rig actor. The rig's own SetRotation (user slider) is independent of this
	// camera-relative tracking, which only rotates the PARENT.
	for (FActorIterator It(PreviewWorld.Get()); It; ++It)
	{
		AActor* Actor = *It;
		if (IsValid(Actor) && Actor->GetClass()->ImplementsInterface(UCharacterEnvironmentLightRig::StaticClass()))
		{
			if (AActor* ParentActor = Actor->GetAttachParentActor())
			{
				return ParentActor;
			}
		}
	}

	return nullptr;
}

TOptional<FRotator> UCharacterLightingEnvironmentTool::CaptureLightRigParentRotation() const
{
	if (const AActor* ParentActor = FindLightRigParentActor())
	{
		return ParentActor->GetActorRotation();
	}

	return TOptional<FRotator>();
}

void UCharacterLightingEnvironmentTool::SetLightRigParentRotation(const FRotator& InRotation)
{
	if (AActor* ParentActor = FindLightRigParentActor())
	{
		ParentActor->SetActorRotation(InRotation);
	}
}

void UCharacterLightingEnvironmentTool::ResetCameraRelativeLightingTracking()
{
	WeakLightRigParent = nullptr;
	bHasPrevCameraYaw = false;
}

void UCharacterLightingEnvironmentTool::SetCameraProvider(ICharacterLightingCameraProvider* InProvider)
{
	CameraProvider = InProvider;

	// Re-baseline against the new provider's camera next tick.
	ResetCameraRelativeLightingTracking();
}

ETickableTickType UCharacterLightingEnvironmentTool::GetTickableTickType() const
{
	// Conditional so IsTickable() gates per-frame; the CDO never ticks.
	return HasAnyFlags(RF_ClassDefaultObject) ? ETickableTickType::Never : ETickableTickType::Conditional;
}

bool UCharacterLightingEnvironmentTool::IsTickable() const
{
	// Only tick with camera-relative work to do (tracking on, world attached, provider set); keeps idle instances idle.
	return bEnableLightRigCameraTracking && HasPreviewWorld() && CameraProvider != nullptr;
}

TStatId UCharacterLightingEnvironmentTool::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCharacterLightingEnvironmentTool, STATGROUP_Tickables);
}

void UCharacterLightingEnvironmentTool::Tick(float DeltaTime)
{
	// IsTickable() guarantees these are set, but guard defensively.
	if (!CameraProvider)
	{
		return;
	}

	// bIsViewportSettled false suspends + re-baselines tracking.
	const ICharacterLightingCameraProvider::FCameraInfo CameraInfo = CameraProvider->GetLightingCameraInfo();
	UpdateLightRigParentRotation(CameraInfo.WorldCameraRotation.Yaw, CameraInfo.WorldCameraRotation.Pitch, CameraInfo.bIsViewportSettled);
}

void UCharacterLightingEnvironmentTool::UpdateLightRigParentRotation(double InWorldCameraYaw, double InWorldCameraPitch, bool bIsViewportSettled)
{
	// While framing, the initial focus produces a transient yaw; drop tracking to re-baseline once settled.
	if (!bIsViewportSettled)
	{
		ResetCameraRelativeLightingTracking();
		return;
	}

	AActor* LightRigParent = FindLightRigParentActor();
	if (!LightRigParent)
	{
		// No rig yet (no environment / still streaming); drop tracking to re-baseline when one appears.
		ResetCameraRelativeLightingTracking();
		return;
	}

	// Gimbal lock near the vertical poles: extracted yaw can jump 180 in one tick through a top-down view.
	// Drop tracking near the pole, re-baseline when the camera returns.
	constexpr double NearVerticalPitchDegrees = 89.0;
	if (FMath::Abs(InWorldCameraPitch) > NearVerticalPitchDegrees)
	{
		bHasPrevCameraYaw = false;
		return;
	}

	// First observation of this parent: adopt its rotation as the baseline and store the camera yaw, preserving
	// the authored/restored rotation (never write the parent on a baseline tick).
	const bool bNewParent = (WeakLightRigParent.Get() != LightRigParent);
	if (bNewParent || !bHasPrevCameraYaw)
	{
		WeakLightRigParent = LightRigParent;
		LastCameraYaw = InWorldCameraYaw;
		bHasPrevCameraYaw = true;
		return;
	}

	// Shortest-arc yaw delta since the last tracked tick.
	const double DeltaYaw = FMath::UnwindDegrees(InWorldCameraYaw - LastCameraYaw);
	LastCameraYaw = InWorldCameraYaw;

	if (FMath::IsNearlyZero(DeltaYaw, UE_KINDA_SMALL_NUMBER))
	{
		return;
	}

	// += because the rig must yaw WITH the camera (camera-relative), staying on the same side of the screen.
	FRotator ParentRotation = LightRigParent->GetActorRotation();
	ParentRotation.Yaw = FMath::UnwindDegrees(ParentRotation.Yaw + DeltaYaw);
	LightRigParent->SetActorRotation(ParentRotation);
}

bool UCharacterLightingEnvironmentTool::HasLightRig() const
{
	if (!PreviewWorld.IsValid())
	{
		return false;
	}

	for (FActorIterator It(PreviewWorld.Get()); It; ++It)
	{
		const AActor* Actor = *It;
		if (Actor && Actor->GetClass()->ImplementsInterface(UCharacterEnvironmentLightRig::StaticClass()))
		{
			return true;
		}
	}

	return false;
}

bool UCharacterLightingEnvironmentTool::HasBackground() const
{
	if (!PreviewWorld.IsValid())
	{
		return false;
	}

	for (FActorIterator It(PreviewWorld.Get()); It; ++It)
	{
		const AActor* Actor = *It;
		if (Actor && Actor->GetClass()->ImplementsInterface(UCharacterLightingEnvironmentBackground::StaticClass()))
		{
			return true;
		}
	}

	return false;
}

float UCharacterLightingEnvironmentTool::GetLightRigRotation() const
{
	return State.LightRotation;
}

FLinearColor UCharacterLightingEnvironmentTool::GetBackgroundColor() const
{
	return State.BackgroundColor;
}

FText UCharacterLightingEnvironmentTool::GetActiveEnvironmentDisplayName() const
{
	if (IsActiveEnvironmentCustom())
	{
		const FName CustomEnvironmentName = State.ActiveEnvironmentName;
		return CustomEnvironmentName.IsNone() ? FText::GetEmpty() : FText::FromName(CustomEnvironmentName);
	}

	if (const UCharacterLightingEnvironmentConfig* Set = GetEnvironmentSet())
	{
		if (const FCharacterLightingScenario* Scenario = Set->FindScenarioByName(State.ActiveEnvironmentName))
		{
			return Scenario->DisplayName.IsEmpty() ? FText::FromName(Scenario->Name) : Scenario->DisplayName;
		}
	}

	return FText::GetEmpty();
}

//////////////////////////////////////////////////////////////////////////
// Internals

FString UCharacterLightingEnvironmentTool::ResolveScenarioLevelAssetName(FName ScenarioName) const
{
	if (const UCharacterLightingEnvironmentConfig* Set = GetEnvironmentSet())
	{
		if (const FCharacterLightingScenario* Scenario = Set->FindScenarioByName(ScenarioName))
		{
			return Scenario->Level.ToSoftObjectPath().GetAssetName();
		}
	}

	return FString();
}

void UCharacterLightingEnvironmentTool::ReapplyActiveActorState()
{
	// State is the source of truth; apply directly (no broadcast — the caller broadcasts once per switch).
	ApplyLightRotationToActors(State.LightRotation);
	ApplyBackgroundColorToActors(State.BackgroundColor);
}

ULevelStreaming* UCharacterLightingEnvironmentTool::LoadLevel(const FSoftObjectPath& LevelPath, const FTransform& LevelTransform)
{
	if (!PreviewWorld.IsValid())
	{
		return nullptr;
	}

	TSoftObjectPtr<UWorld> LevelAsset(LevelPath);

	bool bLoaded = false;
	const FString OptionalOverrideName;
	const bool bLoadAsTempPackage = true;
	TSubclassOf<ULevelStreamingDynamic> OptionalStreamingClass;
	ULevelStreamingDynamic* StreamingLevel = ULevelStreamingDynamic::LoadLevelInstanceBySoftObjectPtr(PreviewWorld.Get(),
		LevelAsset,
		LevelTransform,
		bLoaded,
		OptionalOverrideName,
		OptionalStreamingClass,
		bLoadAsTempPackage);

	// Report a failed load (missing/renamed asset) so the caller can skip it instead of crashing.
	if (!bLoaded || !IsValid(StreamingLevel))
	{
		UE_LOGF(LogCharacterEditTools, Error, "Failed to stream lighting scenario %ls.", *LevelPath.ToString());
		return nullptr;
	}

	StreamingLevel->SetShouldBeVisibleInEditor(false);

	PreviewWorld->FlushLevelStreaming(EFlushLevelStreamingType::Full);

	ULevel* NewLevel = StreamingLevel->GetLoadedLevel();

	if (!NewLevel)
	{
		UE_LOGF(LogCharacterEditTools, Error, "Failed to add lighting scenario %ls.", *LevelPath.ToString());
		return nullptr;
	}

	ResetLoaders(StreamingLevel->GetWorldAsset().LoadSynchronous());

	// OFPA / World Partition actors live in their own packages; reset their loaders too, or a held FLinkerLoad
	// keeps a file handle open and blocks saving the source asset while loaded as a temp package.
	TSet<UObject*> ExternalActorPackages;
	for (const AActor* Actor : NewLevel->Actors)
	{
		if (UPackage* ExternalPackage = Actor ? Actor->GetExternalPackage() : nullptr)
		{
			ExternalActorPackages.Add(ExternalPackage);
		}
	}
	if (!ExternalActorPackages.IsEmpty())
	{
		ResetLoaders(ExternalActorPackages.Array());
	}

	return StreamingLevel;
}

void UCharacterLightingEnvironmentTool::LoadPostProcessScenario(const FSoftObjectPath& BaseLevelPath)
{
	// Order matters here.
	if (ULevelStreaming* BaseLevel = LoadLevel(BaseLevelPath))
	{
		BaseLevel->SetShouldBeVisibleInEditor(true);
		PostProcessLevels.Add(BaseLevel);
	}
}

void UCharacterLightingEnvironmentTool::LoadLightingScenarios(TConstArrayView<FSoftObjectPath> LevelPaths)
{
	for (const FSoftObjectPath& LightingScenarioPath : LevelPaths)
	{
		LoadLevel(LightingScenarioPath);
	}
}

void UCharacterLightingEnvironmentTool::AddResidentLevels(TConstArrayView<FSoftObjectPath> LevelPaths)
{
	for (const FSoftObjectPath& Path : LevelPaths)
	{
		ResidentLevelPaths.Add(Path);
	}
}

void UCharacterLightingEnvironmentTool::SetPostProcessVisible(bool bVisible)
{
	if (PostProcessLevels.Num() > 0 && PostProcessLevels[0])
	{
		PostProcessLevels[0]->SetShouldBeVisibleInEditor(bVisible);
	}
}

bool UCharacterLightingEnvironmentTool::ShowOnlyScenarioLevel(const FString& LevelAssetName)
{
	if (!PreviewWorld.IsValid())
	{
		return false;
	}

	bool bFound = false;
	for (ULevelStreaming* LevelStreaming : PreviewWorld->GetStreamingLevels())
	{
		if (!IsValid(LevelStreaming))
		{
			continue;
		}

		// Skip post-process levels and those pending unload/removal.
		if (PostProcessLevels.Contains(LevelStreaming) || LevelStreaming->GetIsRequestingUnloadAndRemoval())
		{
			continue;
		}

		const FString LightingScenarioName = LevelStreaming->GetWorldAsset().ToSoftObjectPath().GetAssetName();
		const bool bMatch = (LevelAssetName == LightingScenarioName);
		LevelStreaming->SetShouldBeVisibleInEditor(bMatch);
		bFound |= bMatch;
	}

	return bFound;
}

void UCharacterLightingEnvironmentTool::HideAllScenarioLevels()
{
	if (!PreviewWorld.IsValid())
	{
		return;
	}

	for (ULevelStreaming* LevelStreaming : PreviewWorld->GetStreamingLevels())
	{
		if (!IsValid(LevelStreaming))
		{
			continue;
		}

		if (PostProcessLevels.Contains(LevelStreaming) || LevelStreaming->GetIsRequestingUnloadAndRemoval())
		{
			continue;
		}

		LevelStreaming->SetShouldBeVisibleInEditor(false);
	}
}

void UCharacterLightingEnvironmentTool::Flush()
{
	if (PreviewWorld.IsValid())
	{
		PreviewWorld->FlushLevelStreaming(EFlushLevelStreamingType::Full);
	}
}

void UCharacterLightingEnvironmentTool::LoadCustomEnvironmentLevels(const FSoftObjectPath& EnvironmentPath)
{
	ULevelStreaming* MainLevel = LoadLevel(EnvironmentPath);
	if (!IsValid(MainLevel))
	{
		ReportError(FTokenizedMessage::Create(EMessageSeverity::Error,
			FText::Format(LOCTEXT("FailedToCreateStreamingLevel", "Failed to create streaming level of ({0})"),
				FText::FromString(FPackageName::ObjectPathToPackageName(EnvironmentPath.ToString())))));
		return;
	}
	SelectedCustomLightingEnvStreamingLevels.Add(MainLevel);

	UWorld* OuterWorld = MainLevel->GetWorldAsset().LoadSynchronous();

	// Warn on World Partition levels: their actors are partition-streamed (not active in this preview), so
	// they load empty here.
	if (IsValid(OuterWorld) && OuterWorld->IsPartitionedWorld()
		&& GetDefault<UCharacterEditToolsSettings>()->bValidateLightingEnvironments)
	{
		TSharedRef<FTokenizedMessage> Message = FTokenizedMessage::Create(EMessageSeverity::Warning);
		Message->AddText(LOCTEXT("CustomEnvironmentUsesWorldPartition_Body", "Custom lighting environment"));
		Message->AddToken(FAssetNameToken::Create(EnvironmentPath.GetLongPackageName()));
		Message->AddText(LOCTEXT("CustomEnvironmentUsesWorldPartition_Tail",
			"uses World Partition, which is not supported in the preview and may not load correctly."));
		ReportError(Message);
	}

	if (IsValid(OuterWorld))
	{
		for (const ULevelStreaming* SubLevelStreaming : OuterWorld->GetStreamingLevels())
		{
			if (!IsValid(SubLevelStreaming))
			{
				continue;
			}

			const FSoftObjectPath SubLevelPath = SubLevelStreaming->GetWorldAsset().ToSoftObjectPath();
			if (ResidentLevelPaths.Contains(SubLevelPath))
			{
				for (ULevelStreaming* ExistingLevel : PreviewWorld->GetStreamingLevels())
				{
					if (!IsValid(ExistingLevel))
					{
						continue;
					}

					if (ExistingLevel->PackageNameToLoad == *FPackageName::ObjectPathToPackageName(SubLevelPath.ToString()))
					{
						ExistingLevel->SetShouldBeVisibleInEditor(true);
						break;
					}
				}
			}
			else
			{
				ULevelStreaming* SubLevel = LoadLevel(SubLevelPath, SubLevelStreaming->LevelTransform);
				if (IsValid(SubLevel))
				{
					SelectedCustomLightingEnvStreamingLevels.Add(SubLevel);
				}
				else
				{
					ReportError(FTokenizedMessage::Create(EMessageSeverity::Error,
						FText::Format(LOCTEXT("FailedToCreateSubStreamingLevel", "Failed to create sub streaming level of ({0})"),
							FText::FromString(FPackageName::ObjectPathToPackageName(SubLevelPath.ToString())))));
				}
			}
		}

		// Recursively stream any LevelInstance sublevels.
		const int32 CurrentCount = SelectedCustomLightingEnvStreamingLevels.Num();
		for (int32 Idx = 0; Idx < CurrentCount; ++Idx)
		{
			if (SelectedCustomLightingEnvStreamingLevels[Idx].IsValid())
			{
				if (ULevel* LoadedLevel = SelectedCustomLightingEnvStreamingLevels[Idx]->GetLoadedLevel())
				{
					LoadLevelInstanceSubLevelsRecursive(LoadedLevel);
				}
			}
		}
	}

	for (TWeakObjectPtr<ULevelStreaming>& Level : SelectedCustomLightingEnvStreamingLevels)
	{
		if (Level.IsValid())
		{
			Level->SetShouldBeVisibleInEditor(true);
		}
	}
}

void UCharacterLightingEnvironmentTool::UnloadCustomEnvironmentLevels()
{
	// Capture loaded ULevel*s before unload to drop them from PreviewWorld->Levels[] after the flush
	// (UWorld::RemoveFromWorld only does that for game worlds).
	TArray<ULevel*> LoadedLevelsToRemove;
	for (TWeakObjectPtr<ULevelStreaming>& Level : SelectedCustomLightingEnvStreamingLevels)
	{
		if (ULevelStreaming* StreamingLevel = Level.Get())
		{
			if (ULevel* LoadedLevel = StreamingLevel->GetLoadedLevel())
			{
				LoadedLevelsToRemove.Add(LoadedLevel);
			}
			RequestStreamingLevelUnload(StreamingLevel);
		}
	}
	SelectedCustomLightingEnvStreamingLevels.Empty();

	if (PreviewWorld.IsValid())
	{
		PreviewWorld->FlushLevelStreaming(EFlushLevelStreamingType::Full);

		for (ULevel* LoadedLevel : LoadedLevelsToRemove)
		{
			if (IsValid(LoadedLevel))
			{
				DiscardUnloadedLevel(PreviewWorld.Get(), LoadedLevel);
			}
		}
	}
}

void UCharacterLightingEnvironmentTool::LoadLevelInstanceSubLevelsRecursive(ULevel* InLoadedLevel)
{
	TArray<AActor*> ActorsToDestroy;
	LoadLevelInstanceSubLevelsRecursive(InLoadedLevel, FTransform::Identity, ActorsToDestroy);

	// Destroy LevelInstance actors so they never register with the subsystem (safe: temp-package levels).
	for (AActor* Actor : ActorsToDestroy)
	{
		if (IsValid(Actor))
		{
			Actor->Destroy();
		}
	}
}

void UCharacterLightingEnvironmentTool::LoadLevelInstanceSubLevelsRecursive(ULevel* InLoadedLevel, const FTransform& InParentTransform, TArray<AActor*>& OutActorsToDestroy)
{
	for (AActor* Actor : InLoadedLevel->Actors)
	{
		if (!IsValid(Actor))
		{
			continue;
		}

		ILevelInstanceInterface* LevelInstance = Cast<ILevelInstanceInterface>(Actor);
		if (!LevelInstance || !LevelInstance->IsWorldAssetValid())
		{
			continue;
		}

		const FSoftObjectPath WorldAssetPath = LevelInstance->GetWorldAsset().ToSoftObjectPath();

		const USceneComponent* Root = Actor->GetRootComponent();
		if (!IsValid(Root))
		{
			// No root component: nothing to compose; skip rather than deref null.
			continue;
		}

		OutActorsToDestroy.Add(Actor);
		const FTransform ActorTransformWorld = FTransform(Root->GetRelativeRotation(), Root->GetRelativeLocation(), Root->GetRelativeScale3D()) * InParentTransform;

		ULevelStreaming* LevelInstanceLevel = LoadLevel(WorldAssetPath, ActorTransformWorld);
		if (IsValid(LevelInstanceLevel))
		{
			SelectedCustomLightingEnvStreamingLevels.Add(LevelInstanceLevel);

			if (ULevel* LoadedLevel = LevelInstanceLevel->GetLoadedLevel())
			{
				LoadLevelInstanceSubLevelsRecursive(LoadedLevel, ActorTransformWorld, OutActorsToDestroy);
			}
		}
	}
}

void UCharacterLightingEnvironmentTool::ReportError(TSharedRef<FTokenizedMessage> Message) const
{
	if (OnError.IsBound())
	{
		OnError.Execute(Message);
	}
	else
	{
		UE_LOGF(LogCharacterEditTools, Error, "%ls", *Message->ToText().ToString());
	}
}

#undef LOCTEXT_NAMESPACE
