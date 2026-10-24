// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigSequencerEditorLibrary.h"
#include "Animation/AnimSequence.h"
#include "AnimSequenceLevelSequenceLink.h"
#include "LevelSequence.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"
#include "Sequencer/MovieSceneControlRigParameterSection.h"
#include "Components/SkeletalMeshComponent.h"
#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "Engine/SkeletalMesh.h"
#include "Framework/Application/SlateApplication.h"
#include "UnrealEdGlobals.h"
#include "ISequencer.h"
#include "ControlRigEditorModule.h"
#include "Channels/FloatChannelCurveModel.h"
#include "TransformNoScale.h"
#include "ControlRigComponent.h"
#include "MovieSceneToolHelpers.h"
#include "Rigs/FKControlRig.h"
#include "Units/Execution/RigUnit_InverseExecution.h"
#include "ControlRig.h"
#include "ControlRigRuntimeAsset.h"
#include "EditMode/ControlRigEditMode.h"
#include "EditorModeManager.h"
#include "Engine/Selection.h"
#include "ControlRigObjectBinding.h"
#include "Engine/SCS_Node.h"
#include "ILevelSequenceEditorToolkit.h"
#include "ISequencer.h"
#include "LevelSequencePlayer.h"
#include "LevelSequenceActor.h"
#include "Logging/LogMacros.h"
#include "Units/Execution/RigUnit_InverseExecution.h"
#include "Tracks/MovieSceneSkeletalAnimationTrack.h"
#include "Exporters/AnimSeqExportOption.h"
#include "MovieSceneCommonHelpers.h"
#include "MovieSceneTimeHelpers.h"
#include "ScopedTransaction.h"
#include "Misc/ScopedSlowTask.h"
#include "Sequencer/ControlRigParameterTrackEditor.h"
#include "ControlRigSpaceChannelEditors.h"
#include "LevelSequenceEditorBlueprintLibrary.h"
#include "Tools/ConstraintBaker.h"
#include "Transform/TransformConstraint.h"
#include "Transform/TransformConstraintUtil.h"
#include "Rigs/FKControlRig.h"
#include "Subsystems/UnrealEditorSubsystem.h"
#include "EditorScriptingHelpers.h"
#include "ConstraintsScripting.h"
#include "Constraints/ControlRigTransformableHandle.h"
#include "Constraints/MovieSceneConstraintChannelHelper.h"
#include "Sections/MovieSceneConstrainedSection.h"
#include "BakingAnimationKeySettings.h"
#include "EditMode/ControlRigEditMode.h"
#include "SequencerTools.h"
#include "EditMode/Tween/ControlRigTweenModel.h"
#include "EditMode/Tween/ControlRigMirrorTweenModel.h"
#include "Math/Abstraction/KeyBlendingAbstraction.h"
#include "Math/Models/CurveBufferTweenModel.h"
#include "Math/Models/CurveKeyOffsetTweenModel.h"
#include "Math/Models/CurveTimeOffsetTweenModel.h"
#include "Misc/SequencerUtils.h"
#include "Tools/EvaluateSequencerTools.h"
#include "Sequencer/AnimLayers/AnimLayers.h"
#include "Sequencer/SelectionSets/SelectionSets.h"
#include "Sequencer/Scripting/MovieSceneScriptingSpace.h"
#include "Sequencer/Scripting/MovieSceneScriptingConstraint.h"
#include "ExtensionLibraries/MovieSceneSectionExtensions.h"
#include "TrackEditors/CommonAnimationTrackEditor.h"
#include "IMovieSceneLinkedAnimTrackProvider.h"
#include "Sequencer/Scripting/ControlRigScriptingAccess.h"
#include "Misc/ScopeExit.h"
#include "HAL/FileManager.h"
#include "UObject/Stack.h"
#include "Misc/PackageName.h"
#include "EditMode/ControlRigEditModeSettings.h"
#include "TransformGizmoEditorSettings.h"
#include "Algo/AllOf.h"
#include "AnimationDataSource.h"
#include "AsyncFunctionResult/AsyncFunctionResultVoid.h"
#include "SequencerAsyncEvaluation.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ControlRigSequencerEditorLibrary)

#define LOCTEXT_NAMESPACE "ControlrigSequencerEditorLibrary"

static TSharedPtr<ISequencer> GetSequencerFromAsset()
{
	//if getting sequencer from level sequence need to use the current(leader), not the focused
	ULevelSequence* LevelSequence = ULevelSequenceEditorBlueprintLibrary::GetCurrentLevelSequence();
	if (!LevelSequence)
	{
		return nullptr;
	}
	IAssetEditorInstance* AssetEditor = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->FindEditorForAsset(LevelSequence, false);
	ILevelSequenceEditorToolkit* LevelSequenceEditor = static_cast<ILevelSequenceEditorToolkit*>(AssetEditor);
	TSharedPtr<ISequencer> Sequencer = LevelSequenceEditor ? LevelSequenceEditor->GetSequencer() : nullptr;
	if (Sequencer.IsValid() == false)
	{
		UE_LOGF(LogControlRig, Error, "Can not open Sequencer for the LevelSequence %ls", *(LevelSequence->GetPathName()));
	}
	return Sequencer;
}

namespace UE::ControlRigEditor::SequencerLibraryScripting
{
	using namespace UE::ControlRigEditor::Scripting;

	/** Returns the open Sequencer, or raises and returns null when no level sequence is open. */
	static TSharedPtr<ISequencer> RequireSequencer(const TCHAR* FunctionName)
	{
		TSharedPtr<ISequencer> Sequencer = ULevelSequenceEditorBlueprintLibrary::GetCurrentLevelSequence() ? GetSequencerFromAsset() : nullptr;
		if (!Sequencer.IsValid())
		{
			RaiseError(FString::Printf(TEXT("%s: No level sequence is open in Sequencer"), FunctionName));
		}
		return Sequencer;
	}

	/** Returns the open Sequencer when LevelSequence is valid and is its focused sequence; raises and returns null otherwise. */
	static TSharedPtr<ISequencer> RequireFocusedSequencer(const ULevelSequence* LevelSequence, const TCHAR* FunctionName)
	{
		if (!CheckMovieScene(LevelSequence, false, FunctionName))
		{
			return nullptr;
		}
		TSharedPtr<ISequencer> Sequencer = RequireSequencer(FunctionName);
		if (Sequencer.IsValid() && Sequencer->GetFocusedMovieSceneSequence() != LevelSequence)
		{
			RaiseError(FString::Printf(TEXT("%s: Level sequence '%s' is not the sequence focused in Sequencer"), FunctionName, *LevelSequence->GetName()));
			return nullptr;
		}
		return Sequencer;
	}

	/** Returns the active Control Rig Animation Mode, or raises and returns null when it is not active. */
	static FControlRigEditMode* RequireAnimationMode(const TCHAR* FunctionName)
	{
		FControlRigEditMode* ControlRigEditMode = IsRunningCommandlet() ? nullptr
			: static_cast<FControlRigEditMode*>(GLevelEditorModeTools().GetActiveMode(FControlRigEditMode::ModeName));
		if (!ControlRigEditMode)
		{
			RaiseError(FString::Printf(TEXT("%s: Animation Mode is not active"), FunctionName));
		}
		return ControlRigEditMode;
	}

	/** Returns the named control, or raises and returns null when the rig is null or has no such control. */
	static FRigControlElement* RequireControl(UControlRig* ControlRig, FName ControlName, const TCHAR* FunctionName)
	{
		if (!CheckNotNull(ControlRig, FunctionName, TEXT("The Control Rig is null")))
		{
			return nullptr;
		}
		FRigControlElement* ControlElement = ControlRig->FindControl(ControlName);
		if (!ControlElement)
		{
			RaiseError(FString::Printf(TEXT("%s: Control '%s' does not exist on Control Rig '%s'"), FunctionName, *ControlName.ToString(), *ControlRig->GetName()));
		}
		return ControlElement;
	}

	/** Returns the section as a Control Rig section, or raises and returns null when it is null, not a Control Rig section, or inaccessible. */
	static UMovieSceneControlRigParameterSection* RequireControlRigSection(UMovieSceneSection* Section, bool bRequireWritable, const TCHAR* FunctionName)
	{
		if (!CheckAccess(Section, bRequireWritable, FunctionName, TEXT("The section is null")))
		{
			return nullptr;
		}
		UMovieSceneControlRigParameterSection* ControlRigSection = Cast<UMovieSceneControlRigParameterSection>(Section);
		if (!ControlRigSection)
		{
			RaiseError(FString::Printf(TEXT("%s: Section '%s' is not a Control Rig section"), FunctionName, *Section->GetName()));
		}
		return ControlRigSection;
	}

	/** Returns the track as a Control Rig track, or raises and returns null when it is null, not a Control Rig track, or inaccessible. */
	static UMovieSceneControlRigParameterTrack* RequireControlRigTrack(UMovieSceneTrack* Track, bool bRequireWritable, const TCHAR* FunctionName)
	{
		if (!CheckAccess(Track, bRequireWritable, FunctionName, TEXT("The track is null")))
		{
			return nullptr;
		}
		UMovieSceneControlRigParameterTrack* ControlRigTrack = Cast<UMovieSceneControlRigParameterTrack>(Track);
		if (!ControlRigTrack)
		{
			RaiseError(FString::Printf(TEXT("%s: Track '%s' is not a Control Rig track"), FunctionName, *Track->GetName()));
		}
		return ControlRigTrack;
	}
}

TArray<FName> UControlRigSequencerEditorLibrary::GetToolsToHide_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	if (Provider.GetInterface() && Provider->IsRestricted())
	{
		// Hide FBX export from restricted hosts.
		return {
			GET_FUNCTION_NAME_CHECKED(UControlRigSequencerEditorLibrary, ExportFBXFromControlRigSection),
			GET_FUNCTION_NAME_CHECKED(UControlRigSequencerEditorLibrary, ExportFBXFromControlRigSectionAsync)
		};
	}
	return {};
}

TArray<UControlRig*> UControlRigSequencerEditorLibrary::GetVisibleControlRigs()
{
	TArray<UControlRig*> ControlRigs;
	if (FControlRigEditMode* ControlRigEditMode = UE::ControlRigEditor::SequencerLibraryScripting::RequireAnimationMode(TEXT("GetVisibleControlRigs")))
	{
		ControlRigs = ControlRigEditMode->GetControlRigsArray(true /*bIsVisible*/);
	}
	return ControlRigs;
}

TArray<FControlRigSequencerBindingProxy> UControlRigSequencerEditorLibrary::GetControlRigs(ULevelSequence* LevelSequence)
{
	TArray<FControlRigSequencerBindingProxy> ControlRigBindingProxies;
	// Asset permission checks apply to script callers only; editor callers keep a plain null check.
	const bool bIsScriptCall = UE::ControlRigEditor::Scripting::IsScriptCall();
	const bool bValidSequence = bIsScriptCall ? UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, false, TEXT("GetControlRigs")) != nullptr
		: (LevelSequence && LevelSequence->GetMovieScene());
	if (bValidSequence)
	{
		const UMovieScene* MovieScene = LevelSequence->GetMovieScene();
		if (MovieScene)
		{
			const TArray<FMovieSceneBinding>& Bindings = MovieScene->GetBindings();
			for (const FMovieSceneBinding& Binding : Bindings)
			{
				TArray<UMovieSceneTrack*> Tracks = MovieScene->FindTracks(UMovieSceneControlRigParameterTrack::StaticClass(), Binding.GetObjectGuid(), NAME_None);
				for (UMovieSceneTrack* AnyOleTrack : Tracks)
				{
					UMovieSceneControlRigParameterTrack* Track = Cast<UMovieSceneControlRigParameterTrack>(AnyOleTrack);
					if (Track && Track->GetControlRig())
					{
						FControlRigSequencerBindingProxy BindingProxy;
						BindingProxy.Track = Track;
						
						BindingProxy.ControlRig = Cast<UControlRig>(Track->GetControlRig());
						BindingProxy.Proxy.BindingID = Binding.GetObjectGuid();
						BindingProxy.Proxy.Sequence = LevelSequence;
						ControlRigBindingProxies.Add(BindingProxy);
					}
				}
			}
		}
	}
	return ControlRigBindingProxies;
}

static TArray<UObject*> GetBoundObjects(UWorld* World, ULevelSequence* LevelSequence, const FMovieSceneBindingProxy& Binding, ULevelSequencePlayer** OutPlayer, ALevelSequenceActor** OutActor)
{
	FMovieSceneSequencePlaybackSettings Settings;

	ULevelSequencePlayer* Player = ULevelSequencePlayer::CreateLevelSequencePlayer(World, LevelSequence, Settings, *OutActor);
	*OutPlayer = Player;
	if (!Player || !Player->GetEvaluationState())
	{
		return {};
	}

	// Evaluation needs to occur in order to obtain spawnables
	Player->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(LevelSequence->GetMovieScene()->GetPlaybackRange().GetLowerBoundValue().Value, EUpdatePositionMethod::Play));

	FMovieSceneSequenceID SequenceId = Player->GetEvaluationState()->FindSequenceId(LevelSequence);

	FMovieSceneObjectBindingID ObjectBinding = UE::MovieScene::FFixedObjectBindingID(Binding.BindingID, SequenceId);
	TArray<UObject*> BoundObjects = Player->GetBoundObjects(ObjectBinding);
	
	return BoundObjects;
}

static void AcquireSkeletonAndSkelMeshCompFromObject(UObject* BoundObject, USkeleton** OutSkeleton, USkeletalMeshComponent** OutSkeletalMeshComponent)
{
	*OutSkeletalMeshComponent = nullptr;
	*OutSkeleton = nullptr;
	if (AActor* Actor = Cast<AActor>(BoundObject))
	{
		for (UActorComponent* Component : Actor->GetComponents())
		{
			USkeletalMeshComponent* SkeletalMeshComp = Cast<USkeletalMeshComponent>(Component);
			if (SkeletalMeshComp)
			{
				*OutSkeletalMeshComponent = SkeletalMeshComp;
				if (SkeletalMeshComp->GetSkeletalMeshAsset() && SkeletalMeshComp->GetSkeletalMeshAsset()->GetSkeleton())
				{
					*OutSkeleton = SkeletalMeshComp->GetSkeletalMeshAsset()->GetSkeleton();
				}
				return;
			}
		}

		AActor* ActorCDO = Cast<AActor>(Actor->GetClass()->GetDefaultObject());
		if (ActorCDO)
		{
			for (UActorComponent* Component : ActorCDO->GetComponents())
			{
				USkeletalMeshComponent* SkeletalMeshComp = Cast<USkeletalMeshComponent>(Component);
				if (SkeletalMeshComp)
				{
					*OutSkeletalMeshComponent = SkeletalMeshComp;
					if (SkeletalMeshComp->GetSkeletalMeshAsset() && SkeletalMeshComp->GetSkeletalMeshAsset()->GetSkeleton())
					{
						*OutSkeleton = SkeletalMeshComp->GetSkeletalMeshAsset()->GetSkeleton();
					}
					return;
				}
			}
		}

		UBlueprintGeneratedClass* ActorBlueprintGeneratedClass = Cast<UBlueprintGeneratedClass>(Actor->GetClass());
		if (ActorBlueprintGeneratedClass)
		{
			const TArray<USCS_Node*>& ActorBlueprintNodes = ActorBlueprintGeneratedClass->SimpleConstructionScript->GetAllNodes();

			for (USCS_Node* Node : ActorBlueprintNodes)
			{
				if (Node->ComponentClass && Node->ComponentClass->IsChildOf(USkeletalMeshComponent::StaticClass()))
				{
					USkeletalMeshComponent* SkeletalMeshComp = Cast<USkeletalMeshComponent>(Node->GetActualComponentTemplate(ActorBlueprintGeneratedClass));
					if (SkeletalMeshComp)
					{
						*OutSkeletalMeshComponent = SkeletalMeshComp;
						if (SkeletalMeshComp->GetSkeletalMeshAsset() && SkeletalMeshComp->GetSkeletalMeshAsset()->GetSkeleton())
						{
							*OutSkeleton = SkeletalMeshComp->GetSkeletalMeshAsset()->GetSkeleton();
						}
					}
				}
			}
		}
	}
	else if (USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(BoundObject))
	{
		*OutSkeletalMeshComponent = SkeletalMeshComponent;
		if (SkeletalMeshComponent->GetSkeletalMeshAsset() && SkeletalMeshComponent->GetSkeletalMeshAsset()->GetSkeleton())
		{
			*OutSkeleton = SkeletalMeshComponent->GetSkeletalMeshAsset()->GetSkeleton();
		}
	}
}


UMovieSceneControlRigParameterTrack* UControlRigSequencerEditorLibrary::AddControlRigToBinding(ULevelSequence* LevelSequence, const FControlRigAssetStrongReference& InRef, FGuid ObjectBinding, UControlRig* InExistingControlRig, bool bIsAdditiveControlRig, TFunction<UMovieSceneControlRigParameterTrack*(FGuid)> InTrackCreationCallback)
{
	// Guarded because Get() asserts (check(CurrentApplication.IsValid())) when Slate
	// isn't up. This is now a public entry point reachable from Python, so it can be
	// called from a commandlet or during startup/shutdown - and the assert would fire
	// here, ahead of any argument validation. Dismissing menus is purely cosmetic
	// cleanup for the interactive case, so skipping it headless costs nothing.
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().DismissAllMenus();
	}
	FControlRigAssetStrongReference RigSource = InExistingControlRig ? InExistingControlRig->GetAssetReference() : InRef;
	const UClass* ResolvedRigClass = RigSource.GetRigClass();
	if (!RigSource.IsValid() || !ResolvedRigClass || !ResolvedRigClass->IsChildOf(UControlRig::StaticClass()) ||
		!LevelSequence || !LevelSequence->GetMovieScene())
	{
		return nullptr;
	}
	
	UMovieScene* OwnerMovieScene = LevelSequence->GetMovieScene();
	TSharedPtr<ISequencer> SharedSequencer = GetSequencerFromAsset();
	ISequencer* Sequencer = nullptr; // will be valid  if we have a ISequencer AND it's focused.
	if (SharedSequencer.IsValid() && SharedSequencer->GetFocusedMovieSceneSequence() == LevelSequence)
	{
		Sequencer = SharedSequencer.Get();
	}
	LevelSequence->Modify();
	OwnerMovieScene->Modify();

	// Additive check evaluates against the rig class — for the asset branch this is the host
	// class (UControlRig/UModularRig), whose CDO does not reflect the asset's actual event
	// support. 
	if (bIsAdditiveControlRig && RigSource.GetBlueprintClass() != UFKControlRig::StaticClass() && !RigSource.GetSupportedEvents().Contains(FRigUnit_InverseExecution::EventName))
	{
		UE_LOGF(LogControlRigEditor, Error, "Cannot add an additive control rig which does not contain a backwards solve event.");
		return nullptr;
	}
	
	FScopedTransaction AddControlRigTrackTransaction(LOCTEXT("AddControlRigTrack", "Add Control Rig Track"));

	// Optional callback lets callers (e.g. the mixer-layer entry point) plug in alternate
	// track creation while reusing all of the CR instantiation / section setup below.
	UMovieSceneControlRigParameterTrack* Track = InTrackCreationCallback
		? InTrackCreationCallback(ObjectBinding)
		: Cast<UMovieSceneControlRigParameterTrack>(OwnerMovieScene->AddTrack(UMovieSceneControlRigParameterTrack::StaticClass(), ObjectBinding));
	if (Track)
	{
		FString ObjectName = InRef.GetName();
		ObjectName.RemoveFromEnd(TEXT("_C"));

		bool bSequencerOwnsControlRig = false;
		UControlRig* ControlRig = InExistingControlRig;
		if (ControlRig == nullptr)
		{
			ControlRig = InRef.CreateInstance(Track, FName(*ObjectName), RF_Transactional);
			bSequencerOwnsControlRig = true;
		}
		if (ControlRig == nullptr)
		{
			UE_LOGF(LogControlRigEditor, Error, "Failed to create a Control Rig instance for %ls.", *ObjectName);
			if (!InTrackCreationCallback)
			{
				OwnerMovieScene->RemoveTrack(*Track);
			}
			return nullptr;
		}

		ControlRig->Modify();
		if (UFKControlRig* FKControlRig = Cast<UFKControlRig>(Cast<UControlRig>(ControlRig)))
		{
			if (bIsAdditiveControlRig)
			{
				FKControlRig->SetApplyMode(EControlRigFKRigExecuteMode::Additive);
			}
		}
		else
		{
			ControlRig->SetIsAdditive(bIsAdditiveControlRig);
		}
		// Binds the binding's skeletal mesh component before Initialize, as the track editor does.
		USkeletalMeshComponent* SkeletalMeshComponent = nullptr;
		if (Sequencer)
		{
			for (const TWeakObjectPtr<>& BoundObject : Sequencer->FindBoundObjects(ObjectBinding, Sequencer->GetFocusedTemplateID()))
			{
				USkeleton* Skeleton = nullptr;
				AcquireSkeletonAndSkelMeshCompFromObject(BoundObject.Get(), &Skeleton, &SkeletalMeshComponent);
				if (SkeletalMeshComponent)
				{
					break;
				}
			}
		}
		ControlRig->SetObjectBinding(MakeShared<FControlRigObjectBinding>());
		if (SkeletalMeshComponent)
		{
			ControlRig->GetObjectBinding()->BindToObject(SkeletalMeshComponent);
			ControlRig->GetDataSourceRegistry()->RegisterDataSource(UControlRig::OwnerComponent, SkeletalMeshComponent);
		}
		// Do not re-initialize an existing rig. The asset branch's CreateInstance already ran
		// InitializeInstance, so it re-initializes only when a skeletal mesh component was bound,
		// re-running construction with the binding as the track editor does.
		if (!InExistingControlRig && (InRef.GetBlueprintClass() || SkeletalMeshComponent))
		{
			ControlRig->Initialize();
		}
		ControlRig->Evaluate_AnyThread();

		if (SharedSequencer.IsValid())
		{
			SharedSequencer->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::MovieSceneStructureItemsChanged);
		}

		Track->Modify();
		UMovieSceneSection* NewSection = Track->CreateControlRigSection(0, ControlRig, bSequencerOwnsControlRig);
		NewSection->Modify();

		Track->SetTrackName(FName(*ObjectName));
		if (bIsAdditiveControlRig)
		{
			const FString AdditiveObjectName = ObjectName + TEXT(" (Layered)");
			Track->SetDisplayName(FText::FromString(AdditiveObjectName));
		}
		else
		{
			Track->SetDisplayName(FText::FromString(ObjectName));
		}
		UControlRigSequencerEditorLibrary::MarkLayeredModeOnTrackDisplay(Track);

		if (SharedSequencer.IsValid())
		{
			SharedSequencer->EmptySelection();
			SharedSequencer->SelectSection(NewSection);
			SharedSequencer->ThrobSectionSelection();
			SharedSequencer->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::MovieSceneStructureItemAdded);
			SharedSequencer->ObjectImplicitlyAdded(ControlRig);
		}

		// GLevelEditorModeTools() hard-asserts in a commandlet
		// (checkf(!IsRunningCommandlet()) in UnrealEdGlobals.cpp), and this sits after
		// the track is created but before it is returned - so an unguarded call would
		// crash a script/commandlet caller instead of handing back the finished track.
		// Activating the Control Rig edit mode is interactive-only polish, so skipping
		// it headless leaves the created track fully valid.
		if (!IsRunningCommandlet())
		{
			FControlRigEditMode* ControlRigEditMode = static_cast<FControlRigEditMode*>(GLevelEditorModeTools().GetActiveMode(FControlRigEditMode::ModeName));
			if (!ControlRigEditMode)
			{
				GLevelEditorModeTools().ActivateMode(FControlRigEditMode::ModeName);
				ControlRigEditMode = static_cast<FControlRigEditMode*>(GLevelEditorModeTools().GetActiveMode(FControlRigEditMode::ModeName));

			}
			if (ControlRigEditMode)
			{
				ControlRigEditMode->AddControlRigObject(ControlRig, SharedSequencer);
			}
		}
		return Track;
	}
	return nullptr;
}

UMovieSceneTrack* UControlRigSequencerEditorLibrary::FindOrCreateControlRigTrack(UWorld* World, ULevelSequence* LevelSequence, const UClass* ControlRigClass, const FMovieSceneBindingProxy& InBinding, bool bIsLayeredControlRig)
{
	if (!ControlRigClass)
	{
		return nullptr;
	}

	FControlRigAssetStrongReference Ref(const_cast<UClass*>(ControlRigClass));
	return FindOrCreateControlRigTrackFromReference(World, LevelSequence, Ref, InBinding, bIsLayeredControlRig);
}

UMovieSceneTrack* UControlRigSequencerEditorLibrary::FindOrCreateControlRigTrackFromReference(UWorld* World, ULevelSequence* LevelSequence, const FControlRigAssetStrongReference& InRef, const FMovieSceneBindingProxy& InBinding, bool bIsLayeredControlRig)
{
	using namespace UE::ControlRigEditor::Scripting;
	static const TCHAR* FunctionName = TEXT("FindOrCreateControlRigTrackFromReference");

	if (!InRef.IsValid() || !InRef.GetRigClass() || !InRef.GetRigClass()->IsChildOf(UControlRig::StaticClass()))
	{
		RaiseError(FString::Printf(TEXT("%s: The Control Rig reference is not a valid Control Rig class or asset"), FunctionName));
		return nullptr;
	}
	UMovieScene* MovieScene = CheckMovieScene(LevelSequence, true, FunctionName);
	if (!MovieScene)
	{
		return nullptr;
	}
	if (InBinding.Sequence != LevelSequence)
	{
		RaiseError(FString::Printf(TEXT("%s: The binding does not belong to level sequence '%s'"), FunctionName, *LevelSequence->GetName()));
		return nullptr;
	}
	const FMovieSceneBinding* Binding = InBinding.BindingID.IsValid() ? MovieScene->FindBinding(InBinding.BindingID) : nullptr;
	if (!Binding)
	{
		RaiseError(FString::Printf(TEXT("%s: The binding does not exist in level sequence '%s'"), FunctionName, *LevelSequence->GetName()));
		return nullptr;
	}

	TArray<UMovieSceneTrack*> Tracks = MovieScene->FindTracks(UMovieSceneControlRigParameterTrack::StaticClass(), Binding->GetObjectGuid(), NAME_None);
	for (UMovieSceneTrack* AnyOleTrack : Tracks)
	{
		UMovieSceneControlRigParameterTrack* Track = Cast<UMovieSceneControlRigParameterTrack>(AnyOleTrack);
		if (Track && Track->GetControlRig() && InRef.IsSourceOf(Track->GetControlRig()))
		{
			return Track;
		}
	}

	if (bIsLayeredControlRig && InRef.GetBlueprintClass() != UFKControlRig::StaticClass() && !InRef.GetSupportedEvents().Contains(FRigUnit_InverseExecution::EventName))
	{
		RaiseError(FString::Printf(TEXT("%s: A layered Control Rig requires a backwards solve event, which '%s' does not have"), FunctionName, *InRef.GetName()));
		return nullptr;
	}

	UMovieSceneControlRigParameterTrack* NewTrack = UControlRigSequencerEditorLibrary::AddControlRigToBinding(LevelSequence, InRef, InBinding.BindingID, nullptr, bIsLayeredControlRig, nullptr);
	if (!NewTrack)
	{
		RaiseError(FString::Printf(TEXT("%s: Failed to create a Control Rig track for '%s'"), FunctionName, *InRef.GetName()));
	}
	return NewTrack;
}

FControlRigAssetStrongReference UControlRigSequencerEditorLibrary::MakeControlRigReference(const FString& AssetOrClassPath)
{
	using namespace UE::ControlRigEditor::Scripting;
	static const TCHAR* FunctionName = TEXT("MakeControlRigReference");

	// A package path such as /Game/Rigs/CR_Body names the asset of the same name inside the package.
	FString ObjectPath = AssetOrClassPath;
	if (FPackageName::IsValidLongPackageName(ObjectPath))
	{
		ObjectPath = FString::Printf(TEXT("%s.%s"), *ObjectPath, *FPackageName::GetShortName(ObjectPath));
	}
	UObject* LoadedObject = ObjectPath.IsEmpty() ? nullptr : StaticLoadObject(UObject::StaticClass(), nullptr, *ObjectPath, nullptr, LOAD_NoWarn);

	FControlRigAssetStrongReference Reference;
	if (UClass* LoadedClass = Cast<UClass>(LoadedObject))
	{
		if (LoadedClass->ClassGeneratedBy && !CheckAccess(LoadedClass->ClassGeneratedBy, false, FunctionName, TEXT("The asset is null")))
		{
			return Reference;
		}
		if (LoadedClass->IsChildOf(UControlRig::StaticClass()))
		{
			Reference = FControlRigAssetStrongReference(TSubclassOf<UControlRig>(LoadedClass));
		}
	}
	else if (LoadedObject)
	{
		if (!CheckAccess(LoadedObject, false, FunctionName, TEXT("The asset is null")))
		{
			return Reference;
		}
		Reference = FControlRigAssetStrongReference(LoadedObject);
	}

	if (!Reference.IsValid() || !Reference.GetRigClass())
	{
		RaiseError(FString::Printf(TEXT("%s: '%s' is not a Control Rig asset or Control Rig class"), FunctionName, *AssetOrClassPath));
		return FControlRigAssetStrongReference();
	}
	return Reference;
}

TArray<FControlRigSequencerBindingProxy> UControlRigSequencerEditorLibrary::FindControlRigTracks(ULevelSequence* LevelSequence, const FControlRigAssetStrongReference& InRef)
{
	TArray<FControlRigSequencerBindingProxy> Matches;
	if (!InRef.IsValid())
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("FindControlRigTracks: The Control Rig reference is not a valid Control Rig class or asset"));
		return Matches;
	}
	for (const FControlRigSequencerBindingProxy& Proxy : GetControlRigs(LevelSequence))
	{
		if (Proxy.ControlRig && InRef.IsSourceOf(Proxy.ControlRig))
		{
			Matches.Add(Proxy);
		}
	}
	return Matches;
}

TArray<FControlRigSequencerControlInfo> UControlRigSequencerEditorLibrary::GetControlRigControls(UControlRig* ControlRig)
{
	TArray<FControlRigSequencerControlInfo> Controls;
	if (!UE::ControlRigEditor::Scripting::CheckAccess(ControlRig, false, TEXT("GetControlRigControls"), TEXT("The Control Rig is null")) || !ControlRig->GetHierarchy())
	{
		return Controls;
	}
	for (const FName& ControlName : ControlRig->GetSortedControls())
	{
		if (FRigControlElement* ControlElement = ControlRig->FindControl(ControlName))
		{
			FControlRigSequencerControlInfo& Info = Controls.AddDefaulted_GetRef();
			Info.ControlName = ControlName;
			Info.ControlType = ControlRig->GetHierarchy()->GetControlSettingsTopology(ControlElement).ControlType;
		}
	}
	return Controls;
}

TArray<FName> UControlRigSequencerEditorLibrary::GetSelectedControlRigControls(UControlRig* ControlRig)
{
	if (!UE::ControlRigEditor::Scripting::CheckAccess(ControlRig, false, TEXT("GetSelectedControlRigControls"), TEXT("The Control Rig is null")))
	{
		return {};
	}
	return ControlRig->CurrentControlSelection();
}

void UControlRigSequencerEditorLibrary::SelectControlRigControls(UControlRig* ControlRig, const TArray<FName>& ControlNames, bool bSelect, bool bClearSelection)
{
	using namespace UE::ControlRigEditor::Scripting;
	static const TCHAR* FunctionName = TEXT("SelectControlRigControls");
	if (!CheckAccess(ControlRig, false, FunctionName, TEXT("The Control Rig is null")))
	{
		return;
	}
	TArray<FString> MissingControls;
	for (const FName& ControlName : ControlNames)
	{
		if (!ControlRig->FindControl(ControlName))
		{
			MissingControls.Add(ControlName.ToString());
		}
	}
	if (MissingControls.Num() > 0)
	{
		RaiseError(FString::Printf(TEXT("%s: Controls do not exist on Control Rig '%s': %s"), FunctionName, *ControlRig->GetName(), *FString::Join(MissingControls, TEXT(", "))));
		return;
	}

	constexpr bool bSetupUndo = true;
	const FScopedTransaction Transaction(LOCTEXT("SelectControlRigControls_Transaction", "Select Control Rig Controls"));
	if (bSelect && bClearSelection)
	{
		ControlRig->ClearControlSelection(bSetupUndo);
	}
	for (const FName& ControlName : ControlNames)
	{
		ControlRig->SelectControl(ControlName, bSelect, bSetupUndo);
	}
}

FControlRigAnimationModeSettings UControlRigSequencerEditorLibrary::GetAnimationModeSettings()
{
	const UControlRigEditModeSettings* EditModeSettings = GetDefault<UControlRigEditModeSettings>();
	FControlRigAnimationModeSettings Settings;
	Settings.TransformGizmoSize = GetDefault<UTransformGizmoEditorSettings>()->TransformGizmoSize;
	Settings.bDisplayHierarchy = EditModeSettings->bDisplayHierarchy;
	Settings.bDisplayNulls = EditModeSettings->bDisplayNulls;
	Settings.bHideControlShapes = EditModeSettings->bHideControlShapes;
	Settings.bOnlySelectRigControls = EditModeSettings->bOnlySelectRigControls;
	Settings.bLocalTransformsInEachLocalSpace = EditModeSettings->bLocalTransformsInEachLocalSpace;
	return Settings;
}

void UControlRigSequencerEditorLibrary::SetAnimationModeSettings(const FControlRigAnimationModeSettings& Settings)
{
	if (!FMath::IsFinite(Settings.TransformGizmoSize) || Settings.TransformGizmoSize < -10.0f || Settings.TransformGizmoSize > 150.0f)
	{
		UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("SetAnimationModeSettings: TransformGizmoSize %f is outside -10 to 150"), Settings.TransformGizmoSize));
		return;
	}

	UControlRigEditModeSettings* EditModeSettings = GetMutableDefault<UControlRigEditModeSettings>();
	EditModeSettings->bDisplayHierarchy = Settings.bDisplayHierarchy;
	EditModeSettings->bDisplayNulls = Settings.bDisplayNulls;
	EditModeSettings->bHideControlShapes = Settings.bHideControlShapes;
	EditModeSettings->bOnlySelectRigControls = Settings.bOnlySelectRigControls;
	EditModeSettings->bLocalTransformsInEachLocalSpace = Settings.bLocalTransformsInEachLocalSpace;
	// Saves the config and broadcasts OnSettingsChange to open Animation Mode sessions.
	EditModeSettings->PostEditChange();

	GetMutableDefault<UTransformGizmoEditorSettings>()->SetTransformGizmoSize(Settings.TransformGizmoSize);
}


