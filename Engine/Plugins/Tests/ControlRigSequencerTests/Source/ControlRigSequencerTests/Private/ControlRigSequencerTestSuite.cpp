// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigSequencerTestSuite.h"

#include "Animation/SkeletalMeshActor.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/SkeletalMeshComponent.h"
#include "ControlRig.h"
#include "ControlRigAssetReference.h"
#include "ControlRigSequencerEditorLibrary.h"
#include "EditMode/ControlRigEditMode.h"
#include "Editor.h"
#include "EditorDirectories.h"
#include "EditorModeManager.h"
#include "Engine/SkeletalMesh.h"
#include "ExtensionLibraries/MovieSceneBindingExtensions.h"
#include "ExtensionLibraries/MovieSceneSequenceExtensions.h"
#include "HAL/FileManager.h"
#include "ISequencer.h"
#include "LevelSequence.h"
#include "LevelSequenceEditorBlueprintLibrary.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ModularTest.h"
#include "PackageTools.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"
#include "SequencerCurveEditorObject.h"
#include "Subsystems/EditorAssetSubsystem.h"
#include "TickableEditorObject.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ControlRigSequencerTestSuite)

namespace
{
	const FFrameRate DisplayRate(30, 1);
	constexpr int32 PlaybackEndFrame = 120;
	const FVector FirstActorLocation(0.0, 0.0, 100.0);
	const FVector SecondActorLocation(200.0, 0.0, 100.0);

	/** The folder on disk of a content folder (long package path). */
	FString GetContentFolderOnDisk(const FString& ContentFolder)
	{
		return FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(ContentFolder + TEXT("/")));
	}

	bool DoesContentFolderExist(const FString& ContentFolder)
	{
		return IAssetRegistry::GetChecked().PathExists(ContentFolder) || IFileManager::Get().DirectoryExists(*GetContentFolderOnDisk(ContentFolder));
	}

	/** True when a content folder holds no asset or sub-folder in the asset registry and no file or folder on disk. */
	bool IsContentFolderEmpty(const FString& ContentFolder)
	{
		const IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
		TArray<FAssetData> FolderAssets;
		AssetRegistry.GetAssetsByPath(*ContentFolder, FolderAssets, /*bRecursive*/ true);
		TArray<FString> SubFolders;
		AssetRegistry.GetSubPaths(ContentFolder, SubFolders, /*bInRecurse*/ false);
		bool bHasEntriesOnDisk = false;
		IFileManager::Get().IterateDirectory(*GetContentFolderOnDisk(ContentFolder), [&bHasEntriesOnDisk](const TCHAR* /*Path*/, bool /*bIsDirectory*/)
		{
			bHasEntriesOnDisk = true;
			return false;
		});
		return FolderAssets.IsEmpty() && SubFolders.IsEmpty() && !bHasEntriesOnDisk;
	}
}

void UControlRigSequencerTestSuite::OnBeforeTest(UModularTest* Test)
{
	Super::OnBeforeTest(Test);
	PreexistingTestContentFolders.Reset();
	for (const FString& Folder : UE::ControlRigSequencerTests::GetTestContentFolders())
	{
		if (DoesContentFolderExist(Folder))
		{
			PreexistingTestContentFolders.Add(Folder);
		}
	}
}

UWorld* UControlRigSequencerTestSuite::GetTestWorld_Implementation() const
{
	return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
}

void UControlRigSequencerTestSuite::CreateLevelSequence()
{
	ContentRoot = UE::ControlRigSequencerTests::MakeTestContentRoot();
	const FString SequenceName = TEXT("LS_ControlRigTrack");
	UPackage* SequencePackage = CreatePackage(*(ContentRoot / SequenceName));
	LevelSequence = NewObject<ULevelSequence>(SequencePackage, *SequenceName, RF_Public | RF_Standalone | RF_Transactional);
	TEST_REQUIRE_VALID(TEXT("A level sequence is created"), LevelSequence);
	LevelSequence->Initialize();
	FAssetRegistryModule::AssetCreated(LevelSequence);
	UMovieSceneSequenceExtensions::SetDisplayRate(LevelSequence, DisplayRate);
	UMovieSceneSequenceExtensions::SetPlaybackStart(LevelSequence, 0);
	UMovieSceneSequenceExtensions::SetPlaybackEnd(LevelSequence, PlaybackEndFrame);
}

