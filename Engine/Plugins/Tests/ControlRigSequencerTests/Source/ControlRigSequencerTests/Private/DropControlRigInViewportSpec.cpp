// Copyright Epic Games, Inc. All Rights Reserved.

#include "DropControlRigInViewportSpec.h"

#include "Animation/SkeletalMeshActor.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Components/SkeletalMeshComponent.h"
#include "Containers/Ticker.h"
#include "ControlRig.h"
#include "ControlRigAssetReference.h"
#include "ControlRigBlueprintEditorLibrary.h"
#include "ControlRigBlueprintLegacy.h"
#include "ControlRigObjectBinding.h"
#include "ControlRigRuntimeAsset.h"
#include "ControlRigSequencerTestHelpers.h"
#include "ControlRigSequencerTestSuite.h"
#include "EditMode/ControlRigEditMode.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "Engine/SkeletalMesh.h"
#include "EngineUtils.h"
#include "ExtensionLibraries/MovieSceneSequenceExtensions.h"
#include "LevelEditorViewport.h"
#include "LevelSequence.h"
#include "LevelSequenceActor.h"
#include "LevelSequenceEditorBlueprintLibrary.h"
#include "Misc/PackageName.h"
#include "MovieSceneSection.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"
#include "Subsystems/EditorAssetSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DropControlRigInViewportSpec)

//UE-TC-23299: drag and drop a Control Rig into the viewport to create a level sequence with that Control Rig in it
using namespace UE::ControlRigSequencerTests;

namespace
{
	const TCHAR* const RigAssetName = TEXT("CR_DroppedRig");
	/** What the user types in the Content Browser search box: part of the rig's name. */
	const TCHAR* const RigSearchText = TEXT("droppedrig");
	const TCHAR* const DroppedRigControlName = TEXT("TestControl");
	/** The drop sets up its level sequence on the next editor tick; the timeout only bounds the wait when it never does. */
	constexpr float DropSetupTimeoutSeconds = 10.0f;

	/** The class the Content Browser lists a new Control Rig of this type as. */
	const UClass* GetControlRigAssetClass(EControlRigAssetType AssetType)
	{
		return AssetType == EControlRigAssetType::Blueprint ? UControlRigBlueprint::StaticClass() : UControlRigRuntimeAsset::StaticClass();
	}

	/** The assets in Folder (and its subfolders) whose name contains SearchText, ignoring case, as the Content Browser search box lists them. */
	TArray<FAssetData> SearchFolderByAssetName(const FString& Folder, const FString& SearchText)
	{
		FARFilter Filter;
		Filter.PackagePaths.Add(*Folder);
		Filter.bRecursivePaths = true;
		TArray<FAssetData> FoundAssets;
		IAssetRegistry::GetChecked().GetAssets(Filter, FoundAssets);
		FoundAssets.RemoveAll([&SearchText](const FAssetData& Asset) { return !Asset.AssetName.ToString().Contains(SearchText); });
		return FoundAssets;
	}

	/** Does what releasing a dragged asset over the level viewport does (FLevelEditorViewportClient::DropObjectsAtCoordinates) and returns the actors it placed. */
	TArray<AActor*> DropAssetInLevelViewport(UWorld* World, UObject* Asset)
	{
		return FLevelEditorViewportClient::TryPlacingActorFromObject(World->GetCurrentLevel(), Asset, /*bSelectActors*/ true, RF_Transactional, /*FactoryToUse*/ nullptr);
	}

	/**
	 * Whether the active Control Rig edit mode holds an instance of RigAsset. Adding the rig to the edit mode is the last step
	 * of the level sequence setup a Control Rig drop defers to the next editor tick (OnSpawnedSkeletalMeshActorChanged).
	 */
	bool IsControlRigEditModeHoldingRig(UObject* RigAsset)
	{
		FControlRigEditMode* ControlRigEditMode = static_cast<FControlRigEditMode*>(GLevelEditorModeTools().GetActiveMode(FControlRigEditMode::ModeName));
		if (!ControlRigEditMode)
		{
			return false;
		}
		const FControlRigAssetStrongReference RigReference(RigAsset);
		return ControlRigEditMode->GetControlRigsArray(/*bIsVisible*/ false).ContainsByPredicate([&RigReference](UControlRig* ControlRig) { return RigReference.IsSourceOf(ControlRig); });
	}