TArray<UMovieSceneTrack*> UControlRigSequencerEditorLibrary::FindOrCreateControlRigComponentTrack(UWorld* World, ULevelSequence* LevelSequence, const FMovieSceneBindingProxy& InBinding)
{
	using namespace UE::ControlRigEditor::Scripting;
	static const TCHAR* FunctionName = TEXT("FindOrCreateControlRigComponentTrack");

	TArray< UMovieSceneTrack*> Tracks;
	TArray<UObject*, TInlineAllocator<1>> Result;
	UMovieScene* MovieScene = CheckMovieScene(LevelSequence, true, FunctionName);
	if (!MovieScene || !CheckNotNull(World, FunctionName, TEXT("The world is null")))
	{
		return Tracks;
	}
	if (InBinding.Sequence != LevelSequence || !MovieScene->FindBinding(InBinding.BindingID))
	{
		RaiseError(FString::Printf(TEXT("%s: The binding does not exist in level sequence '%s'"), FunctionName, *LevelSequence->GetName()));
		return Tracks;
	}
	ALevelSequenceActor* OutActor = nullptr;
	ULevelSequencePlayer* OutPlayer = nullptr;
	Result = GetBoundObjects(World, LevelSequence, InBinding, &OutPlayer, &OutActor);
	if (Result.Num() == 0 || !Result[0])
	{
		RaiseError(FString::Printf(TEXT("%s: The binding has no bound object"), FunctionName));
	}
	else
	{
		UObject* BoundObject = Result[0];
		if (AActor* BoundActor = Cast<AActor>(BoundObject))
		{
			TArray<UControlRigComponent*> ControlRigComponents;
			BoundActor->GetComponents<UControlRigComponent>(ControlRigComponents);
			for (UControlRigComponent* ControlRigComponent : ControlRigComponents)
			{
				if (UControlRig* CR = Cast<UControlRig>(ControlRigComponent->GetControlRig()))
				{
					UMovieSceneControlRigParameterTrack* GoodTrack = nullptr;
					if (FMovieSceneBinding* Binding = MovieScene->FindBinding(InBinding.BindingID))
					{
						for (UMovieSceneTrack* Track : Binding->GetTracks())
						{
							if (UMovieSceneControlRigParameterTrack* ControlRigParameterTrack = Cast<UMovieSceneControlRigParameterTrack>(Track))
							{
								if (ControlRigParameterTrack->GetControlRig() == CR)
								{
									GoodTrack = ControlRigParameterTrack;
									break;
								}
							}
						}
					}

					if (GoodTrack == nullptr)
					{
						GoodTrack = UControlRigSequencerEditorLibrary::AddControlRigToBinding(LevelSequence, CR->GetAssetReference(), InBinding.BindingID, CR, false, nullptr);
					}
					// AddControlRigToBinding has several nullptr-returning paths; adding
					// unconditionally would hand a BlueprintCallable caller an array with
					// null entries in it.
					if (GoodTrack)
					{
						Tracks.Add(GoodTrack);
					}
				}
			}
		}
	}

	if (OutActor)
	{
		World->DestroyActor(OutActor);
	}

	return Tracks;
}

bool UControlRigSequencerEditorLibrary::TweenControlRig(ULevelSequence* LevelSequence, UControlRig* ControlRig, float TweenValue)
{
	using namespace UE::TweeningUtilsEditor;
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("TweenControlRig");

	TWeakPtr<ISequencer> WeakSequencer = SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, FunctionName);
	if (WeakSequencer.IsValid() && Scripting::CheckAccess(ControlRig, true, FunctionName, TEXT("The Control Rig is null"))
		&& Scripting::CheckMovieScene(LevelSequence, true, FunctionName))
	{
		LevelSequence->GetMovieScene()->Modify();
		
		TControlRigTweenModel<EBlendFunction::ControlsToTween> BlendTool(WeakSequencer); 
		BlendTool.StartBlendOperationWithControlRigs({ ControlRig });
		BlendTool.BlendValues(TweenValue);
		BlendTool.StopBlendOperation();
		return true;
	}
	return false;
}

namespace UE::ControlRigEditor::SequencerLibraryDetail
{

// Constructs TModel from InArgs, blends once if StartBlendOperation found a target, and reports whether it did.
// TModel must be default- or single-argument-constructible via brace-init so an empty InArgs pack (BlendToMirror) default-constructs it.
// Whether this properly dirties/marks undo for what it changes depends entirely on TModel's own BlendValues; unlike
// the live UI slider, this does not wrap the call in TTransactionalTweenModelProxy's FScopedCurveChange.
template<typename TModel, typename... TArgs>
static bool BlendOnce(double InBlendValue, TArgs... InArgs)
{
	TModel Model { InArgs... };
	Model.StartBlendOperation();

	const bool bHasTarget = Model.HasBlendTarget();
	if (bHasTarget)
	{
		Model.BlendValues(static_cast<float>(InBlendValue));
	}

	Model.StopBlendOperation();

	return bHasTarget;
}

static bool BlendSingle(
	const TWeakPtr<ISequencer>& InWeakSequencer,
	const TWeakPtr<FControlRigEditMode> InWeakMode,
	EAnimToolBlendOperation InOperation,
	double InBlendValue
	)
{
	using namespace TweeningUtilsEditor;

	// Only resolved for the operations that need it, not computed up front for every case.
	const auto GetWeakCurveEditor = [&InWeakSequencer]() -> TWeakPtr<FCurveEditor>
	{
		return GetCurveEditorFromSequencer(InWeakSequencer.Pin());
	};

	switch (InOperation)
	{
	case EAnimToolBlendOperation::Tween:
		return TControlRigTweenModel<EBlendFunction::ControlsToTween>(InWeakSequencer, InWeakMode).BlendSingle(InBlendValue);
	case EAnimToolBlendOperation::BlendToNeighbor:
		return TControlRigTweenModel<EBlendFunction::BlendNeighbor>(InWeakSequencer, InWeakMode).BlendSingle(InBlendValue);
	case EAnimToolBlendOperation::PushPull:
		return TControlRigTweenModel<EBlendFunction::PushPull>(InWeakSequencer, InWeakMode).BlendSingle(InBlendValue);
	case EAnimToolBlendOperation::BlendRelative:
		return TControlRigTweenModel<EBlendFunction::BlendRelative>(InWeakSequencer, InWeakMode).BlendSingle(InBlendValue);
	case EAnimToolBlendOperation::BlendToEase:
		return TControlRigTweenModel<EBlendFunction::BlendEase>(InWeakSequencer, InWeakMode).BlendSingle(InBlendValue);
	case EAnimToolBlendOperation::SmoothRough:
		return TControlRigTweenModel<EBlendFunction::SmoothRough>(InWeakSequencer, InWeakMode).BlendSingle(InBlendValue);
	case EAnimToolBlendOperation::ScaleFromNeighborLeft:
		return TControlRigTweenModel<EBlendFunction::ScaleFromNeighborLeft>(InWeakSequencer, InWeakMode).BlendSingle(InBlendValue);
	case EAnimToolBlendOperation::ScaleFromNeighborRight:
		return TControlRigTweenModel<EBlendFunction::ScaleFromNeighborRight>(InWeakSequencer, InWeakMode).BlendSingle(InBlendValue);
	case EAnimToolBlendOperation::EasyEase:
		return TControlRigTweenModel<EBlendFunction::EasyEase>(InWeakSequencer, InWeakMode).BlendSingle(InBlendValue);
	case EAnimToolBlendOperation::BlendToTrajectory:
		return TControlRigTweenModel<EBlendFunction::BlendToTrajectory>(InWeakSequencer, InWeakMode).BlendSingle(InBlendValue);
	case EAnimToolBlendOperation::TimeOffset:
		return BlendOnce<FCurveTimeOffsetTweenModel>(InBlendValue, GetWeakCurveEditor());
	case EAnimToolBlendOperation::BlendToNoise:
		return BlendOnce<FCurveNoiseTweenModel>(InBlendValue, GetWeakCurveEditor());
	case EAnimToolBlendOperation::BlendToWave:
		return BlendOnce<FCurveWaveTweenModel>(InBlendValue, GetWeakCurveEditor());
	case EAnimToolBlendOperation::BlendToBuffer:
	{
		FCurveBufferTweenModel Model{GetWeakCurveEditor()};
		Model.StartBlendOperation();

		bool bBlended = false;
		if (Model.HasBlendTarget())
		{
			Model.BlendValues(static_cast<float>(InBlendValue));
			bBlended = Model.DidBlend();
		}

		Model.StopBlendOperation();
		return bBlended;
	}
	case EAnimToolBlendOperation::BlendToMirror:
		return BlendOnce<FControlRigMirrorTweenModel>(InBlendValue);
	default: ensure(false); return false;
	}
}

} // namespace UE::ControlRigEditor::SequencerLibraryDetail

bool UControlRigSequencerEditorLibrary::BlendValuesOnSelected(ULevelSequence* LevelSequence, EAnimToolBlendOperation BlendOperation, float BlendValue)
{
	using namespace UE::TweeningUtilsEditor;
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("BlendValuesOnSelected");

	TWeakPtr<ISequencer> WeakSequencer = SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, FunctionName);
	if (!WeakSequencer.IsValid() || !Scripting::CheckMovieScene(LevelSequence, true, FunctionName))
	{
		return false;
	}
	FControlRigEditMode* EditMode = SequencerLibraryScripting::RequireAnimationMode(FunctionName);
	if (!EditMode)
	{
		return false;
	}
	TWeakPtr<FControlRigEditMode> WeakMode = StaticCastSharedRef<FControlRigEditMode, FEdMode>(EditMode->AsShared()).ToWeakPtr();
	LevelSequence->GetMovieScene()->Modify();
	if (!SequencerLibraryDetail::BlendSingle(WeakSequencer, WeakMode, BlendOperation, BlendValue))
	{
		Scripting::RaiseError(FString::Printf(TEXT("%s: Nothing was blended; select Control Rig controls or keys first"), FunctionName));
		return false;
	}
	return true;
}

UTickableConstraint* UControlRigSequencerEditorLibrary::AddConstraint(UWorld* World, ETransformConstraintType InType, UTransformableHandle* InChildHandle, UTransformableHandle* InParentHandle, const bool bMaintainOffset)
{
	if (!World)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("AddConstraint: The world is null"));
		return nullptr;
	}

	if (!InChildHandle || !InChildHandle->IsValid())
    {
    	UE::ControlRigEditor::Scripting::RaiseError(TEXT("AddConstraint: The child handle is null or invalid"));
    	return nullptr;
    }

	if (!InParentHandle || !InParentHandle->IsValid())
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("AddConstraint: The parent handle is null or invalid"));
		return nullptr;
	}

	UTickableTransformConstraint* Constraint = UE::TransformConstraintUtil::CreateFromType(World, InType);
	if (!Constraint)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("AddConstraint: Could not create a constraint of that type"));
		return nullptr;
	}

	if(UE::TransformConstraintUtil::AddConstraint(World, InParentHandle, InChildHandle, Constraint, bMaintainOffset) == false)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("AddConstraint: The constraint could not be added; the child may already be constrained to that parent or the result would create a cycle"));
		Constraint->MarkAsGarbage();
		return nullptr;
	}

	const TSharedPtr<ISequencer> Sequencer = ULevelSequenceEditorBlueprintLibrary::GetCurrentLevelSequence() ? GetSequencerFromAsset() : nullptr;
	if (Sequencer.IsValid())
	{
		FMovieSceneConstraintChannelHelper::SmartConstraintKey(Sequencer, Constraint, TOptional<bool>(), TOptional<FFrameNumber>());
	}
	else
	{
		FConstraintsManagerController& Controller = FConstraintsManagerController::Get(World);
		Controller.StaticConstraintCreated(Constraint);
	}
	return Constraint;
}

TArray <UTickableConstraint*> UControlRigSequencerEditorLibrary::GetConstraintsForHandle(UWorld* InWorld, const UTransformableHandle* InChild)
{
	TArray <UTickableConstraint*> Constraints;
	if (!UE::ControlRigEditor::Scripting::CheckNotNull(InWorld, TEXT("GetConstraintsForHandle"), TEXT("The world is null"))
		|| !UE::ControlRigEditor::Scripting::CheckNotNull(InChild, TEXT("GetConstraintsForHandle"), TEXT("The child handle is null")))
	{
		return Constraints;
	}
	const FConstraintsManagerController& Controller = FConstraintsManagerController::Get(InWorld);
	const TArray<TWeakObjectPtr<UTickableConstraint>>& AllConstraints = Controller.GetAllConstraints(false);
	for (const TWeakObjectPtr<UTickableConstraint>& TickConstraint : AllConstraints)
	{
		if (TObjectPtr<UTickableTransformConstraint> Constraint = Cast<UTickableTransformConstraint>(TickConstraint.Get()))
		{
			if (Constraint->ChildTRSHandle == InChild)
			{
				Constraints.Add(Constraint.Get());
			}
		}
	}
	return Constraints;
}

bool UControlRigSequencerEditorLibrary::Compensate(UTickableConstraint* InConstraint, FFrameNumber InTime, EMovieSceneTimeUnit TimeUnit)
{
	TWeakPtr<ISequencer> WeakSequencer = GetSequencerFromAsset();
	if (WeakSequencer.IsValid() == false)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("Compensate: No level sequence is open in Sequencer"));
		return false;
	}
	if (UTickableTransformConstraint* Constraint = Cast<UTickableTransformConstraint>(InConstraint))
	{
		TSharedPtr<ISequencer>  Sequencer = WeakSequencer.Pin();
		FFrameRate TickResolution = Sequencer->GetFocusedTickResolution();
		FFrameRate DisplayRate = Sequencer->GetFocusedDisplayRate();
		if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
		{
			InTime = FFrameRate::TransformTime(FFrameTime(InTime, 0), DisplayRate, TickResolution).RoundToFrame();
		}
		TOptional<FFrameNumber> OptTime(InTime);
		FMovieSceneConstraintChannelHelper::Compensate(Sequencer, Constraint, OptTime, true /*bCompPreviousTick*/);
		return true;
	}
	else
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("Compensate: The constraint is null or not a transform constraint"));
	}
	return false;
}

bool UControlRigSequencerEditorLibrary::CompensateAll(UTickableConstraint* InConstraint)
{
	TWeakPtr<ISequencer> WeakSequencer = GetSequencerFromAsset();
	if (WeakSequencer.IsValid() == false)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("CompensateAll: No level sequence is open in Sequencer"));
		return false;
	}
	if (UTickableTransformConstraint* Constraint = Cast<UTickableTransformConstraint>(InConstraint))
	{
		FMovieSceneConstraintChannelHelper::Compensate(WeakSequencer.Pin(), Constraint, TOptional<FFrameNumber>(), true /*bCompPreviousTick*/);
		return true;
	}
	else
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("CompensateAll: The constraint is null or not a transform constraint"));
	}
	return false;
}

bool UControlRigSequencerEditorLibrary::SetConstraintActiveKey(UTickableConstraint* InConstraint, bool bActive, FFrameNumber InTime, EMovieSceneTimeUnit TimeUnit)
{
	TWeakPtr<ISequencer> WeakSequencer = GetSequencerFromAsset();
	if (WeakSequencer.IsValid() == false)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("SetConstraintActiveKey: No level sequence is open in Sequencer"));
		return false;
	}

	if (UTickableTransformConstraint* Constraint = Cast<UTickableTransformConstraint>(InConstraint))
	{
		TSharedPtr<ISequencer>  Sequencer = WeakSequencer.Pin();
		FFrameRate TickResolution = Sequencer->GetFocusedTickResolution();
		FFrameRate DisplayRate = Sequencer->GetFocusedDisplayRate();

		if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
		{
			InTime = FFrameRate::TransformTime(FFrameTime(InTime, 0), DisplayRate, TickResolution).RoundToFrame();
		}
		return FMovieSceneConstraintChannelHelper::SmartConstraintKey(Sequencer, Constraint, TOptional<bool>(bActive), TOptional<FFrameNumber>(InTime));
	}
	else
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("SetConstraintActiveKey: The constraint is null or not a transform constraint"));
	}
	return false;
}

bool UControlRigSequencerEditorLibrary::GetConstraintKeys(UTickableConstraint* InConstraint, UMovieSceneSection* ConstraintSection, TArray<bool>& OutBools, TArray<FFrameNumber>& OutFrames, EMovieSceneTimeUnit TimeUnit)
{
	if (InConstraint == nullptr)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("GetConstraintKeys: The constraint is null"));
		return false;
	}
	TWeakPtr<ISequencer> WeakSequencer = GetSequencerFromAsset();
	if (WeakSequencer.IsValid() == false)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("GetConstraintKeys: No level sequence is open in Sequencer"));
		return false;
	}

	IMovieSceneConstrainedSection* ConstrainedSection = Cast<IMovieSceneConstrainedSection>(ConstraintSection);
	if (ConstrainedSection == nullptr)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("GetConstraintKeys: The section is null or does not support constraints"));
		return false;
	}
	FConstraintAndActiveChannel* ConstraintAndChannel = ConstrainedSection->GetConstraintChannel(InConstraint->ConstraintID);
	if (ConstraintAndChannel == nullptr)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("GetConstraintKeys: The constraint has no channel in the section"));
		return false;
	}

	if (UTickableTransformConstraint* Constraint = Cast<UTickableTransformConstraint>(InConstraint))
	{
		TSharedPtr<ISequencer>  Sequencer = WeakSequencer.Pin();
		FFrameRate TickResolution = Sequencer->GetFocusedTickResolution();
		FFrameRate DisplayRate = Sequencer->GetFocusedDisplayRate();


		TArray<FFrameNumber> OurKeyTimes;
		TArray<FKeyHandle> OurKeyHandles;
		TRange<FFrameNumber> CurrentFrameRange;
		CurrentFrameRange.SetLowerBound(TRangeBound<FFrameNumber>());
		CurrentFrameRange.SetUpperBound(TRangeBound<FFrameNumber>());

		TMovieSceneChannelData<bool> ChannelInterface = ConstraintAndChannel->ActiveChannel.GetData();
		ChannelInterface.GetKeys(CurrentFrameRange, &OurKeyTimes, &OurKeyHandles);
		
		if (OurKeyTimes.Num() > 0)
		{
			OutBools.SetNum(OurKeyTimes.Num());
			OutFrames.SetNum(OurKeyTimes.Num());
			int32 Index = 0;
			for (FFrameNumber Frame : OurKeyTimes)
			{
				ConstraintAndChannel->ActiveChannel.Evaluate(FFrameTime(Frame, 0.0f), OutBools[Index]);
				if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
				{
					Frame = FFrameRate::TransformTime(FFrameTime(Frame, 0), TickResolution,DisplayRate).RoundToFrame();
				}
				OutFrames[Index] = Frame;
				++Index;
			}
		}
		else
		{
			OutBools.SetNum(0);
			OutFrames.SetNum(0);
		}
	}
	else
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("GetConstraintKeys: The constraint is null or not a transform constraint"));
		return false;
	}
	return true;
}


bool UControlRigSequencerEditorLibrary::MoveConstraintKey(UTickableConstraint* Constraint, UMovieSceneSection* ConstraintSection, FFrameNumber InTime, FFrameNumber InNewTime, EMovieSceneTimeUnit TimeUnit)
{
	TWeakPtr<ISequencer> WeakSequencer = GetSequencerFromAsset();
	if (WeakSequencer.IsValid() == false)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("MoveConstraintKey: No level sequence is open in Sequencer"));
		return false;
	}
	IMovieSceneConstrainedSection* ConstrainedSection = Cast<IMovieSceneConstrainedSection>(ConstraintSection);
	if (ConstrainedSection == nullptr)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("MoveConstraintKey: The section is null or does not support constraints"));
		return false;
	}
	if (Constraint == nullptr)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("MoveConstraintKey: The constraint is null"));
		return false;
	}
	FConstraintAndActiveChannel* ConstraintAndChannel = ConstrainedSection->GetConstraintChannel(Constraint->ConstraintID);
	if (ConstraintAndChannel == nullptr)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("MoveConstraintKey: The constraint has no channel in the section"));
		return false;
	}
	TSharedPtr<ISequencer>  Sequencer = WeakSequencer.Pin();
	FFrameRate TickResolution = Sequencer->GetFocusedTickResolution();
	FFrameRate DisplayRate = Sequencer->GetFocusedDisplayRate();

	if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
	{
		InTime = FFrameRate::TransformTime(FFrameTime(InTime, 0), DisplayRate, TickResolution).RoundToFrame();
		InNewTime = FFrameRate::TransformTime(FFrameTime(InNewTime, 0), DisplayRate, TickResolution).RoundToFrame();
	}

	TArray<FFrameNumber> OurKeyTimes;
	TArray<FKeyHandle> OurKeyHandles;
	TRange<FFrameNumber> CurrentFrameRange;
	CurrentFrameRange.SetLowerBound(TRangeBound<FFrameNumber>(InTime));
	CurrentFrameRange.SetUpperBound(TRangeBound<FFrameNumber>(InTime));
	TMovieSceneChannelData<bool> ChannelInterface = ConstraintAndChannel->ActiveChannel.GetData();
	ChannelInterface.GetKeys(CurrentFrameRange, &OurKeyTimes, &OurKeyHandles);
	if (OurKeyHandles.Num() > 0)
	{
		ConstraintSection->TryModify();
		TArray<FFrameNumber> NewKeyTimes;
		NewKeyTimes.Add(InNewTime);
		ConstraintAndChannel->ActiveChannel.SetKeyTimes(OurKeyHandles, NewKeyTimes);
		WeakSequencer.Pin()->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::TrackValueChanged);
	}
	else
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("MoveConstraintKey: No constraint key exists at that time"));
		return false;
	}
	return true;
}

bool UControlRigSequencerEditorLibrary::DeleteConstraintKey(UTickableConstraint* Constraint, UMovieSceneSection* ConstraintSection, FFrameNumber InTime, EMovieSceneTimeUnit TimeUnit)
{
	TWeakPtr<ISequencer> WeakSequencer = GetSequencerFromAsset();
	if (WeakSequencer.IsValid() == false)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("DeleteConstraintKey: No level sequence is open in Sequencer"));
		return false;
	}
	IMovieSceneConstrainedSection* ConstrainedSection = Cast<IMovieSceneConstrainedSection>(ConstraintSection);
	if (ConstrainedSection == nullptr)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("DeleteConstraintKey: The section is null or does not support constraints"));
		return false;
	}
	if (Constraint == nullptr)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("DeleteConstraintKey: The constraint is null"));
		return false;
	}
	FConstraintAndActiveChannel* ConstraintAndChannel = ConstrainedSection->GetConstraintChannel(Constraint->ConstraintID);
	if (ConstraintAndChannel == nullptr)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("DeleteConstraintKey: The constraint has no channel in the section"));
		return false;
	}
	TSharedPtr<ISequencer>  Sequencer = WeakSequencer.Pin();
	FFrameRate TickResolution = Sequencer->GetFocusedTickResolution();
	FFrameRate DisplayRate = Sequencer->GetFocusedDisplayRate();

	if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
	{
		InTime = FFrameRate::TransformTime(FFrameTime(InTime, 0), DisplayRate, TickResolution).RoundToFrame();
	}

	TArray<FFrameNumber> OurKeyTimes;
	TArray<FKeyHandle> OurKeyHandles;
	TRange<FFrameNumber> CurrentFrameRange;
	CurrentFrameRange.SetLowerBound(TRangeBound<FFrameNumber>(InTime));
	CurrentFrameRange.SetUpperBound(TRangeBound<FFrameNumber>(InTime));
	TMovieSceneChannelData<bool> ChannelInterface = ConstraintAndChannel->ActiveChannel.GetData();
	ChannelInterface.GetKeys(CurrentFrameRange, &OurKeyTimes, &OurKeyHandles);
	if (OurKeyHandles.Num() > 0)
	{
		ConstraintSection->TryModify();
		ConstraintAndChannel->ActiveChannel.DeleteKeys(OurKeyHandles);
		WeakSequencer.Pin()->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::TrackValueChanged);
	}
	else
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("DeleteConstraintKey: No constraint key exists at that time"));
		return false;
	}
	return true;
}

bool UControlRigSequencerEditorLibrary::BakeConstraint(UWorld* World, UTickableConstraint* Constraint, const TArray<FFrameNumber>& Frames, EMovieSceneTimeUnit TimeUnit)
{
	if (!World)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("BakeConstraint: The world is null"));
		return false;
	}
	TOptional< FBakingAnimationKeySettings> Settings;

	if (UTickableTransformConstraint* TransformConstraint = Cast<UTickableTransformConstraint>(Constraint))
	{
		TSharedPtr<ISequencer> Sequencer = GetSequencerFromAsset();
		if (!Sequencer || !Sequencer->GetFocusedMovieSceneSequence())
		{
			UE::ControlRigEditor::Scripting::RaiseError(TEXT("BakeConstraint: No level sequence is open in Sequencer"));
			return false;
		}
		const UMovieScene* MovieScene = Sequencer->GetFocusedMovieSceneSequence()->GetMovieScene();
		if (!MovieScene)
		{
			UE::ControlRigEditor::Scripting::RaiseError(TEXT("BakeConstraint: The focused sequence has no movie scene"));
			return false;
		}
		
		TOptional<TArray<FFrameNumber>> FramesToBake;
		TArray<FFrameNumber> RealFramesToBake;
		RealFramesToBake.SetNum(Frames.Num());

		int32 Index = 0;
		for (FFrameNumber Frame : Frames) 
		{
			if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
			{
				Frame = FFrameRate::TransformTime(FFrameTime(Frame, 0), MovieScene->GetDisplayRate(), MovieScene->GetTickResolution()).RoundToFrame();
			}
			RealFramesToBake[Index++] = Frame;
		} 
		if (RealFramesToBake.Num() > 0)
		{
			FramesToBake = RealFramesToBake;
		}
		FConstraintBaker::Bake(World, TransformConstraint, Sequencer, Settings, FramesToBake);
	}
	else
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("BakeConstraint: The constraint is not a valid transform constraint"));
		return false;
	}
	return true;
}

static bool LocalBakeConstraints(UWorld* World, const TArray<UTickableConstraint*>& InConstraints, const FBakingAnimationKeySettings& InSettings, const TCHAR* FunctionName)
{
	if (!World)
	{
		UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("%s: The world is null"), FunctionName));
		return false;
	}

	TSharedPtr<ISequencer> Sequencer = GetSequencerFromAsset();
	if (!Sequencer || !Sequencer->GetFocusedMovieSceneSequence())
	{
		UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("%s: No level sequence is open in Sequencer"), FunctionName));
		return false;
	}
	const UMovieScene* MovieScene = Sequencer->GetFocusedMovieSceneSequence()->GetMovieScene();
	if (!MovieScene)
	{
		UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("%s: The focused sequence has no movie scene"), FunctionName));
		return false;
	}
	TArray<UTickableTransformConstraint*> TransformConstraints;
	for (UTickableConstraint* Constraint : InConstraints)
	{
		if (UTickableTransformConstraint* TransformConstraint = Cast<UTickableTransformConstraint>(Constraint))
		{
			TransformConstraints.Add(TransformConstraint);
		}
		else
		{
			UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("%s: Every constraint must be a valid transform constraint"), FunctionName));
			return false;
		}
	}

	if(FConstraintBaker::BakeMultiple(World, TransformConstraints, Sequencer, InSettings) == false)
	{
		UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("%s: Baking the constraints failed"), FunctionName));
		return false;
	}
	return true;
}

bool UControlRigSequencerEditorLibrary::BakeConstraints(UWorld* World, TArray<UTickableConstraint*>& InConstraints, const FBakingAnimationKeySettings& InSettings)
{
	return LocalBakeConstraints(World, InConstraints, InSettings, TEXT("BakeConstraints"));
}

bool UControlRigSequencerEditorLibrary::BakeConstraintsWithSettings(UWorld* World, const TArray<UTickableConstraint*>& Constraints, const FBakingAnimationKeySettings& Settings)
{
	return LocalBakeConstraints(World, Constraints, Settings, TEXT("BakeConstraintsWithSettings"));
}


bool UControlRigSequencerEditorLibrary::SnapControlRig(ULevelSequence* LevelSequence, FFrameNumber StartFrame, FFrameNumber EndFrame, const FControlRigSnapperSelection& ChildrenToSnap,
	const FControlRigSnapperSelection& ParentToSnap, const UControlRigSnapSettings* SnapSettings, EMovieSceneTimeUnit TimeUnit)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("SnapControlRig");
	if (!Scripting::CheckMovieScene(LevelSequence, true, FunctionName)
		|| !SequencerLibraryScripting::RequireSequencer(FunctionName).IsValid()
		|| !Scripting::CheckNotNull(SnapSettings, FunctionName, TEXT("The snap settings are null")))
	{
		return false;
	}
	FControlRigSnapper Snapper;
	if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
	{
		StartFrame = FFrameRate::TransformTime(FFrameTime(StartFrame, 0), LevelSequence->GetMovieScene()->GetDisplayRate(), LevelSequence->GetMovieScene()->GetTickResolution()).RoundToFrame();
		EndFrame = FFrameRate::TransformTime(FFrameTime(EndFrame, 0), LevelSequence->GetMovieScene()->GetDisplayRate(), LevelSequence->GetMovieScene()->GetTickResolution()).RoundToFrame();

	}
	if (EndFrame < StartFrame)
	{
		Scripting::RaiseError(FString::Printf(TEXT("%s: EndFrame must not be before StartFrame"), FunctionName));
		return false;
	}
	if (!Snapper.SnapIt(StartFrame, EndFrame, ChildrenToSnap, ParentToSnap, SnapSettings))
	{
		Scripting::RaiseError(FString::Printf(TEXT("%s: Snapping failed; check that the children and parent are valid and bound in the open sequence"), FunctionName));
		return false;
	}
	return true;
}

FTransform UControlRigSequencerEditorLibrary::GetActorWorldTransform(ULevelSequence* LevelSequence, AActor* Actor, FFrameNumber Frame, EMovieSceneTimeUnit TimeUnit)
{
	TArray<FFrameNumber> Frames;
	Frames.Add(Frame);
	TArray<FTransform> Transforms = GetActorWorldTransforms(LevelSequence, Actor, Frames, TimeUnit);
	if (Transforms.Num() == 1)
	{
		return Transforms[0];
	}
	return FTransform::Identity;
}
static void ConvertFramesToTickResolution(UMovieScene* MovieScene, const TArray<FFrameNumber>& InFrames, EMovieSceneTimeUnit TimeUnit, TArray<FFrameNumber>& OutFrames)
{
	OutFrames.SetNum(InFrames.Num());
	int32 Index = 0;
	for (const FFrameNumber& Frame : InFrames)
	{
		FFrameTime FrameTime(Frame);
		if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
		{
			FrameTime = FFrameRate::TransformTime(FrameTime, MovieScene->GetDisplayRate(), MovieScene->GetTickResolution());
		}
		OutFrames[Index++] = FrameTime.RoundToFrame();
	}
}

TArray<FTransform> UControlRigSequencerEditorLibrary::GetActorWorldTransforms(ULevelSequence* LevelSequence,AActor* Actor, const TArray<FFrameNumber>& InFrames, EMovieSceneTimeUnit TimeUnit)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("GetActorWorldTransforms");
	TArray<FTransform> OutWorldTransforms;
	if (!Scripting::CheckMovieScene(LevelSequence, false, FunctionName) || !Scripting::CheckNotNull(Actor, FunctionName, TEXT("The actor is null")))
	{
		return OutWorldTransforms;
	}
	TWeakPtr<ISequencer> WeakSequencer = SequencerLibraryScripting::RequireSequencer(FunctionName);
	if (WeakSequencer.IsValid())
	{
		FActorForWorldTransforms Actors;
		Actors.Actor = Actor;
		TArray<FFrameNumber> Frames;
		ConvertFramesToTickResolution(LevelSequence->GetMovieScene(), InFrames, TimeUnit, Frames);
		MovieSceneToolHelpers::GetActorWorldTransforms(WeakSequencer.Pin().Get(), Actors, Frames, OutWorldTransforms); 
	}
	return OutWorldTransforms;

}

FTransform UControlRigSequencerEditorLibrary::GetSkeletalMeshComponentWorldTransform(ULevelSequence* LevelSequence,USkeletalMeshComponent* SkeletalMeshComponent, FFrameNumber Frame, 
	EMovieSceneTimeUnit TimeUnit, FName SocketName)
{
	TArray<FFrameNumber> Frames;
	Frames.Add(Frame);
	TArray<FTransform> Transforms = GetSkeletalMeshComponentWorldTransforms(LevelSequence, SkeletalMeshComponent, Frames, TimeUnit,SocketName);
	if (Transforms.Num() == 1)
	{
		return Transforms[0];
	}
	return FTransform::Identity;
}

TArray<FTransform> UControlRigSequencerEditorLibrary::GetSkeletalMeshComponentWorldTransforms(ULevelSequence* LevelSequence,USkeletalMeshComponent* SkeletalMeshComponent, const TArray<FFrameNumber>& InFrames,
	EMovieSceneTimeUnit TimeUnit, FName SocketName)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("GetSkeletalMeshComponentWorldTransforms");
	TArray<FTransform> OutWorldTransforms;
	if (!Scripting::CheckMovieScene(LevelSequence, false, FunctionName)
		|| !Scripting::CheckNotNull(SkeletalMeshComponent, FunctionName, TEXT("The skeletal mesh component is null")))
	{
		return OutWorldTransforms;
	}
	TWeakPtr<ISequencer> WeakSequencer = SequencerLibraryScripting::RequireSequencer(FunctionName);
	if (WeakSequencer.IsValid())
	{
		FActorForWorldTransforms Actors;
		AActor* Actor = SkeletalMeshComponent->GetTypedOuter<AActor>();
		if (!Actor)
		{
			Scripting::RaiseError(FString::Printf(TEXT("%s: The skeletal mesh component is not owned by an actor"), FunctionName));
		}
		else
		{
			Actors.Actor = Actor;
			Actors.Component = SkeletalMeshComponent;
			Actors.SocketName = SocketName;
			TArray<FFrameNumber> Frames;
			ConvertFramesToTickResolution(LevelSequence->GetMovieScene(), InFrames, TimeUnit, Frames);
			MovieSceneToolHelpers::GetActorWorldTransforms(WeakSequencer.Pin().Get(), Actors, Frames, OutWorldTransforms);
		}
	}
	return OutWorldTransforms;
}

FTransform UControlRigSequencerEditorLibrary::GetControlRigWorldTransform(
	ULevelSequence* LevelSequence,
	UControlRig* ControlRig,
	FName ControlName,
	FFrameNumber Frame,
	EMovieSceneTimeUnit TimeUnit)
{
	TArray<FFrameNumber> Frames;
	Frames.Add(Frame);
	TArray<FTransform> Transforms = GetControlRigWorldTransforms(LevelSequence, ControlRig, ControlName, Frames, TimeUnit);
	if (Transforms.Num() == 1)
	{
		return Transforms[0];
	}
	return FTransform::Identity;
}

TArray<FTransform> UControlRigSequencerEditorLibrary::GetControlRigWorldTransforms(
	ULevelSequence* LevelSequence,
	UControlRig* ControlRig,
	FName ControlName,
	const TArray<FFrameNumber>& InFrames,
	EMovieSceneTimeUnit TimeUnit)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("GetControlRigWorldTransforms");
	TArray<FTransform> OutWorldTransforms;

	if (!Scripting::CheckMovieScene(LevelSequence, false, FunctionName) || !SequencerLibraryScripting::RequireControl(ControlRig, ControlName, FunctionName))
	{
		return OutWorldTransforms;
	}
	TSharedPtr<ISequencer> Sequencer = SequencerLibraryScripting::RequireSequencer(FunctionName);
	if (!Sequencer.IsValid())
	{
		return OutWorldTransforms;
	}

	const TSharedPtr<IControlRigObjectBinding> ObjectBinding = ControlRig->GetObjectBinding();
	USceneComponent* Component = ObjectBinding ? Cast<USceneComponent>(ObjectBinding->GetBoundObject()) : nullptr;
	AActor* Actor = Component ? Component->GetTypedOuter< AActor >() : nullptr;
	if (!Actor)
	{
		Scripting::RaiseError(FString::Printf(TEXT("%s: Control Rig '%s' is not bound to a scene component in an actor"), FunctionName, *ControlRig->GetName()));
		return OutWorldTransforms;
	}

	UMovieScene* MovieScene = LevelSequence->GetMovieScene();
				
	TArray<FFrameNumber> Frames;
	ConvertFramesToTickResolution(MovieScene, InFrames, TimeUnit, Frames);
	OutWorldTransforms.Init(FTransform::Identity, Frames.Num());

	const float DisplayRate = static_cast<float>(MovieScene->GetDisplayRate().AsDecimal());
	const float DeltaTime = DisplayRate > 0.f ? 1.f / DisplayRate : 1.f / 30.f;
	const UE::AIE::FControlRigWorldTransformProvider Provider(Actor, Component, ControlRig, DeltaTime);
	
	MovieSceneToolHelpers::RunSequencerTask(Sequencer.Get(), Actor->GetWorld(), Frames, 
	[&OutWorldTransforms, &Provider, ControlName](int32 Index)
	{
		if (OutWorldTransforms.IsValidIndex(Index))
		{
			constexpr bool bUpdateAnimation = true;
			OutWorldTransforms[Index] = Provider.GetTransform(ControlName, bUpdateAnimation);
		}
	});
		
	return OutWorldTransforms;
}