void UControlRigSequencerTestSuite::OpenLevelSequence()
{
	TEST_REQUIRE_VALID(TEXT("The level sequence to open"), LevelSequence);
	bIsLevelSequenceOpen = ULevelSequenceEditorBlueprintLibrary::OpenLevelSequence(LevelSequence);
	TEST_REQUIRE_TRUE(TEXT("The sequence opens in Sequencer"), bIsLevelSequenceOpen);
}

void UControlRigSequencerTestSuite::BindFirstActor(const TCHAR* MeshPath)
{
	BindSkeletalMeshActor(FirstActor, MeshPath, FirstActorLocation, TEXT("ControlRigSequencerTests_FirstActor"));
}

void UControlRigSequencerTestSuite::BindSecondActor(const TCHAR* MeshPath)
{
	BindSkeletalMeshActor(SecondActor, MeshPath, SecondActorLocation, TEXT("ControlRigSequencerTests_SecondActor"));
}

void UControlRigSequencerTestSuite::CreateLevelSequenceWithBoundActor(const TCHAR* MeshPath)
{
	CreateLevelSequence();
	if (LevelSequence)
	{
		BindFirstActor(MeshPath);
	}
	if (UMovieSceneBindingExtensions::IsValid(FirstActor.Binding))
	{
		OpenLevelSequence();
	}
}

void UControlRigSequencerTestSuite::BindSkeletalMeshActor(FControlRigSequencerTestActor& BoundActor, const TCHAR* MeshPath, const FVector& Location, const TCHAR* ActorLabel)
{
	UWorld* EditorWorld = GetTestWorld();
	TEST_REQUIRE_VALID(TEXT("The editor world"), EditorWorld);
	TEST_REQUIRE_VALID(TEXT("The level sequence to bind the actor in"), LevelSequence);
	BoundActor.SkeletalMesh = LoadObject<USkeletalMesh>(nullptr, MeshPath);
	TEST_REQUIRE_VALID(MeshPath, BoundActor.SkeletalMesh);

	BoundActor.Actor = EditorWorld->SpawnActor<ASkeletalMeshActor>(Location, FRotator::ZeroRotator);
	TEST_REQUIRE_VALID(TEXT("A SkeletalMeshActor is spawned"), BoundActor.Actor);
	BoundActor.Actor->SetActorLabel(ActorLabel);
	BoundActor.Actor->GetSkeletalMeshComponent()->SetSkeletalMeshAsset(BoundActor.SkeletalMesh);

	BoundActor.Binding = UMovieSceneSequenceExtensions::AddPossessable(LevelSequence, BoundActor.Actor);
	TEST_REQUIRE_TRUE(TEXT("The actor is bound in the sequence"), UMovieSceneBindingExtensions::IsValid(BoundActor.Binding));
}

void UControlRigSequencerTestSuite::SetNewControlRigAssetType(UE::ControlRigSequencerTests::EControlRigAssetType AssetType)
{
	// Restore the value from before this test first, so the scope always restores what the test started with.
	NewControlRigAssetType.Reset();
	NewControlRigAssetType.Emplace(AssetType);
}

UObject* UControlRigSequencerTestSuite::CreateControlRigAsset(const UE::ControlRigSequencerTests::FControlRigDescription& Description)
{
	return UE::ControlRigSequencerTests::CreateControlRigAsset(ContentRoot / Description.AssetName, Description);
}