	/** The LevelSequenceActors in World that play Sequence. */
	TArray<ALevelSequenceActor*> FindLevelSequenceActors(UWorld* World, const ULevelSequence* Sequence)
	{
		TArray<ALevelSequenceActor*> LevelSequenceActors;
		for (TActorIterator<ALevelSequenceActor> It(World); It; ++It)
		{
			if (Sequence && It->GetSequence() == Sequence)
			{
				LevelSequenceActors.Add(*It);
			}
		}
		return LevelSequenceActors;
	}

	FString FormatPathNames(TConstArrayView<UObject*> Objects)
	{
		TArray<FString> PathNames;
		for (const UObject* Object : Objects)
		{
			PathNames.Add(GetPathNameSafe(Object));
		}
		return FString::Join(PathNames, TEXT(", "));
	}
}

TSubclassOf<UModularTestSuite> UDropControlRigInViewportSpec::GetTestSuite_Implementation() const
{
	return UControlRigSequencerTestSuite::StaticClass();
}

FString UDropControlRigInViewportSpec::GetTags_Implementation() const
{
	return TEXT("[Sequencer][ControlRig][LevelViewport]");
}

void UDropControlRigInViewportSpec::Setup_Implementation(UModularTestSuite* Suite)
{
	TestSuite = Cast<UControlRigSequencerTestSuite>(Suite);
	TEST_REQUIRE_VALID(TEXT("The Control Rig Sequencer test suite"), TestSuite.Get());
}

void UDropControlRigInViewportSpec::Teardown_Implementation(UModularTestSuite* Suite)
{
	TestSuite.Reset();
}

void UDropControlRigInViewportSpec::Define()
{
	Describe(TEXT("Drop a Control Rig from the Content Browser in the level viewport"), [this]()
	{
		BeforeEach([this]()
		{
			// With a sequence already open, the drop adds the rig to that sequence instead of creating one.
			TEST_REQUIRE_NULL(TEXT("No level sequence is open in Sequencer before the drop"), ULevelSequenceEditorBlueprintLibrary::GetCurrentLevelSequence());
			TestSuite->ContentRoot = MakeTestContentRoot();
			TestSuite->UseContentRootForNewAssets();
		});

		AfterEach([this]()
		{
			// The drop selects the LevelSequenceActor it creates; deselect it so the next selection change does not meet a destroyed actor.
			GEditor->SelectNone(/*bNoteSelectionChange*/ true, /*bDeselectBSPSurfs*/ true);
			ULevelSequence* DroppedRigSequence = TestSuite->LevelSequence;
			for (ALevelSequenceActor* LevelSequenceActor : FindLevelSequenceActors(TestSuite->GetTestWorld(), DroppedRigSequence))
			{
				LevelSequenceActor->Destroy();
			}
			const bool bIsOutsideContentRoot = DroppedRigSequence && !DroppedRigSequence->GetPackage()->GetName().StartsWith(TestSuite->ContentRoot + TEXT("/"));
			// Closes Sequencer, destroys the dropped actor, deletes the content root with the rig and the drop's level sequence,
			// and restores the new Control Rig asset type.
			TestSuite->DeleteTestContent();
			if (bIsOutsideContentRoot)
			{
				GEditor->GetEditorSubsystem<UEditorAssetSubsystem>()->DeleteLoadedAsset(DroppedRigSequence);
			}
			// Closing Sequencer normally ends the Control Rig edit mode the drop entered.
			if (GLevelEditorModeTools().IsModeActive(FControlRigEditMode::ModeName))
			{
				GLevelEditorModeTools().DeactivateMode(FControlRigEditMode::ModeName);
			}
		});

		// Latent: the drop finishes its setup on a later editor tick, and Done runs the AfterEach once the checks have run.
		LatentIt(TEXT("opens a Control Rig Runtime asset in a new level sequence with the dropped actor"), [this](TFunction<void()> Done)
		{
			DropControlRigInViewportBaseTest(EControlRigAssetType::RuntimeAsset, MoveTemp(Done));
		});

		LatentIt(TEXT("opens a Control Rig Blueprint in a new level sequence with the dropped actor"), [this](TFunction<void()> Done)
		{
			DropControlRigInViewportBaseTest(EControlRigAssetType::Blueprint, MoveTemp(Done));
		});
	});
}