static void LocalSetControlRigWorldTransforms(ULevelSequence* LevelSequence,UControlRig* ControlRig, FName ControlName, EControlRigSetKey SetKey, const TArray<FFrameNumber>& InFrames,
	const TArray<FTransform>& WorldTransforms, EMovieSceneTimeUnit TimeUnit, const TCHAR* FunctionName)
{
	using namespace UE::ControlRigEditor;
	if (!Scripting::CheckMovieScene(LevelSequence, true, FunctionName) || !SequencerLibraryScripting::RequireControl(ControlRig, ControlName, FunctionName))
	{
		return;
	}
	if (InFrames.Num() != WorldTransforms.Num())
	{
		Scripting::RaiseError(FString::Printf(TEXT("%s: %d frames and %d world transforms were given; the counts must match"), FunctionName, InFrames.Num(), WorldTransforms.Num()));
		return;
	}
	TSharedPtr<ISequencer> SequencerPtr = SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, FunctionName);
	if (SequencerPtr)
	{
		const TSharedPtr<IControlRigObjectBinding> ObjectBinding = ControlRig->GetObjectBinding();
		USceneComponent* Component = ObjectBinding ? Cast<USceneComponent>(ObjectBinding->GetBoundObject()) : nullptr;
		AActor* Actor = Component ? Component->GetTypedOuter<AActor>() : nullptr;
		if (!Actor)
		{
			Scripting::RaiseError(FString::Printf(TEXT("%s: Control Rig '%s' is not bound to a scene component in an actor"), FunctionName, *ControlRig->GetName()));
			return;
		}
		FRigControlElement* ControlElement = ControlRig->GetHierarchy()->Find<FRigControlElement>((FRigElementKey(ControlName, ERigElementType::Control)));
		UMovieSceneSequence* FocusedSequence = SequencerPtr->GetFocusedMovieSceneSequence();
		UMovieScene* MovieScene = FocusedSequence ? FocusedSequence->GetMovieScene() : nullptr;
		if (!ControlElement || !MovieScene)
		{
			return;
		}
		TArray<FFrameNumber> Frames;
		ConvertFramesToTickResolution(LevelSequence->GetMovieScene(), InFrames, TimeUnit, Frames);

		FFrameRate TickResolution = MovieScene->GetTickResolution();
		FRigControlModifiedContext Context;
		Context.SetKey = SetKey;

		ControlRig->Modify();
		TArray<FTransform> ControlRigParentWorldTransforms;
		FActorForWorldTransforms ControlRigActorSelection;
		ControlRigActorSelection.Actor = Actor;
		MovieSceneToolHelpers::GetActorWorldTransforms(SequencerPtr.Get(), ControlRigActorSelection, Frames, ControlRigParentWorldTransforms);
		FControlRigSnapper Snapper;

		TArray<FFrameNumber> OneFrame;
		OneFrame.SetNum(1);
		TArray<FTransform> CurrentControlRigTransform, CurrentParentWorldTransform;
		CurrentControlRigTransform.SetNum(1);
		CurrentParentWorldTransform.SetNum(1);

		for (int32 Index = 0; Index < WorldTransforms.Num(); ++Index)
		{
			OneFrame[0] = Frames[Index];
			CurrentParentWorldTransform[0] = ControlRigParentWorldTransforms[Index];
			//this will evaluate at the current frame which we want
			Snapper.GetControlRigControlTransforms(SequencerPtr.Get(), ControlRig, ControlName, OneFrame, CurrentParentWorldTransform, CurrentControlRigTransform);

			const FFrameNumber& FrameNumber = Frames[Index];
			Context.LocalTime = TickResolution.AsSeconds(FFrameTime(FrameNumber));
			FTransform GlobalTransform = WorldTransforms[Index].GetRelativeTransform(ControlRigParentWorldTransforms[Index]);

			constexpr ERigTransformType::Type TransformType = ERigTransformType::CurrentGlobal;
			FRigControlValue Value = ControlRig->GetControlValueFromGlobalTransform(ControlName, GlobalTransform, TransformType);
			const FControlSettingsTopology& ControlElementSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(ControlElement);
			GlobalTransform = Value.GetAsTransform(ControlElementSettings.ControlType, ControlElementSettings.PrimaryAxis);
			FEulerTransform EulerTransform(GlobalTransform);
			UE::AIE::FSetTransformHelpers::SetControlTransform(EulerTransform, ControlRig, ControlElement, Context);
		}
	}
}

void UControlRigSequencerEditorLibrary::SetControlRigWorldTransform(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, const FTransform& WorldTransform,
	EMovieSceneTimeUnit TimeUnit, bool bSetKey)
{
	EControlRigSetKey SetKey = bSetKey ? EControlRigSetKey::Always : EControlRigSetKey::DoNotCare;
	TArray<FFrameNumber> Frames;
	Frames.Add(Frame);
	TArray<FTransform> WorldTransforms;
	WorldTransforms.Add(WorldTransform);

	LocalSetControlRigWorldTransforms(LevelSequence, ControlRig, ControlName, SetKey, Frames, WorldTransforms, TimeUnit, TEXT("SetControlRigWorldTransform"));

}

void UControlRigSequencerEditorLibrary::SetControlRigWorldTransforms(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, const TArray<FTransform>& WorldTransforms,
	EMovieSceneTimeUnit TimeUnit)
{
	LocalSetControlRigWorldTransforms(LevelSequence, ControlRig, ControlName, EControlRigSetKey::Always, Frames, WorldTransforms, TimeUnit, TEXT("SetControlRigWorldTransforms"));
}

static bool LocalSmartReduce(FSmartReduceParams& ReduceParams, UMovieSceneSection* MovieSceneSection, const TCHAR* FunctionName)
{
	using namespace UE::ControlRigEditor;
	TSharedPtr<ISequencer> Sequencer = SequencerLibraryScripting::RequireSequencer(FunctionName);
	if (!Sequencer.IsValid())
	{
		return false;
	}
	UMovieSceneControlRigParameterSection* Section = SequencerLibraryScripting::RequireControlRigSection(MovieSceneSection, true, FunctionName);
	if (!Section)
	{
		return false;
	}
	FControlRigParameterTrackEditor::SmartReduce(Sequencer, ReduceParams, Section);
	return true;
}

bool UControlRigSequencerEditorLibrary::SmartReduce(FSmartReduceParams& ReduceParams, UMovieSceneSection* MovieSceneSection)
{
	return LocalSmartReduce(ReduceParams, MovieSceneSection, TEXT("SmartReduce"));
}

bool UControlRigSequencerEditorLibrary::SmartReduceSection(UMovieSceneSection* MovieSceneSection, const FSmartReduceParams& ReduceParams)
{
	FSmartReduceParams Params = ReduceParams;
	return LocalSmartReduce(Params, MovieSceneSection, TEXT("SmartReduceSection"));
}

bool UControlRigSequencerEditorLibrary::BakeKeys(FFrameNumber BakeInterval, UMovieSceneSection* MovieSceneSection)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("BakeKeys");
	TSharedPtr<ISequencer> Sequencer = SequencerLibraryScripting::RequireSequencer(FunctionName);
	if (!Sequencer.IsValid())
	{
		return false;
	}
	UMovieSceneControlRigParameterSection* Section = SequencerLibraryScripting::RequireControlRigSection(MovieSceneSection, true, FunctionName);
	if (!Section)
	{
		return false;
	}
	if (BakeInterval.Value <= 0)
	{
		Scripting::RaiseError(FString::Printf(TEXT("%s: BakeInterval must be at least one frame"), FunctionName));
		return false;
	}
	FControlRigParameterTrackEditor::BakeKeys(Sequencer, BakeInterval, Section);
	return true;
}

bool UControlRigSequencerEditorLibrary::ExportAnimSequenceFromSequencer(UAnimSequence* AnimSequence, UAnimSeqExportOption* ExportOptions, const FMovieSceneBindingProxy& Binding, bool bCreateLink)
{
	//get level sequence if one exists...
	TWeakPtr<ISequencer> WeakSequencer = GetSequencerFromAsset();
	if (WeakSequencer.IsValid() == false)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("ExportAnimSequenceFromSequencer: No level sequence is open in Sequencer"));
		return false;
	}
	const TSharedPtr<ISequencer> ParentSequencer = WeakSequencer.Pin();

	UMovieSceneSequence* MovieSceneSequence = ParentSequencer->GetFocusedMovieSceneSequence();
	if (MovieSceneSequence == nullptr)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("ExportAnimSequenceFromSequencer: Sequencer has no focused sequence"));
		return false;
	}
	ULevelSequence* Sequence = Cast<ULevelSequence>(MovieSceneSequence);
	if (Sequence == nullptr)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("ExportAnimSequenceFromSequencer: The focused sequence is not a level sequence"));
		return false;
	}
	if (Binding.Sequence != Sequence)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("ExportAnimSequenceFromSequencer: The binding does not belong to the sequence focused in Sequencer"));
		return false;
	}
	if (!UE::ControlRigEditor::Scripting::CheckAccess(AnimSequence, true, TEXT("ExportAnimSequenceFromSequencer"), TEXT("The animation sequence is null")))
	{
		return false;
	}

	bool bResult = false;

	IMovieScenePlayer* Player = ParentSequencer.Get();
	FMovieSceneSequenceIDRef Template = ParentSequencer->GetFocusedTemplateID();
	TArrayView<TWeakObjectPtr<>>  Result = Player->FindBoundObjects(Binding.BindingID, Template);

	if (Result.Num() > 0 && Result[0].IsValid())
	{
		UObject* BoundObject = Result[0].Get();
		USkeleton* Skeleton = nullptr;
		USkeletalMeshComponent* SkeletalMeshComp = nullptr;
		AcquireSkeletonAndSkelMeshCompFromObject(BoundObject, &Skeleton, &SkeletalMeshComp);

		if (SkeletalMeshComp && SkeletalMeshComp->GetSkeletalMeshAsset() && SkeletalMeshComp->GetSkeletalMeshAsset()->GetSkeleton())
		{
			AnimSequence->SetSkeleton(SkeletalMeshComp->GetSkeletalMeshAsset()->GetSkeleton());

			UMovieSceneSequence* RootMovieSceneSequence = ParentSequencer->GetRootMovieSceneSequence();
			FMovieSceneSequenceTransform RootToLocalTransform = ParentSequencer->GetFocusedMovieSceneSequenceTransformUnwarped();
			FAnimExportSequenceParameters AESQ;
			AESQ.Player = Player;
			AESQ.RootToLocalTransform = RootToLocalTransform;
			AESQ.MovieSceneSequence = Sequence;
			AESQ.RootMovieSceneSequence = RootMovieSceneSequence;
			AESQ.bForceUseOfMovieScenePlaybackRange = ParentSequencer.Get()->GetSequencerSettings()->ShouldEvaluateSubSequencesInIsolation();
			bResult = MovieSceneToolHelpers::ExportToAnimSequence(AnimSequence, ExportOptions, AESQ, SkeletalMeshComp);
			if (!bResult)
			{
				UE::ControlRigEditor::Scripting::RaiseError(TEXT("ExportAnimSequenceFromSequencer: Exporting to the animation sequence failed"));
			}
		}
		else
		{
			UE::ControlRigEditor::Scripting::RaiseError(TEXT("ExportAnimSequenceFromSequencer: The bound skeletal mesh component has no skeletal mesh or skeleton"));
		}
	}
	else
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("ExportAnimSequenceFromSequencer: The binding has no bound object in Sequencer"));
	}

	//the recording will have sequencer evaluating the last frame, force an evaluation so it re-evaluates at the current frame.
	WeakSequencer.Pin()->ForceEvaluate();

	//create the link to the anim sequence
	if (bResult && bCreateLink)
	{
		if (!USequencerToolsFunctionLibrary::LinkAnimSequence(Sequence, AnimSequence, ExportOptions, Binding))
		{
			UE::ControlRigEditor::Scripting::RaiseError(TEXT("ExportAnimSequenceFromSequencer: The animation was exported but linking it to the level sequence failed"));
			return false;
		}
	}
	return bResult;
}

bool UControlRigSequencerEditorLibrary::DeleteLinkedAnimSequence(const FMovieSceneBindingProxy& Binding)
{
	ULevelSequence* LevelSequence = Cast<ULevelSequence>(Binding.Sequence);
	if (!UE::ControlRigEditor::Scripting::CheckAccess(LevelSequence, true, TEXT("DeleteLinkedAnimSequence"), TEXT("The binding has no level sequence")))
	{
		return false;
	}
	if (IInterface_AssetUserData* AssetUserDataInterface = Cast<IInterface_AssetUserData>(LevelSequence))
	{
		ULevelSequenceAnimSequenceLink* LevelAnimLink = AssetUserDataInterface->GetAssetUserData<ULevelSequenceAnimSequenceLink>();
		if (LevelAnimLink)
		{
			for (FLevelSequenceAnimSequenceLinkItem& Item : LevelAnimLink->AnimSequenceLinks)
			{
				if (Item.SkelTrackGuid == Binding.BindingID)
				{
					if (UAnimSequence* AnimSequence = Item.ResolveAnimSequence())
					{
						UE::Sequencer::FCommonAnimationTrackEditor::UnlinkLinkedAnimSequence(AnimSequence);
						return true;
					}
				}
			}
		}
	}
	UE::ControlRigEditor::Scripting::RaiseError(TEXT("DeleteLinkedAnimSequence: The binding has no linked animation sequence"));
	return false;
}

bool UControlRigSequencerEditorLibrary::DeleteLinkedAnimTrack(const FMovieSceneBindingProxy& Binding)
{
	TSharedPtr<ISequencer> Sequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireSequencer(TEXT("DeleteLinkedAnimTrack"));
	if (!Sequencer.IsValid())
	{
		return false;
	}
	if (!UE::Sequencer::FCommonAnimationTrackEditor::DeleteLinkedAnimTrackForBinding(Sequencer, Binding.BindingID, /*bOnlyAutoBaked=*/false))
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("DeleteLinkedAnimTrack: The binding has no linked animation track"));
		return false;
	}
	return true;
}

UMovieSceneTrack* UControlRigSequencerEditorLibrary::GetLinkedAnimTrack(const FMovieSceneBindingProxy& InBinding)
{
	TSharedPtr<ISequencer> Sequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireSequencer(TEXT("GetLinkedAnimTrack"));
	if (!Sequencer.IsValid())
	{
		return nullptr;
	}
	if (IMovieSceneLinkedAnimTrackProvider* Provider =
		UE::Sequencer::FCommonAnimationTrackEditor::FindProviderForBinding(Sequencer, InBinding.BindingID))
	{
		return Provider->GetLinkedAnimTrack(Sequencer, InBinding.BindingID);
	}
	return nullptr;
}

UMovieSceneTrack* UControlRigSequencerEditorLibrary::GetOrCreateLinkedAnimTrack(const FMovieSceneBindingProxy& InBinding)
{
	TSharedPtr<ISequencer> Sequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireSequencer(TEXT("GetOrCreateLinkedAnimTrack"));
	if (!Sequencer.IsValid())
	{
		return nullptr;
	}
	UMovieSceneTrack* Track = UE::Sequencer::FCommonAnimationTrackEditor::GetOrCreateLinkedAnimTrack(Sequencer, InBinding.BindingID);
	if (!Track)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("GetOrCreateLinkedAnimTrack: Failed to find or create a linked animation track for the binding"));
	}
	return Track;
}

void UControlRigSequencerEditorLibrary::AddAutoBake(const TArray<FMovieSceneBindingProxy>& InBindings)
{
	TSharedPtr<ISequencer> Sequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireSequencer(TEXT("AddAutoBake"));
	if (!Sequencer.IsValid())
	{
		return;
	}
	TArray<FGuid> Guids;
	Guids.Reserve(InBindings.Num());
	for (const FMovieSceneBindingProxy& Binding : InBindings)
	{
		Guids.Add(Binding.BindingID);
	}
	UE::Sequencer::FCommonAnimationTrackEditor::ConfigureAutoBake(Sequencer, Guids);
}

void UControlRigSequencerEditorLibrary::AddAutoBakeWithAnimSequences(const TArray<FMovieSceneBindingProxy>& InBindings, const TArray<UAnimSequence*>& InAnimSequences)
{
	static const TCHAR* FunctionName = TEXT("AddAutoBakeWithAnimSequences");
	TSharedPtr<ISequencer> Sequencer = GetSequencerFromAsset();
	if (!Sequencer.IsValid())
	{
		return;
	}
	ULevelSequence* LevelSequence = Cast<ULevelSequence>(Sequencer->GetFocusedMovieSceneSequence());
	if (!LevelSequence)
	{
		// Links are stored on a level sequence, and rejecting here stops the providers leaving an empty track behind.
		FFrame::KismetExecutionMessage(*FString::Printf(TEXT("%s: The sequence focused in Sequencer is not a level sequence"), FunctionName), ELogVerbosity::Error);
		return;
	}
	if (InBindings.Num() != InAnimSequences.Num())
	{
		FFrame::KismetExecutionMessage(*FString::Printf(TEXT("%s: There are %d anim sequences for %d bindings, which must match"), FunctionName, InAnimSequences.Num(), InBindings.Num()), ELogVerbosity::Error);
		return;
	}

	// Validate every binding before changing anything, so a raised error never leaves partial changes.
	TArray<FGuid> Guids;
	Guids.Reserve(InBindings.Num());
	for (int32 BindingIndex = 0; BindingIndex < InBindings.Num(); ++BindingIndex)
	{
		const FGuid& BindingID = InBindings[BindingIndex].BindingID;
		UAnimSequence* AnimSequence = InAnimSequences[BindingIndex];
		if (Guids.Contains(BindingID))
		{
			FFrame::KismetExecutionMessage(*FString::Printf(TEXT("%s: The binding at index %d is repeated"), FunctionName, BindingIndex), ELogVerbosity::Error);
			return;
		}
		if (InBindings[BindingIndex].Sequence != LevelSequence)
		{
			FFrame::KismetExecutionMessage(*FString::Printf(TEXT("%s: The binding at index %d does not belong to the sequence focused in Sequencer"), FunctionName, BindingIndex), ELogVerbosity::Error);
			return;
		}
		if (!AnimSequence)
		{
			FFrame::KismetExecutionMessage(*FString::Printf(TEXT("%s: The anim sequence at index %d is null"), FunctionName, BindingIndex), ELogVerbosity::Error);
			return;
		}
		if (!AnimSequence->GetSkeleton())
		{
			FFrame::KismetExecutionMessage(*FString::Printf(TEXT("%s: Anim sequence '%s' at index %d has no skeleton"), FunctionName, *AnimSequence->GetName(), BindingIndex), ELogVerbosity::Error);
			return;
		}
		if (!UE::Sequencer::FCommonAnimationTrackEditor::AcquireSkeletalMeshFromObjectGuid(BindingID, Sequencer))
		{
			// Without a skeletal mesh component ConfigureAutoBake can't create the recorder, so the link would never be baked.
			FFrame::KismetExecutionMessage(*FString::Printf(TEXT("%s: The binding at index %d has no skeletal mesh component to auto bake"), FunctionName, BindingIndex), ELogVerbosity::Error);
			return;
		}
		const USkeleton* BindingSkeleton = UE::Sequencer::FCommonAnimationTrackEditor::AcquireSkeletonFromObjectGuid(BindingID, Sequencer);
		if (BindingSkeleton && !BindingSkeleton->IsCompatibleForEditor(AnimSequence->GetSkeleton()))
		{
			FFrame::KismetExecutionMessage(*FString::Printf(TEXT("%s: Anim sequence '%s' at index %d is not compatible with the skeleton of its binding"), FunctionName, *AnimSequence->GetName(), BindingIndex), ELogVerbosity::Error);
			return;
		}
		if (IInterface_AssetUserData* AnimAssetUserData = Cast<IInterface_AssetUserData>(AnimSequence))
		{
			UAnimSequenceLevelSequenceLink* ExistingLink = AnimAssetUserData->GetAssetUserData<UAnimSequenceLevelSequenceLink>();
			const ULevelSequence* LinkedLevelSequence = ExistingLink ? ExistingLink->ResolveLevelSequence() : nullptr;
			if (LinkedLevelSequence && (LinkedLevelSequence != LevelSequence || ExistingLink->SkelTrackGuid != BindingID))
			{
				FFrame::KismetExecutionMessage(*FString::Printf(TEXT("%s: Anim sequence '%s' at index %d is already linked to another binding or level sequence ('%s')"), FunctionName, *AnimSequence->GetName(), BindingIndex, *LinkedLevelSequence->GetName()), ELogVerbosity::Error);
				return;
			}
		}
		if (InAnimSequences.IndexOfByKey(AnimSequence) != BindingIndex)
		{
			FFrame::KismetExecutionMessage(*FString::Printf(TEXT("%s: Anim sequence '%s' at index %d is also used by an earlier binding"), FunctionName, *AnimSequence->GetName(), BindingIndex), ELogVerbosity::Error);
			return;
		}
		if (!UE::Sequencer::FCommonAnimationTrackEditor::GetLinkedAnimSequences(Sequencer, BindingID).IsEmpty())
		{
			FFrame::KismetExecutionMessage(*FString::Printf(TEXT("%s: The binding at index %d already has a linked anim sequence, remove it first with DeleteLinkedAnimTrack"), FunctionName, BindingIndex), ELogVerbosity::Error);
			return;
		}
		Guids.Add(BindingID);
	}
	// An empty anim sequence array makes ConfigureAutoBake prompt for them, which a scripted call must never do.
	if (Guids.IsEmpty())
	{
		return;
	}
	UE::Sequencer::FCommonAnimationTrackEditor::ConfigureAutoBake(Sequencer, Guids, InAnimSequences);

	for (int32 Index = 0; Index < Guids.Num(); ++Index)
	{
		UAnimSequence* ExpectedAnimSequence = InAnimSequences[Index];
		const bool bIsLinked = UE::Sequencer::FCommonAnimationTrackEditor::GetLinkedAnimSequences(Sequencer, Guids[Index]).ContainsByPredicate(
			[ExpectedAnimSequence](FLevelSequenceAnimSequenceLinkItem* Item)
			{
				return Item && Item->ResolveAnimSequence() == ExpectedAnimSequence;
			});
		if (!bIsLinked)
		{
			FFrame::KismetExecutionMessage(*FString::Printf(TEXT("%s: Failed to link anim sequence '%s'"), FunctionName, *ExpectedAnimSequence->GetName()), ELogVerbosity::Error);
		}
	}
}

bool UControlRigSequencerEditorLibrary::IsolateLinkedAnimTrack(const FMovieSceneBindingProxy& InBinding, bool bIsolate)
{
	TSharedPtr<ISequencer> Sequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireSequencer(TEXT("IsolateLinkedAnimTrack"));
	if (!Sequencer.IsValid())
	{
		return false;
	}
	return UE::Sequencer::FCommonAnimationTrackEditor::IsolateLinkedAnimTrack(Sequencer, InBinding.BindingID, bIsolate);
}

bool UControlRigSequencerEditorLibrary::IsolateLinkedAnimTracksForAllBindings(bool bIsolate)
{
	TSharedPtr<ISequencer> Sequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireSequencer(TEXT("IsolateLinkedAnimTracksForAllBindings"));
	if (!Sequencer.IsValid())
	{
		return false;
	}
	UMovieSceneSequence* Sequence = Sequencer->GetFocusedMovieSceneSequence();
	if (!Sequence)
	{
		return false;
	}
	const UMovieScene* MovieScene = Sequence->GetMovieScene();
	if (!MovieScene)
	{
		return false;
	}
	const TArray<FMovieSceneBinding>& Bindings = MovieScene->GetBindings();
	TArray<FGuid> Guids;
	Guids.SetNum(Bindings.Num());
	for (int32 Index = 0; Index < Bindings.Num(); ++Index)
	{
		Guids[Index] = Bindings[Index].GetObjectGuid();
	}
	return UE::Sequencer::FCommonAnimationTrackEditor::IsolateLinkedAnimTracks(Sequencer, Guids, bIsolate);
}

bool UControlRigSequencerEditorLibrary::BakeToControlRig(UWorld* World, ULevelSequence* LevelSequence, UClass* InClass, UAnimSeqExportOption* ExportOptions, bool bReduceKeys, float Tolerance,
	const FMovieSceneBindingProxy& Binding, bool bResetControls)
{
	if (!InClass)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("BakeToControlRig: The Control Rig class is null"));
		return false;
	}
	return BakeToControlRigFromReference(World, LevelSequence, FControlRigAssetStrongReference(InClass), ExportOptions, bReduceKeys, Tolerance, Binding, bResetControls);
}

bool UControlRigSequencerEditorLibrary::BakeToControlRigFromReference(UWorld* World, ULevelSequence* LevelSequence, const FControlRigAssetStrongReference& InRef, UAnimSeqExportOption* ExportOptions, bool bReduceKeys, float Tolerance,
	const FMovieSceneBindingProxy& Binding, bool bResetControls)
{
	using namespace UE::ControlRigEditor::Scripting;
	static const TCHAR* FunctionName = TEXT("BakeToControlRigFromReference");
	if (!CheckNotNull(World, FunctionName, TEXT("The world is null"))
		|| !CheckNotNull(ExportOptions, FunctionName, TEXT("The export options are null")))
	{
		return false;
	}
	if (!InRef.IsValid())
	{
		RaiseError(FString::Printf(TEXT("%s: The Control Rig reference is not a valid Control Rig class or asset"), FunctionName));
		return false;
	}
	UMovieScene* MovieScene = CheckMovieScene(LevelSequence, true, FunctionName);
	if (!MovieScene)
	{
		return false;
	}
	if (Binding.Sequence != LevelSequence)
	{
		RaiseError(FString::Printf(TEXT("%s: The binding does not belong to level sequence '%s'"), FunctionName, *LevelSequence->GetName()));
		return false;
	}
	//get level sequence if one exists...
	TWeakPtr<ISequencer> WeakSequencer = GetSequencerFromAsset();

	ALevelSequenceActor* OutActor = nullptr;
	FMovieSceneSequencePlaybackSettings Settings;
	FMovieSceneSequenceID Template = MovieSceneSequenceID::Root;
	if (const TSharedPtr<ISequencer> ParentSequencer = WeakSequencer.Pin())
	{
		Template = ParentSequencer->GetFocusedTemplateID();
	}
	FMovieSceneSequenceTransform RootToLocalTransform;
	IMovieScenePlayer* Player = nullptr;
	ULevelSequencePlayer* LevelPlayer = nullptr;
	UMovieScene* MovieSceneForSpawnableRestore = nullptr;
	if (WeakSequencer.IsValid())
	{
		Player = WeakSequencer.Pin().Get();
	}
	else
	{
		Player = LevelPlayer = ULevelSequencePlayer::CreateLevelSequencePlayer(World, LevelSequence, Settings, OutActor);
		MovieSceneForSpawnableRestore = MovieScene;
	}
	// Destroys the player actor after the transaction closes
	ON_SCOPE_EXIT
	{
		if (OutActor)
		{
			World->DestroyActor(OutActor);
		}
	};
	if (Player == nullptr)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("BakeToControlRigFromReference: Failed to set up a player to evaluate the sequence"));
		return false;
	}
	bool bResult = false;
	const FScopedTransaction Transaction(LOCTEXT("BakeToControlRig_Transaction", "Bake To Control Rig"));
	// Stops the player before the transaction closes
	ON_SCOPE_EXIT
	{
		if (LevelPlayer)
		{
			LevelPlayer->Stop();
		}
	};
	{
		FAllSpawnableRestoreState SpawnableRestoreState(Player->GetSharedPlaybackState().ToSharedPtr(), MovieSceneForSpawnableRestore);

		if (LevelPlayer && SpawnableRestoreState.bWasChanged)
		{
			// Evaluate at the beginning of the subscene time to ensure that spawnables are created before export
			FFrameTime StartTime = FFrameRate::TransformTime(UE::MovieScene::DiscreteInclusiveLower(MovieScene->GetPlaybackRange()).Value, MovieScene->GetTickResolution(), MovieScene->GetDisplayRate());
			LevelPlayer->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(StartTime, EUpdatePositionMethod::Play));
		}
		TArrayView<TWeakObjectPtr<>>  Result = Player->FindBoundObjects(Binding.BindingID, static_cast<FMovieSceneSequenceIDRef>(Template));
		
		if (Result.Num() > 0 && Result[0].IsValid())
		{
			UObject* BoundObject = Result[0].Get();
			USkeleton* Skeleton = nullptr;
			USkeletalMeshComponent* SkeletalMeshComp = nullptr;
			AcquireSkeletonAndSkelMeshCompFromObject(BoundObject, &Skeleton, &SkeletalMeshComp);
			if (SkeletalMeshComp && SkeletalMeshComp->GetSkeletalMeshAsset() && SkeletalMeshComp->GetSkeletalMeshAsset()->GetSkeleton())
			{
				UAnimSequence* TempAnimSequence = NewObject<UAnimSequence>(GetTransientPackage(), NAME_None);
				TempAnimSequence->SetSkeleton(Skeleton);
				FAnimExportSequenceParameters AESP;
				AESP.Player = Player;
				AESP.RootToLocalTransform = RootToLocalTransform;
				AESP.MovieSceneSequence = LevelSequence;
				AESP.RootMovieSceneSequence = LevelSequence;
				AESP.bForceUseOfMovieScenePlaybackRange = false;
				bResult = MovieSceneToolHelpers::ExportToAnimSequence(TempAnimSequence, ExportOptions, AESP, SkeletalMeshComp);
				if (bResult == false)
				{
					TempAnimSequence->MarkAsGarbage();
					RaiseError(FString::Printf(TEXT("%s: Exporting the bound skeletal mesh animation failed"), FunctionName));
					return false;
				}

				MovieScene->Modify();

				// Existing tracks are removed only once the new rig is known to be usable.
				const TArray<UMovieSceneTrack*> ExistingTracks = MovieScene->FindTracks(UMovieSceneControlRigParameterTrack::StaticClass(), Binding.BindingID, NAME_None);

				UMovieSceneControlRigParameterTrack* Track = Cast<UMovieSceneControlRigParameterTrack>(MovieScene->AddTrack(UMovieSceneControlRigParameterTrack::StaticClass(), Binding.BindingID));
				if (Track)
				{
					Track->Modify();
					FString ObjectName = InRef.GetName();
					ObjectName.RemoveFromEnd(TEXT("_C"));
					UControlRig* ControlRig = InRef.CreateInstance(Track, FName(*ObjectName), RF_Transactional);
					if (!ControlRig)
					{
						TempAnimSequence->MarkAsGarbage();
						MovieScene->RemoveTrack(*Track);
						RaiseError(FString::Printf(TEXT("%s: Failed to create a Control Rig instance for '%s'"), FunctionName, *ObjectName));
						return false;
					}
					FName OldEventString = FName(FString(TEXT("Inverse")));

					if (InRef.GetBlueprintClass() != UFKControlRig::StaticClass() && !(ControlRig->SupportsEvent(FRigUnit_InverseExecution::EventName) || ControlRig->SupportsEvent(OldEventString)))
					{
						TempAnimSequence->MarkAsGarbage();
						MovieScene->RemoveTrack(*Track);
						RaiseError(FString::Printf(TEXT("%s: Baking requires a backwards solve event, which '%s' does not have"), FunctionName, *ObjectName));
						return false;
					}
					for (UMovieSceneTrack* Existing : ExistingTracks)
					{
						MovieScene->RemoveTrack(*Existing);
					}
					FControlRigEditMode* ControlRigEditMode = nullptr;
					if (WeakSequencer.IsValid())
					{
						ControlRigEditMode = static_cast<FControlRigEditMode*>(GLevelEditorModeTools().GetActiveMode(FControlRigEditMode::ModeName));
						if (!ControlRigEditMode)
						{
							GLevelEditorModeTools().ActivateMode(FControlRigEditMode::ModeName);
							ControlRigEditMode = static_cast<FControlRigEditMode*>(GLevelEditorModeTools().GetActiveMode(FControlRigEditMode::ModeName));

						}
						else
						{
							/* mz todo we don't unbind  will test more
							UControlRig* OldControlRig = ControlRigEditMode->GetControlRig(false);
							if (OldControlRig)
							{
								WeakSequencer.Pin()->ObjectImplicitlyRemoved(OldControlRig);
							}
							*/
						}
					}

					ControlRig->Modify();
					ControlRig->SetObjectBinding(MakeShared<FControlRigObjectBinding>());
					ControlRig->GetObjectBinding()->BindToObject(SkeletalMeshComp);
					ControlRig->GetDataSourceRegistry()->RegisterDataSource(UControlRig::OwnerComponent, ControlRig->GetObjectBinding()->GetBoundObject());
					// Skip Initialize() for the BPI branch — CreateInstance -> InstantiateObject already ran InitializeInstance.
					if (InRef.GetBlueprintClass())
					{
						ControlRig->Initialize();
					}
					ControlRig->RequestInit();
					ControlRig->SetBoneInitialTransformsFromSkeletalMeshComponent(SkeletalMeshComp, true);
					ControlRig->Evaluate_AnyThread();

					bool bSequencerOwnsControlRig = true;
					UMovieSceneSection* NewSection = Track->CreateControlRigSection(0, ControlRig, bSequencerOwnsControlRig);
					UMovieSceneControlRigParameterSection* ParamSection = Cast<UMovieSceneControlRigParameterSection>(NewSection);

					//mz todo need to have multiple rigs with same class
					Track->SetTrackName(FName(*ObjectName));
					Track->SetDisplayName(FText::FromString(ObjectName));

					EMovieSceneKeyInterpolation DefaultInterpolation = EMovieSceneKeyInterpolation::SmartAuto;
					if (WeakSequencer.IsValid())
					{
						WeakSequencer.Pin()->EmptySelection();
						WeakSequencer.Pin()->SelectSection(NewSection);
						WeakSequencer.Pin()->ThrobSectionSelection();
						WeakSequencer.Pin()->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::MovieSceneStructureItemAdded);
						DefaultInterpolation = WeakSequencer.Pin()->GetKeyInterpolation();
					}
					FFrameNumber StartFrame = MovieScene->GetPlaybackRange().GetLowerBoundValue();
					UMovieSceneControlRigParameterSection::FLoadAnimSequenceData Data;
					Data.bKeyReduce = bReduceKeys;
					Data.Tolerance = Tolerance;
					Data.bResetControls = bResetControls;
					Data.StartFrame = FFrameNumber(0);
					FControlRigParameterTrackEditor::LoadAnimSequenceIntoSection(ParamSection, TempAnimSequence, StartFrame, MovieScene, SkeletalMeshComp,
						Data, DefaultInterpolation, WeakSequencer.Pin());

					//Turn Off Any Skeletal Animation Tracks
					UMovieSceneSkeletalAnimationTrack* SkelTrack = Cast<UMovieSceneSkeletalAnimationTrack>(MovieScene->FindTrack(UMovieSceneSkeletalAnimationTrack::StaticClass(), Binding.BindingID, NAME_None));
					if (SkelTrack)
					{
						SkelTrack->Modify();

						MovieSceneHelpers::DisableTrack(SkelTrack);
					}
					//Finish Setup
					if (ControlRigEditMode)
					{
						ControlRigEditMode->AddControlRigObject(ControlRig, WeakSequencer.Pin());
					}

					TempAnimSequence->MarkAsGarbage();
					if (WeakSequencer.IsValid())
					{
						WeakSequencer.Pin()->ObjectImplicitlyAdded(ControlRig);
						WeakSequencer.Pin()->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::MovieSceneStructureItemAdded);
					}
					bResult = true;
				}
				else
				{
					RaiseError(FString::Printf(TEXT("%s: Failed to add a Control Rig track to the binding"), FunctionName));
				}
			}
			else
			{
				RaiseError(FString::Printf(TEXT("%s: The bound object has no skeletal mesh component with a skeleton"), FunctionName));
			}
		}
		else
		{
			RaiseError(FString::Printf(TEXT("%s: The binding has no bound object"), FunctionName));
		}
	}
	return bResult;
}

