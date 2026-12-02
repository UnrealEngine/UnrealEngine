// Copyright Epic Games, Inc. All Rights Reserved.

#include "SequencerTransientWorldTestSuite.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "LevelSequence.h"
#include "LevelSequenceActor.h"
#include "LevelSequencePlayer.h"
#include "Misc/PackageName.h"
#include "MovieScene.h"
#include "MovieSceneObjectBindingID.h"
#include "ObjectTools.h"
#include "PackageTools.h"
#include "SequencerTestHelpers.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SequencerTransientWorldTestSuite)

FText USequencerTransientWorldTestSuite::GetDisplayName_Implementation() const
{
	return FText::FromString(TEXT("SequencerTransientWorld"));
}

bool USequencerTransientWorldTestSuite::CreateLevelSequenceWithCube(const FString& CubeName, const FString& SequenceName, int32 PlaybackEndFrame)
{
	using namespace UE::SequencerTests;

	UWorld* World = GetTestWorld();
	if (!World)
	{
		return false;
	}
	Cube = SpawnCubeActor(*World, FVector::ZeroVector, FName(*CubeName));
	if (!Cube)
	{
		return false;
	}
	Cube->SetMobility(EComponentMobility::Movable);

	// Transient package, so nothing is saved.
	Sequence = NewObject<ULevelSequence>(GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), ULevelSequence::StaticClass(), FName(*SequenceName)), RF_Transient);
	Sequence->Initialize();
	UMovieScene* MovieScene = Sequence->GetMovieScene();
	MovieScene->SetDisplayRate(FFrameRate(30, 1));
	MovieScene->SetPlaybackRange(TRange<FFrameNumber>(DisplayFrameToTick(*MovieScene, 0), DisplayFrameToTick(*MovieScene, PlaybackEndFrame)));

	// Possessable binding, as Sequencer creates it when the actor is added to the sequence.
	CubeBindingId = MovieScene->AddPossessable(Cube->GetName(), Cube->GetClass());
	Sequence->BindPossessableObject(CubeBindingId, *Cube, World);
	return true;
}

bool USequencerTransientWorldTestSuite::CreateSequencePlayer()
{
	FMovieSceneSequencePlaybackSettings Settings;
	Settings.bAutoPlay = false;
	ALevelSequenceActor* CreatedActor = nullptr;
	const ULevelSequencePlayer* Player = ULevelSequencePlayer::CreateLevelSequencePlayer(GetTestWorld(), Sequence, Settings, CreatedActor);
	SequenceActor = CreatedActor;
	if (!Player || !SequenceActor)
	{
		return false;
	}
	return true;
}

void USequencerTransientWorldTestSuite::DestroySequencePlayer()
{
	if (SequenceActor)
	{
		if (ULevelSequencePlayer* Player = SequenceActor->GetSequencePlayer())
		{
			Player->Stop();
		}
		SequenceActor->Destroy();
		SequenceActor = nullptr;
	}
}

