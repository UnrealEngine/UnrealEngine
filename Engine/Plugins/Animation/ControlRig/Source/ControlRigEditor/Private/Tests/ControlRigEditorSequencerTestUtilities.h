// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/SkeletalMeshActor.h"
#include "Blueprint/BlueprintExceptionInfo.h"
#include "Components/SkeletalMeshComponent.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "ControlRig.h"
#include "ControlRigAssetReference.h"
#include "ControlRigSequencerEditorLibrary.h"
#include "Delegates/IDelegateInstance.h"
#include "EditMode/ControlRigEditMode.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "ISequencer.h"
#include "Kismet/KismetSystemLibrary.h"
#include "LevelSequence.h"
#include "LevelSequenceEditorBlueprintLibrary.h"
#include "Logging/LogMacros.h"
#include "MovieScene.h"
#include "MovieSceneBindingProxy.h"
#include "Rigs/FKControlRig.h"
#include "Rigs/RigHierarchy.h"
#include "Sequencer/MovieSceneControlRigParameterSection.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"
#include "Templates/Function.h"
#include "UObject/Package.h"
#include "UObject/Script.h"
#include "UObject/Stack.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::ControlRigEditor::Tests
{
	/**
	 * Collects script errors raised while alive. Pushes a script frame so UKismetSystemLibrary::RaiseScriptError reports,
	 * and claims the exception broadcast. Same mechanism as UE::SequencerScripting::Tests::FScriptErrorCapture.
	 */
	struct FScriptErrorCapture
	{
		FScriptErrorCapture()
			: Frame(GetMutableDefault<UKismetSystemLibrary>(),
				UKismetSystemLibrary::StaticClass()->FindFunctionByName(GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, RaiseScriptError)), nullptr)
		{
			Handle = FBlueprintCoreDelegates::OnScriptException.AddLambda(
				[this](const UObject*, const FFrame&, const FBlueprintExceptionInfo& Info)
				{
					Errors.Add(Info.GetDescription().ToString());
				});
		}

		~FScriptErrorCapture()
		{
			FBlueprintCoreDelegates::OnScriptException.Remove(Handle);
		}

		FScriptErrorCapture(const FScriptErrorCapture&) = delete;
		FScriptErrorCapture& operator=(const FScriptErrorCapture&) = delete;

		TArray<FString> Errors;
		FScopedClaimScriptException Claim;
		FFrame Frame;
		FDelegateHandle Handle;
	};

	/** Runs Func inside a script frame and returns each script error it raised, in order. */
	inline TArray<FString> CaptureScriptErrors(TFunctionRef<void()> Func)
	{
		FScriptErrorCapture Capture;
		Func();
		return MoveTemp(Capture.Errors);
	}

	/** True when exactly one error was raised and it contains Text. */
	inline bool IsSingleError(const TArray<FString>& Errors, const TCHAR* Text)
	{
		return Errors.Num() == 1 && Errors[0].Contains(Text);
	}

	/** True when any raised error contains Text. */
	inline bool HasError(const TArray<FString>& Errors, const TCHAR* Text)
	{
		return Errors.ContainsByPredicate([Text](const FString& Error) { return Error.Contains(Text); });
	}

	/** Restores the level sequence open in Sequencer, and whether Animation Mode was active, as they were when this was constructed. */
	struct FRestoreOpenSequence
	{
		FRestoreOpenSequence()
			: PreviousSequence(ULevelSequenceEditorBlueprintLibrary::GetCurrentLevelSequence())
			, bAnimationModeWasActive(GLevelEditorModeTools().IsModeActive(FControlRigEditMode::ModeName))
		{
		}

		~FRestoreOpenSequence()
		{
			ULevelSequence* Sequence = PreviousSequence.Get();
			if (Sequence && ULevelSequenceEditorBlueprintLibrary::GetCurrentLevelSequence() != Sequence)
			{
				ULevelSequenceEditorBlueprintLibrary::OpenLevelSequence(Sequence);
			}
			const bool bAnimationModeIsActive = GLevelEditorModeTools().IsModeActive(FControlRigEditMode::ModeName);
			if (bAnimationModeWasActive && !bAnimationModeIsActive)
			{
				GLevelEditorModeTools().ActivateMode(FControlRigEditMode::ModeName);
			}
			else if (!bAnimationModeWasActive && bAnimationModeIsActive)
			{
				GLevelEditorModeTools().DeactivateMode(FControlRigEditMode::ModeName);
			}
		}

		TWeakObjectPtr<ULevelSequence> PreviousSequence;
		bool bAnimationModeWasActive = false;
	};

	/**
	 * A level sequence opened in Sequencer, binding a SkeletalCube actor with an FK Control Rig track, for the fixture's lifetime.
	 * Check IsValid() before use.
	 */
	struct FControlRigSequenceFixture
	{
		FControlRigSequenceFixture()
		{
			World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
			USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
			if (!World || !Mesh)
			{
				return;
			}
			bWorldWasDirty = World->GetOutermost()->IsDirty();

			const FString FolderPath = FString::Printf(TEXT("/Game/Automation/ControlRigEditorSequencer/%s"), *FGuid::NewGuid().ToString());
			Package.Reset(CreatePackage(*(FolderPath + TEXT("/Sequence"))));
			Sequence.Reset(NewObject<ULevelSequence>(Package.Get(), TEXT("Sequence"), RF_Public | RF_Standalone | RF_Transactional));
			Sequence->Initialize();
			UMovieScene* MovieScene = Sequence->GetMovieScene();
			MovieScene->SetPlaybackRange(FFrameNumber(0), MovieScene->GetTickResolution().AsFrameNumber(4.0).Value);

			Actor = World->SpawnActor<ASkeletalMeshActor>();
			if (!Actor.IsValid())
			{
				return;
			}
			Actor->GetSkeletalMeshComponent()->SetSkeletalMeshAsset(Mesh);
			const FGuid Guid = MovieScene->AddPossessable(Actor->GetActorLabel(), Actor->GetClass());
			Sequence->BindPossessableObject(Guid, *Actor, World);
			Binding = FMovieSceneBindingProxy(Guid, Sequence.Get());

			Package->SetDirtyFlag(false);
			bOpened = ULevelSequenceEditorBlueprintLibrary::OpenLevelSequence(Sequence.Get());
			if (!bOpened)
			{
				return;
			}

			Track = Cast<UMovieSceneControlRigParameterTrack>(UControlRigSequencerEditorLibrary::FindOrCreateControlRigTrackFromReference(
				World, Sequence.Get(), FControlRigAssetStrongReference(TSubclassOf<UControlRig>(UFKControlRig::StaticClass())), Binding));
			if (Track)
			{
				ControlRig = Track->GetControlRig();
				Section = Cast<UMovieSceneControlRigParameterSection>(Track->GetSectionToKey());
				if (!Section && Track->GetAllSections().Num() > 0)
				{
					Section = Cast<UMovieSceneControlRigParameterSection>(Track->GetAllSections()[0]);
				}
			}
			if (ControlRig)
			{
				// Prefer an EulerTransform control so value round trips can run.
				for (FRigControlElement* Control : ControlRig->GetAvailableControls())
				{
					if (ControlName == NAME_None)
					{
						ControlName = Control->GetFName();
					}
					if (ControlRig->GetHierarchy()->GetControlSettingsTopology(Control).ControlType == ERigControlType::EulerTransform)
					{
						ControlName = Control->GetFName();
						break;
					}
				}
				// A control with a parent, whose space can be switched to world.
				for (FRigControlElement* Control : ControlRig->GetAvailableControls())
				{
					const URigHierarchy* Hierarchy = ControlRig->GetHierarchy();
					if (Hierarchy->GetControlSettingsTopology(Control).ControlType == ERigControlType::EulerTransform
						&& Hierarchy->GetFirstParent(Control->GetKey()).IsValid())
					{
						ParentedControlName = Control->GetFName();
						break;
					}
				}
			}
		}

		~FControlRigSequenceFixture()
		{
			if (bOpened)
			{
				ULevelSequenceEditorBlueprintLibrary::CloseLevelSequence();
			}
			if (GLevelEditorModeTools().IsModeActive(FControlRigEditMode::ModeName))
			{
				GLevelEditorModeTools().DeactivateMode(FControlRigEditMode::ModeName);
			}
			if (World && Actor.IsValid())
			{
				World->DestroyActor(Actor.Get());
			}
			if (World)
			{
				World->GetOutermost()->SetDirtyFlag(bWorldWasDirty);
			}
			if (Sequence)
			{
				Sequence->ClearFlags(RF_Public | RF_Standalone);
			}
			if (Package)
			{
				Package->SetDirtyFlag(false);
			}
		}

		FControlRigSequenceFixture(const FControlRigSequenceFixture&) = delete;
		FControlRigSequenceFixture& operator=(const FControlRigSequenceFixture&) = delete;

		/** True when the sequence is open in Sequencer and the Control Rig track, section, and a control exist. */
		bool IsValid() const
		{
			const TSharedPtr<ISequencer> Sequencer = ULevelSequenceEditorBlueprintLibrary::GetCurrentSequencer();
			TArray<FString> Missing;
			if (!World)
			{
				Missing.Add(TEXT("editor world"));
			}
			if (!Actor.IsValid())
			{
				Missing.Add(TEXT("SkeletalCube actor"));
			}
			if (!bOpened)
			{
				Missing.Add(TEXT("OpenLevelSequence returned false"));
			}
			if (!Sequencer)
			{
				Missing.Add(TEXT("no current Sequencer"));
			}
			else if (Sequencer->GetRootMovieSceneSequence() != Sequence.Get())
			{
				Missing.Add(FString::Printf(TEXT("Sequencer root is '%s'"), *GetNameSafe(Sequencer->GetRootMovieSceneSequence())));
			}
			if (!Track)
			{
				Missing.Add(TEXT("Control Rig track"));
			}
			if (!Section)
			{
				Missing.Add(TEXT("Control Rig section"));
			}
			if (!ControlRig)
			{
				Missing.Add(TEXT("Control Rig"));
			}
			else if (ControlName == NAME_None)
			{
				Missing.Add(FString::Printf(TEXT("control (rig has %d available controls)"), ControlRig->GetAvailableControls().Num()));
			}
			if (!Missing.IsEmpty())
			{
				UE_LOGF(LogTemp, Display, "FControlRigSequenceFixture is invalid: %ls", *FString::Join(Missing, TEXT("; ")));
			}
			return Missing.IsEmpty();
		}

		/** Declared first so it captures editor state before the fixture changes it and restores it after the fixture cleans up. */
		FRestoreOpenSequence RestoreOpenSequence;
		UWorld* World = nullptr;
		bool bWorldWasDirty = false;
		TStrongObjectPtr<UPackage> Package;
		TStrongObjectPtr<ULevelSequence> Sequence;
		TWeakObjectPtr<ASkeletalMeshActor> Actor;
		FMovieSceneBindingProxy Binding;
		bool bOpened = false;
		UMovieSceneControlRigParameterTrack* Track = nullptr;
		UMovieSceneControlRigParameterSection* Section = nullptr;
		UControlRig* ControlRig = nullptr;
		FName ControlName = NAME_None;
		/** An EulerTransform control with a parent; NAME_None when the rig has none. */
		FName ParentedControlName = NAME_None;
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