//deprecreated 5.6
bool UControlRigSequencerEditorLibrary::LoadAnimSequenceIntoControlRigSection(UMovieSceneSection* MovieSceneSection, UAnimSequence* AnimSequence, USkeletalMeshComponent* SkelMeshComp,
	FFrameNumber InStartFrame, EMovieSceneTimeUnit TimeUnit, bool bKeyReduce, float Tolerance, EMovieSceneKeyInterpolation Interpolation, bool bResetControls)
{
	return  UControlRigSequencerEditorLibrary::LoadAnimSequenceIntoControlRigSectionWithRange(MovieSceneSection, AnimSequence, SkelMeshComp, InStartFrame,
		false, FFrameNumber(0), FFrameNumber(0),
		TimeUnit, bKeyReduce, Tolerance, Interpolation, bResetControls, false);
}

bool UControlRigSequencerEditorLibrary::LoadAnimSequenceIntoControlRigSectionWithRange(UMovieSceneSection* MovieSceneSection, UAnimSequence* AnimSequence, USkeletalMeshComponent* SkelMeshComp,
	FFrameNumber InStartFrame, bool bUseCustomAnimRange, FFrameNumber AnimStartRange, FFrameNumber AnimEndRange,
	EMovieSceneTimeUnit TimeUnit,bool bKeyReduce, float Tolerance, EMovieSceneKeyInterpolation Interpolation, bool bResetControls, bool bOntoSelectedControls)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("LoadAnimSequenceIntoControlRigSectionWithRange");
	UMovieSceneControlRigParameterSection* Section = SequencerLibraryScripting::RequireControlRigSection(MovieSceneSection, true, FunctionName);
	if (!Section || !Scripting::CheckAccess(AnimSequence, false, FunctionName, TEXT("The animation sequence is null")))
	{
		return false;
	}
	UMovieScene* MovieScene = MovieSceneSection->GetTypedOuter<UMovieScene>();
	if (MovieScene == nullptr)
	{
		Scripting::RaiseError(FString::Printf(TEXT("%s: The section is not in a movie scene"), FunctionName));
		return false;
	}
	if (!SkelMeshComp)
	{
		// Resolve the skeletal mesh component bound to the binding that owns the section's track.
		TSharedPtr<ISequencer> Sequencer = SequencerLibraryScripting::RequireSequencer(FunctionName);
		if (!Sequencer.IsValid())
		{
			return false;
		}
		if (Section->GetTypedOuter<UMovieSceneSequence>() != Sequencer->GetFocusedMovieSceneSequence())
		{
			Scripting::RaiseError(FString::Printf(TEXT("%s: Finding the skeletal mesh component requires the section's sequence to be focused in Sequencer; focus it or pass SkelMeshComp"), FunctionName));
			return false;
		}
		const UMovieSceneTrack* OwningTrack = Section->GetTypedOuter<UMovieSceneTrack>();
		FGuid BindingID;
		if (!OwningTrack || !MovieScene->FindTrackBinding(*OwningTrack, BindingID))
		{
			Scripting::RaiseError(FString::Printf(TEXT("%s: The section's track is not on a binding, so pass SkelMeshComp explicitly"), FunctionName));
			return false;
		}
		for (const TWeakObjectPtr<>& BoundObject : Sequencer->FindBoundObjects(BindingID, Sequencer->GetFocusedTemplateID()))
		{
			USkeleton* Skeleton = nullptr;
			AcquireSkeletonAndSkelMeshCompFromObject(BoundObject.Get(), &Skeleton, &SkelMeshComp);
			if (SkelMeshComp)
			{
				break;
			}
		}
		if (!SkelMeshComp)
		{
			Scripting::RaiseError(FString::Printf(TEXT("%s: The section's binding has no skeletal mesh component in the open Sequencer"), FunctionName));
			return false;
		}
	}
	if (bUseCustomAnimRange && AnimEndRange < AnimStartRange)
	{
		Scripting::RaiseError(FString::Printf(TEXT("%s: AnimEndRange must not be before AnimStartRange"), FunctionName));
		return false;
	}
	{
		if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
		{
			InStartFrame = FFrameRate::TransformTime(FFrameTime(InStartFrame, 0), MovieScene->GetDisplayRate(),MovieScene->GetTickResolution()).RoundToFrame();
		}
		FFrameNumber StartFrame  = MovieScene->GetPlaybackRange().GetLowerBoundValue();
		UMovieSceneControlRigParameterSection::FLoadAnimSequenceData Data;
		Data.bKeyReduce = bKeyReduce;
		Data.Tolerance = Tolerance;
		Data.bResetControls = bResetControls;
		Data.StartFrame = InStartFrame;
		Data.bOntoSelectedControls = bOntoSelectedControls;
		if (bUseCustomAnimRange)
		{
			TRange<FFrameNumber> Range{ 0 };
			Range.SetLowerBoundValue(AnimStartRange);
			Range.SetUpperBoundValue(AnimEndRange);
			Data.AnimFrameRange = Range;
		}
		if (!FControlRigParameterTrackEditor::LoadAnimSequenceIntoSection(Section, AnimSequence, StartFrame, MovieScene, SkelMeshComp, Data, Interpolation))
		{
			Scripting::RaiseError(FString::Printf(TEXT("%s: Loading the animation sequence into the section failed"), FunctionName));
			return false;
		}
		return true;
	}
}

/** Resolves the sequence for the batch control functions; raises and returns false when the inputs cannot be evaluated. */
static bool ResolveBatchControlInputs(ULevelSequence*& InOutLevelSequence, TSharedPtr<ISequencer>& InOutSequencer, UControlRig* ControlRig,
	const TArray<FName>& ControlNames, int32 NumFrames, const TCHAR* FunctionName)
{
	using namespace UE::ControlRigEditor::Scripting;
	if (!InOutLevelSequence)
	{
		if (InOutSequencer.IsValid())
		{
			InOutLevelSequence = Cast<ULevelSequence>(InOutSequencer->GetFocusedMovieSceneSequence());
		}
		if (!InOutLevelSequence)
		{
			RaiseError(FString::Printf(TEXT("%s: No level sequence was given and none is open in Sequencer"), FunctionName));
			return false;
		}
	}
	else if (InOutSequencer.IsValid() && InOutLevelSequence != InOutSequencer->GetFocusedMovieSceneSequence())
	{
		InOutSequencer.Reset();
	}
	if (!CheckMovieScene(InOutLevelSequence, false, FunctionName) || !CheckNotNull(ControlRig, FunctionName, TEXT("The Control Rig is null")))
	{
		return false;
	}
	if (!ControlRig->GetWorld() || !ControlRig->GetHierarchy())
	{
		RaiseError(FString::Printf(TEXT("%s: Control Rig '%s' is not bound to a world"), FunctionName, *ControlRig->GetName()));
		return false;
	}
	if (NumFrames <= 0)
	{
		RaiseError(FString::Printf(TEXT("%s: Frames is empty"), FunctionName));
		return false;
	}
	TArray<FString> MissingNames;
	for (const FName& ControlName : ControlNames)
	{
		if (!ControlRig->FindControl(ControlName))
		{
			MissingNames.Add(ControlName.ToString());
		}
	}
	if (MissingNames.Num() > 0)
	{
		RaiseError(FString::Printf(TEXT("%s: Controls do not exist on Control Rig '%s': %s"), FunctionName, *ControlRig->GetName(), *FString::Join(MissingNames, TEXT(", "))));
		return false;
	}
	return true;
}

static bool SetUpArrayOfControlRigValues(UControlRig* ControlRig, const TArray<FName>& ControlNames, int32 NumFrames, TArray<FArrayOfRigControlValues>& OutValues)
{
	if (ControlRig && NumFrames > 0)
	{
		for (const FName& ControlName : ControlNames)
		{
			if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
			{
				FArrayOfRigControlValues ControlValues;
				ControlValues.ControlName = ControlName;
				ControlValues.CachedElement = Element;
				ControlValues.Values.SetNum(NumFrames);
				OutValues.Add(ControlValues);
			}
		}
		return true;
	}
	return false;
}

static void StoreControlRigValues(UControlRig* ControlRig, int32 CurrentFrame, TArray<FArrayOfRigControlValues>& Values)
{
	if (ControlRig)
	{
		for (FArrayOfRigControlValues& Value : Values)
		{
			if (Value.CachedElement && CurrentFrame >= 0 && CurrentFrame < Value.Values.Num())
			{
				FRigControlValue RigValue = ControlRig->GetControlValue(Value.CachedElement, ERigControlValueType::Current);
				Value.Values[CurrentFrame] = RigValue;
			}
		}
	}
}

static bool LocalGetControlRigControlArrayOfValues(IMovieScenePlayer* Player, UMovieSceneSequence* MovieSceneSequence, FMovieSceneSequenceIDRef Template, FMovieSceneSequenceTransform& RootToLocalTransform,
	UControlRig* ControlRig, const TArray<FName>& ControlNames, EMovieSceneTimeUnit TimeUnit,
	const TArray<FFrameNumber>& InFrames, TArray<FArrayOfRigControlValues>& OutValues)

{
	if (Player == nullptr || MovieSceneSequence == nullptr || ControlRig == nullptr)
	{
		return false;
	}
	
	if (UMovieScene* MovieScene = MovieSceneSequence->GetMovieScene())
	{

		FFrameRate TickResolution = MovieScene->GetTickResolution();
		for (int32 Index = 0; Index < InFrames.Num(); ++Index)
		{
			const FFrameNumber& FrameNumber = InFrames[Index];
			FFrameTime GlobalTime(FrameNumber);
			if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
			{
				GlobalTime = FFrameRate::TransformTime(GlobalTime, MovieScene->GetDisplayRate(), MovieScene->GetTickResolution());
			}
			GlobalTime = RootToLocalTransform.Inverse().TryTransformTime(GlobalTime).Get(GlobalTime);
			FMovieSceneContext Context = FMovieSceneContext(FMovieSceneEvaluationRange(GlobalTime, TickResolution), Player->GetPlaybackStatus()).SetHasJumped(true);

			Player->GetEvaluationTemplate().EvaluateSynchronousBlocking(Context);
			ControlRig->Evaluate_AnyThread();
			StoreControlRigValues(ControlRig, Index, OutValues);
		}
	}
	else
	{
		return false;
	}
	return true;
}
TArray<FArrayOfRigControlValues> UControlRigSequencerEditorLibrary::GetControlValues(ULevelSequence* LevelSequence, UControlRig* ControlRig, const TArray<FName>& ControlNames,
	const TArray<FFrameNumber>& Frames, EMovieSceneTimeUnit TimeUnit)
{
	TArray<FArrayOfRigControlValues> ControlValues;

	TSharedPtr<ISequencer> Sequencer = ULevelSequenceEditorBlueprintLibrary::GetCurrentLevelSequence() ? GetSequencerFromAsset() : nullptr;
	if (!ResolveBatchControlInputs(LevelSequence, Sequencer, ControlRig, ControlNames, Frames.Num(), TEXT("GetControlValues")))
	{
		return ControlValues;
	}

	UWorld* World = ControlRig->GetWorld();

	UMovieScene* MovieScene = LevelSequence->GetMovieScene();

	ALevelSequenceActor* OutActor = nullptr;
	FMovieSceneSequencePlaybackSettings Settings;
	FMovieSceneSequenceID Template = MovieSceneSequenceID::Root;
	if (Sequencer.IsValid())
	{
		Template = Sequencer->GetFocusedTemplateID();
	}
	FMovieSceneSequenceTransform RootToLocalTransform;
	IMovieScenePlayer* Player = nullptr;
	ULevelSequencePlayer* LevelPlayer = nullptr;
	UMovieScene* MovieSceneForSpawnableRestore = nullptr;
	if (Sequencer.IsValid())
	{
		Player = Sequencer.Get();
		Template = Sequencer->GetFocusedTemplateID();
		RootToLocalTransform = Sequencer->GetFocusedMovieSceneSequenceTransformUnwarped();
	}
	else
	{
		Player = LevelPlayer = ULevelSequencePlayer::CreateLevelSequencePlayer(World, LevelSequence, Settings, OutActor);
	}
	if (Player == nullptr)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("GetControlValues: Failed to set up a player to evaluate the sequence"));
		return ControlValues;
	}

	if (SetUpArrayOfControlRigValues(ControlRig, ControlNames,Frames.Num(), ControlValues) == false)
	{
		return ControlValues;
	}

	bool bJustGetCurrent = false; // if we are at current sequencer time and just getting one frame don't evaluate
	if (Frames.Num() == 1 && Sequencer.IsValid())
	{
		FFrameTime GlobalTime(Frames[0]);
		if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
		{
			GlobalTime = FFrameRate::TransformTime(GlobalTime, MovieScene->GetDisplayRate(), MovieScene->GetTickResolution());
		}
		GlobalTime = RootToLocalTransform.Inverse().TryTransformTime(GlobalTime).Get(GlobalTime);
		if (Sequencer->GetLocalTime().Time == GlobalTime.GetFrame())
		{
			bJustGetCurrent = true;
		}
	}
	if (bJustGetCurrent)
	{
		constexpr int32 StartIndex = 0;
		StoreControlRigValues(ControlRig, StartIndex, ControlValues);
	}
	else
	{
		LocalGetControlRigControlArrayOfValues(Player, LevelSequence, Template, RootToLocalTransform,
			ControlRig, ControlNames, TimeUnit, Frames, ControlValues);
	}

	if (LevelPlayer)
	{
		LevelPlayer->Stop();
	}
	if (OutActor)
	{
		World->DestroyActor(OutActor);
	}
	if (Sequencer.IsValid())
	{
		Sequencer->ForceEvaluate();
	}
	return ControlValues;
}


static bool SetUpArrayOfControlRigTransforms(UControlRig* ControlRig, const TArray<FName>& ControlNames, int32 NumFrames, TArray<FArrayOfRigControlTransforms>& OutValues)
{
	if (ControlRig && NumFrames > 0)
	{
		for (const FName& ControlName : ControlNames)
		{
			if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
			{
				FArrayOfRigControlTransforms ControlValues;
				ControlValues.ControlName = ControlName;
				ControlValues.CachedElement = Element;
				ControlValues.Transforms.SetNum(NumFrames);
				OutValues.Add(ControlValues);
			}
		}
		return true;
	}
	return false;
}

static void StoreControlRigTransforms(UControlRig* ControlRig, int32 CurrentFrame, EControlRigTransformSpace Space, TArray<FArrayOfRigControlTransforms>& Values)
{
	constexpr bool bInitial = false;
	if (ControlRig && ControlRig->GetHierarchy())
	{
		for (FArrayOfRigControlTransforms& Value : Values)
		{
			if (Value.CachedElement && CurrentFrame >= 0 && CurrentFrame < Value.Transforms.Num())
			{
				if (Space == EControlRigTransformSpace::Local)
				{
					if (ControlRig->IsAdditive())
					{
						const FControlSettingsTopology& CachedElementSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(Value.CachedElement);
						FTransform Transform = ControlRig->GetControlValue(Value.CachedElement, ERigControlValueType::Current).GetAsTransform(CachedElementSettings.ControlType, CachedElementSettings.PrimaryAxis);
						Value.Transforms[CurrentFrame] = Transform;
					}
					else
					{
						FTransform Transform  = ControlRig->GetHierarchy()->GetLocalTransformByIndex(Value.CachedElement->GetIndex(), bInitial);
						Value.Transforms[CurrentFrame] = Transform;
					}
				} 
				else //global
				{
					FTransform Transform = ControlRig->GetHierarchy()->GetGlobalTransformByIndex(Value.CachedElement->GetIndex(), bInitial);
					Value.Transforms[CurrentFrame] = Transform;

				}
			}
		}
	}
}

static bool LocalGetControlRigControlTransformOfValues(IMovieScenePlayer* Player, UMovieSceneSequence* MovieSceneSequence, FMovieSceneSequenceIDRef Template, FMovieSceneSequenceTransform& RootToLocalTransform,
	UControlRig* ControlRig, const TArray<FName>& ControlNames, EControlRigTransformSpace Space, EMovieSceneTimeUnit TimeUnit,
	const TArray<FFrameNumber>& InFrames, TArray<FArrayOfRigControlTransforms>& OutValues)

{
	if (Player == nullptr || MovieSceneSequence == nullptr || ControlRig == nullptr)
	{
		return false;
	}
	FAllSpawnableRestoreState SpawnableRestoreState(Player->GetSharedPlaybackState().ToSharedPtr());
	UWorld* World = ControlRig->GetWorld();

	if (UMovieScene* MovieScene = MovieSceneSequence->GetMovieScene())
	{

		FFrameRate TickResolution = MovieScene->GetTickResolution();
		for (int32 Index = 0; Index < InFrames.Num(); ++Index)
		{
			const FFrameNumber& FrameNumber = InFrames[Index];
			FFrameTime GlobalTime(FrameNumber);
			if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
			{
				GlobalTime = FFrameRate::TransformTime(GlobalTime, MovieScene->GetDisplayRate(), MovieScene->GetTickResolution());
			}
			GlobalTime = RootToLocalTransform.Inverse().TryTransformTime(GlobalTime).Get(GlobalTime);
			FMovieSceneContext Context = FMovieSceneContext(FMovieSceneEvaluationRange(GlobalTime, TickResolution), Player->GetPlaybackStatus()).SetHasJumped(true);

			Player->GetEvaluationTemplate().EvaluateSynchronousBlocking(Context);
			const FConstraintsManagerController& Controller = FConstraintsManagerController::Get(World);
			Controller.EvaluateAllConstraints();
			ControlRig->Evaluate_AnyThread();
			StoreControlRigTransforms(ControlRig, Index, Space, OutValues);
		}
	}
	else
	{
		return false;
	}
	return true;
}

TArray<FArrayOfRigControlTransforms> UControlRigSequencerEditorLibrary::BatchGetControlTransforms(ULevelSequence* LevelSequence, UControlRig* ControlRig, const TArray<FName>& ControlNames, const TArray<FFrameNumber>& Frames,
	EControlRigTransformSpace Space, EMovieSceneTimeUnit TimeUnit)
{
	TArray<FArrayOfRigControlTransforms> ControlValues;

	TSharedPtr<ISequencer> Sequencer = ULevelSequenceEditorBlueprintLibrary::GetCurrentLevelSequence() ? GetSequencerFromAsset() : nullptr;
	if (!ResolveBatchControlInputs(LevelSequence, Sequencer, ControlRig, ControlNames, Frames.Num(), TEXT("BatchGetControlTransforms")))
	{
		return ControlValues;
	}

	UWorld* World = ControlRig->GetWorld();

	UMovieScene* MovieScene = LevelSequence->GetMovieScene();

	ALevelSequenceActor* OutActor = nullptr;
	FMovieSceneSequencePlaybackSettings Settings;
	FMovieSceneSequenceID Template = MovieSceneSequenceID::Root;
	if (Sequencer.IsValid())
	{
		Template = Sequencer->GetFocusedTemplateID();
	}
	FMovieSceneSequenceTransform RootToLocalTransform;
	IMovieScenePlayer* Player = nullptr;
	ULevelSequencePlayer* LevelPlayer = nullptr;
	UMovieScene* MovieSceneForSpawnableRestore = nullptr;
	if (Sequencer.IsValid())
	{
		Player = Sequencer.Get();
		Template = Sequencer->GetFocusedTemplateID();
		RootToLocalTransform = Sequencer->GetFocusedMovieSceneSequenceTransformUnwarped();
	}
	else
	{
		Player = LevelPlayer = ULevelSequencePlayer::CreateLevelSequencePlayer(World, LevelSequence, Settings, OutActor);
	}
	if (Player == nullptr)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("BatchGetControlTransforms: Failed to set up a player to evaluate the sequence"));
		return ControlValues;
	}

	if (SetUpArrayOfControlRigTransforms(ControlRig, ControlNames, Frames.Num(), ControlValues) == false)
	{
		return ControlValues;
	}

	bool bJustGetCurrent = false; // if we are at current sequencer time and just getting one frame don't evaluate
	if (Frames.Num() == 1 && Sequencer.IsValid())
	{
		FFrameTime GlobalTime(Frames[0]);
		if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
		{
			GlobalTime = FFrameRate::TransformTime(GlobalTime, MovieScene->GetDisplayRate(), MovieScene->GetTickResolution());
		}
		GlobalTime = RootToLocalTransform.Inverse().TryTransformTime(GlobalTime).Get(GlobalTime);
		if (Sequencer->GetLocalTime().Time == GlobalTime.GetFrame())
		{
			bJustGetCurrent = true;
		}
	}
	if (bJustGetCurrent)
	{
		constexpr int32 StartIndex = 0;
		StoreControlRigTransforms(ControlRig, StartIndex, Space, ControlValues);
	}
	else
	{
		LocalGetControlRigControlTransformOfValues(Player, LevelSequence, Template, RootToLocalTransform,
			ControlRig, ControlNames, Space, TimeUnit, Frames, ControlValues);
	}

	if (LevelPlayer)
	{
		LevelPlayer->Stop();
	}
	if (OutActor)
	{
		World->DestroyActor(OutActor);
	}
	if (Sequencer.IsValid())
	{
		Sequencer->ForceEvaluate();
	}
	return ControlValues;
}

bool UControlRigSequencerEditorLibrary::BatchSetControlTransforms(ULevelSequence* LevelSequence, UControlRig* ControlRig, const TArray<FArrayOfRigControlTransforms>& InControls, const TArray<FFrameNumber>& Frames,
	EControlRigTransformSpace Space, UMovieSceneControlRigParameterSection* OptionalSectionToSet, EMovieSceneTimeUnit TimeUnit)
{
	using namespace UE::ControlRigEditor::Scripting;
	static const TCHAR* FunctionName = TEXT("BatchSetControlTransforms");
	TSharedPtr<ISequencer> Sequencer = ULevelSequenceEditorBlueprintLibrary::GetCurrentLevelSequence() ? GetSequencerFromAsset() : nullptr;
	TArray<FName> ControlNames;
	for (const FArrayOfRigControlTransforms& ArrayOfCRTransforms : InControls)
	{
		if (ArrayOfCRTransforms.Transforms.Num() != Frames.Num())
		{
			RaiseError(FString::Printf(TEXT("%s: Control '%s' has %d transforms but %d frames were given"), FunctionName,
				*ArrayOfCRTransforms.ControlName.ToString(), ArrayOfCRTransforms.Transforms.Num(), Frames.Num()));
			return false;
		}
		ControlNames.Add(ArrayOfCRTransforms.ControlName);
	}
	if (!ResolveBatchControlInputs(LevelSequence, Sequencer, ControlRig, ControlNames, Frames.Num(), FunctionName))
	{
		return false;
	}
	if (!Sequencer.IsValid())
	{
		RaiseError(FString::Printf(TEXT("%s: Keying requires level sequence '%s' to be open and focused in Sequencer"), FunctionName, *LevelSequence->GetName()));
		return false;
	}
	if (!CheckMovieScene(LevelSequence, true, FunctionName))
	{
		return false;
	}

	UWorld* World = ControlRig->GetWorld();

	ALevelSequenceActor* OutActor = nullptr;
	FMovieSceneSequencePlaybackSettings Settings;
	FMovieSceneSequenceID Template = MovieSceneSequenceID::Root;
	if (Sequencer.IsValid())
	{
		Template = Sequencer->GetFocusedTemplateID();
	}
	FMovieSceneSequenceTransform RootToLocalTransform;
	IMovieScenePlayer* Player = nullptr;
	ULevelSequencePlayer* LevelPlayer = nullptr;
	UMovieScene* MovieSceneForSpawnableRestore = nullptr;
	if (Sequencer.IsValid())
	{
		Player = Sequencer.Get();
		Template = Sequencer->GetFocusedTemplateID();
		RootToLocalTransform = Sequencer->GetFocusedMovieSceneSequenceTransformUnwarped();
	}
	else
	{
		Player = LevelPlayer = ULevelSequencePlayer::CreateLevelSequencePlayer(World, LevelSequence, Settings, OutActor);
	}
	if (Player == nullptr)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("BatchSetControlTransforms: Failed to set up a player to evaluate the sequence"));
		return false;
	}

	//remove controls that don't have transforms set up or have wrong name/type
	TArray<FArrayOfRigControlTransforms> Controls = InControls;
	for (int32 ControlIndex = Controls.Num() - 1; ControlIndex >= 0; --ControlIndex)
	{
		FArrayOfRigControlTransforms& ArrayOfCRTransforms = Controls[ControlIndex];
		if (ArrayOfCRTransforms.Transforms.Num() != Frames.Num())
		{
			Controls.RemoveAt(ControlIndex);
			continue;
		}
		ArrayOfCRTransforms.CachedElement = ControlRig->FindControl(ArrayOfCRTransforms.ControlName);
		if(ArrayOfCRTransforms.CachedElement == nullptr)
		{
			Controls.RemoveAt(ControlIndex);
			continue;
		}
	}
	UMovieSceneControlRigParameterTrack* Track = OptionalSectionToSet ? OptionalSectionToSet->GetTypedOuter<UMovieSceneControlRigParameterTrack>()
		: nullptr;
	TMap<FName, TWeakObjectPtr<UMovieSceneSection>> Empty;
	//if Track,Section null is fine, will just do nothing, otherwise if set it will make sure we set the keys on that section
	FControlRigParameterTrackSectionToKeyRestore Restore(Track, OptionalSectionToSet, Empty);
	FScopedLegacyEvaluationTrack RetoreEval(Track);
	FRigControlModifiedContext CRContext;
	CRContext.SetKey = EControlRigSetKey::Always;
	constexpr ERigTransformType::Type TransformType = ERigTransformType::CurrentGlobal;
	FScopedTransaction AddControlRigTrackTransaction(LOCTEXT("BatchSetControlRigTransforms", "Batch Set Control Rig Transforms"));
	FScopedSlowTask Progress(Frames.Num(), LOCTEXT("BatchSetControlTransforms_SlowTask", "Batch Set Control Rig Transforms..."));
	Progress.MakeDialog(true);


	UMovieScene* MovieScene = LevelSequence->GetMovieScene();
	FFrameRate TickResolution = MovieScene->GetTickResolution();
	for (int32 Index = 0; Index < Frames.Num(); ++Index)
	{
		Progress.EnterProgressFrame(1);
		const FFrameNumber& FrameNumber = Frames[Index];
		FFrameTime GlobalTime(FrameNumber);
		if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
		{
			GlobalTime = FFrameRate::TransformTime(GlobalTime, MovieScene->GetDisplayRate(), MovieScene->GetTickResolution());
		}
		GlobalTime = RootToLocalTransform.Inverse().TryTransformTime(GlobalTime).Get(GlobalTime);
		FMovieSceneContext Context = FMovieSceneContext(FMovieSceneEvaluationRange(GlobalTime, TickResolution), Player->GetPlaybackStatus()).SetHasJumped(true);

		Player->GetEvaluationTemplate().EvaluateSynchronousBlocking(Context);
		const FConstraintsManagerController& Controller = FConstraintsManagerController::Get(World);
		Controller.EvaluateAllConstraints();
		ControlRig->Evaluate_AnyThread();
		CRContext.LocalTime = TickResolution.AsSeconds(GlobalTime);
		constexpr bool bFixEulerFlips = true;
		constexpr bool bNotify = true;
		constexpr bool bSetupUndo = false;
		for (FArrayOfRigControlTransforms& ArrayOfCRTransforms : Controls)
		{
			FTransform Transform = ArrayOfCRTransforms.Transforms[Index];
			
			if (ArrayOfCRTransforms.CachedElement)
			{
				const FControlSettingsTopology& CachedElementSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(ArrayOfCRTransforms.CachedElement);
				if (Space == EControlRigTransformSpace::Global)
				{
					//todo create function that uses index or element directly

					FRigControlValue Value = ControlRig->GetControlValueFromGlobalTransform(ArrayOfCRTransforms.ControlName, Transform, TransformType);
					Transform = Value.GetAsTransform(CachedElementSettings.ControlType, CachedElementSettings.PrimaryAxis);
					FEulerTransform EulerTransform(Transform);
					UE::AIE::FSetTransformHelpers::SetControlTransform(EulerTransform, ControlRig, ArrayOfCRTransforms.CachedElement, CRContext);
				}
				else
				{
					FRigControlValue Value;
					Value.SetFromTransform(Transform, CachedElementSettings.ControlType, CachedElementSettings.PrimaryAxis);

					ControlRig->SetControlValue(ArrayOfCRTransforms.ControlName, Value, bNotify, CRContext, bSetupUndo, false /*bPrintPython not defined!*/, bFixEulerFlips);
				}
			}
		}
	}

	if (LevelPlayer)
	{
		LevelPlayer->Stop();
	}
	if (OutActor)
	{
		World->DestroyActor(OutActor);
	}
	if (Sequencer.IsValid())
	{
		Sequencer->ForceEvaluate();
	}

	return true;
}

static bool LocalGetControlRigControlValues(IMovieScenePlayer* Player, UMovieSceneSequence* MovieSceneSequence, FMovieSceneSequenceIDRef Template, FMovieSceneSequenceTransform& RootToLocalTransform,
	UControlRig* ControlRig, const FName& ControlName, EMovieSceneTimeUnit TimeUnit,
	const TArray<FFrameNumber>& InFrames, TArray<FRigControlValue>& OutValues)
{
	if (Player == nullptr || MovieSceneSequence == nullptr || ControlRig == nullptr)
	{
		return false;
	}
	if (ControlRig->FindControl(ControlName) == nullptr)
	{
		UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("LocalGetControlRigControlValues: Can not find Control %s"), *(ControlName.ToString())));
		return false;
	}
	if (UMovieScene* MovieScene = MovieSceneSequence->GetMovieScene())
	{

		FFrameRate TickResolution = MovieScene->GetTickResolution();
		OutValues.SetNum(InFrames.Num());
		for (int32 Index = 0; Index < InFrames.Num(); ++Index)
		{
			const FFrameNumber& FrameNumber = InFrames[Index];
			FFrameTime GlobalTime(FrameNumber);
			if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
			{
				GlobalTime = FFrameRate::TransformTime(GlobalTime, MovieScene->GetDisplayRate(), MovieScene->GetTickResolution());
			}
			GlobalTime = RootToLocalTransform.Inverse().TryTransformTime(GlobalTime).Get(GlobalTime);
			FMovieSceneContext Context = FMovieSceneContext(FMovieSceneEvaluationRange(GlobalTime, TickResolution), Player->GetPlaybackStatus()).SetHasJumped(true);

			Player->GetEvaluationTemplate().EvaluateSynchronousBlocking(Context);
			ControlRig->Evaluate_AnyThread();
			OutValues[Index] = ControlRig->GetControlValue(ControlName);
		}
	}
	return true;
}

static bool GetControlRigValues(ISequencer* Sequencer, UControlRig* ControlRig, const FName& ControlName, EMovieSceneTimeUnit TimeUnit,
	const TArray<FFrameNumber>& Frames,  TArray<FRigControlValue>& OutValues)
{
	if (Sequencer->GetFocusedMovieSceneSequence())
	{
		FMovieSceneSequenceIDRef Template = Sequencer->GetFocusedTemplateID();
		FMovieSceneSequenceTransform RootToLocalTransform = Sequencer->GetFocusedMovieSceneSequenceTransformUnwarped();
		bool bGood = LocalGetControlRigControlValues(Sequencer, Sequencer->GetFocusedMovieSceneSequence(), Template, RootToLocalTransform,
			ControlRig, ControlName,TimeUnit, Frames, OutValues);
		Sequencer->RequestEvaluate();
		return bGood;
	}
	return false;
}

static bool GetControlRigValue(ISequencer* Sequencer, UControlRig* ControlRig, const FName& ControlName, EMovieSceneTimeUnit TimeUnit,
	const FFrameNumber Frame, FRigControlValue& OutValue)
{
	if (Sequencer->GetFocusedMovieSceneSequence())
	{
		TArray<FFrameNumber> Frames;
		Frames.Add(Frame);
		TArray<FRigControlValue> OutValues;
		FMovieSceneSequenceIDRef Template = Sequencer->GetFocusedTemplateID();
		FMovieSceneSequenceTransform RootToLocalTransform = Sequencer->GetFocusedMovieSceneSequenceTransformUnwarped();
		bool bVal = LocalGetControlRigControlValues(Sequencer, Sequencer->GetFocusedMovieSceneSequence(), Template, RootToLocalTransform,
			ControlRig, ControlName,TimeUnit, Frames, OutValues);
		Sequencer->RequestEvaluate();
		if (bVal)
		{
			OutValue = OutValues[0];
		}
		return bVal;
	}
	return false;
}

static bool GetControlRigValues(UWorld* World, ULevelSequence* LevelSequence, UControlRig* ControlRig, const FName& ControlName, EMovieSceneTimeUnit TimeUnit,
	const TArray<FFrameNumber>& Frames, TArray<FRigControlValue>& OutValues)
{
	if (LevelSequence)
	{
		ALevelSequenceActor* OutActor = nullptr;
		FMovieSceneSequencePlaybackSettings Settings;
		FMovieSceneSequenceIDRef Template = MovieSceneSequenceID::Root;
		FMovieSceneSequenceTransform RootToLocalTransform;
		ULevelSequencePlayer* Player = ULevelSequencePlayer::CreateLevelSequencePlayer(World, LevelSequence, Settings, OutActor);
		return LocalGetControlRigControlValues(Player, LevelSequence, Template, RootToLocalTransform,
			ControlRig, ControlName,TimeUnit, Frames, OutValues);

	}
	return false;
}

float UControlRigSequencerEditorLibrary::GetLocalControlRigFloat(ULevelSequence* LevelSequence,UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, EMovieSceneTimeUnit TimeUnit)
{
	float Value = 0.0f;
	TWeakPtr<ISequencer> WeakSequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("GetLocalControlRigFloat"));

	if (WeakSequencer.IsValid() && UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, TEXT("GetLocalControlRigFloat")))
	{
		if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
		{
			const FControlSettingsTopology& ElementSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(Element);
			if (ElementSettings.ControlType != ERigControlType::Float && ElementSettings.ControlType != ERigControlType::ScaleFloat)
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("GetLocalControlRigFloat: Control '%s' has the wrong type for this function"), *ControlName.ToString()));
				return Value;
			}
		}
		FRigControlValue RigValue;
		if (GetControlRigValue(WeakSequencer.Pin().Get(), ControlRig, ControlName, TimeUnit, Frame, RigValue))
		{
			Value = RigValue.Get<float>();
		}
	}
	return Value;
}

TArray<float> UControlRigSequencerEditorLibrary::GetLocalControlRigFloats(ULevelSequence* LevelSequence,UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, EMovieSceneTimeUnit TimeUnit)
{
	TArray<float> Values;
	TWeakPtr<ISequencer> WeakSequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("GetLocalControlRigFloats"));

	if (WeakSequencer.IsValid() && UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, TEXT("GetLocalControlRigFloats")))
	{
		if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
		{
			const FControlSettingsTopology& ElementSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(Element);
			if (ElementSettings.ControlType != ERigControlType::Float && ElementSettings.ControlType != ERigControlType::ScaleFloat)
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("GetLocalControlRigFloats: Control '%s' has the wrong type for this function"), *ControlName.ToString()));
				return Values;
			}
		}

		TArray<FRigControlValue> RigValues;
		if (GetControlRigValues(WeakSequencer.Pin().Get(), ControlRig, ControlName,TimeUnit, Frames, RigValues))
		{
			Values.Reserve(RigValues.Num());
			for (const FRigControlValue& RigValue : RigValues)
			{
				float Value = RigValue.Get<float>();
				Values.Add(Value);
			}
		}
	}
	return Values;
}