void UControlRigSequencerTestSuite::AddControlRigTrack(FControlRigSequencerTestActor& BoundActor, const FControlRigAssetStrongReference& Rig)
{
	BoundActor.ControlRigTrack = Cast<UMovieSceneControlRigParameterTrack>(UControlRigSequencerEditorLibrary::FindOrCreateControlRigTrackFromReference(
		GetTestWorld(), LevelSequence, Rig, BoundActor.Binding, /*bIsLayeredControlRig*/ false));
	TEST_REQUIRE_VALID(TEXT("A normal Control Rig track is on the binding"), BoundActor.ControlRigTrack);
	BoundActor.ControlRig = BoundActor.ControlRigTrack->GetControlRig();
	TEST_REQUIRE_VALID(TEXT("The track has a Control Rig"), BoundActor.ControlRig);
	TEST_REQUIRE_FALSE(TEXT("The track has a section"), BoundActor.ControlRigTrack->GetAllSections().IsEmpty());
}

void UControlRigSequencerTestSuite::ReloadLevelSequenceFromDisk()
{
	TEST_REQUIRE_VALID(TEXT("The level sequence to reload"), LevelSequence);
	const FString SequencePath = LevelSequence->GetPathName();
	UPackage* SequencePackage = LevelSequence->GetPackage();

	// Close Sequencer first so the reload does not swap the package under it.
	CloseLevelSequence();
	for (FControlRigSequencerTestActor* BoundActor : { &FirstActor, &SecondActor })
	{
		BoundActor->ControlRigTrack = nullptr;
		BoundActor->ControlRig = nullptr;
		BoundActor->Binding = FMovieSceneBindingProxy();
	}
	LevelSequence = nullptr;

	FText ReloadErrorMessage;
	const bool bIsReloaded = UPackageTools::ReloadPackages({ SequencePackage }, ReloadErrorMessage, EReloadPackagesInteractionMode::AssumePositive);
	TEST_REQUIRE_TRUE(*FString::Printf(TEXT("The level sequence package reloads (%s)"), *ReloadErrorMessage.ToString()), bIsReloaded);

	LevelSequence = LoadObject<ULevelSequence>(nullptr, *SequencePath);
	TEST_REQUIRE_VALID(TEXT("The reloaded level sequence loads"), LevelSequence);
	bIsLevelSequenceOpen = ULevelSequenceEditorBlueprintLibrary::OpenLevelSequence(LevelSequence);
	TEST_REQUIRE_TRUE(TEXT("The reloaded sequence opens in Sequencer"), bIsLevelSequenceOpen);
}

void UControlRigSequencerTestSuite::CloseLevelSequence()
{
	if (bIsLevelSequenceOpen)
	{
		ULevelSequenceEditorBlueprintLibrary::CloseLevelSequence();
		bIsLevelSequenceOpen = false;
	}
}

void UControlRigSequencerTestSuite::DeleteTestContent()
{
	CloseCurveEditor();
	CloseLevelSequence();
	// Before deleting the content, so Animation Mode no longer holds the tracks' rigs.
	if (bDeactivateAnimationMode)
	{
		GLevelEditorModeTools().DeactivateMode(FControlRigEditMode::ModeName);
		bDeactivateAnimationMode = false;
	}
	for (FControlRigSequencerTestActor* BoundActor : { &FirstActor, &SecondActor })
	{
		if (BoundActor->Actor)
		{
			BoundActor->Actor->Destroy();
		}
		*BoundActor = FControlRigSequencerTestActor();
	}
	UEditorAssetSubsystem* EditorAssetSubsystem = GEditor->GetEditorSubsystem<UEditorAssetSubsystem>();
	if (LevelSequence && !ContentRoot.IsEmpty())
	{
		// First, as it references the other assets in the content root: a saved rig it still references fails to delete.
		EditorAssetSubsystem->DeleteLoadedAsset(LevelSequence);
	}
	LevelSequence = nullptr;

	if (!ContentRoot.IsEmpty())
	{
		EditorAssetSubsystem->DeleteDirectory(ContentRoot);
		TEST_ASSERT_FALSE(*FString::Printf(TEXT("The test content root %s is gone from the asset registry"), *ContentRoot), IAssetRegistry::GetChecked().PathExists(ContentRoot));
		const FString ContentRootOnDisk = GetContentFolderOnDisk(ContentRoot);
		TEST_ASSERT_FALSE(*FString::Printf(TEXT("The test content root's folder %s is gone from disk"), *ContentRootOnDisk), IFileManager::Get().DirectoryExists(*ContentRootOnDisk));
		ContentRoot.Reset();
		DeleteEmptyTestContentFolders();
	}
	NewControlRigAssetType.Reset();
	if (PreviousNewAssetDirectory.IsSet())
	{
		FEditorDirectories::Get().SetLastDirectory(ELastDirectory::NEW_ASSET, PreviousNewAssetDirectory.GetValue());
		PreviousNewAssetDirectory.Reset();
	}
}