void UDropControlRigInViewportSpec::DropControlRigInViewportBaseTest(EControlRigAssetType AssetType, TFunction<void()> Done)
{
	// Step 1: a Control Rig of this type, made from a skeletal mesh in the editor, which gives it that mesh as its preview mesh.
	TestSuite->SetNewControlRigAssetType(AssetType);
	USkeletalMesh* SkeletalCube = LoadObject<USkeletalMesh>(nullptr, SkeletalCubeMeshPath);
	TEST_REQUIRE_VALID(SkeletalCubeMeshPath, SkeletalCube);

	FControlRigDescription RigDescription;
	RigDescription.AssetName = RigAssetName;
	RigDescription.SkeletalMesh = SkeletalCube;
	RigDescription.Controls.Add({ DroppedRigControlName });
	UObject* RigAsset = TestSuite->CreateControlRigAsset(RigDescription);
	TEST_REQUIRE_VALID(*FString::Printf(TEXT("A %s"), LexToString(AssetType)), RigAsset);
	UControlRigBlueprintEditorLibrary::SetPreviewMesh(RigAsset, SkeletalCube);

	// Step 2: the Content Browser search finds the rig.
	const TArray<FAssetData> FoundAssets = SearchFolderByAssetName(TestSuite->ContentRoot, RigSearchText);

	TEST_REQUIRE_EQUAL_INT(TEXT("The search lists one asset"), FoundAssets.Num(), 1);
	TEST_ASSERT_EQUAL_STRING(TEXT("The search lists the Control Rig"), FoundAssets[0].GetObjectPathString(), RigAsset->GetPathName());
	TEST_ASSERT_EQUAL_STRING(TEXT("The Control Rig is listed with its asset type"),
		FoundAssets[0].AssetClassPath.ToString(), GetControlRigAssetClass(AssetType)->GetClassPathName().ToString());

	// Step 3: drop the rig in the level viewport.
	UWorld* EditorWorld = TestSuite->GetTestWorld();
	const TArray<AActor*> PlacedActors = DropAssetInLevelViewport(EditorWorld, RigAsset);

	ASkeletalMeshActor* DroppedActor = PlacedActors.Num() == 1 ? Cast<ASkeletalMeshActor>(PlacedActors[0]) : nullptr;
	TestSuite->FirstActor.Actor = DroppedActor;
	TEST_ASSERT_EQUAL_INT(TEXT("The drop places one actor in the level"), PlacedActors.Num(), 1);
	TEST_ASSERT_VALID(TEXT("The dropped Control Rig is a SkeletalMeshActor in the level"), DroppedActor);
	TEST_ASSERT_EQUAL_STRING(TEXT("The dropped actor shows the rig's preview mesh"),
		GetPathNameSafe(DroppedActor ? DroppedActor->GetSkeletalMeshComponent()->GetSkeletalMeshAsset() : nullptr),
		GetPathNameSafe(UControlRigBlueprintEditorLibrary::GetPreviewMesh(RigAsset)));

	// Still step 3: once the drop's deferred setup is done, Sequencer is open on a new level sequence with the dropped actor and its rig.
	const auto ExpectSequencerOpenOnDroppedRig = [this, RigAsset, EditorWorld, DroppedActor]()
	{
		ULevelSequence* Sequence = ULevelSequenceEditorBlueprintLibrary::GetFocusedLevelSequence();
		TestSuite->LevelSequence = Sequence;
		TestSuite->bIsLevelSequenceOpen = Sequence != nullptr;
		TEST_REQUIRE_VALID(TEXT("Sequencer is open and focused on a level sequence"), Sequence);
		TEST_REQUIRE_VALID(TEXT("The dropped actor"), DroppedActor);
		TEST_ASSERT_EQUAL_STRING(TEXT("Sequencer's open (root) sequence is the focused one"),
			GetPathNameSafe(ULevelSequenceEditorBlueprintLibrary::GetCurrentLevelSequence()), GetPathNameSafe(Sequence));
		TEST_ASSERT_EQUAL_STRING(TEXT("The level sequence is new and named after the rig"), Sequence->GetName(), FString::Printf(TEXT("%s_Take1"), RigAssetName));
		TEST_ASSERT_EQUAL_STRING(TEXT("The level sequence is created in the last-used new asset folder"),
			FPackageName::GetLongPackagePath(Sequence->GetPackage()->GetName()), TestSuite->ContentRoot);
		TEST_ASSERT_EQUAL_INT(TEXT("A LevelSequenceActor plays the new sequence in the level"), FindLevelSequenceActors(EditorWorld, Sequence).Num(), 1);

		const TArray<FMovieSceneBindingProxy> Bindings = UMovieSceneSequenceExtensions::GetBindings(Sequence);
		TEST_REQUIRE_EQUAL_INT(TEXT("The sequence has one binding"), Bindings.Num(), 1);
		TEST_ASSERT_EQUAL_STRING(TEXT("The binding is the dropped actor"),
			FormatPathNames(UMovieSceneSequenceExtensions::LocateBoundObjects(Sequence, Bindings[0], EditorWorld)), DroppedActor->GetPathName());

		const TArray<UMovieSceneTrack*> ControlRigTracks = FindControlRigTracks(Bindings[0]);
		TEST_REQUIRE_EQUAL_INT(TEXT("The actor's binding has one Control Rig track"), ControlRigTracks.Num(), 1);
		const UMovieSceneControlRigParameterTrack* ControlRigTrack = Cast<UMovieSceneControlRigParameterTrack>(ControlRigTracks[0]);
		UControlRig* TrackRig = ControlRigTrack->GetControlRig();
		TEST_REQUIRE_VALID(TEXT("The Control Rig track has a rig"), TrackRig);
		TEST_ASSERT_TRUE(TEXT("The track's rig is an instance of the dropped Control Rig"), FControlRigAssetStrongReference(RigAsset).IsSourceOf(TrackRig));
		TEST_ASSERT_EQUAL_STRING(TEXT("The track's rig drives the dropped actor's skeletal mesh"),
			GetPathNameSafe(TrackRig->GetObjectBinding() ? TrackRig->GetObjectBinding()->GetBoundObject() : nullptr), GetPathNameSafe(DroppedActor->GetSkeletalMeshComponent()));
		TEST_REQUIRE_EQUAL_INT(TEXT("The Control Rig track has one section"), ControlRigTrack->GetAllSections().Num(), 1);
		TEST_ASSERT_GT_INT(TEXT("The section has channels for the rig's control"), ControlRigTrack->GetAllSections()[0]->GetChannelProxy().NumChannels(), 0);

		FControlRigEditMode* ControlRigEditMode = static_cast<FControlRigEditMode*>(GLevelEditorModeTools().GetActiveMode(FControlRigEditMode::ModeName));
		TEST_REQUIRE_TRUE(TEXT("The Control Rig edit mode is active"), ControlRigEditMode != nullptr);
		TEST_ASSERT_TRUE(TEXT("The Control Rig edit mode shows the dropped rig's controls"), ControlRigEditMode->GetControlRigsArray(/*bIsVisible*/ false).Contains(TrackRig));
	};

	// The editor does not run automation latent commands (ADD_LATENT_AUTOMATION_COMMAND) while an MTF test is running, so the
	// wait is a core ticker that checks the condition once per editor tick, then runs the checks and Done (the AfterEach).
	const double WaitStartSeconds = FPlatformTime::Seconds();
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [RigAsset, WaitStartSeconds, ExpectSequencerOpenOnDroppedRig, Done](float)
	{
		if (IsControlRigEditModeHoldingRig(RigAsset))
		{
			ExpectSequencerOpenOnDroppedRig();
		}
		else if (FPlatformTime::Seconds() - WaitStartSeconds < DropSetupTimeoutSeconds)
		{
			return true;
		}
		else
		{
			TEST_ASSERT_TRUE(*FString::Printf(TEXT("The drop finishes setting up its level sequence within %.0f seconds"), DropSetupTimeoutSeconds), false);
		}
		Done();
		return false;
	}));
}