namespace UE::Private
{
	FRigControlModifiedContext GetContext(FFrameNumber InFrame, const UMovieScene* InMovieScene, const EMovieSceneTimeUnit InTimeUnit, const bool bInSetKey)
	{
		const FFrameRate TickResolution = InMovieScene->GetTickResolution();
		if (InTimeUnit == EMovieSceneTimeUnit::DisplayRate)
		{
			InFrame = FFrameRate::TransformTime(FFrameTime(InFrame, 0), InMovieScene->GetDisplayRate(), TickResolution).RoundToFrame();
		}
		
		FRigControlModifiedContext Context;
		Context.SetKey = bInSetKey ? EControlRigSetKey::Always : EControlRigSetKey::DoNotCare;
		Context.LocalTime = TickResolution.AsSeconds(FFrameTime(InFrame));

		return MoveTemp(Context);
	}
	
	struct FRigSetterContext
	{
	public:
		FRigSetterContext(UControlRig* InControlRig, const FName InControlName, const TCHAR* InFunctionName)
			: ControlRig(InControlRig)
			, ControlName(InControlName)
			, FunctionName(InFunctionName)
		{}

		FRigControlElement* GetControl(const TFunctionRef<bool(const ERigControlType ControlType)>& InTypeFilter) const
		{
			FRigControlElement* Control = UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, FunctionName);
			if (!Control)
			{
				return nullptr;
			}

			const FControlSettingsTopology& ControlSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(Control);
			if (!InTypeFilter(ControlSettings.ControlType))
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("%s: Control '%s' has the wrong type for this function"), FunctionName, *ControlName.ToString()));
				return nullptr;
			}

			return Control;
		}

		FRigControlElement* GetControl(const ERigControlType InControlType) const
		{
			return GetControl([InControlType](const ERigControlType ControlType)
			{
				return ControlType == InControlType;
			});
		}
		
	private:
		UControlRig* ControlRig = nullptr;
		FName ControlName = NAME_None;
		const TCHAR* FunctionName = nullptr;
	};

	static bool bIsInteracting = false;
}

void UControlRigSequencerEditorLibrary::SetInteraction(bool bIsInteracting)
{
	UE::Private::bIsInteracting = bIsInteracting;
}

void UControlRigSequencerEditorLibrary::SetLocalControlRigFloat(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName,
	FFrameNumber Frame, float Value, EMovieSceneTimeUnit TimeUnit, bool bSetKey)
{
	const UMovieScene* MovieScene = UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("SetLocalControlRigFloat"));
	if (MovieScene == nullptr || !UE::ControlRigEditor::Scripting::CheckNotNull(ControlRig, TEXT("SetLocalControlRigFloat"), TEXT("The Control Rig is null")) || !(!bSetKey || UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("SetLocalControlRigFloat")).IsValid()))
	{
		return;
	}

	const UE::Private::FRigSetterContext Setter(ControlRig, ControlName, TEXT("SetLocalControlRigFloat"));
	const FRigControlElement* Control = Setter.GetControl([](const ERigControlType ControlType)
	{
		return ControlType == ERigControlType::Float || ControlType == ERigControlType::ScaleFloat;
	});

	if (!Control)
	{
		return;
	}
	
	const FRigControlModifiedContext Context = UE::Private::GetContext(Frame, MovieScene, TimeUnit, bSetKey);
	if (UE::Private::bIsInteracting)
	{
		FControlRigInteractionScope InteractionScope(ControlRig, Control->GetKey());
		ControlRig->SetControlValue<float>(ControlName, Value, true, Context);
		ControlRig->Evaluate_AnyThread();
	}
	else
	{
		ControlRig->SetControlValue<float>(ControlName, Value, true, Context);
	}
}

void UControlRigSequencerEditorLibrary::SetLocalControlRigFloats(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, const TArray<float> Values,
	EMovieSceneTimeUnit TimeUnit)
{
	const UMovieScene* MovieScene = UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("SetLocalControlRigFloats"));
	if (MovieScene == nullptr || !UE::ControlRigEditor::Scripting::CheckNotNull(ControlRig, TEXT("SetLocalControlRigFloats"), TEXT("The Control Rig is null")) || !UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("SetLocalControlRigFloats")).IsValid())
	{
		return;
	}
	if (Frames.Num() != Values.Num())
	{
		UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("SetLocalControlRigFloats: %d frames and %d values were given; the counts must match"), Frames.Num(), Values.Num()));
		return;
	}

	const UE::Private::FRigSetterContext Setter(ControlRig, ControlName, TEXT("SetLocalControlRigFloats"));
	const FRigControlElement* Control = Setter.GetControl([](const ERigControlType ControlType)
	{
		return ControlType == ERigControlType::Float || ControlType == ERigControlType::ScaleFloat;
	});

	if (!Control)
	{
		return;
	}

	const FFrameRate TickResolution = MovieScene->GetTickResolution();
	const FFrameRate DisplayRate = MovieScene->GetDisplayRate();
	
	FRigControlModifiedContext Context;
	Context.SetKey = EControlRigSetKey::Always;
	
	for (int32 Index = 0; Index < Frames.Num(); ++Index)
	{
		FFrameNumber Frame = Frames[Index];
		if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
		{
			Frame = FFrameRate::TransformTime(FFrameTime(Frame, 0), DisplayRate, TickResolution).RoundToFrame();
		}
		float  Value = Values[Index];
		Context.LocalTime = TickResolution.AsSeconds(FFrameTime(Frame));
		ControlRig->SetControlValue<float>(ControlName, Value, true, Context);
	}
}


bool UControlRigSequencerEditorLibrary::GetLocalControlRigBool(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, EMovieSceneTimeUnit TimeUnit)
{
	bool Value = false;
	TWeakPtr<ISequencer> WeakSequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("GetLocalControlRigBool"));

	if (WeakSequencer.IsValid() && UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, TEXT("GetLocalControlRigBool")))
	{
		if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
		{
			const FControlSettingsTopology& ElementSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(Element);
			if (ElementSettings.ControlType != ERigControlType::Bool)
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("GetLocalControlRigBool: Control '%s' has the wrong type for this function"), *ControlName.ToString()));
				return Value;
			}
		}
		FRigControlValue RigValue;
		if (GetControlRigValue(WeakSequencer.Pin().Get(), ControlRig, ControlName,TimeUnit, Frame, RigValue))
		{
			Value = RigValue.Get<bool>();
		}
	}
	return Value;
}

TArray<bool> UControlRigSequencerEditorLibrary::GetLocalControlRigBools(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, EMovieSceneTimeUnit TimeUnit)
{
	TArray<bool> Values;
	TWeakPtr<ISequencer> WeakSequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("GetLocalControlRigBools"));

	if (WeakSequencer.IsValid() && UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, TEXT("GetLocalControlRigBools")))
	{
		if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
		{
			const FControlSettingsTopology& ElementSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(Element);
			if (ElementSettings.ControlType != ERigControlType::Bool)
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("GetLocalControlRigBools: Control '%s' has the wrong type for this function"), *ControlName.ToString()));
				return Values;
			}
		}
		TArray<FRigControlValue> RigValues;
		if (GetControlRigValues(WeakSequencer.Pin().Get(), ControlRig, ControlName,TimeUnit, Frames, RigValues))
		{
			Values.Reserve(RigValues.Num());
			for (const FRigControlValue& RigValue : RigValues)
			{
				bool Value = RigValue.Get<bool>();
				Values.Add(Value);
			}
		}
	}
	return Values;
}

void UControlRigSequencerEditorLibrary::SetLocalControlRigBool(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName,
	FFrameNumber Frame, bool Value, EMovieSceneTimeUnit TimeUnit, bool bSetKey)
{
	const UMovieScene* MovieScene = UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("SetLocalControlRigBool"));
	if (MovieScene == nullptr || !UE::ControlRigEditor::Scripting::CheckNotNull(ControlRig, TEXT("SetLocalControlRigBool"), TEXT("The Control Rig is null")) || !(!bSetKey || UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("SetLocalControlRigBool")).IsValid()))
	{
		return;
	}

	const UE::Private::FRigSetterContext Setter(ControlRig, ControlName, TEXT("SetLocalControlRigBool"));
	const FRigControlElement* Control = Setter.GetControl(ERigControlType::Bool);
	if (!Control)
	{
		return;
	}

	const FRigControlModifiedContext Context = UE::Private::GetContext(Frame, MovieScene, TimeUnit, bSetKey);
	
	if (UE::Private::bIsInteracting)
	{
		FControlRigInteractionScope InteractionScope(ControlRig, Control->GetKey());
		ControlRig->SetControlValue<bool>(ControlName, Value, true, Context);
		ControlRig->Evaluate_AnyThread();
	}
	else
	{
		ControlRig->SetControlValue<bool>(ControlName, Value, true, Context);
	}
}

void UControlRigSequencerEditorLibrary::SetLocalControlRigBools(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames,
	const TArray<bool> Values, EMovieSceneTimeUnit TimeUnit)
{	
	const UMovieScene* MovieScene = UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("SetLocalControlRigBools"));
	if (MovieScene == nullptr || !UE::ControlRigEditor::Scripting::CheckNotNull(ControlRig, TEXT("SetLocalControlRigBools"), TEXT("The Control Rig is null")) || !UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("SetLocalControlRigBools")).IsValid())
	{
		return;
	}
	if (Frames.Num() != Values.Num())
	{
		UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("SetLocalControlRigBools: %d frames and %d values were given; the counts must match"), Frames.Num(), Values.Num()));
		return;
	}

	const UE::Private::FRigSetterContext Setter(ControlRig, ControlName, TEXT("SetLocalControlRigBools"));
	const FRigControlElement* Control = Setter.GetControl(ERigControlType::Bool);
	if (!Control)
	{
		return;
	}

	const FFrameRate TickResolution = MovieScene->GetTickResolution();
	const FFrameRate DisplayRate = MovieScene->GetDisplayRate();
	
	FRigControlModifiedContext Context;
	Context.SetKey = EControlRigSetKey::Always;

	for (int32 Index = 0; Index < Frames.Num(); ++Index)
	{
		FFrameNumber Frame = Frames[Index];
		if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
		{
			Frame = FFrameRate::TransformTime(FFrameTime(Frame, 0), DisplayRate, TickResolution).RoundToFrame();
		}
		
		bool Value = Values[Index];
		Context.LocalTime = TickResolution.AsSeconds(FFrameTime(Frame));
		ControlRig->SetControlValue<bool>(ControlName, Value, true, Context);
	}
}

int32 UControlRigSequencerEditorLibrary::GetLocalControlRigInt(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, EMovieSceneTimeUnit TimeUnit)
{
	int32 Value = 0;
	TWeakPtr<ISequencer> WeakSequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("GetLocalControlRigInt"));

	if (WeakSequencer.IsValid() && UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, TEXT("GetLocalControlRigInt")))
	{
		if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
		{
			const FControlSettingsTopology& ElementSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(Element);
			if (ElementSettings.ControlType != ERigControlType::Integer)
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("GetLocalControlRigInt: Control '%s' has the wrong type for this function"), *ControlName.ToString()));
				return Value;
			}
		}
		FRigControlValue RigValue;
		if (GetControlRigValue(WeakSequencer.Pin().Get(), ControlRig, ControlName,TimeUnit, Frame, RigValue))
		{
			Value = RigValue.Get<int32>();
		}
	}
	return Value;
}

TArray<int32> UControlRigSequencerEditorLibrary::GetLocalControlRigInts(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, EMovieSceneTimeUnit TimeUnit)
{
	TArray<int32> Values;
	TWeakPtr<ISequencer> WeakSequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("GetLocalControlRigInts"));

	if (WeakSequencer.IsValid() && UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, TEXT("GetLocalControlRigInts")))
	{
		if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
		{
			const FControlSettingsTopology& ElementSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(Element);
			if (ElementSettings.ControlType != ERigControlType::Integer)
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("GetLocalControlRigInts: Control '%s' has the wrong type for this function"), *ControlName.ToString()));
				return Values;
			}
		}
		TArray<FRigControlValue> RigValues;
		if (GetControlRigValues(WeakSequencer.Pin().Get(), ControlRig, ControlName, TimeUnit,Frames, RigValues))
		{
			Values.Reserve(RigValues.Num());
			for (const FRigControlValue& RigValue : RigValues)
			{
				int32 Value = RigValue.Get<int32>();
				Values.Add(Value);
			}
		}
	}
	return Values;
}

void UControlRigSequencerEditorLibrary::SetLocalControlRigInt(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName,
	FFrameNumber Frame, int32 Value, EMovieSceneTimeUnit TimeUnit,bool bSetKey)
{
	const UMovieScene* MovieScene = UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("SetLocalControlRigInt"));
	if (MovieScene == nullptr || !UE::ControlRigEditor::Scripting::CheckNotNull(ControlRig, TEXT("SetLocalControlRigInt"), TEXT("The Control Rig is null")) || !(!bSetKey || UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("SetLocalControlRigInt")).IsValid()))
	{
		return;
	}

	const UE::Private::FRigSetterContext Setter(ControlRig, ControlName, TEXT("SetLocalControlRigInt"));
	const FRigControlElement* Control = Setter.GetControl(ERigControlType::Integer);
	if (!Control)
	{
		return;
	}

	const FRigControlModifiedContext Context = UE::Private::GetContext(Frame, MovieScene, TimeUnit, bSetKey);

	if (UE::Private::bIsInteracting)
	{
		FControlRigInteractionScope InteractionScope(ControlRig, Control->GetKey());
		ControlRig->SetControlValue<int32>(ControlName, Value, true, Context);
		ControlRig->Evaluate_AnyThread();
	}
	else
	{
		ControlRig->SetControlValue<int32>(ControlName, Value, true, Context);
	}
}

void UControlRigSequencerEditorLibrary::SetLocalControlRigInts(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames,
	const TArray<int32> Values , EMovieSceneTimeUnit TimeUnit)
{
	const UMovieScene* MovieScene = UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("SetLocalControlRigInts"));
	if (MovieScene == nullptr || !UE::ControlRigEditor::Scripting::CheckNotNull(ControlRig, TEXT("SetLocalControlRigInts"), TEXT("The Control Rig is null")) || !UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("SetLocalControlRigInts")).IsValid())
	{
		return;
	}
	if (Frames.Num() != Values.Num())
	{
		UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("SetLocalControlRigInts: %d frames and %d values were given; the counts must match"), Frames.Num(), Values.Num()));
		return;
	}
	
	const UE::Private::FRigSetterContext Setter(ControlRig, ControlName, TEXT("SetLocalControlRigInts"));
	const FRigControlElement* Control = Setter.GetControl(ERigControlType::Integer);
	if (!Control)
	{
		return;
	}
	
	const FFrameRate TickResolution = MovieScene->GetTickResolution();
	const FFrameRate DisplayRate = MovieScene->GetDisplayRate();
	
	FRigControlModifiedContext Context;
	Context.SetKey = EControlRigSetKey::Always;
	
	for (int32 Index = 0; Index < Frames.Num(); ++Index)
	{
		FFrameNumber Frame = Frames[Index];
		if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
		{
			Frame = FFrameRate::TransformTime(FFrameTime(Frame, 0), DisplayRate, TickResolution).RoundToFrame();
		}
		int32 Value = Values[Index];
		Context.LocalTime = TickResolution.AsSeconds(FFrameTime(Frame));
		ControlRig->SetControlValue<int32>(ControlName, Value, true, Context);
	}
}


FVector2D UControlRigSequencerEditorLibrary::GetLocalControlRigVector2D(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, EMovieSceneTimeUnit TimeUnit)
{
	FVector2D Value = FVector2D::ZeroVector;
	TWeakPtr<ISequencer> WeakSequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("GetLocalControlRigVector2D"));

	if (WeakSequencer.IsValid() && UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, TEXT("GetLocalControlRigVector2D")))
	{
		if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
		{
			const FControlSettingsTopology& ElementSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(Element);
			if (ElementSettings.ControlType != ERigControlType::Vector2D)
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("GetLocalControlRigVector2D: Control '%s' has the wrong type for this function"), *ControlName.ToString()));
				return Value;
			}
		}
		FRigControlValue RigValue;
		if (GetControlRigValue(WeakSequencer.Pin().Get(), ControlRig, ControlName, TimeUnit, Frame, RigValue))
		{
			const FVector3f TempValue = RigValue.Get<FVector3f>(); 
			Value = FVector2D(TempValue.X, TempValue.Y);
		}
	}
	return Value;
}

TArray<FVector2D> UControlRigSequencerEditorLibrary::GetLocalControlRigVector2Ds(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, EMovieSceneTimeUnit TimeUnit)
{
	TArray<FVector2D> Values;
	TWeakPtr<ISequencer> WeakSequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("GetLocalControlRigVector2Ds"));

	if (WeakSequencer.IsValid() && UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, TEXT("GetLocalControlRigVector2Ds")))
	{
		if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
		{
			const FControlSettingsTopology& ElementSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(Element);
			if (ElementSettings.ControlType != ERigControlType::Vector2D)
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("GetLocalControlRigVector2Ds: Control '%s' has the wrong type for this function"), *ControlName.ToString()));
				return Values;
			}
		}
		TArray<FRigControlValue> RigValues;
		if (GetControlRigValues(WeakSequencer.Pin().Get(), ControlRig, ControlName, TimeUnit, Frames, RigValues))
		{
			Values.Reserve(RigValues.Num());
			for (const FRigControlValue& RigValue : RigValues)
			{
				const FVector3f TempValue = RigValue.Get<FVector3f>(); 
				Values.Add(FVector2D(TempValue.X, TempValue.Y));
			}
		}
	}
	return Values;

}

void UControlRigSequencerEditorLibrary::SetLocalControlRigVector2D(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName,
	FFrameNumber Frame, FVector2D Value, EMovieSceneTimeUnit TimeUnit,bool bSetKey)
{
	const UMovieScene* MovieScene = UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("SetLocalControlRigVector2D"));
	if (MovieScene == nullptr || !UE::ControlRigEditor::Scripting::CheckNotNull(ControlRig, TEXT("SetLocalControlRigVector2D"), TEXT("The Control Rig is null")) || !(!bSetKey || UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("SetLocalControlRigVector2D")).IsValid()))
	{
		return;
	}

	const UE::Private::FRigSetterContext Setter(ControlRig, ControlName, TEXT("SetLocalControlRigVector2D"));
	const FRigControlElement* Control = Setter.GetControl(ERigControlType::Vector2D);
	if (!Control)
	{
		return;
	}

	const FRigControlModifiedContext Context = UE::Private::GetContext(Frame, MovieScene, TimeUnit, bSetKey);
	if (UE::Private::bIsInteracting)
	{
		FControlRigInteractionScope InteractionScope(ControlRig, Control->GetKey());
		ControlRig->SetControlValue<FVector3f>(ControlName, FVector3f(Value.X, Value.Y, 0.f), true, Context);
		ControlRig->Evaluate_AnyThread();
	}
	else
	{
		ControlRig->SetControlValue<FVector3f>(ControlName, FVector3f(Value.X, Value.Y, 0.f), true, Context);
	}
}

void UControlRigSequencerEditorLibrary::SetLocalControlRigVector2Ds(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, 
	const TArray<FVector2D> Values, EMovieSceneTimeUnit TimeUnit)
{
	const UMovieScene* MovieScene = UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("SetLocalControlRigVector2Ds"));
	if (MovieScene == nullptr || !UE::ControlRigEditor::Scripting::CheckNotNull(ControlRig, TEXT("SetLocalControlRigVector2Ds"), TEXT("The Control Rig is null")) || !UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("SetLocalControlRigVector2Ds")).IsValid())
	{
		return;
	}
	if (Frames.Num() != Values.Num())
	{
		UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("SetLocalControlRigVector2Ds: %d frames and %d values were given; the counts must match"), Frames.Num(), Values.Num()));
		return;
	}

	const UE::Private::FRigSetterContext Setter(ControlRig, ControlName, TEXT("SetLocalControlRigVector2Ds"));
	const FRigControlElement* Control = Setter.GetControl(ERigControlType::Vector2D);
	if (!Control)
	{
		return;
	}
	
	const FFrameRate TickResolution = MovieScene->GetTickResolution();
	const FFrameRate DisplayRate = MovieScene->GetDisplayRate();
	
	FRigControlModifiedContext Context;
	Context.SetKey = EControlRigSetKey::Always;
	for (int32 Index = 0; Index < Frames.Num(); ++Index)
	{
		FFrameNumber Frame = Frames[Index];
		if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
		{
			Frame = FFrameRate::TransformTime(FFrameTime(Frame, 0), DisplayRate, TickResolution).RoundToFrame();
		}
		FVector2D Value = Values[Index];
		Context.LocalTime = TickResolution.AsSeconds(FFrameTime(Frame));
		ControlRig->SetControlValue<FVector3f>(ControlName, FVector3f(Value.X, Value.Y, 0.f), true, Context);
	}
}


FVector UControlRigSequencerEditorLibrary::GetLocalControlRigPosition(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, EMovieSceneTimeUnit TimeUnit)
{
	FVector Value = FVector::ZeroVector;
	TWeakPtr<ISequencer> WeakSequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("GetLocalControlRigPosition"));

	if (WeakSequencer.IsValid() && UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, TEXT("GetLocalControlRigPosition")))
	{
		if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
		{
			const FControlSettingsTopology& ElementSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(Element);
			if (ElementSettings.ControlType != ERigControlType::Position)
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("GetLocalControlRigPosition: Control '%s' has the wrong type for this function"), *ControlName.ToString()));
				return Value;
			}
		}
		FRigControlValue RigValue;
		if (GetControlRigValue(WeakSequencer.Pin().Get(), ControlRig, ControlName, TimeUnit, Frame, RigValue))
		{
			Value = (FVector)RigValue.Get<FVector3f>();
		}
	}
	return Value;
}

TArray<FVector> UControlRigSequencerEditorLibrary::GetLocalControlRigPositions(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, EMovieSceneTimeUnit TimeUnit)
{
	TArray<FVector> Values;
	TWeakPtr<ISequencer> WeakSequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("GetLocalControlRigPositions"));

	if (WeakSequencer.IsValid() && UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, TEXT("GetLocalControlRigPositions")))
	{
		if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
		{
			const FControlSettingsTopology& ElementSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(Element);
			if (ElementSettings.ControlType != ERigControlType::Position)
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("GetLocalControlRigPositions: Control '%s' has the wrong type for this function"), *ControlName.ToString()));
				return Values;
			}
		}
		TArray<FRigControlValue> RigValues;
		if (GetControlRigValues(WeakSequencer.Pin().Get(), ControlRig, ControlName, TimeUnit, Frames, RigValues))
		{
			Values.Reserve(RigValues.Num());
			for (const FRigControlValue& RigValue : RigValues)
			{
				FVector Value = (FVector)RigValue.Get<FVector3f>();
				Values.Add(Value);
			}
		}
	}
	return Values;
}

void UControlRigSequencerEditorLibrary::SetLocalControlRigPosition(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName,
	FFrameNumber Frame, FVector Value, EMovieSceneTimeUnit TimeUnit,bool bSetKey)
{
	const UMovieScene* MovieScene = UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("SetLocalControlRigPosition"));
	if (MovieScene == nullptr || !UE::ControlRigEditor::Scripting::CheckNotNull(ControlRig, TEXT("SetLocalControlRigPosition"), TEXT("The Control Rig is null")) || !(!bSetKey || UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("SetLocalControlRigPosition")).IsValid()))
	{
		return;
	}

	const UE::Private::FRigSetterContext Setter(ControlRig, ControlName, TEXT("SetLocalControlRigPosition"));
	const FRigControlElement* Control = Setter.GetControl(ERigControlType::Position);
	if (!Control)
	{
		return;
	}
	
	const FRigControlModifiedContext Context = UE::Private::GetContext(Frame, MovieScene, TimeUnit, bSetKey);

	if (UE::Private::bIsInteracting)
	{
		FControlRigInteractionScope InteractionScope(ControlRig, Control->GetKey());
		ControlRig->SetControlValue<FVector3f>(ControlName, (FVector3f)Value, true, Context);
		ControlRig->Evaluate_AnyThread();
	}
	else
	{
		ControlRig->SetControlValue<FVector3f>(ControlName, (FVector3f)Value, true, Context);
	}
}

void UControlRigSequencerEditorLibrary::SetLocalControlRigPositions(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, 
	const TArray<FVector> Values, EMovieSceneTimeUnit TimeUnit)
{
	const UMovieScene* MovieScene = UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("SetLocalControlRigPositions"));
	if (MovieScene == nullptr || !UE::ControlRigEditor::Scripting::CheckNotNull(ControlRig, TEXT("SetLocalControlRigPositions"), TEXT("The Control Rig is null")) || !UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("SetLocalControlRigPositions")).IsValid())
	{
		return;
	}
	if (Frames.Num() != Values.Num())
	{
		UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("SetLocalControlRigPositions: %d frames and %d values were given; the counts must match"), Frames.Num(), Values.Num()));
		return;
	}
	
	const UE::Private::FRigSetterContext Setter(ControlRig, ControlName, TEXT("SetLocalControlRigPositions"));
	const FRigControlElement* Control = Setter.GetControl(ERigControlType::Position);
	if (!Control)
	{
		return;
	}

	const FFrameRate TickResolution = MovieScene->GetTickResolution();
	const FFrameRate DisplayRate = MovieScene->GetDisplayRate();
	
	FRigControlModifiedContext Context;
	Context.SetKey = EControlRigSetKey::Always;
	for (int32 Index = 0; Index < Frames.Num(); ++Index)
	{
		FFrameNumber Frame = Frames[Index];
		if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
		{
			Frame = FFrameRate::TransformTime(FFrameTime(Frame, 0), DisplayRate, TickResolution).RoundToFrame();
		}
		FVector Value = Values[Index];
		Context.LocalTime = TickResolution.AsSeconds(FFrameTime(Frame));
		ControlRig->SetControlValue<FVector3f>(ControlName, (FVector3f)Value, true, Context);
	}
}


FRotator UControlRigSequencerEditorLibrary::GetLocalControlRigRotator(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, EMovieSceneTimeUnit TimeUnit)
{
	FRotator Value = FRotator::ZeroRotator;
	TWeakPtr<ISequencer> WeakSequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("GetLocalControlRigRotator"));

	if (WeakSequencer.IsValid() && UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, TEXT("GetLocalControlRigRotator")))
	{
		if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
		{
			const FControlSettingsTopology& ElementSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(Element);
			if (ElementSettings.ControlType != ERigControlType::Rotator)
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("GetLocalControlRigRotator: Control '%s' has the wrong type for this function"), *ControlName.ToString()));
				return Value;
			}
		}
		FRigControlValue RigValue;
		if (GetControlRigValue(WeakSequencer.Pin().Get(), ControlRig, ControlName,TimeUnit, Frame, RigValue))
		{
			Value = FRotator::MakeFromEuler((FVector)RigValue.Get<FVector3f>());
		}
	}
	return Value;
}

TArray<FRotator> UControlRigSequencerEditorLibrary::GetLocalControlRigRotators(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, EMovieSceneTimeUnit TimeUnit)
{
	TArray<FRotator> Values;
	TWeakPtr<ISequencer> WeakSequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("GetLocalControlRigRotators"));

	if (WeakSequencer.IsValid() && UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, TEXT("GetLocalControlRigRotators")))
	{
		if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
		{
			const FControlSettingsTopology& ElementSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(Element);
			if (ElementSettings.ControlType != ERigControlType::Rotator)
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("GetLocalControlRigRotators: Control '%s' has the wrong type for this function"), *ControlName.ToString()));
				return Values;
			}
		}
		TArray<FRigControlValue> RigValues;
		if (GetControlRigValues(WeakSequencer.Pin().Get(), ControlRig, ControlName, TimeUnit, Frames, RigValues))
		{
			Values.Reserve(RigValues.Num());
			for (const FRigControlValue& RigValue : RigValues)
			{
				FRotator Value = FRotator::MakeFromEuler((FVector)RigValue.Get<FVector3f>());
				Values.Add(Value);
			}
		}
	}
	return Values;
}

void UControlRigSequencerEditorLibrary::SetLocalControlRigRotator(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName,
	FFrameNumber Frame, FRotator Value, EMovieSceneTimeUnit TimeUnit, bool bSetKey)
{
	const UMovieScene* MovieScene = UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("SetLocalControlRigRotator"));
	if (MovieScene == nullptr || !UE::ControlRigEditor::Scripting::CheckNotNull(ControlRig, TEXT("SetLocalControlRigRotator"), TEXT("The Control Rig is null")) || !(!bSetKey || UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("SetLocalControlRigRotator")).IsValid()))
	{
		return;
	}

	const UE::Private::FRigSetterContext Setter(ControlRig, ControlName, TEXT("SetLocalControlRigRotator"));
	FRigControlElement* Control = Setter.GetControl(ERigControlType::Rotator);
	if (!Control)
	{
		return;
	}

	const FVector EulerAngle(Value.Roll, Value.Pitch, Value.Yaw);
	ControlRig->GetHierarchy()->SetControlSpecifiedEulerAngle(Control, EulerAngle);

	const FRigControlModifiedContext Context = UE::Private::GetContext(Frame, MovieScene, TimeUnit, bSetKey);

	if (UE::Private::bIsInteracting)
	{
		FControlRigInteractionScope InteractionScope(ControlRig, Control->GetKey());
		ControlRig->SetControlValue<FVector3f>(ControlName, (FVector3f)Value.Euler(), true, Context);
		ControlRig->Evaluate_AnyThread();
	}
	else
	{
		ControlRig->SetControlValue<FVector3f>(ControlName, (FVector3f)Value.Euler(), true, Context);
	}
}

void UControlRigSequencerEditorLibrary::SetLocalControlRigRotators(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames,
	const TArray<FRotator> Values, EMovieSceneTimeUnit TimeUnit)
{
	const UMovieScene* MovieScene = UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("SetLocalControlRigRotators"));
	if (MovieScene == nullptr || !UE::ControlRigEditor::Scripting::CheckNotNull(ControlRig, TEXT("SetLocalControlRigRotators"), TEXT("The Control Rig is null")) || !UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("SetLocalControlRigRotators")).IsValid())
	{
		return;
	}
	if (Frames.Num() != Values.Num())
	{
		UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("SetLocalControlRigRotators: %d frames and %d values were given; the counts must match"), Frames.Num(), Values.Num()));
		return;
	}

	const UE::Private::FRigSetterContext Setter(ControlRig, ControlName, TEXT("SetLocalControlRigRotators"));
	FRigControlElement* Control = Setter.GetControl(ERigControlType::Rotator);
	if (!Control)
	{
		return;
	}

	const FFrameRate TickResolution = MovieScene->GetTickResolution();
	const FFrameRate DisplayRate = MovieScene->GetDisplayRate();
	
	FRigControlModifiedContext Context;
	Context.SetKey = EControlRigSetKey::Always;
	for (int32 Index = 0; Index < Frames.Num(); ++Index)
	{
		FFrameNumber Frame = Frames[Index];
		if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
		{
			Frame = FFrameRate::TransformTime(FFrameTime(Frame, 0), DisplayRate, TickResolution).RoundToFrame();
		}
		Context.LocalTime = TickResolution.AsSeconds(FFrameTime(Frame));

		const FRotator Value = Values[Index];
		const FVector EulerAngle(Value.Roll, Value.Pitch, Value.Yaw);
		ControlRig->GetHierarchy()->SetControlSpecifiedEulerAngle(Control, EulerAngle);
		ControlRig->SetControlValue<FVector3f>(ControlName, (FVector3f)Value.Euler(), true, Context);
	}
}


FVector UControlRigSequencerEditorLibrary::GetLocalControlRigScale(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame,  EMovieSceneTimeUnit TimeUnit)
{
	FVector Value = FVector::ZeroVector;
	TWeakPtr<ISequencer> WeakSequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("GetLocalControlRigScale"));

	if (WeakSequencer.IsValid() && UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, TEXT("GetLocalControlRigScale")))
	{
		if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
		{
			const FControlSettingsTopology& ElementSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(Element);
			if (ElementSettings.ControlType != ERigControlType::Scale)
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("GetLocalControlRigScale: Control '%s' has the wrong type for this function"), *ControlName.ToString()));
				return Value;
			}
		}
		FRigControlValue RigValue;
		if (GetControlRigValue(WeakSequencer.Pin().Get(), ControlRig, ControlName,TimeUnit, Frame, RigValue))
		{
			Value = (FVector)RigValue.Get<FVector3f>();
		}
	}
	return Value;
}

TArray<FVector>UControlRigSequencerEditorLibrary::GetLocalControlRigScales(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, EMovieSceneTimeUnit TimeUnit)
{
	TArray<FVector> Values;
	TWeakPtr<ISequencer> WeakSequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("GetLocalControlRigScales"));

	if (WeakSequencer.IsValid() && UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, TEXT("GetLocalControlRigScales")))
	{
		if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
		{
			const FControlSettingsTopology& ElementSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(Element);
			if (ElementSettings.ControlType != ERigControlType::Scale)
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("GetLocalControlRigScales: Control '%s' has the wrong type for this function"), *ControlName.ToString()));
				return Values;
			}
		}
		TArray<FRigControlValue> RigValues;
		if (GetControlRigValues(WeakSequencer.Pin().Get(), ControlRig, ControlName,TimeUnit, Frames, RigValues))
		{
			Values.Reserve(RigValues.Num());
			for (const FRigControlValue& RigValue : RigValues)
			{
				FVector Value = (FVector)RigValue.Get<FVector3f>();
				Values.Add(Value);
			}
		}
	}
	return Values;
}

void UControlRigSequencerEditorLibrary::SetLocalControlRigScale(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName,
	FFrameNumber Frame, FVector Value, EMovieSceneTimeUnit TimeUnit, bool bSetKey)
{
	const UMovieScene* MovieScene = UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("SetLocalControlRigScale"));
	if (MovieScene == nullptr || !UE::ControlRigEditor::Scripting::CheckNotNull(ControlRig, TEXT("SetLocalControlRigScale"), TEXT("The Control Rig is null")) || !(!bSetKey || UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("SetLocalControlRigScale")).IsValid()))
	{
		return;
	}

	const UE::Private::FRigSetterContext Setter(ControlRig, ControlName, TEXT("SetLocalControlRigScale"));
	const FRigControlElement* Control = Setter.GetControl(ERigControlType::Scale);
	if (!Control)
	{
		return;
	}
	
	const FRigControlModifiedContext Context = UE::Private::GetContext(Frame, MovieScene, TimeUnit, bSetKey);
	
	if (UE::Private::bIsInteracting)
	{
		FControlRigInteractionScope InteractionScope(ControlRig, Control->GetKey());
		ControlRig->SetControlValue<FVector3f>(ControlName, (FVector3f)Value, true, Context);
		ControlRig->Evaluate_AnyThread();
	}
	else
	{
		ControlRig->SetControlValue<FVector3f>(ControlName, (FVector3f)Value, true, Context);
	}
}