void UControlRigSequencerTestSuite::DeleteEmptyTestContentFolders()
{
	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	for (const FString& Folder : UE::ControlRigSequencerTests::GetTestContentFolders())
	{
		// A folder that is kept also keeps every folder above it, which is not empty while it holds that folder.
		if (PreexistingTestContentFolders.Contains(Folder) || !IsContentFolderEmpty(Folder))
		{
			return;
		}
		AssetRegistry.RemovePath(Folder);
		const FString FolderOnDisk = GetContentFolderOnDisk(Folder);
		IFileManager::Get().DeleteDirectory(*FolderOnDisk, /*RequireExists*/ false, /*Tree*/ false);
		TEST_ASSERT_FALSE(*FString::Printf(TEXT("The test content folder %s is gone from the asset registry"), *Folder), AssetRegistry.PathExists(Folder));
		TEST_ASSERT_FALSE(*FString::Printf(TEXT("The test content folder %s is gone from disk"), *FolderOnDisk), IFileManager::Get().DirectoryExists(*FolderOnDisk));
	}
}

void UControlRigSequencerTestSuite::UseContentRootForNewAssets()
{
	TEST_REQUIRE_FALSE(TEXT("The content root is set before it is used for new assets"), ContentRoot.IsEmpty());
	if (!PreviousNewAssetDirectory.IsSet())
	{
		PreviousNewAssetDirectory = FEditorDirectories::Get().GetLastDirectory(ELastDirectory::NEW_ASSET);
	}
	FEditorDirectories::Get().SetLastDirectory(ELastDirectory::NEW_ASSET, FPackageName::LongPackageNameToFilename(ContentRoot));
}

void UControlRigSequencerTestSuite::ActivateAnimationMode()
{
	if (!GLevelEditorModeTools().IsModeActive(FControlRigEditMode::ModeName))
	{
		// What the level editor's Shift+8 mode shortcut runs (LevelEditorModesActions).
		GLevelEditorModeTools().ActivateMode(FControlRigEditMode::ModeName);
		bDeactivateAnimationMode = true;
	}
	TEST_REQUIRE_TRUE(TEXT("Animation Mode is active"), GLevelEditorModeTools().IsModeActive(FControlRigEditMode::ModeName));
}

void UControlRigSequencerTestSuite::OpenCurveEditor()
{
	TEST_REQUIRE_TRUE(TEXT("The level sequence is open in Sequencer"), bIsLevelSequenceOpen);
	CurveEditor = NewObject<USequencerCurveEditorObject>(this);
	{
		// Sequencer expects a single persistent reference to itself, so the suite keeps none beyond this scope.
		TSharedPtr<ISequencer> Sequencer = ULevelSequenceEditorBlueprintLibrary::GetCurrentSequencer();
		CurveEditor->SetSequencer(Sequencer);
	}
	CurveEditor->OpenCurveEditor();
	// Sequencer's tick (one editor frame) passes the tracks and keys added since its last tick to its view model, which fills
	// the Curve Editor's tree with the sequence's channels. Not for input: the tests send none.
	FTickableEditorObject::TickObjects(1.0f / 30.0f);
	TEST_REQUIRE_TRUE(TEXT("The Curve Editor opens"), CurveEditor->IsCurveEditorOpen());
}

void UControlRigSequencerTestSuite::CloseCurveEditor()
{
	if (CurveEditor)
	{
		CurveEditor->CloseCurveEditor();
		CurveEditor = nullptr;
	}
}