bool USequencerTransientWorldTestSuite::SaveSequenceAsAsset(const FString& ContentFolder)
{
	if (!Sequence)
	{
		return false;
	}
	const FString AssetName = FString::Printf(TEXT("%s_%s"), *Sequence->GetName(), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	const FString PackageName = ContentFolder / AssetName;
	UPackage* Package = CreatePackage(*PackageName);
	if (!Package || !Sequence->Rename(*AssetName, Package, REN_DontCreateRedirectors | REN_NonTransactional))
	{
		return false;
	}
	Sequence->ClearFlags(RF_Transient);
	Sequence->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
	FAssetRegistryModule::AssetCreated(Sequence);
	Package->MarkPackageDirty();
	SavedPackageName = PackageName;
	return UEditorLoadingAndSavingUtils::SavePackages({ Package }, /*bOnlyDirty*/ false) && !Package->IsDirty();
}

bool USequencerTransientWorldTestSuite::ReloadSequenceAsset(FText& OutError)
{
	UPackage* Package = Sequence ? Sequence->GetPackage() : nullptr;
	if (!Package || SavedPackageName.IsEmpty())
	{
		OutError = FText::FromString(TEXT("The sequence is not a saved asset"));
		return false;
	}
	const FSoftObjectPath SequencePath(Sequence);
	// The player plays the object that is about to be replaced.
	DestroySequencePlayer();
	TransformTrack = nullptr;
	AddedTransformSection = nullptr;
	// FAssetFileContextMenu::ExecuteReload calls UPackageTools::ReloadPackages, which asks whether to discard the changes of a
	// dirty package; AssumePositive is the user's Yes.
	const bool bReloaded = UPackageTools::ReloadPackages({ Package }, OutError, UPackageTools::EReloadPackagesInteractionMode::AssumePositive);
	Sequence = Cast<ULevelSequence>(SequencePath.ResolveObject());
	return bReloaded && Sequence;
}

void USequencerTransientWorldTestSuite::DeleteSavedSequenceAsset()
{
	if (SavedPackageName.IsEmpty())
	{
		return;
	}
	DestroySequencePlayer();
	if (Sequence)
	{
		ObjectTools::ForceDeleteObjects({ Sequence }, /*ShowConfirmation*/ false);
		Sequence = nullptr;
	}
	TransformTrack = nullptr;
	AddedTransformSection = nullptr;

	// Remove the package file if the delete left it, then every folder under /Game/ that is now empty.
	const FString PackageFilename = FPackageName::LongPackageNameToFilename(SavedPackageName, FPackageName::GetAssetPackageExtension());
	IFileManager::Get().Delete(*PackageFilename, /*RequireExists*/ false, /*EvenReadOnly*/ true, /*Quiet*/ true);
	for (FString Folder = FPackageName::GetLongPackagePath(SavedPackageName); Folder.StartsWith(TEXT("/Game/")); Folder = FPackageName::GetLongPackagePath(Folder))
	{
		const FString FolderOnDisk = FPackageName::LongPackageNameToFilename(Folder + TEXT("/"));
		if (!IFileManager::Get().DeleteDirectory(*FolderOnDisk, /*RequireExists*/ false, /*Tree*/ false))
		{
			break;
		}
		FAssetRegistryModule::GetRegistry().RemovePath(Folder);
	}
	SavedPackageName.Reset();
}

TArray<UObject*> USequencerTransientWorldTestSuite::GetObjectsBoundToCube() const
{
	ULevelSequencePlayer* Player = SequenceActor ? SequenceActor->GetSequencePlayer() : nullptr;
	if (!Player)
	{
		return {};
	}
	return Player->GetBoundObjects(FMovieSceneObjectBindingID(UE::MovieScene::FRelativeObjectBindingID(CubeBindingId)));
}

bool USequencerTransientWorldTestSuite::EvaluateCubeTransformAtFrame(int32 Frame, EUpdatePositionMethod UpdateMethod, FVector& OutLocation, FRotator& OutRotation) const
{
	ULevelSequencePlayer* Player = SequenceActor ? SequenceActor->GetSequencePlayer() : nullptr;
	if (!Player || !Cube)
	{
		return false;
	}
	Player->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(FFrameTime(Frame), UpdateMethod));
	const USceneComponent* Root = Cube->GetRootComponent();
	OutLocation = Root->GetRelativeLocation();
	OutRotation = Root->GetRelativeRotation();
	return true;
}

void USequencerTransientWorldTestSuite::DestroyTestContent()
{
	DestroySequencePlayer();
	DeleteSavedSequenceAsset();
	if (Cube)
	{
		Cube->Destroy();
		Cube = nullptr;
	}
	if (Sequence)
	{
		Sequence->MarkAsGarbage();
		Sequence = nullptr;
	}
	CubeBindingId.Invalidate();
	TransformTrack = nullptr;
	AddedTransformSection = nullptr;
}