void UControlRigSequencerEditorLibrary::SetLocalControlRigScales(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, 
	const TArray<FVector> Values, EMovieSceneTimeUnit TimeUnit)
{
	const UMovieScene* MovieScene = UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("SetLocalControlRigScales"));
	if (MovieScene == nullptr || !UE::ControlRigEditor::Scripting::CheckNotNull(ControlRig, TEXT("SetLocalControlRigScales"), TEXT("The Control Rig is null")) || !UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("SetLocalControlRigScales")).IsValid())
	{
		return;
	}
	if (Frames.Num() != Values.Num())
	{
		UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("SetLocalControlRigScales: %d frames and %d values were given; the counts must match"), Frames.Num(), Values.Num()));
		return;
	}
	
	const UE::Private::FRigSetterContext Setter(ControlRig, ControlName, TEXT("SetLocalControlRigScales"));
	const FRigControlElement* Control = Setter.GetControl(ERigControlType::Scale);
	if (!Control)
	{
		return;
	}

	const FFrameRate TickResolution = MovieScene->GetTickResolution();
	const FFrameRate DisplayRate = MovieScene->GetDisplayRate();
	
	FRigControlModifiedContext Context;
	Context.SetKey = EControlRigSetKey::Always;
	for (int32 Index = 0; Index < Frames.Num(); ++Index)
	{
		FFrameNumber Frame = Frames[Index];
		if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
		{
			Frame = FFrameRate::TransformTime(FFrameTime(Frame, 0), DisplayRate, TickResolution).RoundToFrame();
		}
		FVector Value = Values[Index];
		Context.LocalTime = TickResolution.AsSeconds(FFrameTime(Frame));
		ControlRig->SetControlValue<FVector3f>(ControlName, (FVector3f)Value, true, Context);
	}
}


FEulerTransform UControlRigSequencerEditorLibrary::GetLocalControlRigEulerTransform(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, EMovieSceneTimeUnit TimeUnit)
{
	FEulerTransform Value = FEulerTransform::Identity;
	TWeakPtr<ISequencer> WeakSequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("GetLocalControlRigEulerTransform"));

	if (WeakSequencer.IsValid() && UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, TEXT("GetLocalControlRigEulerTransform")))
	{
		if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
		{
			const FControlSettingsTopology& ElementSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(Element);
			if (ElementSettings.ControlType != ERigControlType::EulerTransform)
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("GetLocalControlRigEulerTransform: Control '%s' has the wrong type for this function"), *ControlName.ToString()));
				return Value;
			}
		}
		FRigControlValue RigValue;
		if (GetControlRigValue(WeakSequencer.Pin().Get(), ControlRig, ControlName, TimeUnit, Frame, RigValue))
		{
			Value = RigValue.Get<FRigControlValue::FEulerTransform_Float>().ToTransform();
		}
	}
	return Value;
}

TArray<FEulerTransform> UControlRigSequencerEditorLibrary::GetLocalControlRigEulerTransforms(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, EMovieSceneTimeUnit TimeUnit)
{
	TArray<FEulerTransform> Values;
	TWeakPtr<ISequencer> WeakSequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("GetLocalControlRigEulerTransforms"));

	if (WeakSequencer.IsValid() && UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, TEXT("GetLocalControlRigEulerTransforms")))
	{
		if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
		{
			const FControlSettingsTopology& ElementSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(Element);
			if (ElementSettings.ControlType != ERigControlType::EulerTransform)
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("GetLocalControlRigEulerTransforms: Control '%s' has the wrong type for this function"), *ControlName.ToString()));
				return Values;
			}
		}
		TArray<FRigControlValue> RigValues;
		if (GetControlRigValues(WeakSequencer.Pin().Get(), ControlRig, ControlName, TimeUnit, Frames, RigValues))
		{
			Values.Reserve(RigValues.Num());
			for (const FRigControlValue& RigValue : RigValues)
			{
				FEulerTransform Value = RigValue.Get<FRigControlValue::FEulerTransform_Float>().ToTransform();
				Values.Add(Value);
			}
		}
	}
	return Values;
}

void UControlRigSequencerEditorLibrary::SetLocalControlRigEulerTransform(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, FEulerTransform Value,
	EMovieSceneTimeUnit TimeUnit, bool bSetKey)
{
	const UMovieScene* MovieScene = UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("SetLocalControlRigEulerTransform"));
	if (MovieScene == nullptr || !UE::ControlRigEditor::Scripting::CheckNotNull(ControlRig, TEXT("SetLocalControlRigEulerTransform"), TEXT("The Control Rig is null")) || !(!bSetKey || UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("SetLocalControlRigEulerTransform")).IsValid()))
	{
		return;
	}
	
	const UE::Private::FRigSetterContext Setter(ControlRig, ControlName, TEXT("SetLocalControlRigEulerTransform"));
	FRigControlElement* Control = Setter.GetControl(ERigControlType::EulerTransform);
	if (!Control)
	{
		return;
	}

	const FVector EulerAngle(Value.Rotation.Roll, Value.Rotation.Pitch, Value.Rotation.Yaw);
	ControlRig->GetHierarchy()->SetControlSpecifiedEulerAngle(Control, EulerAngle);

	const FRigControlModifiedContext Context = UE::Private::GetContext(Frame, MovieScene, TimeUnit, bSetKey);
	if (UE::Private::bIsInteracting)
	{
		FControlRigInteractionScope InteractionScope(ControlRig, Control->GetKey());
		ControlRig->SetControlValue<FRigControlValue::FEulerTransform_Float>(ControlName, Value, true, Context);
		ControlRig->Evaluate_AnyThread();
	}
	else
	{
		ControlRig->SetControlValue<FRigControlValue::FEulerTransform_Float>(ControlName, Value, true, Context);
	}
}

void UControlRigSequencerEditorLibrary::SetLocalControlRigEulerTransforms(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames,
	const TArray<FEulerTransform> Values, EMovieSceneTimeUnit TimeUnit)
{
	const UMovieScene* MovieScene = UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("SetLocalControlRigEulerTransforms"));
	if (MovieScene == nullptr || !UE::ControlRigEditor::Scripting::CheckNotNull(ControlRig, TEXT("SetLocalControlRigEulerTransforms"), TEXT("The Control Rig is null")) || !UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("SetLocalControlRigEulerTransforms")).IsValid())
	{
		return;
	}
	if (Frames.Num() != Values.Num())
	{
		UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("SetLocalControlRigEulerTransforms: %d frames and %d values were given; the counts must match"), Frames.Num(), Values.Num()));
		return;
	}

	const UE::Private::FRigSetterContext Setter(ControlRig, ControlName, TEXT("SetLocalControlRigEulerTransforms"));
	FRigControlElement* Control = Setter.GetControl(ERigControlType::EulerTransform);
	if (!Control)
	{
		return;
	}
	
	URigHierarchy* Hierarchy = ControlRig->GetHierarchy();
	const FFrameRate TickResolution = MovieScene->GetTickResolution();
	const FFrameRate DisplayRate = MovieScene->GetDisplayRate();
	
	FRigControlModifiedContext Context;
	Context.SetKey = EControlRigSetKey::Always;
	for (int32 Index = 0; Index < Frames.Num(); ++Index)
	{
		FFrameNumber Frame = Frames[Index];
		if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
		{
			Frame = FFrameRate::TransformTime(FFrameTime(Frame, 0), DisplayRate, TickResolution).RoundToFrame();
		}
		FEulerTransform Value = Values[Index];
		Context.LocalTime = TickResolution.AsSeconds(FFrameTime(Frame));

		const FVector EulerAngle(Value.Rotation.Roll, Value.Rotation.Pitch, Value.Rotation.Yaw);
		Hierarchy->SetControlSpecifiedEulerAngle(Control, EulerAngle);
		ControlRig->SetControlValue<FRigControlValue::FEulerTransform_Float>(ControlName, Value, true, Context);
	}
}


FTransformNoScale UControlRigSequencerEditorLibrary::GetLocalControlRigTransformNoScale(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, EMovieSceneTimeUnit TimeUnit)
{
	FTransformNoScale Value = FTransformNoScale::Identity;
	TWeakPtr<ISequencer> WeakSequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("GetLocalControlRigTransformNoScale"));

	if (WeakSequencer.IsValid() && UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, TEXT("GetLocalControlRigTransformNoScale")))
	{
		if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
		{
			const FControlSettingsTopology& ElementSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(Element);
			if (ElementSettings.ControlType != ERigControlType::TransformNoScale)
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("GetLocalControlRigTransformNoScale: Control '%s' has the wrong type for this function"), *ControlName.ToString()));
				return Value;
			}
		}
		FRigControlValue RigValue;
		if (GetControlRigValue(WeakSequencer.Pin().Get(), ControlRig, ControlName,TimeUnit, Frame, RigValue))
		{
			Value = RigValue.Get<FRigControlValue::FTransformNoScale_Float>().ToTransform();
		}
	}
	return Value;
}

TArray<FTransformNoScale> UControlRigSequencerEditorLibrary::GetLocalControlRigTransformNoScales(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, EMovieSceneTimeUnit TimeUnit)
{
	TArray<FTransformNoScale> Values;
	TWeakPtr<ISequencer> WeakSequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("GetLocalControlRigTransformNoScales"));

	if (WeakSequencer.IsValid() && UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, TEXT("GetLocalControlRigTransformNoScales")))
	{
		if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
		{
			const FControlSettingsTopology& ElementSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(Element);
			if (ElementSettings.ControlType != ERigControlType::TransformNoScale)
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("GetLocalControlRigTransformNoScales: Control '%s' has the wrong type for this function"), *ControlName.ToString()));
				return Values;
			}
		}
		TArray<FRigControlValue> RigValues;
		if (GetControlRigValues(WeakSequencer.Pin().Get(), ControlRig, ControlName,TimeUnit, Frames, RigValues))
		{
			Values.Reserve(RigValues.Num());
			for (const FRigControlValue& RigValue : RigValues)
			{
				FTransformNoScale Value = RigValue.Get<FRigControlValue::FTransformNoScale_Float>().ToTransform();
				Values.Add(Value);
			}
		}
	}
	return Values;
}

void UControlRigSequencerEditorLibrary::SetLocalControlRigTransformNoScale(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName,
	FFrameNumber Frame, FTransformNoScale Value, EMovieSceneTimeUnit TimeUnit,bool bSetKey)
{
	const UMovieScene* MovieScene = UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("SetLocalControlRigTransformNoScale"));
	if (MovieScene == nullptr || !UE::ControlRigEditor::Scripting::CheckNotNull(ControlRig, TEXT("SetLocalControlRigTransformNoScale"), TEXT("The Control Rig is null")) || !(!bSetKey || UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("SetLocalControlRigTransformNoScale")).IsValid()))
	{
		return;
	}
	
	const UE::Private::FRigSetterContext Setter(ControlRig, ControlName, TEXT("SetLocalControlRigTransformNoScale"));
	const FRigControlElement* Control = Setter.GetControl(ERigControlType::TransformNoScale);
	if (!Control)
	{
		return;
	}

	const FRigControlModifiedContext Context = UE::Private::GetContext(Frame, MovieScene, TimeUnit, bSetKey);
	if (UE::Private::bIsInteracting)
	{
		FControlRigInteractionScope InteractionScope(ControlRig, Control->GetKey());
		ControlRig->SetControlValue<FRigControlValue::FTransformNoScale_Float>(ControlName, Value, true, Context);
		ControlRig->Evaluate_AnyThread();
	}
	else
	{
		ControlRig->SetControlValue<FRigControlValue::FTransformNoScale_Float>(ControlName, Value, true, Context);
	}
}

void UControlRigSequencerEditorLibrary::SetLocalControlRigTransformNoScales(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, 
	const TArray<FTransformNoScale> Values, EMovieSceneTimeUnit TimeUnit)
{
	const UMovieScene* MovieScene = UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("SetLocalControlRigTransformNoScales"));
	if (MovieScene == nullptr || !UE::ControlRigEditor::Scripting::CheckNotNull(ControlRig, TEXT("SetLocalControlRigTransformNoScales"), TEXT("The Control Rig is null")) || !UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("SetLocalControlRigTransformNoScales")).IsValid())
	{
		return;
	}
	if (Frames.Num() != Values.Num())
	{
		UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("SetLocalControlRigTransformNoScales: %d frames and %d values were given; the counts must match"), Frames.Num(), Values.Num()));
		return;
	}

	const UE::Private::FRigSetterContext Setter(ControlRig, ControlName, TEXT("SetLocalControlRigTransformNoScales"));
	const FRigControlElement* Control = Setter.GetControl(ERigControlType::TransformNoScale);
	if (!Control)
	{
		return;
	}

	const FFrameRate TickResolution = MovieScene->GetTickResolution();
	const FFrameRate DisplayRate = MovieScene->GetDisplayRate();
	
	FRigControlModifiedContext Context;
	Context.SetKey = EControlRigSetKey::Always;
	for (int32 Index = 0; Index < Frames.Num(); ++Index)
	{
		FFrameNumber Frame = Frames[Index];
		if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
		{
			Frame = FFrameRate::TransformTime(FFrameTime(Frame, 0), DisplayRate, TickResolution).RoundToFrame();
		}
		FTransformNoScale Value = Values[Index];
		Context.LocalTime = TickResolution.AsSeconds(FFrameTime(Frame));
		ControlRig->SetControlValue<FRigControlValue::FTransformNoScale_Float>(ControlName, Value, true, Context);
	}
}


FTransform UControlRigSequencerEditorLibrary::GetLocalControlRigTransform(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, EMovieSceneTimeUnit TimeUnit)
{
	FTransform Value = FTransform::Identity;
	TWeakPtr<ISequencer> WeakSequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("GetLocalControlRigTransform"));
	if (WeakSequencer.IsValid() && UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, TEXT("GetLocalControlRigTransform")))
	{
		if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
		{
			const FControlSettingsTopology& ElementSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(Element);
			if (ElementSettings.ControlType != ERigControlType::Transform)
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("GetLocalControlRigTransform: Control '%s' has the wrong type for this function"), *ControlName.ToString()));
				return Value;
			}
		}
		
		FRigControlValue RigValue;
		if (GetControlRigValue(WeakSequencer.Pin().Get(), ControlRig, ControlName, TimeUnit, Frame, RigValue))
		{
			Value = RigValue.Get<FRigControlValue::FTransform_Float>().ToTransform();
		}
	}
	return Value;
}

TArray<FTransform> UControlRigSequencerEditorLibrary::GetLocalControlRigTransforms(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, EMovieSceneTimeUnit TimeUnit)
{
	TArray<FTransform> Values;
	TWeakPtr<ISequencer> WeakSequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("GetLocalControlRigTransforms"));

	if (WeakSequencer.IsValid() && UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, TEXT("GetLocalControlRigTransforms")))
	{
		if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
		{
			const FControlSettingsTopology& ElementSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(Element);
			if (ElementSettings.ControlType != ERigControlType::Transform)
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("GetLocalControlRigTransforms: Control '%s' has the wrong type for this function"), *ControlName.ToString()));
				return Values;
			}
		}
		TArray<FRigControlValue> RigValues;
		if (GetControlRigValues(WeakSequencer.Pin().Get(), ControlRig, ControlName, TimeUnit, Frames, RigValues))
		{
			Values.Reserve(RigValues.Num());
			for (const FRigControlValue& RigValue : RigValues)
			{
				FTransform Value = RigValue.Get<FRigControlValue::FTransform_Float>().ToTransform();
				Values.Add(Value);
			}
		}
	}
	return Values;
}

void UControlRigSequencerEditorLibrary::SetLocalControlRigTransform(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName,
	FFrameNumber Frame, FTransform Value, EMovieSceneTimeUnit TimeUnit, bool bSetKey)
{
	const UMovieScene* MovieScene = UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("SetLocalControlRigTransform"));
	if (MovieScene == nullptr || !UE::ControlRigEditor::Scripting::CheckNotNull(ControlRig, TEXT("SetLocalControlRigTransform"), TEXT("The Control Rig is null")) || !(!bSetKey || UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("SetLocalControlRigTransform")).IsValid()))
	{
		return;
	}


	const UE::Private::FRigSetterContext Setter(ControlRig, ControlName, TEXT("SetLocalControlRigTransform"));
	const FRigControlElement* Control = Setter.GetControl(ERigControlType::Transform);
	if (!Control)
	{
		return;
	}

	const FRigControlModifiedContext Context = UE::Private::GetContext(Frame, MovieScene, TimeUnit, bSetKey);
	if (UE::Private::bIsInteracting)
	{
		FControlRigInteractionScope InteractionScope(ControlRig, Control->GetKey());
		ControlRig->SetControlValue<FRigControlValue::FTransform_Float>(ControlName, Value, true, Context);
		ControlRig->Evaluate_AnyThread();
	}
	else
	{
		ControlRig->SetControlValue<FRigControlValue::FTransform_Float>(ControlName, Value, true, Context);
	}
}

void UControlRigSequencerEditorLibrary::SetLocalControlRigTransforms(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, 
	const TArray<FTransform> Values, EMovieSceneTimeUnit TimeUnit)
{
	const UMovieScene* MovieScene = UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("SetLocalControlRigTransforms"));
	if (MovieScene == nullptr || !UE::ControlRigEditor::Scripting::CheckNotNull(ControlRig, TEXT("SetLocalControlRigTransforms"), TEXT("The Control Rig is null")) || !UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("SetLocalControlRigTransforms")).IsValid())
	{
		return;
	}
	if (Frames.Num() != Values.Num())
	{
		UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("SetLocalControlRigTransforms: %d frames and %d values were given; the counts must match"), Frames.Num(), Values.Num()));
		return;
	}
	
	const UE::Private::FRigSetterContext Setter(ControlRig, ControlName, TEXT("SetLocalControlRigTransforms"));
	const FRigControlElement* Control = Setter.GetControl(ERigControlType::Transform);
	if (!Control)
	{
		return;
	}
	
	const FFrameRate TickResolution = MovieScene->GetTickResolution();
	const FFrameRate DisplayRate = MovieScene->GetDisplayRate();
	
	FRigControlModifiedContext Context;
	Context.SetKey = EControlRigSetKey::Always;
	for (int32 Index = 0; Index < Frames.Num(); ++Index)
	{
		FFrameNumber Frame = Frames[Index];
		if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
		{
			Frame = FFrameRate::TransformTime(FFrameTime(Frame, 0), DisplayRate, TickResolution).RoundToFrame();
		}
		FTransform Value = Values[Index];
		Context.LocalTime = TickResolution.AsSeconds(FFrameTime(Frame));
		ControlRig->SetControlValue<FRigControlValue::FTransform_Float>(ControlName, Value, true, Context);
	}
}

bool UControlRigSequencerEditorLibrary::ImportFBXToControlRigTrack(UWorld* World, ULevelSequence* Sequence, UMovieSceneControlRigParameterTrack* InTrack, UMovieSceneControlRigParameterSection* InSection,
	const TArray<FString>& ControlRigNames,
	UMovieSceneUserImportFBXControlRigSettings* ImportFBXControlRigSettings,
	const FString& ImportFilename)
{
	using namespace UE::ControlRigEditor::Scripting;
	static const TCHAR* FunctionName = TEXT("ImportFBXToControlRigTrack");
	UMovieScene* MovieScene = CheckMovieScene(Sequence, true, FunctionName);
	if (!MovieScene
		|| !CheckAccess(InTrack, true, FunctionName, TEXT("The track is null"))
		|| !CheckNotNull(ImportFBXControlRigSettings, FunctionName, TEXT("The import settings are null")))
	{
		return false;
	}
	if (InTrack->GetTypedOuter<UMovieScene>() != MovieScene || (InSection && InSection->GetTypedOuter<UMovieSceneControlRigParameterTrack>() != InTrack))
	{
		RaiseError(FString::Printf(TEXT("%s: The track and section must belong to level sequence '%s'"), FunctionName, *Sequence->GetName()));
		return false;
	}
	if (!IFileManager::Get().FileExists(*ImportFilename))
	{
		RaiseError(FString::Printf(TEXT("%s: The file '%s' does not exist"), FunctionName, *ImportFilename));
		return false;
	}

	bool bValid = false;
	INodeAndChannelMappings* ChannelMapping = Cast<INodeAndChannelMappings>(InTrack);
	if (ChannelMapping)
	{
		TArray<FRigControlFBXNodeAndChannels>* NodeAndChannels = ChannelMapping->GetNodeAndChannelMappings(InSection);
		TArray<FName> SelectedControls;
		for (const FString& StringName : ControlRigNames)
		{
			FName Name(*StringName);
			SelectedControls.Add(Name);
		}

		bValid = MovieSceneToolHelpers::ImportFBXIntoControlRigChannels(MovieScene, ImportFilename, ImportFBXControlRigSettings,
			NodeAndChannels, SelectedControls, MovieScene->GetTickResolution());
		if (NodeAndChannels)
		{
			delete NodeAndChannels;
		}
	}
	if (!bValid)
	{
		RaiseError(FString::Printf(TEXT("%s: Importing '%s' failed; check that the file is a valid FBX with nodes matching the Control Rig's controls"), FunctionName, *ImportFilename));
	}
	return bValid;
}

bool UControlRigSequencerEditorLibrary::ControlRigCopyVectorParameterCurvesToTransform(UMovieSceneControlRigParameterTrack* InTrack,
	const FName& InControlName, ERigControlType InType)
{
	if (InTrack == nullptr)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("ControlRigCopyVectorParameterCurvesToTransform: The track is null"));
		return false;
	}
	bool bPassed = false;
	for (UMovieSceneSection* Section : InTrack->GetAllSections())
	{
		if (Section)
		{
			UMovieSceneControlRigParameterSection* CRSection = Cast<UMovieSceneControlRigParameterSection>(Section);
			if (CRSection)
			{
				if (CRSection->CopyVectorParameterCurvesToTransform(InControlName, InType))
				{
					bPassed = true;
				}
			}
		}
	}
	if (bPassed == false)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("ControlRigCopyVectorParameterCurvesToTransform: No section had vector parameter curves to convert for that control"));
	}
	return bPassed;
}

bool UControlRigSequencerEditorLibrary::ExportFBXFromControlRigSection(ULevelSequence* Sequence, const UMovieSceneControlRigParameterSection* Section, const UMovieSceneUserExportFBXControlRigSettings* ExportFBXControlRigSettings)
{
	using namespace UE::ControlRigEditor::Scripting;
	static const TCHAR* FunctionName = TEXT("ExportFBXFromControlRigSection");
	if (!CheckMovieScene(Sequence, false, FunctionName)
		|| !CheckAccess(Section, false, FunctionName, TEXT("The section is null"))
		|| !CheckNotNull(ExportFBXControlRigSettings, FunctionName, TEXT("The export settings are null")))
	{
		return false;
	}
	if (!Section->GetControlRig())
	{
		RaiseError(FString::Printf(TEXT("%s: The section has no Control Rig"), FunctionName));
		return false;
	}

	TArray<FName> SelectedControls;
	if (UMovieSceneControlRigParameterTrack* Track = Section->GetTypedOuter<UMovieSceneControlRigParameterTrack>())
	{
		Track->GetSelectedNodes(SelectedControls);
	}

	FMovieSceneSequenceTransform RootToLocalTransform;
	if (IAssetEditorInstance* AssetEditor = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->FindEditorForAsset(Sequence, false))
	{
		if (const ILevelSequenceEditorToolkit* LevelSequenceEditor = static_cast<ILevelSequenceEditorToolkit*>(AssetEditor))
		{
			if (const TSharedPtr<ISequencer> Sequencer = LevelSequenceEditor->GetSequencer())
			{
				RootToLocalTransform = Sequencer->GetFocusedMovieSceneSequenceTransformUnwarped();
			}
		}
	}
	
	if (!MovieSceneToolHelpers::ExportFBXFromControlRigChannels(Section, ExportFBXControlRigSettings, SelectedControls, RootToLocalTransform))
	{
		RaiseError(FString::Printf(TEXT("%s: Exporting the section to FBX failed; check the export file name in the settings"), FunctionName));
		return false;
	}
	return true;
}

static bool LocalCollapseControlRigAnimLayers(UMovieSceneControlRigParameterTrack* InTrack, const FBakingAnimationKeySettings* InSettings, bool bKeyReduce, float Tolerance, const TCHAR* FunctionName)
{
	using namespace UE::ControlRigEditor;
	TSharedPtr<ISequencer> SequencerPtr = SequencerLibraryScripting::RequireSequencer(FunctionName);
	if (!SequencerPtr.IsValid() || !SequencerLibraryScripting::RequireControlRigTrack(InTrack, true, FunctionName))
	{
		return false;
	}
	FBakingAnimationKeySettings CollapseControlsSettings;
	if (InSettings)
	{
		CollapseControlsSettings = *InSettings;
	}
	else
	{
		UMovieSceneSequence* FocusedSequence = SequencerPtr->GetFocusedMovieSceneSequence();
		UMovieScene* FocusedMovieScene = FocusedSequence ? FocusedSequence->GetMovieScene() : nullptr;
		if (!FocusedMovieScene)
		{
			Scripting::RaiseError(FString::Printf(TEXT("%s: Sequencer has no focused sequence"), FunctionName));
			return false;
		}
		const TRange<FFrameNumber> Range = FocusedMovieScene->GetPlaybackRange();
		CollapseControlsSettings.StartFrame = Range.GetLowerBoundValue();
		CollapseControlsSettings.EndFrame = Range.GetUpperBoundValue();
		CollapseControlsSettings.bReduceKeys = bKeyReduce;
		CollapseControlsSettings.Tolerance = Tolerance;
	}
	if (!FControlRigParameterTrackEditor::CollapseAllLayers(SequencerPtr, InTrack, CollapseControlsSettings))
	{
		Scripting::RaiseError(FString::Printf(TEXT("%s: Collapsing the track's sections failed"), FunctionName));
		return false;
	}
	return true;
}

bool UControlRigSequencerEditorLibrary::CollapseControlRigAnimLayersWithSettings(ULevelSequence* InSequence, UMovieSceneControlRigParameterTrack* InTrack, const FBakingAnimationKeySettings& InSettings)
{
	return LocalCollapseControlRigAnimLayers(InTrack, &InSettings, false, 0.0f, TEXT("CollapseControlRigAnimLayersWithSettings"));
}

bool UControlRigSequencerEditorLibrary::CollapseControlRigAnimLayers(ULevelSequence* LevelSequence, UMovieSceneControlRigParameterTrack* InTrack, bool bKeyReduce, float Tolerance)
{
	return LocalCollapseControlRigAnimLayers(InTrack, nullptr, bKeyReduce, Tolerance, TEXT("CollapseControlRigAnimLayers"));
}

bool UControlRigSequencerEditorLibrary::DeleteTimeWarp(UMovieSceneControlRigParameterSection* InSection)
{
	using namespace UE::ControlRigEditor::Scripting;
	if (!CheckAccess(InSection, true, TEXT("DeleteTimeWarp"), TEXT("The section is null")))
	{
		return false;
	}
	if (!InSection->HasTimeWarp())
	{
		RaiseError(TEXT("DeleteTimeWarp: The section has no time warp"));
		return false;
	}
	FScopedTransaction Transaction(LOCTEXT("DeleteTimeWarp", "Delete Time Warp"));
	InSection->DeleteTimeWarp();
	return true;
}

bool UControlRigSequencerEditorLibrary::BakeTimeWarp(UMovieSceneControlRigParameterSection* InSection)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("BakeTimeWarp");
	TSharedPtr<ISequencer> SequencerPtr = SequencerLibraryScripting::RequireSequencer(FunctionName);
	if (!SequencerPtr.IsValid() || !Scripting::CheckAccess(InSection, true, FunctionName, TEXT("The section is null")))
	{
		return false;
	}
	if (!InSection->HasTimeWarp())
	{
		Scripting::RaiseError(FString::Printf(TEXT("%s: The section has no time warp"), FunctionName));
		return false;
	}
	FScopedTransaction Transaction(LOCTEXT("BakeTimeWarp", "Bake Time Warp"));
	if (!FControlRigParameterTrackEditor::BakeTimeWarp(SequencerPtr, InSection))
	{
		Scripting::RaiseError(FString::Printf(TEXT("%s: Baking the time warp failed"), FunctionName));
		return false;
	}
	return true;
}

UMovieSceneScriptingChannel* UControlRigSequencerEditorLibrary::GetSpaceChannel(UMovieSceneSequence* InSequence, UControlRig* ControlRig, FName ControlName, bool bCreateIfNeeded)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("GetSpaceChannel");
	UMovieSceneScriptingChannel* ScriptingChannel = nullptr;
	UMovieScene* MovieScene = Scripting::CheckMovieScene(InSequence, bCreateIfNeeded, FunctionName);
	if (!MovieScene || !SequencerLibraryScripting::RequireControl(ControlRig, ControlName, FunctionName))
	{
		return ScriptingChannel;
	}

	bool bFoundTrack = false;

	const TArray<FMovieSceneBinding>& Bindings = ((const UMovieScene*)MovieScene)->GetBindings();
	bool bRecreateCurves = false;
	TArray<TPair<UControlRig*, FName>> ControlRigPairsToReselect;
	for (const FMovieSceneBinding& Binding : Bindings)
	{
		TArray<UMovieSceneTrack*> Tracks = MovieScene->FindTracks(UMovieSceneControlRigParameterTrack::StaticClass(), Binding.GetObjectGuid(), NAME_None);
		for (UMovieSceneTrack* Track : Tracks)
		{
			UMovieSceneControlRigParameterTrack* ControlRigParameterTrack = Cast<UMovieSceneControlRigParameterTrack>(Track);
			if (ControlRigParameterTrack && ControlRigParameterTrack->GetControlRig() == ControlRig)
			{
				bFoundTrack = true;
				TArray<UMovieSceneSection*> AllSections = ControlRigParameterTrack->GetAllSections();
				if (UMovieSceneControlRigParameterSection* ActiveSection = Cast<UMovieSceneControlRigParameterSection>(AllSections.Num() > 0 ? AllSections[0] : nullptr))
				{
					FSpaceControlNameAndChannel* NameAndChannel = ActiveSection->GetSpaceChannel(ControlName);
					if (NameAndChannel == nullptr && bCreateIfNeeded)
					{
						ControlRig->Modify();
						ActiveSection->AddSpaceChannel(ControlName, true /*ReconstructChannelProxy*/);
						NameAndChannel = ActiveSection->GetSpaceChannel(ControlName);
						//important we don't want the adding of the space channel to be in the undo since we want the channel to stick around if we get undone
						ActiveSection->Modify();
					}

					if (NameAndChannel)
					{
						FMovieSceneChannelProxy& ChannelProxy = ActiveSection->GetChannelProxy();
						TArray<UMovieSceneScriptingChannel*> Channels;
						GetScriptingChannelsForChannel<FMovieSceneControlRigSpaceChannel, UMovieSceneScriptingSpaceChannel>(ChannelProxy, InSequence, ActiveSection, Channels);
						if (Channels.Num() > 0)
						{
							for (UMovieSceneScriptingChannel* Channel : Channels)
							{
								if (Channel)
								{
									FString ChannelName = Channel->ChannelName.ToString();
									FString CName, SpaceName;
									ChannelName.Split(".", &CName, &SpaceName);
									if (NameAndChannel->ControlName == FName(*CName))
									{
										ScriptingChannel = Channel;
										break;
									}
								}
							}
						}
					}
				}
				break;
			}
		}
	}
	if (!bFoundTrack)
	{
		Scripting::RaiseError(FString::Printf(TEXT("%s: Control Rig '%s' has no track in sequence '%s'"), FunctionName, *ControlRig->GetName(), *InSequence->GetName()));
	}
	return ScriptingChannel;
}

bool UControlRigSequencerEditorLibrary::SetControlRigSpace(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const FRigElementKey& InSpaceKey, FFrameNumber InTime, EMovieSceneTimeUnit TimeUnit)
{
	TWeakPtr<ISequencer> WeakSequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("SetControlRigSpace"));
	bool bValid = false;

	if (WeakSequencer.IsValid() && UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("SetControlRigSpace")) && UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, TEXT("SetControlRigSpace")))
	{
		if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
		{
			TSharedPtr<ISequencer>  Sequencer = WeakSequencer.Pin();
			
			constexpr bool bDoNotCreate = false;
			FSpaceChannelAndSection SpaceChannelAndSection = FControlRigSpaceChannelHelpers::FindSpaceChannelAndSectionForControl(ControlRig, ControlName, Sequencer.Get(), bDoNotCreate);
			if (!SpaceChannelAndSection.SpaceChannel)
			{
				// no need to create a space channel if InSpaceKey is the current parent
				const FRigElementKey ControlKey(ControlName, ERigElementType::Control);
				if (ControlRig->GetHierarchy()->GetActiveParent(ControlKey) == InSpaceKey)
				{
					return true;
				}
			}
			
			FScopedTransaction Transaction(LOCTEXT("KeyControlRigSpace", "Key Control Rig Space"));
			SpaceChannelAndSection = FControlRigSpaceChannelHelpers::FindSpaceChannelAndSectionForControl(ControlRig, ControlName, Sequencer.Get(), true /*bCreateIfNeeded*/);
			if (SpaceChannelAndSection.SpaceChannel)
			{
				if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
				{
					InTime = FFrameRate::TransformTime(FFrameTime(InTime, 0), LevelSequence->GetMovieScene()->GetDisplayRate(), LevelSequence->GetMovieScene()->GetTickResolution()).RoundToFrame();
				}
				FKeyHandle Handle = FControlRigSpaceChannelHelpers::SequencerKeyControlRigSpaceChannel(ControlRig, Sequencer.Get(), SpaceChannelAndSection.SpaceChannel, SpaceChannelAndSection.SectionToKey, InTime, ControlRig->GetHierarchy(), Element->GetKey(), InSpaceKey);
				bValid = Handle != FKeyHandle::Invalid();
				if (!bValid)
				{
					UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("SetControlRigSpace: Keying space '%s' on control '%s' failed; the space must be a valid parent that does not create a cycle"),
						*InSpaceKey.ToString(), *ControlName.ToString()));
				}
			}
			else
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("SetControlRigSpace: Failed to create a space channel for control '%s'"), *ControlName.ToString()));
				return false;
			}
		}
		else
		{
			UE::ControlRigEditor::Scripting::RaiseError(TEXT("SetControlRigSpace: Can not find Control with that Name"));
			return false;
		}
	}
	return bValid;
}


bool UControlRigSequencerEditorLibrary::SpaceCompensate(UControlRig* InControlRig, FFrameNumber InTime, EMovieSceneTimeUnit TimeUnit)
{
	using namespace UE::ControlRigEditor;
	TWeakPtr<ISequencer> WeakSequencer = SequencerLibraryScripting::RequireSequencer(TEXT("SpaceCompensate"));
	if (WeakSequencer.IsValid() && Scripting::CheckAccess(InControlRig, true, TEXT("SpaceCompensate"), TEXT("The Control Rig is null")))
	{
		if (!FControlRigSpaceChannelHelpers::GetControlRigSection(WeakSequencer.Pin().Get(), InControlRig))
		{
			Scripting::RaiseError(FString::Printf(TEXT("SpaceCompensate: Control Rig '%s' has no section in the open sequence"), *InControlRig->GetName()));
			return false;
		}
		TSharedPtr<ISequencer>  Sequencer = WeakSequencer.Pin();
		TOptional<FFrameNumber> OptionalTime;
		if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
		{
			const FFrameRate TickResolution = Sequencer->GetFocusedTickResolution();
			const FFrameRate& FrameRate = Sequencer->GetFocusedDisplayRate();
			OptionalTime = FFrameRate::TransformTime(FFrameTime(InTime, 0), FrameRate, TickResolution).RoundToFrame();
		}
		else
		{
			OptionalTime = InTime;
		}
		FScopedTransaction Transaction(LOCTEXT("SpacecCompensate", "Space Compensate"));
		// compensate spaces
		if (UMovieSceneControlRigParameterSection* CRSection = FControlRigSpaceChannelHelpers::GetControlRigSection(Sequencer.Get(), InControlRig))
		{
			// compensate spaces
			FControlRigSpaceChannelHelpers::CompensateIfNeeded(
				InControlRig, Sequencer.Get(), CRSection,
				OptionalTime, true /*comp previous*/);
		}
		return true;
	}
	return false;
}

bool UControlRigSequencerEditorLibrary::SpaceCompensateAll(UControlRig* InControlRig)
{
	using namespace UE::ControlRigEditor;
	TWeakPtr<ISequencer> WeakSequencer = SequencerLibraryScripting::RequireSequencer(TEXT("SpaceCompensateAll"));
	TSharedPtr<ISequencer>  Sequencer = WeakSequencer.Pin();
	if (WeakSequencer.IsValid() && Scripting::CheckAccess(InControlRig, true, TEXT("SpaceCompensateAll"), TEXT("The Control Rig is null")))
	{
		TOptional<FFrameNumber> OptionalTime;
		FScopedTransaction Transaction(LOCTEXT("SpacecCompensateAll", "Space Compensate All"));
		// compensate spaces
		if (UMovieSceneControlRigParameterSection* CRSection = FControlRigSpaceChannelHelpers::GetControlRigSection(Sequencer.Get(), InControlRig))
		{
			// compensate spaces
			FControlRigSpaceChannelHelpers::CompensateIfNeeded(
				InControlRig, Sequencer.Get(), CRSection,
				OptionalTime, true /*comp previous*/);
		}
		return true;
	}
	return false;
}

bool UControlRigSequencerEditorLibrary::BakeControlRigSpace(ULevelSequence* InSequence, UControlRig* InControlRig, const TArray<FName>& InControlNames, FRigSpacePickerBakeSettings InSettings, EMovieSceneTimeUnit TimeUnit)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("BakeControlRigSpace");
	TWeakPtr<ISequencer> WeakSequencer = SequencerLibraryScripting::RequireSequencer(FunctionName);
	bool bValid = false;
	if (!WeakSequencer.IsValid() || !Scripting::CheckAccess(InControlRig, true, FunctionName, TEXT("The Control Rig is null")))
	{
		return false;
	}
	if (InControlNames.Num() == 0)
	{
		Scripting::RaiseError(FString::Printf(TEXT("%s: InControlNames is empty"), FunctionName));
		return false;
	}
	{
		TArray<FString> MissingControls;
		TArray<FString> ControlsWithoutSpaceChannel;
		for (const FName& ControlName : InControlNames)
		{
			if (!InControlRig->FindControl(ControlName))
			{
				MissingControls.Add(ControlName.ToString());
			}
			else if (!FControlRigSpaceChannelHelpers::FindSpaceChannelAndSectionForControl(InControlRig, ControlName, WeakSequencer.Pin().Get(), false /*bCreateIfNeeded*/).SpaceChannel)
			{
				ControlsWithoutSpaceChannel.Add(ControlName.ToString());
			}
		}
		if (MissingControls.Num() > 0)
		{
			Scripting::RaiseError(FString::Printf(TEXT("%s: Controls do not exist on Control Rig '%s': %s"), FunctionName, *InControlRig->GetName(), *FString::Join(MissingControls, TEXT(", "))));
			return false;
		}
		if (ControlsWithoutSpaceChannel.Num() > 0)
		{
			Scripting::RaiseError(FString::Printf(TEXT("%s: Controls have no space channel; key a space with SetControlRigSpace first: %s"), FunctionName, *FString::Join(ControlsWithoutSpaceChannel, TEXT(", "))));
			return false;
		}
	}
	{
		TSharedPtr<ISequencer>  Sequencer = WeakSequencer.Pin();
		const FFrameRate TickResolution = Sequencer->GetFocusedTickResolution();
		const FFrameRate& FrameRate = Sequencer->GetFocusedDisplayRate();
		FFrameNumber FrameRateInFrameNumber = TickResolution.AsFrameNumber(FrameRate.AsInterval());
		if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
		{
			InSettings.Settings.StartFrame = FFrameRate::TransformTime(FFrameTime(InSettings.Settings.StartFrame, 0), FrameRate, TickResolution).RoundToFrame();
			InSettings.Settings.EndFrame = FFrameRate::TransformTime(FFrameTime(InSettings.Settings.EndFrame, 0), FrameRate, TickResolution).RoundToFrame();
		}

		FScopedTransaction Transaction(LOCTEXT("BakeControlToSpace", "Bake Control In Space"));
		for (const FName& ControlName : InControlNames)
		{
			if (FRigControlElement* Element = InControlRig->FindControl(ControlName))
			{
				FSpaceChannelAndSection SpaceChannelAndSection = FControlRigSpaceChannelHelpers::FindSpaceChannelAndSectionForControl(InControlRig, ControlName, Sequencer.Get(), false /*bCreateIfNeeded*/);
				if (SpaceChannelAndSection.SpaceChannel)
				{
					FControlRigSpaceChannelHelpers::SequencerBakeControlInSpace(InControlRig, Sequencer.Get(), SpaceChannelAndSection.SpaceChannel, SpaceChannelAndSection.SectionToKey,
						InControlRig->GetHierarchy(), Element->GetKey(), InSettings);
				}
			}
		}
		bValid = true;
	}
	return bValid;
}

bool UControlRigSequencerEditorLibrary::DeleteControlRigSpace(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber InTime, EMovieSceneTimeUnit TimeUnit)
{
	TWeakPtr<ISequencer> WeakSequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("DeleteControlRigSpace"));
	bool bValid = false;

	if (WeakSequencer.IsValid() && UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("DeleteControlRigSpace")) && UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, TEXT("DeleteControlRigSpace")))
	{
		if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
		{
			TSharedPtr<ISequencer>  Sequencer = WeakSequencer.Pin();
			FSpaceChannelAndSection SpaceChannelAndSection = FControlRigSpaceChannelHelpers::FindSpaceChannelAndSectionForControl(ControlRig, ControlName, Sequencer.Get(), false /*bCreateIfNeeded*/);
			if (SpaceChannelAndSection.SpaceChannel)
			{

				if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
				{
					InTime = FFrameRate::TransformTime(FFrameTime(InTime, 0), LevelSequence->GetMovieScene()->GetDisplayRate(), LevelSequence->GetMovieScene()->GetTickResolution()).RoundToFrame();
				}
				UMovieSceneControlRigParameterSection* ParamSection = Cast<UMovieSceneControlRigParameterSection>(SpaceChannelAndSection.SectionToKey);


				TArray<FFrameNumber> OurKeyTimes;
				TArray<FKeyHandle> OurKeyHandles;
				TRange<FFrameNumber> CurrentFrameRange;
				CurrentFrameRange.SetLowerBound(TRangeBound<FFrameNumber>(InTime));
				CurrentFrameRange.SetUpperBound(TRangeBound<FFrameNumber>(InTime));
				TMovieSceneChannelData<FMovieSceneControlRigSpaceBaseKey> ChannelInterface = SpaceChannelAndSection.SpaceChannel->GetData();
				ChannelInterface.GetKeys(CurrentFrameRange, &OurKeyTimes, &OurKeyHandles);
				if (OurKeyHandles.Num() > 0)
				{
					FScopedTransaction DeleteKeysTransaction(LOCTEXT("DeleteSpaceChannelKeys_Transaction", "Delete Space Channel Keys"));
					ParamSection->TryModify();
					SpaceChannelAndSection.SpaceChannel->DeleteKeys(OurKeyHandles);
					WeakSequencer.Pin()->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::TrackValueChanged);
					bValid = true;
				}
				else
				{
					UE::ControlRigEditor::Scripting::RaiseError(TEXT("DeleteControlRigSpace: No space key exists at that time"));
					return false;
				}
			}
			else
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("DeleteControlRigSpace: Control '%s' has no space channel; key a space with SetControlRigSpace first"), *ControlName.ToString()));
				return false;
			}
		}
		else
		{
			UE::ControlRigEditor::Scripting::RaiseError(TEXT("DeleteControlRigSpace: Can not find Control with that Name"));
			return false;
		}
	}
	return bValid;
}

bool UControlRigSequencerEditorLibrary::MoveControlRigSpace(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber InTime, FFrameNumber InNewTime, EMovieSceneTimeUnit TimeUnit)
{
	TWeakPtr<ISequencer> WeakSequencer = UE::ControlRigEditor::SequencerLibraryScripting::RequireFocusedSequencer(LevelSequence, TEXT("MoveControlRigSpace"));
	bool bValid = false;

	if (WeakSequencer.IsValid() && UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("MoveControlRigSpace")) && UE::ControlRigEditor::SequencerLibraryScripting::RequireControl(ControlRig, ControlName, TEXT("MoveControlRigSpace")))
	{
		if (FRigControlElement* Element = ControlRig->FindControl(ControlName))
		{
			TSharedPtr<ISequencer>  Sequencer = WeakSequencer.Pin();
			FSpaceChannelAndSection SpaceChannelAndSection = FControlRigSpaceChannelHelpers::FindSpaceChannelAndSectionForControl(ControlRig, ControlName, Sequencer.Get(), false /*bCreateIfNeeded*/);
			if (SpaceChannelAndSection.SpaceChannel)
			{

				if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
				{
					InTime = FFrameRate::TransformTime(FFrameTime(InTime, 0), LevelSequence->GetMovieScene()->GetDisplayRate(), LevelSequence->GetMovieScene()->GetTickResolution()).RoundToFrame();
					InNewTime = FFrameRate::TransformTime(FFrameTime(InNewTime, 0), LevelSequence->GetMovieScene()->GetDisplayRate(), LevelSequence->GetMovieScene()->GetTickResolution()).RoundToFrame();
				}
				UMovieSceneControlRigParameterSection* ParamSection = Cast<UMovieSceneControlRigParameterSection>(SpaceChannelAndSection.SectionToKey);

				TArray<FFrameNumber> OurKeyTimes;
				TArray<FKeyHandle> OurKeyHandles;
				TRange<FFrameNumber> CurrentFrameRange;
				CurrentFrameRange.SetLowerBound(TRangeBound<FFrameNumber>(InTime));
				CurrentFrameRange.SetUpperBound(TRangeBound<FFrameNumber>(InTime));
				TMovieSceneChannelData<FMovieSceneControlRigSpaceBaseKey> ChannelInterface = SpaceChannelAndSection.SpaceChannel->GetData();
				ChannelInterface.GetKeys(CurrentFrameRange, &OurKeyTimes, &OurKeyHandles);
				if (OurKeyHandles.Num() > 0)
				{
					FScopedTransaction MoveKeys(LOCTEXT("MoveSpaceChannelKeys_Transaction", "Move Space Channel Keys"));
					ParamSection->TryModify();
					TArray<FFrameNumber> NewKeyTimes;
					NewKeyTimes.Add(InNewTime);
					SpaceChannelAndSection.SpaceChannel->SetKeyTimes(OurKeyHandles, NewKeyTimes);
					WeakSequencer.Pin()->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::TrackValueChanged);
					bValid = true;
				}
				else
				{
					UE::ControlRigEditor::Scripting::RaiseError(TEXT("MoveControlRigSpace: No space key exists at that time"));
					return false;
				}
			}
			else
			{
				UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("MoveControlRigSpace: Control '%s' has no space channel; key a space with SetControlRigSpace first"), *ControlName.ToString()));
				return false;
			}
		}
		else
		{
			UE::ControlRigEditor::Scripting::RaiseError(TEXT("MoveControlRigSpace: Can not find Control with that Name"));
			return false;
		}
	}
	return bValid;
}
bool UControlRigSequencerEditorLibrary::ReplaceControlRig(UMovieSceneTrack* InTrack, UControlRig* InControlRig)
{
	if (InControlRig == nullptr || InTrack == nullptr)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("ReplaceControlRig: The Control Rig and the track must not be null"));
		return false;
	}
	if (UMovieSceneControlRigParameterTrack* CRTrack = Cast<UMovieSceneControlRigParameterTrack>(InTrack))
	{
		if (CRTrack->GetControlRig() != InControlRig)
		{
			CRTrack->Modify();
			CRTrack->ReplaceControlRig(InControlRig, true /*RecreateChannels*/);
		}
		else
		{
			UE::ControlRigEditor::Scripting::RaiseError(TEXT("ReplaceControlRig: That Control Rig is already on the track"));
			return false;
		}
	}
	else
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("ReplaceControlRig: The track is not a Control Rig track"));
		return false;
	}
	return true;
}

bool UControlRigSequencerEditorLibrary::RenameControlRigControlChannels(ULevelSequence* LevelSequence, UControlRig* ControlRig, const TArray<FName>& InOldControlNames, const TArray<FName>& InNewControlNames)
{
	if (LevelSequence == nullptr || ControlRig == nullptr)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("RenameControlRigControlChannels: The level sequence and Control Rig must not be null"));
		return false;
	}
	if (InOldControlNames.Num() != InNewControlNames.Num() || InOldControlNames.Num() < 1)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("RenameControlRigControlChannels: InOldControlNames and InNewControlNames must be non-empty and the same length"));
		return false;
	}
	for (const FName& NewName : InNewControlNames)
	{
		if (ControlRig->FindControl(NewName) == nullptr)
		{
			const FString StringName = NewName.ToString();
			UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("RenameControlRigControlChannels: New control name '%s' does not exist on the Control Rig"), *(StringName)));
			return false;
		}
	}
	bool bValid = false;

	const UMovieScene* MovieScene = UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("RenameControlRigControlChannels"));
	if (MovieScene)
	{
		const TArray<FMovieSceneBinding>& Bindings = MovieScene->GetBindings();
		for (const FMovieSceneBinding& Binding : Bindings)
		{
			TArray<UMovieSceneTrack*> Tracks = MovieScene->FindTracks(UMovieSceneControlRigParameterTrack::StaticClass(), Binding.GetObjectGuid(), NAME_None);
			for (UMovieSceneTrack* AnyOleTrack : Tracks)
			{
				UMovieSceneControlRigParameterTrack* Track = Cast<UMovieSceneControlRigParameterTrack>(AnyOleTrack);
				if (Track && Track->GetControlRig() == ControlRig)
				{
					Track->Modify();
					bValid = true;
					for (int32 Index = 0; Index < InOldControlNames.Num(); ++Index)
					{
						Track->RenameParameterName(InOldControlNames[Index], InNewControlNames[Index]);
					}
				}
			}
		}
		if (!bValid)
		{
			UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("RenameControlRigControlChannels: Control Rig '%s' has no track in level sequence '%s'"), *ControlRig->GetName(), *LevelSequence->GetName()));
		}
	}
	return bValid;
}

FRigElementKey UControlRigSequencerEditorLibrary::GetDefaultParentKey()
{
	return URigHierarchy::GetDefaultParentKey();
}

FRigElementKey UControlRigSequencerEditorLibrary::GetWorldSpaceReferenceKey()
{
	return URigHierarchy::GetWorldSpaceReferenceKey();
}

void UControlRigSequencerEditorLibrary::SetControlRigPriorityOrder(UMovieSceneTrack* InTrack, int32 PriorityOrder)
{
	UMovieSceneControlRigParameterTrack* ParameterTrack = UE::ControlRigEditor::SequencerLibraryScripting::RequireControlRigTrack(InTrack, true, TEXT("SetControlRigPriorityOrder"));
	if (!ParameterTrack)
	{
		return;
	}

	ParameterTrack->SetPriorityOrder(PriorityOrder);
}

int32 UControlRigSequencerEditorLibrary::GetControlRigPriorityOrder(UMovieSceneTrack* InTrack)
{
	UMovieSceneControlRigParameterTrack* ParameterTrack = UE::ControlRigEditor::SequencerLibraryScripting::RequireControlRigTrack(InTrack, false, TEXT("GetControlRigPriorityOrder"));
	if (!ParameterTrack)
	{
		return INDEX_NONE;
	}
	return 	ParameterTrack->GetPriorityOrder();

}

bool UControlRigSequencerEditorLibrary::GetControlsMask(UMovieSceneSection* InSection, FName ControlName)
{
	UMovieSceneControlRigParameterSection* ParameterSection = UE::ControlRigEditor::SequencerLibraryScripting::RequireControlRigSection(InSection, false, TEXT("GetControlsMask"));
	if (!ParameterSection)
	{
		return false;
	}
	
	UControlRig* ControlRig = Cast<UControlRig>(ParameterSection->GetControlRig());
	if (!ControlRig)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("GetControlsMask: The section has no Control Rig"));
		return false;
	}
	return ParameterSection->GetControlNameMask(ControlName);
}

void UControlRigSequencerEditorLibrary::SetControlsMask(UMovieSceneSection* InSection, const TArray<FName>& ControlNames, bool bVisible)
{
	UMovieSceneControlRigParameterSection* ParameterSection = UE::ControlRigEditor::SequencerLibraryScripting::RequireControlRigSection(InSection, true, TEXT("SetControlsMask"));
	if (!ParameterSection)
	{
		return;
	}

	UControlRig* ControlRig = Cast<UControlRig>(ParameterSection->GetControlRig());
	if (!ControlRig)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("SetControlsMask: The section has no Control Rig"));
		return;
	}

	ParameterSection->Modify();
	constexpr bool bReconstructChannelProxy = false;
	for (const FName& ControlName : ControlNames)
	{
		ParameterSection->SetControlNameMask(ControlName, bVisible, bReconstructChannelProxy);
	}
	ParameterSection->ReconstructChannelProxy();

	
}

void UControlRigSequencerEditorLibrary::ClearSelection()
{
	FControlRigEditMode* ControlRigEditMode = UE::ControlRigEditor::SequencerLibraryScripting::RequireAnimationMode(TEXT("ClearSelection"));
	if (ControlRigEditMode)
	{
		ControlRigEditMode->ClearSelection();
	}
}

void UControlRigSequencerEditorLibrary::FrameSelection()
{
	FControlRigEditMode* ControlRigEditMode = UE::ControlRigEditor::SequencerLibraryScripting::RequireAnimationMode(TEXT("FrameSelection"));
	if (ControlRigEditMode)
	{
		ControlRigEditMode->FrameSelection();
	}
}

void UControlRigSequencerEditorLibrary::SelectMirroredControls()
{
	FControlRigEditMode* ControlRigEditMode = UE::ControlRigEditor::SequencerLibraryScripting::RequireAnimationMode(TEXT("SelectMirroredControls"));
	if (ControlRigEditMode)
	{
		ControlRigEditMode->SelectMirroredControls();
	}
}

void UControlRigSequencerEditorLibrary::AddMirroredControlsToSelection()
{
	FControlRigEditMode* ControlRigEditMode = UE::ControlRigEditor::SequencerLibraryScripting::RequireAnimationMode(TEXT("AddMirroredControlsToSelection"));
	if (ControlRigEditMode)
	{
		ControlRigEditMode->AddMirroredControlsToSelection();
	}
}

void UControlRigSequencerEditorLibrary::MirrorSelectedControls()
{
	FControlRigEditMode* ControlRigEditMode = UE::ControlRigEditor::SequencerLibraryScripting::RequireAnimationMode(TEXT("MirrorSelectedControls"));
	if (ControlRigEditMode)
	{
		ControlRigEditMode->MirrorSelectedControls();
	}
}

void UControlRigSequencerEditorLibrary::ZeroTransforms(bool bSelectionOnly, bool bIncludeChannels)
{
	FControlRigEditMode* ControlRigEditMode = UE::ControlRigEditor::SequencerLibraryScripting::RequireAnimationMode(TEXT("ZeroTransforms"));
	if (ControlRigEditMode)
	{
		ControlRigEditMode->ZeroTransforms(bSelectionOnly, bIncludeChannels);
	}
}

void UControlRigSequencerEditorLibrary::InvertInputPose(bool bSelectionOnly, bool bIncludeChannels)
{
	FControlRigEditMode* ControlRigEditMode = UE::ControlRigEditor::SequencerLibraryScripting::RequireAnimationMode(TEXT("InvertInputPose"));
	if (ControlRigEditMode)
	{
		ControlRigEditMode->InvertInputPose(bSelectionOnly, bIncludeChannels);
	}
}

void UControlRigSequencerEditorLibrary::MirrorUnselectedControls()
{
	FControlRigEditMode* ControlRigEditMode = UE::ControlRigEditor::SequencerLibraryScripting::RequireAnimationMode(TEXT("MirrorUnselectedControls"));
	if (ControlRigEditMode)
	{
		ControlRigEditMode->MirrorUnselectedControls();
	}
}

void UControlRigSequencerEditorLibrary::OpenPoseLibraryTab()
{
	FControlRigEditMode* ControlRigEditMode = UE::ControlRigEditor::SequencerLibraryScripting::RequireAnimationMode(TEXT("OpenPoseLibraryTab"));
	if (ControlRigEditMode)
	{
		ControlRigEditMode->OpenPoseLibraryTab();
	}
}

void UControlRigSequencerEditorLibrary::ClosePoseLibraryTab()
{
	FControlRigEditMode* ControlRigEditMode = UE::ControlRigEditor::SequencerLibraryScripting::RequireAnimationMode(TEXT("ClosePoseLibraryTab"));
	if (ControlRigEditMode)
	{
		ControlRigEditMode->ClosePoseLibraryTab();
	}
}

void UControlRigSequencerEditorLibrary::KeyControls(UMovieSceneSection* InSection, const TArray<FName>& ControlNames)
{
	TSharedPtr<ISequencer> Sequencer = GetSequencerFromAsset();
	if (Sequencer.IsValid() == false)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("KeyControls: No level sequence is open in Sequencer"));
		return;
	}
	FFrameNumber FrameNumber = Sequencer->GetLocalTime().Time.GetFrame();
	TArray<FFrameNumber> Frames;
	Frames.Add(FrameNumber);
	UControlRigSequencerEditorLibrary::KeyControlsAtFrames(InSection, ControlNames, Frames, EMovieSceneTimeUnit::TickResolution);
}

void UControlRigSequencerEditorLibrary::KeyControlsAtFrames(UMovieSceneSection* InSection, const TArray<FName>& ControlNames, const TArray<FFrameNumber>& InTimes, EMovieSceneTimeUnit TimeUnit)
{
	using namespace UE::AIE;
	using namespace UE::MovieScene;
	using namespace UE::Sequencer;

	UMovieSceneControlRigParameterSection* ParameterSection = Cast<UMovieSceneControlRigParameterSection>(InSection);
	if (!ParameterSection)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("KeyControlsAtFrames: The section is not a Control Rig section"));
		return;
	}

	UControlRig* ControlRig = Cast<UControlRig>(ParameterSection->GetControlRig());
	if (!ControlRig)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("KeyControlsAtFrames: The section has no Control Rig"));
		return;
	}

	TSharedPtr<ISequencer> Sequencer = ULevelSequenceEditorBlueprintLibrary::GetCurrentLevelSequence() ? GetSequencerFromAsset() : nullptr;
	if (Sequencer.IsValid() == false)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("KeyControlsAtFrames: No level sequence is open in Sequencer"));
		return;
	}
	if (!UE::ControlRigEditor::Scripting::CheckAccess(ParameterSection, true, TEXT("KeyControlsAtFrames"), TEXT("The section is null")))
	{
		return;
	}
	if (InTimes.Num() == 0)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("KeyControlsAtFrames: AtTimes is empty"));
		return;
	}
	{
		TArray<FString> MissingControls;
		for (const FName& ControlName : ControlNames)
		{
			if (!ControlRig->FindControl(ControlName))
			{
				MissingControls.Add(ControlName.ToString());
			}
		}
		if (MissingControls.Num() > 0)
		{
			UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("KeyControlsAtFrames: Controls do not exist on Control Rig '%s': %s"), *ControlRig->GetName(), *FString::Join(MissingControls, TEXT(", "))));
			return;
		}
	}
	const FScopedTransaction Transaction(LOCTEXT("KeyControlFrames_Transaction", "Key Controls"));

	ParameterSection->Modify();
	EMovieSceneKeyInterpolation DefaultInterpolation = Sequencer->GetKeyInterpolation();
	FMovieSceneChannelProxy& ChannelProxy = InSection->GetChannelProxy();

	FFrameRate TickResolution = Sequencer->GetFocusedTickResolution();
	FFrameRate DisplayRate = Sequencer->GetFocusedDisplayRate();

	for (FFrameNumber FrameNumber : InTimes)
	{
		if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
		{
			FrameNumber = FFrameRate::TransformTime(FFrameTime(FrameNumber, 0), DisplayRate, TickResolution).RoundToFrame();
		}

		for (const FName& ControlName : ControlNames)
		{
			if (FRigControlElement* Control = ControlRig->FindControl(ControlName))
			{
				int32 StartIndex = 0, EndIndex = 0;
				if (FControlRigKeys::GetStartEndIndicesForControl(ParameterSection, Control, StartIndex, EndIndex))
				{
					FControlRigInteractionScope InteractionScope(ControlRig, Control->GetKey());

					const FControlSettingsTopology& ControlSettings = ControlRig->GetHierarchy()->GetControlSettingsTopology(Control);
					switch (ControlSettings.ControlType)
					{
						case ERigControlType::Bool:
						{
							if (const FMovieSceneChannelEntry* ChannelEntry = ChannelProxy.FindEntry(FMovieSceneBoolChannel::StaticStruct()->GetFName()))
							{
								TArrayView<FMovieSceneBoolChannel*> Channels = ParameterSection->GetChannelProxy().GetChannels<FMovieSceneBoolChannel>();
								SetCurrentKeys<FMovieSceneBoolChannel, bool>(Channels, StartIndex, EndIndex, DefaultInterpolation, FrameNumber);
							}
							break;
						}
						case ERigControlType::Integer:
						{
							if (ControlSettings.ControlEnum)
							{
								if (const FMovieSceneChannelEntry* ChannelEntry = ChannelProxy.FindEntry(FMovieSceneByteChannel::StaticStruct()->GetFName()))
								{
									TArrayView<FMovieSceneByteChannel*> Channels = ParameterSection->GetChannelProxy().GetChannels<FMovieSceneByteChannel>();
									SetCurrentKeys<FMovieSceneByteChannel, uint8>(Channels, StartIndex, EndIndex, DefaultInterpolation, FrameNumber);
								}
							}
							else
							{
								if (const FMovieSceneChannelEntry* ChannelEntry = ChannelProxy.FindEntry(FMovieSceneIntegerChannel::StaticStruct()->GetFName()))
								{
									TArrayView<FMovieSceneIntegerChannel*> Channels = ParameterSection->GetChannelProxy().GetChannels<FMovieSceneIntegerChannel>();
									SetCurrentKeys<FMovieSceneIntegerChannel, int32>(Channels, StartIndex, EndIndex, DefaultInterpolation, FrameNumber);
								}

							}
							break;
						}
						case ERigControlType::Float:
						case ERigControlType::ScaleFloat:
						case ERigControlType::Vector2D:
						case ERigControlType::Position:
						case ERigControlType::Scale:
						case ERigControlType::Rotator:
						case ERigControlType::Transform:
						case ERigControlType::TransformNoScale:
						case ERigControlType::EulerTransform:
						default:
						{
							if (const FMovieSceneChannelEntry* ChannelEntry = ChannelProxy.FindEntry(FMovieSceneFloatChannel::StaticStruct()->GetFName()))
							{
								TArrayView<FMovieSceneFloatChannel*> Channels = ParameterSection->GetChannelProxy().GetChannels<FMovieSceneFloatChannel>();
								SetCurrentKeys<FMovieSceneFloatChannel, float>(Channels, StartIndex, EndIndex, DefaultInterpolation, FrameNumber);
							}
							break;
						}
					}
				}
			}
		}
	}
	Sequencer->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::TrackValueChanged);
}

void UControlRigSequencerEditorLibrary::ShowAllControls(UMovieSceneSection* InSection)
{
	UMovieSceneControlRigParameterSection* ParameterSection = Cast<UMovieSceneControlRigParameterSection>(InSection);
	if (!ParameterSection)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("ShowAllControls: The section is not a Control Rig section"));
		return;
	}

	ParameterSection->Modify();
	ParameterSection->FillControlNameMask(true);
}

void UControlRigSequencerEditorLibrary::HideAllControls(UMovieSceneSection* InSection)
{
	UMovieSceneControlRigParameterSection* ParameterSection = Cast<UMovieSceneControlRigParameterSection>(InSection);
	if (!ParameterSection)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("HideAllControls: The section is not a Control Rig section"));
		return;
	}

	ParameterSection->Modify();
	ParameterSection->FillControlNameMask(false);
}

bool UControlRigSequencerEditorLibrary::IsFKControlRig(UControlRig* InControlRig)
{
	return UE::ControlRigEditor::Scripting::CheckNotNull(InControlRig, TEXT("IsFKControlRig"), TEXT("The Control Rig is null")) && InControlRig->IsA<UFKControlRig>();
}

bool UControlRigSequencerEditorLibrary::IsLayeredControlRig(UControlRig* InControlRig)
{
	return UE::ControlRigEditor::Scripting::CheckNotNull(InControlRig, TEXT("IsLayeredControlRig"), TEXT("The Control Rig is null")) && InControlRig->IsAdditive();
}

bool UControlRigSequencerEditorLibrary::MarkLayeredModeOnTrackDisplay(UMovieSceneControlRigParameterTrack* InTrack)
{
	if (!InTrack)
	{
		FFrame::KismetExecutionMessage(TEXT("Invalid track"), ELogVerbosity::Error);
		return false;
	}

	UControlRig* ControlRig = InTrack->GetControlRig();
	if (!ControlRig)
	{
		FFrame::KismetExecutionMessage(TEXT("Track does not have a control rig"), ELogVerbosity::Error);
		return false;
	}

	if (ControlRig->IsAdditive())
	{
		InTrack->SetColorTint(UMovieSceneControlRigParameterTrack::LayeredRigTrackColor);
	}
	else
	{
		InTrack->SetColorTint(UMovieSceneControlRigParameterTrack::AbsoluteRigTrackColor);
	}

	return true;
}

bool UControlRigSequencerEditorLibrary::SetControlRigLayeredMode(UMovieSceneControlRigParameterTrack* InTrack, bool bSetIsLayered)
{
	if (!InTrack)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("SetControlRigLayeredMode: The track is null"));
		return false;
	}

	UControlRig* ControlRig = InTrack->GetControlRig();
	if (!ControlRig)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("SetControlRigLayeredMode: The track has no Control Rig"));
		return false;
	}

	if (ControlRig->IsAdditive() == bSetIsLayered)
	{
		if(bSetIsLayered)
		{
			UE::ControlRigEditor::Scripting::RaiseError(TEXT("SetControlRigLayeredMode: The Control Rig is already in layered mode"));
		}
		else
		{
			UE::ControlRigEditor::Scripting::RaiseError(TEXT("SetControlRigLayeredMode: The Control Rig is already in absolute mode"));
		}
		return false;
	}
	if (bSetIsLayered && !ControlRig->IsA<UFKControlRig>() && !ControlRig->SupportsBackwardsSolve())
	{
		UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("SetControlRigLayeredMode: A layered Control Rig requires a backwards solve event, which '%s' does not have"), *ControlRig->GetName()));
		return false;
	}

	const FScopedTransaction Transaction(LOCTEXT("ConvertToLayeredControlRig_Transaction", "Convert to Layered Control Rig"));
	InTrack->Modify();
	ControlRig->Modify();

	if (UFKControlRig* FKRig = Cast<UFKControlRig>(ControlRig))
	{
		FKRig->SetApplyMode(bSetIsLayered ? EControlRigFKRigExecuteMode::Additive : EControlRigFKRigExecuteMode::Replace);
	}
	else
	{
		ControlRig->ClearPoseBeforeBackwardsSolve();
		ControlRig->ResetControlValues();
		ControlRig->SetIsAdditive(bSetIsLayered);

		ControlRig->Evaluate_AnyThread();
	}

	FString ObjectName = ControlRig->GetClass()->GetName(); //GetDisplayNameText().ToString();
	ObjectName.RemoveFromEnd(TEXT("_C"));
	InTrack->SetTrackName(FName(*ObjectName));
	
	MarkLayeredModeOnTrackDisplay(InTrack);

	FControlRigEditMode* ControlRigEditMode = IsRunningCommandlet() ? nullptr : static_cast<FControlRigEditMode*>(GLevelEditorModeTools().GetActiveMode(FControlRigEditMode::ModeName));
	if (ControlRigEditMode)
	{
		ControlRigEditMode->ZeroTransforms(false, true, ControlRig);
	}

	for (UMovieSceneSection* Section : InTrack->GetAllSections())
	{
		if (Section)
		{
			UMovieSceneControlRigParameterSection* CRSection = Cast<UMovieSceneControlRigParameterSection>(Section);
			if (CRSection)
			{
				Section->Modify();
				CRSection->ClearAllParameters();
				CRSection->RecreateWithThisControlRig(CRSection->GetControlRig(), true);
			}
		}
	}

	TWeakPtr<ISequencer> WeakSequencer = GetSequencerFromAsset();
	if (WeakSequencer.IsValid())
	{
		WeakSequencer.Pin()->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::MovieSceneStructureItemsChanged);
	}

	return true;
}

EControlRigFKRigExecuteMode UControlRigSequencerEditorLibrary::GetFKControlRigApplyMode(UControlRig* InControlRig)
{
	EControlRigFKRigExecuteMode ApplyMode = EControlRigFKRigExecuteMode::Direct;
	if (!UE::ControlRigEditor::Scripting::CheckNotNull(InControlRig, TEXT("GetFKControlRigApplyMode"), TEXT("The Control Rig is null")))
	{
		return ApplyMode;
	}
	if (UFKControlRig* FKRig = Cast<UFKControlRig>(InControlRig))
	{
		ApplyMode = FKRig->GetApplyMode();
	}
	else
	{
		UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("GetFKControlRigApplyMode: Control Rig '%s' is not an FK Control Rig"), *InControlRig->GetName()));
	}
	return ApplyMode;
}

bool UControlRigSequencerEditorLibrary::SetControlRigApplyMode(UControlRig* InControlRig, EControlRigFKRigExecuteMode InApplyMode)
{
	if (!UE::ControlRigEditor::Scripting::CheckAccess(InControlRig, true, TEXT("SetControlRigApplyMode"), TEXT("The Control Rig is null")))
	{
		return false;
	}
	if (UFKControlRig* FKRig = Cast<UFKControlRig>(InControlRig))
	{
		FKRig->SetApplyMode(InApplyMode);
		return true;
	}
	UE::ControlRigEditor::Scripting::RaiseError(FString::Printf(TEXT("SetControlRigApplyMode: Control Rig '%s' is not an FK Control Rig"), *InControlRig->GetName()));
	return false;
}

namespace UE::ControlRigEditor::SequencerLibraryScripting
{
	/** Returns the open Sequencer's anim layers; raises and returns null when there is no Sequencer or no layers (and none could be added). */
	static UAnimLayers* RequireAnimLayers(TSharedPtr<ISequencer>& OutSequencer, bool bAddIfDoesNotExist, const TCHAR* FunctionName)
	{
		OutSequencer = RequireSequencer(FunctionName);
		if (!OutSequencer.IsValid())
		{
			return nullptr;
		}
		UAnimLayers* AnimLayers = UAnimLayers::GetAnimLayers(OutSequencer.Get(), bAddIfDoesNotExist);
		if (!AnimLayers)
		{
			RaiseError(FString::Printf(TEXT("%s: The level sequence has no anim layers"), FunctionName));
		}
		return AnimLayers;
	}

	/** Raises and returns false when Index is not a valid anim layer index. */
	static bool CheckAnimLayerIndex(const UAnimLayers* AnimLayers, int32 Index, const TCHAR* FunctionName)
	{
		if (!AnimLayers->AnimLayers.IsValidIndex(Index))
		{
			RaiseError(FString::Printf(TEXT("%s: Anim layer index %d is out of range; the sequence has %d layers"), FunctionName, Index, AnimLayers->AnimLayers.Num()));
			return false;
		}
		return true;
	}
}

bool UControlRigSequencerEditorLibrary::DeleteAnimLayer(int32 Index)
{
	using namespace UE::ControlRigEditor::SequencerLibraryScripting;
	static const TCHAR* FunctionName = TEXT("DeleteAnimLayer");
	TSharedPtr<ISequencer> SequencerPtr;
	UAnimLayers* AnimLayers = RequireAnimLayers(SequencerPtr, false, FunctionName);
	if (!AnimLayers || !CheckAnimLayerIndex(AnimLayers, Index, FunctionName))
	{
		return false;
	}
	if (Index == 0)
	{
		RaiseError(FString::Printf(TEXT("%s: The Base layer cannot be deleted"), FunctionName));
		return false;
	}
	if (!AnimLayers->DeleteAnimLayer(SequencerPtr.Get(), Index))
	{
		RaiseError(FString::Printf(TEXT("%s: Deleting anim layer %d failed"), FunctionName, Index));
		return false;
	}
	return true;
}

int32 UControlRigSequencerEditorLibrary::DuplicateAnimLayer(int32 Index)
{
	using namespace UE::ControlRigEditor::SequencerLibraryScripting;
	static const TCHAR* FunctionName = TEXT("DuplicateAnimLayer");
	TSharedPtr<ISequencer> SequencerPtr;
	UAnimLayers* AnimLayers = RequireAnimLayers(SequencerPtr, false, FunctionName);
	if (!AnimLayers || !CheckAnimLayerIndex(AnimLayers, Index, FunctionName))
	{
		return INDEX_NONE;
	}
	const int32 NewIndex = AnimLayers->DuplicateAnimLayer(SequencerPtr.Get(), Index);
	if (NewIndex == INDEX_NONE)
	{
		RaiseError(FString::Printf(TEXT("%s: Duplicating anim layer %d failed"), FunctionName, Index));
	}
	return NewIndex;
}

int32 UControlRigSequencerEditorLibrary::ExtractAnimLayer(int32 Index)
{
	using namespace UE::ControlRigEditor::SequencerLibraryScripting;
	static const TCHAR* FunctionName = TEXT("ExtractAnimLayer");
	TSharedPtr<ISequencer> SequencerPtr;
	UAnimLayers* AnimLayers = RequireAnimLayers(SequencerPtr, false, FunctionName);
	if (!AnimLayers || !CheckAnimLayerIndex(AnimLayers, Index, FunctionName))
	{
		return INDEX_NONE;
	}
	const int32 NewIndex = AnimLayers->ExtractSelectedObjects(SequencerPtr.Get(), Index);
	if (NewIndex == INDEX_NONE)
	{
		RaiseError(FString::Printf(TEXT("%s: Extracting from anim layer %d failed; select objects in that layer first"), FunctionName, Index));
	}
	return NewIndex;
}

int32 UControlRigSequencerEditorLibrary::AddAnimLayerFromSelection()
{
	using namespace UE::ControlRigEditor::SequencerLibraryScripting;
	static const TCHAR* FunctionName = TEXT("AddAnimLayerFromSelection");
	TSharedPtr<ISequencer> SequencerPtr;
	UAnimLayers* AnimLayers = RequireAnimLayers(SequencerPtr, true, FunctionName);
	if (!AnimLayers)
	{
		return INDEX_NONE;
	}
	const int32 NewIndex = AnimLayers->AddAnimLayerFromSelection(SequencerPtr.Get());
	if (NewIndex == INDEX_NONE)
	{
		RaiseError(FString::Printf(TEXT("%s: Adding an anim layer failed; select controls or objects first"), FunctionName));
	}
	return NewIndex;
}

bool UControlRigSequencerEditorLibrary::CreateAnimLayersFromSelectedTracks(bool bAddToExistingLayers)
{
	using namespace UE::ControlRigEditor::SequencerLibraryScripting;
	static const TCHAR* FunctionName = TEXT("CreateAnimLayersFromSelectedTracks");
	TSharedPtr<ISequencer> SequencerPtr = RequireSequencer(FunctionName);
	if (!SequencerPtr.IsValid())
	{
		return false;
	}
	if (!UAnimLayers::CreateAnimLayersFromSelectedTracks(SequencerPtr.Get(), bAddToExistingLayers))
	{
		RaiseError(FString::Printf(TEXT("%s: No anim layers were created; select tracks with sections first"), FunctionName));
		return false;
	}
	return true;
}

bool UControlRigSequencerEditorLibrary::ReorderAnimLayers(int32 OldIndex, int32 NewIndex)
{
	using namespace UE::ControlRigEditor::SequencerLibraryScripting;
	static const TCHAR* FunctionName = TEXT("ReorderAnimLayers");
	TSharedPtr<ISequencer> SequencerPtr;
	UAnimLayers* AnimLayers = RequireAnimLayers(SequencerPtr, false, FunctionName);
	if (!AnimLayers || !CheckAnimLayerIndex(AnimLayers, OldIndex, FunctionName) || !CheckAnimLayerIndex(AnimLayers, NewIndex, FunctionName))
	{
		return false;
	}
	if (OldIndex == NewIndex)
	{
		return true;
	}
	if (OldIndex == 0 || NewIndex == 0)
	{
		RaiseError(FString::Printf(TEXT("%s: The Base layer (index 0) cannot be moved, and no layer can move to index 0"), FunctionName));
		return false;
	}
	if (!AnimLayers->ReorderAnimLayers(SequencerPtr.Get(), OldIndex, NewIndex))
	{
		RaiseError(FString::Printf(TEXT("%s: Moving anim layer %d to %d failed"), FunctionName, OldIndex, NewIndex));
		return false;
	}
	return true;
}

//remove after 5.7
bool UControlRigSequencerEditorLibrary::MergeAnimLayers(const TArray<int32>& Indices)
{
	TWeakPtr<ISequencer> WeakSequencer = GetSequencerFromAsset();
	if (WeakSequencer.IsValid() == false)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("MergeAnimLayers: No level sequence is open in Sequencer"));
		return false;
	}
	TSharedPtr<ISequencer> SequencerPtr = WeakSequencer.Pin();
	if (UAnimLayers* AnimLayers = UAnimLayers::GetAnimLayers(SequencerPtr.Get()))
	{
		return AnimLayers->MergeAnimLayers(SequencerPtr, Indices, nullptr);
	}
	else
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("MergeAnimLayers: No Anim Layers on Level Sequence"));
	}
	return false;
}

bool UControlRigSequencerEditorLibrary::MergeAnimLayersWithSettings(const TArray<int32>& Indices, const FMergeAnimLayerSettings& MergeAnimLayerSettings)
{
	using namespace UE::ControlRigEditor::SequencerLibraryScripting;
	static const TCHAR* FunctionName = TEXT("MergeAnimLayersWithSettings");
	TSharedPtr<ISequencer> SequencerPtr;
	UAnimLayers* AnimLayers = RequireAnimLayers(SequencerPtr, false, FunctionName);
	if (!AnimLayers)
	{
		return false;
	}
	if (Indices.Num() == 0)
	{
		RaiseError(FString::Printf(TEXT("%s: Indices is empty"), FunctionName));
		return false;
	}
	for (const int32 Index : Indices)
	{
		if (!CheckAnimLayerIndex(AnimLayers, Index, FunctionName))
		{
			return false;
		}
	}
	if (!AnimLayers->MergeAnimLayers(SequencerPtr, Indices, &MergeAnimLayerSettings))
	{
		RaiseError(FString::Printf(TEXT("%s: Merging the anim layers failed"), FunctionName));
		return false;
	}
	return true;
}

TArray<UAnimLayer*> UControlRigSequencerEditorLibrary::GetAnimLayers(bool bAddIfDoesNotExist)
{
	using namespace UE::ControlRigEditor::SequencerLibraryScripting;
	TArray<UAnimLayer*> AnimLayersArray;
	TSharedPtr<ISequencer> SequencerPtr = RequireSequencer(TEXT("GetAnimLayers"));
	if (!SequencerPtr.IsValid())
	{
		return AnimLayersArray;
	}
	UAnimLayers* AnimLayers = UAnimLayers::GetAnimLayers(SequencerPtr.Get(), false);
	if (bAddIfDoesNotExist && (!AnimLayers || AnimLayers->AnimLayers.IsEmpty()))
	{
		ULevelSequence* LevelSequence = Cast<ULevelSequence>(SequencerPtr->GetFocusedMovieSceneSequence());
		if (!UE::ControlRigEditor::Scripting::CheckMovieScene(LevelSequence, true, TEXT("GetAnimLayers")))
		{
			return AnimLayersArray;
		}
		// Adds the anim layer data and its Base layer in one transaction, as adding the first anim layer does.
		const FScopedTransaction Transaction(LOCTEXT("GetAnimLayers_AddBaseLayer", "Add Base Anim Layer"));
		LevelSequence->Modify();
		AnimLayers = UAnimLayers::GetAnimLayers(LevelSequence, true);
		if (AnimLayers)
		{
			AnimLayers->Modify();
			AnimLayers->SetUpBaseLayerSections();
		}
	}
	if (AnimLayers)
	{
		return AnimLayers->AnimLayers;
	}
	if (bAddIfDoesNotExist)
	{
		RaiseError(TEXT("GetAnimLayers: Adding anim layers to the level sequence failed"));
	}
	return AnimLayersArray;
}

int32 UControlRigSequencerEditorLibrary::GetAnimLayerIndex(UAnimLayer* AnimLayer)
{
	using namespace UE::ControlRigEditor::SequencerLibraryScripting;
	static const TCHAR* FunctionName = TEXT("GetAnimLayerIndex");
	if (!CheckNotNull(AnimLayer, FunctionName, TEXT("The anim layer is null")))
	{
		return INDEX_NONE;
	}
	TSharedPtr<ISequencer> SequencerPtr;
	UAnimLayers* AnimLayers = RequireAnimLayers(SequencerPtr, false, FunctionName);
	if (!AnimLayers)
	{
		return INDEX_NONE;
	}
	const int32 Index = AnimLayers->GetAnimLayerIndex(AnimLayer);
	if (Index == INDEX_NONE)
	{
		RaiseError(FString::Printf(TEXT("%s: The anim layer does not belong to the level sequence open in Sequencer"), FunctionName));
	}
	return Index;
}


UAIESelectionSets* UControlRigSequencerEditorLibrary::GetSelectionSets(bool bAddIfDoesNotExist)
{
	TSharedPtr<ISequencer> SequencerPtr = UE::ControlRigEditor::SequencerLibraryScripting::RequireSequencer(TEXT("GetSelectionSets"));
	if (!SequencerPtr.IsValid())
	{
		return nullptr;
	}
	UAIESelectionSets* SelectionSets = UAIESelectionSets::GetSelectionSets(SequencerPtr, bAddIfDoesNotExist);
	if (!SelectionSets && bAddIfDoesNotExist)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("GetSelectionSets: Adding selection sets to the level sequence failed"));
	}
	return SelectionSets;
}

bool UControlRigSequencerEditorLibrary::RecreateControlRigWithNewSettings(UMovieSceneControlRigParameterTrack* InTrack, const TMap<FName, FString>& InSettingsToOverride)
{
	if (!UE::ControlRigEditor::SequencerLibraryScripting::RequireControlRigTrack(InTrack, true, TEXT("RecreateControlRigWithNewSettings")))
	{
		return false;
	}

	UControlRig* ControlRig = InTrack->GetControlRig();
	if (!ControlRig)
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("RecreateControlRigWithNewSettings: The track has no Control Rig"));
		return false;
	}

	FInstancedPropertyBag NewSettings = InTrack->BuildNewRigSettings(InSettingsToOverride);
	if (!NewSettings.IsValid())
	{
		UE::ControlRigEditor::Scripting::RaiseError(TEXT("RecreateControlRigWithNewSettings: The settings overrides did not produce valid rig settings"));
		return false;
	}
	
	FScopedTransaction Transaction(LOCTEXT("RecreateControlRigWithNewSettings_Transaction", "Recreated Control Rig with New Settings"));
	
	InTrack->UpdateControlRigSettingsOverrides(NewSettings);
	InTrack->RecreateControlRig();

	TWeakPtr<ISequencer> WeakSequencer = GetSequencerFromAsset();
	if (WeakSequencer.IsValid())
	{
		WeakSequencer.Pin()->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::MovieSceneStructureItemsChanged);
	}
	
	return true;
}

namespace UE::ControlRigEditor::SequencerLibraryAsync
{
	using UE::ControlRigEditor::Scripting::FScopedErrorCapture;

	/** Keeps a call's UObject inputs alive until its deferred work runs, and reports whether any was destroyed meanwhile. */
	class FInputs
	{
	public:
		FInputs(std::initializer_list<const UObject*> InObjects)
		{
			for (const UObject* Object : InObjects)
			{
				Add(Object);
			}
		}

		void Add(const UObject* Object)
		{
			if (Object)
			{
				Objects.Emplace(Object);
			}
		}

		bool AreAlive() const
		{
			return Algo::AllOf(Objects, [](const TStrongObjectPtr<const UObject>& Object) { return IsValid(Object.Get()); });
		}

	private:
		TArray<TStrongObjectPtr<const UObject>> Objects;
	};

	/** Runs Validate with script errors captured; fails Result and returns false when it raised or returned false. */
	template<typename ValidateT>
	bool ValidateNow(UAsyncFunctionResult* Result, const TCHAR* FunctionName, ValidateT&& Validate)
	{
		FScopedErrorCapture Capture;
		const bool bValid = Validate();
		if (bValid && !Capture.HasErrors())
		{
			return true;
		}
		Result->SetError(Capture.HasErrors() ? Capture.GetErrors() : FString::Printf(TEXT("%s: Invalid arguments"), FunctionName));
		return false;
	}

	UE::Sequencer::FAsyncCompletion FailWith(UAsyncFunctionResult* Result, FString Error)
	{
		return [Result, Error = MoveTemp(Error)]()
		{
			Result->SetError(Error);
		};
	}

	FString DestroyedInputError(const TCHAR* FunctionName)
	{
		return FString::Printf(TEXT("%s: An input was destroyed before the operation ran"), FunctionName);
	}

	/** Depth of deferred Control Rig async work currently running. */
	static int32 RunningWorkDepth = 0;

	/** World-tick timeout for work rescheduled behind other running Control Rig async work. */
	static constexpr double RescheduledWorkTimeoutSeconds = 600.0;

	/** After a world tick, runs Edit with script errors captured, then completes Result after the next world tick. */
	void EditAfterWorldTick(UAsyncFunctionResultVoid* Result, const TCHAR* FunctionName, FInputs&& Inputs, TUniqueFunction<bool()>&& Edit, double TimeoutSeconds = 10.0)
	{
		UE::Sequencer::AfterWorldTick(Result, [Result, FunctionName, Inputs = MoveTemp(Inputs), Edit = MoveTemp(Edit)]() mutable -> UE::Sequencer::FAsyncCompletion
		{
			if (RunningWorkDepth > 0)
			{
				// Reschedules after the next world tick instead of running inside another call's work and capture step.
				return [Result, FunctionName, Inputs = MoveTemp(Inputs), Edit = MoveTemp(Edit)]() mutable
				{
					EditAfterWorldTick(Result, FunctionName, MoveTemp(Inputs), MoveTemp(Edit), RescheduledWorkTimeoutSeconds);
				};
			}
			if (!Inputs.AreAlive())
			{
				return FailWith(Result, DestroyedInputError(FunctionName));
			}
			TGuardValue<int32> DepthGuard(RunningWorkDepth, RunningWorkDepth + 1);
			FScopedErrorCapture Capture;
			const bool bSucceeded = Edit();
			if (Capture.HasErrors() || !bSucceeded)
			{
				return FailWith(Result, Capture.HasErrors() ? Capture.GetErrors() : FString::Printf(TEXT("%s: The operation failed"), FunctionName));
			}
			return [Result]()
			{
				UE::Sequencer::CompleteAfterWorldTick(Result);
			};
		}, {}, TimeoutSeconds);
	}

	/** After a world tick, runs Read with script errors captured and completes Result with its value. */
	template<typename ResultT, typename ReadT>
	void ReadAfterWorldTick(ResultT* Result, const TCHAR* FunctionName, FInputs&& Inputs, ReadT Read, double TimeoutSeconds = 10.0)
	{
		UE::Sequencer::AfterWorldTick(Result, [Result, FunctionName, Inputs = MoveTemp(Inputs), Read = MoveTemp(Read)]() mutable -> UE::Sequencer::FAsyncCompletion
		{
			if (RunningWorkDepth > 0)
			{
				// Reschedules after the next world tick instead of running inside another call's work and capture step.
				return [Result, FunctionName, Inputs = MoveTemp(Inputs), Read = MoveTemp(Read)]() mutable
				{
					ReadAfterWorldTick(Result, FunctionName, MoveTemp(Inputs), MoveTemp(Read), RescheduledWorkTimeoutSeconds);
				};
			}
			if (!Inputs.AreAlive())
			{
				return FailWith(Result, DestroyedInputError(FunctionName));
			}
			TGuardValue<int32> DepthGuard(RunningWorkDepth, RunningWorkDepth + 1);
			FScopedErrorCapture Capture;
			decltype(Read()) Value = Read();
			if (Capture.HasErrors())
			{
				return FailWith(Result, Capture.GetErrors());
			}
			return [Result, Value = MoveTemp(Value)]() mutable
			{
				Result->SetValue(MoveTemp(Value));
			};
		}, {}, TimeoutSeconds);
	}

	bool CheckReference(const FControlRigAssetStrongReference& InRef, const TCHAR* FunctionName)
	{
		if (!InRef.IsValid())
		{
			Scripting::RaiseError(FString::Printf(TEXT("%s: The Control Rig reference is not valid"), FunctionName));
			return false;
		}
		return true;
	}
}

UAsyncFunctionResultVoid* UControlRigSequencerEditorLibrary::BakeToControlRigFromReferenceAsync(UWorld* World, ULevelSequence* LevelSequence, const FControlRigAssetStrongReference& InRef,
	UAnimSeqExportOption* ExportOptions, bool bReduceKeys, float Tolerance, const FMovieSceneBindingProxy& Binding, bool bResetControls)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("BakeToControlRigFromReferenceAsync");
	UAsyncFunctionResultVoid* Result = NewObject<UAsyncFunctionResultVoid>();
	if (SequencerLibraryAsync::ValidateNow(Result, FunctionName, [World, LevelSequence, &InRef, ExportOptions]()
	{
		return Scripting::CheckNotNull(World, FunctionName, TEXT("The world is null"))
			&& Scripting::CheckMovieScene(LevelSequence, true, FunctionName)
			&& SequencerLibraryAsync::CheckReference(InRef, FunctionName)
			&& Scripting::CheckNotNull(ExportOptions, FunctionName, TEXT("The export options are null"));
	}))
	{
		SequencerLibraryAsync::EditAfterWorldTick(Result, FunctionName,
			{ World, LevelSequence, ExportOptions, Binding.Sequence.Get(), InRef.GetBlueprintClass().Get(), InRef.GetControlRigAsset().Get() },
			[World, LevelSequence, InRef, ExportOptions, bReduceKeys, Tolerance, Binding, bResetControls]()
		{
			return BakeToControlRigFromReference(World, LevelSequence, InRef, ExportOptions, bReduceKeys, Tolerance, Binding, bResetControls);
		});
	}
	return Result;
}

UAsyncFunctionResultVoid* UControlRigSequencerEditorLibrary::LoadAnimSequenceIntoControlRigSectionWithRangeAsync(UMovieSceneSection* MovieSceneSection, UAnimSequence* AnimSequence,
	USkeletalMeshComponent* SkelMeshComp, FFrameNumber InStartFrame, bool bUseCustomAnimRange, FFrameNumber AnimStartRange, FFrameNumber AnimEndRange,
	EMovieSceneTimeUnit TimeUnit, bool bKeyReduce, float Tolerance, EMovieSceneKeyInterpolation Interpolation, bool bResetControls, bool bOntoSelectedControls)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("LoadAnimSequenceIntoControlRigSectionWithRangeAsync");
	UAsyncFunctionResultVoid* Result = NewObject<UAsyncFunctionResultVoid>();
	if (SequencerLibraryAsync::ValidateNow(Result, FunctionName, [MovieSceneSection, AnimSequence]()
	{
		return Scripting::CheckAccess(MovieSceneSection, true, FunctionName, TEXT("The section is null"))
			&& Scripting::CheckAccess(AnimSequence, false, FunctionName, TEXT("The animation sequence is null"));
	}))
	{
		SequencerLibraryAsync::EditAfterWorldTick(Result, FunctionName, { MovieSceneSection, AnimSequence, SkelMeshComp },
			[MovieSceneSection, AnimSequence, SkelMeshComp, InStartFrame, bUseCustomAnimRange, AnimStartRange, AnimEndRange, TimeUnit, bKeyReduce, Tolerance,
				Interpolation, bResetControls, bOntoSelectedControls]()
		{
			return LoadAnimSequenceIntoControlRigSectionWithRange(MovieSceneSection, AnimSequence, SkelMeshComp, InStartFrame, bUseCustomAnimRange, AnimStartRange,
				AnimEndRange, TimeUnit, bKeyReduce, Tolerance, Interpolation, bResetControls, bOntoSelectedControls);
		});
	}
	return Result;
}

UAsyncFunctionResultVoid* UControlRigSequencerEditorLibrary::BakeControlRigSpaceAsync(ULevelSequence* InSequence, UControlRig* InControlRig, const TArray<FName>& InControlNames,
	FRigSpacePickerBakeSettings InSettings, EMovieSceneTimeUnit TimeUnit)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("BakeControlRigSpaceAsync");
	UAsyncFunctionResultVoid* Result = NewObject<UAsyncFunctionResultVoid>();
	if (SequencerLibraryAsync::ValidateNow(Result, FunctionName, [InControlRig]()
	{
		return Scripting::CheckNotNull(InControlRig, FunctionName, TEXT("The Control Rig is null"));
	}))
	{
		SequencerLibraryAsync::EditAfterWorldTick(Result, FunctionName, { InSequence, InControlRig },
			[InSequence, InControlRig, InControlNames, InSettings, TimeUnit]()
		{
			return BakeControlRigSpace(InSequence, InControlRig, InControlNames, InSettings, TimeUnit);
		});
	}
	return Result;
}

UAsyncFunctionResultVoid* UControlRigSequencerEditorLibrary::BakeConstraintsWithSettingsAsync(UWorld* World, const TArray<UTickableConstraint*>& Constraints, const FBakingAnimationKeySettings& Settings)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("BakeConstraintsWithSettingsAsync");
	UAsyncFunctionResultVoid* Result = NewObject<UAsyncFunctionResultVoid>();
	if (SequencerLibraryAsync::ValidateNow(Result, FunctionName, [World]()
	{
		return Scripting::CheckNotNull(World, FunctionName, TEXT("The world is null"));
	}))
	{
		SequencerLibraryAsync::FInputs Inputs{ World };
		for (const UTickableConstraint* Constraint : Constraints)
		{
			Inputs.Add(Constraint);
		}
		SequencerLibraryAsync::EditAfterWorldTick(Result, FunctionName, MoveTemp(Inputs), [World, Constraints, Settings]()
		{
			return BakeConstraintsWithSettings(World, Constraints, Settings);
		});
	}
	return Result;
}

UAsyncFunctionResultVoid* UControlRigSequencerEditorLibrary::CollapseControlRigAnimLayersWithSettingsAsync(ULevelSequence* InSequence, UMovieSceneControlRigParameterTrack* InTrack,
	const FBakingAnimationKeySettings& InSettings)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("CollapseControlRigAnimLayersWithSettingsAsync");
	UAsyncFunctionResultVoid* Result = NewObject<UAsyncFunctionResultVoid>();
	if (SequencerLibraryAsync::ValidateNow(Result, FunctionName, [InTrack]()
	{
		return Scripting::CheckAccess(InTrack, true, FunctionName, TEXT("The track is null"));
	}))
	{
		SequencerLibraryAsync::EditAfterWorldTick(Result, FunctionName, { InSequence, InTrack }, [InSequence, InTrack, InSettings]()
		{
			return CollapseControlRigAnimLayersWithSettings(InSequence, InTrack, InSettings);
		});
	}
	return Result;
}

UAsyncFunctionResultVoid* UControlRigSequencerEditorLibrary::MergeAnimLayersWithSettingsAsync(const TArray<int32>& Indices, const FMergeAnimLayerSettings& MergeAnimLayerSettings)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("MergeAnimLayersWithSettingsAsync");
	UAsyncFunctionResultVoid* Result = NewObject<UAsyncFunctionResultVoid>();
	if (SequencerLibraryAsync::ValidateNow(Result, FunctionName, [&Indices]()
	{
		if (Indices.IsEmpty())
		{
			Scripting::RaiseError(FString::Printf(TEXT("%s: No anim layer indices were given"), FunctionName));
			return false;
		}
		return true;
	}))
	{
		SequencerLibraryAsync::EditAfterWorldTick(Result, FunctionName, {}, [Indices, MergeAnimLayerSettings]()
		{
			return MergeAnimLayersWithSettings(Indices, MergeAnimLayerSettings);
		});
	}
	return Result;
}

UAsyncFunctionResultVoid* UControlRigSequencerEditorLibrary::SnapControlRigAsync(ULevelSequence* LevelSequence, FFrameNumber StartFrame, FFrameNumber EndFrame,
	const FControlRigSnapperSelection& ChildrenToSnap, const FControlRigSnapperSelection& ParentToSnap, const UControlRigSnapSettings* SnapSettings, EMovieSceneTimeUnit TimeUnit)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("SnapControlRigAsync");
	UAsyncFunctionResultVoid* Result = NewObject<UAsyncFunctionResultVoid>();
	if (SequencerLibraryAsync::ValidateNow(Result, FunctionName, [LevelSequence]()
	{
		return Scripting::CheckMovieScene(LevelSequence, true, FunctionName) != nullptr;
	}))
	{
		SequencerLibraryAsync::EditAfterWorldTick(Result, FunctionName, { LevelSequence, SnapSettings },
			[LevelSequence, StartFrame, EndFrame, ChildrenToSnap, ParentToSnap, SnapSettings, TimeUnit]()
		{
			return SnapControlRig(LevelSequence, StartFrame, EndFrame, ChildrenToSnap, ParentToSnap, SnapSettings, TimeUnit);
		});
	}
	return Result;
}

UAsyncFunctionResultVoid* UControlRigSequencerEditorLibrary::ExportAnimSequenceFromSequencerAsync(UAnimSequence* AnimSequence, UAnimSeqExportOption* ExportOption,
	const FMovieSceneBindingProxy& Binding, bool bCreateLink)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("ExportAnimSequenceFromSequencerAsync");
	UAsyncFunctionResultVoid* Result = NewObject<UAsyncFunctionResultVoid>();
	if (SequencerLibraryAsync::ValidateNow(Result, FunctionName, [AnimSequence, ExportOption, &Binding]()
	{
		return Scripting::CheckAccess(AnimSequence, true, FunctionName, TEXT("The animation sequence is null"))
			&& Scripting::CheckNotNull(ExportOption, FunctionName, TEXT("The export options are null"))
			&& Scripting::CheckAccess(Binding.Sequence, false, FunctionName, TEXT("The binding has no sequence"));
	}))
	{
		SequencerLibraryAsync::EditAfterWorldTick(Result, FunctionName, { AnimSequence, ExportOption, Binding.Sequence.Get() },
			[AnimSequence, ExportOption, Binding, bCreateLink]()
		{
			return ExportAnimSequenceFromSequencer(AnimSequence, ExportOption, Binding, bCreateLink);
		});
	}
	return Result;
}

UAsyncFunctionResultVoid* UControlRigSequencerEditorLibrary::ImportFBXToControlRigTrackAsync(UWorld* World, ULevelSequence* InSequence, UMovieSceneControlRigParameterTrack* InTrack,
	UMovieSceneControlRigParameterSection* InSection, const TArray<FString>& SelectedControlRigNames,
	UMovieSceneUserImportFBXControlRigSettings* ImportFBXControlRigSettings, const FString& ImportFilename)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("ImportFBXToControlRigTrackAsync");
	UAsyncFunctionResultVoid* Result = NewObject<UAsyncFunctionResultVoid>();
	if (SequencerLibraryAsync::ValidateNow(Result, FunctionName, [World, InSequence, InTrack, ImportFBXControlRigSettings]()
	{
		return Scripting::CheckNotNull(World, FunctionName, TEXT("The world is null"))
			&& Scripting::CheckMovieScene(InSequence, true, FunctionName)
			&& Scripting::CheckAccess(InTrack, true, FunctionName, TEXT("The track is null"))
			&& Scripting::CheckNotNull(ImportFBXControlRigSettings, FunctionName, TEXT("The import settings are null"));
	}))
	{
		SequencerLibraryAsync::EditAfterWorldTick(Result, FunctionName, { World, InSequence, InTrack, InSection, ImportFBXControlRigSettings },
			[World, InSequence, InTrack, InSection, SelectedControlRigNames, ImportFBXControlRigSettings, ImportFilename]()
		{
			return ImportFBXToControlRigTrack(World, InSequence, InTrack, InSection, SelectedControlRigNames, ImportFBXControlRigSettings, ImportFilename);
		});
	}
	return Result;
}

UAsyncFunctionResultVoid* UControlRigSequencerEditorLibrary::ExportFBXFromControlRigSectionAsync(ULevelSequence* Sequence, const UMovieSceneControlRigParameterSection* Section,
	const UMovieSceneUserExportFBXControlRigSettings* ExportFBXControlRigSettings)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("ExportFBXFromControlRigSectionAsync");
	UAsyncFunctionResultVoid* Result = NewObject<UAsyncFunctionResultVoid>();
	if (SequencerLibraryAsync::ValidateNow(Result, FunctionName, [Sequence, Section, ExportFBXControlRigSettings]()
	{
		return Scripting::CheckMovieScene(Sequence, false, FunctionName)
			&& Scripting::CheckAccess(Section, false, FunctionName, TEXT("The section is null"))
			&& Scripting::CheckNotNull(ExportFBXControlRigSettings, FunctionName, TEXT("The export settings are null"));
	}))
	{
		SequencerLibraryAsync::EditAfterWorldTick(Result, FunctionName, { Sequence, Section, ExportFBXControlRigSettings },
			[Sequence, Section, ExportFBXControlRigSettings]()
		{
			return ExportFBXFromControlRigSection(Sequence, Section, ExportFBXControlRigSettings);
		});
	}
	return Result;
}

UControlRigSequencerTransformsAsyncResult* UControlRigSequencerEditorLibrary::GetActorWorldTransformsAsync(ULevelSequence* LevelSequence, AActor* Actor, const TArray<FFrameNumber>& Frames,
	EMovieSceneTimeUnit TimeUnit)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("GetActorWorldTransformsAsync");
	UControlRigSequencerTransformsAsyncResult* Result = NewObject<UControlRigSequencerTransformsAsyncResult>();
	if (SequencerLibraryAsync::ValidateNow(Result, FunctionName, [LevelSequence, Actor]()
	{
		return Scripting::CheckMovieScene(LevelSequence, false, FunctionName)
			&& Scripting::CheckNotNull(Actor, FunctionName, TEXT("The actor is null"));
	}))
	{
		SequencerLibraryAsync::ReadAfterWorldTick(Result, FunctionName, { LevelSequence, Actor }, [LevelSequence, Actor, Frames, TimeUnit]()
		{
			return GetActorWorldTransforms(LevelSequence, Actor, Frames, TimeUnit);
		});
	}
	return Result;
}

UControlRigSequencerTransformsAsyncResult* UControlRigSequencerEditorLibrary::GetSkeletalMeshComponentWorldTransformsAsync(ULevelSequence* LevelSequence,
	USkeletalMeshComponent* SkeletalMeshComponent, const TArray<FFrameNumber>& Frames, EMovieSceneTimeUnit TimeUnit, FName ReferenceName)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("GetSkeletalMeshComponentWorldTransformsAsync");
	UControlRigSequencerTransformsAsyncResult* Result = NewObject<UControlRigSequencerTransformsAsyncResult>();
	if (SequencerLibraryAsync::ValidateNow(Result, FunctionName, [LevelSequence, SkeletalMeshComponent]()
	{
		return Scripting::CheckMovieScene(LevelSequence, false, FunctionName)
			&& Scripting::CheckNotNull(SkeletalMeshComponent, FunctionName, TEXT("The skeletal mesh component is null"));
	}))
	{
		SequencerLibraryAsync::ReadAfterWorldTick(Result, FunctionName, { LevelSequence, SkeletalMeshComponent },
			[LevelSequence, SkeletalMeshComponent, Frames, TimeUnit, ReferenceName]()
		{
			return GetSkeletalMeshComponentWorldTransforms(LevelSequence, SkeletalMeshComponent, Frames, TimeUnit, ReferenceName);
		});
	}
	return Result;
}

UControlRigSequencerTransformsAsyncResult* UControlRigSequencerEditorLibrary::GetControlRigWorldTransformsAsync(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName,
	const TArray<FFrameNumber>& Frames, EMovieSceneTimeUnit TimeUnit)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("GetControlRigWorldTransformsAsync");
	UControlRigSequencerTransformsAsyncResult* Result = NewObject<UControlRigSequencerTransformsAsyncResult>();
	if (SequencerLibraryAsync::ValidateNow(Result, FunctionName, [LevelSequence, ControlRig]()
	{
		return Scripting::CheckMovieScene(LevelSequence, false, FunctionName)
			&& Scripting::CheckNotNull(ControlRig, FunctionName, TEXT("The Control Rig is null"));
	}))
	{
		SequencerLibraryAsync::ReadAfterWorldTick(Result, FunctionName, { LevelSequence, ControlRig }, [LevelSequence, ControlRig, ControlName, Frames, TimeUnit]()
		{
			return GetControlRigWorldTransforms(LevelSequence, ControlRig, ControlName, Frames, TimeUnit);
		});
	}
	return Result;
}

UControlRigSequencerControlValuesAsyncResult* UControlRigSequencerEditorLibrary::GetControlValuesAsync(ULevelSequence* LevelSequence, UControlRig* ControlRig,
	const TArray<FName>& ControlNames, const TArray<FFrameNumber>& Frames, EMovieSceneTimeUnit TimeUnit)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("GetControlValuesAsync");
	UControlRigSequencerControlValuesAsyncResult* Result = NewObject<UControlRigSequencerControlValuesAsyncResult>();
	if (SequencerLibraryAsync::ValidateNow(Result, FunctionName, [LevelSequence, ControlRig]()
	{
		// A null LevelSequence falls back to the sequence open in Sequencer when the read runs.
		return (!LevelSequence || Scripting::CheckMovieScene(LevelSequence, false, FunctionName))
			&& Scripting::CheckNotNull(ControlRig, FunctionName, TEXT("The Control Rig is null"));
	}))
	{
		SequencerLibraryAsync::ReadAfterWorldTick(Result, FunctionName, { LevelSequence, ControlRig }, [LevelSequence, ControlRig, ControlNames, Frames, TimeUnit]()
		{
			return GetControlValues(LevelSequence, ControlRig, ControlNames, Frames, TimeUnit);
		});
	}
	return Result;
}

UControlRigSequencerControlTransformsAsyncResult* UControlRigSequencerEditorLibrary::BatchGetControlTransformsAsync(ULevelSequence* LevelSequence, UControlRig* ControlRig,
	const TArray<FName>& ControlNames, const TArray<FFrameNumber>& Frames, EControlRigTransformSpace Space, EMovieSceneTimeUnit TimeUnit)
{
	using namespace UE::ControlRigEditor;
	static const TCHAR* FunctionName = TEXT("BatchGetControlTransformsAsync");
	UControlRigSequencerControlTransformsAsyncResult* Result = NewObject<UControlRigSequencerControlTransformsAsyncResult>();
	if (SequencerLibraryAsync::ValidateNow(Result, FunctionName, [LevelSequence, ControlRig]()
	{
		// A null LevelSequence falls back to the sequence open in Sequencer when the read runs.
		return (!LevelSequence || Scripting::CheckMovieScene(LevelSequence, false, FunctionName))
			&& Scripting::CheckNotNull(ControlRig, FunctionName, TEXT("The Control Rig is null"));
	}))
	{
		SequencerLibraryAsync::ReadAfterWorldTick(Result, FunctionName, { LevelSequence, ControlRig }, [LevelSequence, ControlRig, ControlNames, Frames, Space, TimeUnit]()
		{
			return BatchGetControlTransforms(LevelSequence, ControlRig, ControlNames, Frames, Space, TimeUnit);
		});
	}
	return Result;
}

#undef LOCTEXT_NAMESPACE
