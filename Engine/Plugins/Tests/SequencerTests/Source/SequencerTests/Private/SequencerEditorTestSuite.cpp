// Copyright Epic Games, Inc. All Rights Reserved.

#include "SequencerEditorTestSuite.h"

#include "AssetDeleteModel.h"
#include "AssetToolsModule.h"
#include "Editor.h"
#include "Editor/EditorEngineDelegates.h"
#include "Editor/Transactor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Factories/Factory.h"
#include "Framework/Commands/UICommandList.h"
#include "HAL/IConsoleManager.h"
#include "IAssetTools.h"
#include "ISequencer.h"
#include "KeyPropertyParams.h"
#include "LevelSequence.h"
#include "LevelSequenceEditorBlueprintLibrary.h"
#include "ModularTest.h"
#include "Modules/ModuleManager.h"
#include "MovieScene.h"
#include "MovieSceneToolsProjectSettings.h"
#include "ObjectTools.h"
#include "PropertyPath.h"
#include "SequencerTestHelpers.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SequencerEditorTestSuite)

namespace UE::SequencerTests::EditorSuite
{
	// The Content Browser's Cinematics > Level Sequence entry creates the asset with this factory (private to LevelSequenceEditor).
	const TCHAR* const LevelSequenceFactoryClassPath = TEXT("/Script/LevelSequenceEditor.LevelSequenceFactoryNew");
	const FVector CubeSpawnLocation(0.0, 0.0, 100.0);

	static TAutoConsoleVariable<bool> CVarKeepCreatedContent(
		TEXT("Sequencer.Tests.KeepCreatedContent"),
		false,
		TEXT("Debugging aid: when true, Sequencer editor tests leave their level sequence open and SM_Cube in the level instead of deleting them, so the Sequencer state can be inspected."));

	/** A frame rate console variable, or Fallback (the value ULevelSequence::Initialize falls back to) if it doesn't parse. */
	FFrameRate ReadFrameRateConsoleVariable(const TCHAR* Name, const FFrameRate& Fallback)
	{
		FFrameRate FrameRate = Fallback;
		if (const IConsoleVariable* ConsoleVariable = IConsoleManager::Get().FindConsoleVariable(Name))
		{
			TryParseString(FrameRate, *ConsoleVariable->GetString());
		}
		return FrameRate;
	}

	FNewLevelSequenceDefaults ReadNewLevelSequenceDefaults()
	{
		FNewLevelSequenceDefaults Defaults;
		// ULevelSequence::Initialize reads these console variables; Project Settings > Level Sequence sets them.
		Defaults.DisplayRate = ReadFrameRateConsoleVariable(TEXT("LevelSequence.DefaultDisplayRate"), FFrameRate(30, 1));
		Defaults.TickResolution = ReadFrameRateConsoleVariable(TEXT("LevelSequence.DefaultTickResolution"), FFrameRate(60000, 1));

		// ULevelSequenceFactoryNew::FactoryCreateNew: SetPlaybackRange(StartTime * TickResolution, Duration * TickResolution).
		const UMovieSceneToolsProjectSettings* Settings = GetDefault<UMovieSceneToolsProjectSettings>();
		const FFrameNumber StartTick = (Settings->DefaultStartTime * Defaults.TickResolution).FloorToFrame();
		const int32 DurationTicks = (Settings->DefaultDuration * Defaults.TickResolution).FloorToFrame().Value;
		Defaults.PlaybackRange = TRange<FFrameNumber>(StartTick, StartTick + DurationTicks);

		auto TickToDisplayFrame = [&Defaults](FFrameNumber Tick)
		{
			return FFrameRate::TransformTime(FFrameTime(Tick), Defaults.TickResolution, Defaults.DisplayRate).RoundToFrame().Value;
		};
		Defaults.FirstFrame = TickToDisplayFrame(StartTick);
		Defaults.LastFrame = TickToDisplayFrame(StartTick + DurationTicks) - 1;
		return Defaults;
	}

	FPropertyPath MakePropertyPath(const UObject* Object, FName PropertyName)
	{
		FPropertyPath Path;
		if (FProperty* Property = FindFProperty<FProperty>(Object->GetClass(), PropertyName))
		{
			Path.AddProperty(FPropertyInfo(Property));
		}
		return Path;
	}
}

using namespace UE::SequencerTests;

FText USequencerEditorTestSuite::GetDisplayName_Implementation() const
{
	return FText::FromString(TEXT("SequencerEditor"));
}

bool USequencerEditorTestSuite::CreateLevelSequenceWithCube(UModularTest& Test)
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	Test.RequireIsValid(TEXT("Editor world"), World);
	if (!World)
	{
		return false;
	}
	EditorWorldPackage = World->GetOutermost();
	bEditorWorldWasDirty = World->GetOutermost()->IsDirty();
	NewLevelSequenceDefaults = EditorSuite::ReadNewLevelSequenceDefaults();

	// Content Browser > right-click > Cinematics > Level Sequence.
	UClass* FactoryClass = FindObject<UClass>(nullptr, EditorSuite::LevelSequenceFactoryClassPath);
	Test.RequireIsValid(TEXT("Level Sequence factory class"), FactoryClass);
	if (!FactoryClass)
	{
		return false;
	}
	UFactory* Factory = NewObject<UFactory>(GetTransientPackage(), FactoryClass);
	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
	const FString AssetName = FString::Printf(TEXT("LS_SequencerTest_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	ULevelSequence* NewSequence = Cast<ULevelSequence>(AssetTools.CreateAsset(AssetName, GetTestContentRoot(), ULevelSequence::StaticClass(), Factory));
	Test.RequireIsValid(TEXT("Level Sequence asset is created"), NewSequence);
	if (!NewSequence)
	{
		return false;
	}
	LevelSequence = NewSequence;
	LevelSequencePath = FSoftObjectPath(NewSequence);

	// Open the created Level Sequence.
	Test.RequireTrue(TEXT("Level Sequence opens in the Level Sequence editor"), ULevelSequenceEditorBlueprintLibrary::OpenLevelSequence(NewSequence));
	const TSharedPtr<ISequencer> OpenedSequencer = ULevelSequenceEditorBlueprintLibrary::GetCurrentSequencer();
	Sequencer = OpenedSequencer;
	Test.RequireTrue(TEXT("Sequencer is open on the created Level Sequence"), OpenedSequencer.IsValid() && OpenedSequencer->GetRootMovieSceneSequence() == NewSequence);
	if (Test.HasFatalFailure())
	{
		return false;
	}

	// SM_Cube: a Static Mesh Actor showing the engine Cube, as dragging the mesh into the level makes it.
	Test.RequireIsValid(TEXT("/Engine/BasicShapes/Cube loads"), LoadObject<UStaticMesh>(nullptr, CubeMeshPath));
	if (Test.HasFatalFailure())
	{
		return false;
	}
	AStaticMeshActor* Actor = SpawnCubeActor(*World, EditorSuite::CubeSpawnLocation);
	Test.RequireIsValid(TEXT("SM_Cube spawns"), Actor);
	if (!Actor)
	{
		return false;
	}
	Cube = Actor;
	Actor->SetActorLabel(CubeActorLabel);
	return true;
}

FGuid USequencerEditorTestSuite::AddCubeToSequencer(UModularTest& Test)
{
	ISequencer* OpenSequencer = RequireSequencer(Test);
	if (!OpenSequencer)
	{
		return FGuid();
	}
	GEditor->SelectNone(/*bNoteSelectionChange*/ true, /*bDeselectBSPSurfs*/ true);
	const TArray<FGuid> Bindings = OpenSequencer->AddActors({ Cube }, /*bSelectActors*/ true);
	Test.RequireEqual_Int(TEXT("Add Actor To Sequencer returns one binding"), Bindings.Num(), 1);
	CubeBinding = Bindings.Num() == 1 ? Bindings[0] : FGuid();
	return CubeBinding;
}

FGuid USequencerEditorTestSuite::AddComponentBinding(UModularTest& Test, UActorComponent* Component)
{
	// FActorSchema::HandleAddComponentActionExecute asks Sequencer for a handle to the component.
	ISequencer* OpenSequencer = RequireSequencer(Test);
	return OpenSequencer ? OpenSequencer->GetHandleToObject(Component, /*bCreateHandleIfMissing*/ true) : FGuid();
}

FGuid USequencerEditorTestSuite::FindBinding(UModularTest& Test, UObject* Object)
{
	ISequencer* OpenSequencer = RequireSequencer(Test);
	return OpenSequencer ? OpenSequencer->GetHandleToObject(Object, /*bCreateHandleIfMissing*/ false) : FGuid();
}

int32 USequencerEditorTestSuite::DeleteLevelSequenceFromContentBrowser(UModularTest& Test)
{
	ULevelSequence* SequenceToDelete = LevelSequence.Get();
	LevelSequence.Reset();
	if (!SequenceToDelete)
	{
		return 0;
	}

	// Content Browser > Delete: FAssetContextMenu::ExecuteDelete -> UContentBrowserAssetDataSource::BulkDeleteItems ->
	// ObjectTools::DeleteAssets -> ObjectTools::DeleteItems, which broadcasts OnAssetsPreDelete and shows SDeleteAssetsDialog
	// as a modal window over an FAssetDeleteModel of the asset. A modal window would block the test, so this runs the same
	// steps without the window: the model's reference scan, then what the dialog's button does.
	TArray<UObject*> ObjectsToDelete = { SequenceToDelete };
	ObjectTools::AddExtraObjectsToDelete(ObjectsToDelete);
	UE::Editor::Assets::OnAssetsPreDelete.Broadcast(ObjectsToDelete);
	const TSharedRef<FAssetDeleteModel> DeleteModel = MakeShared<FAssetDeleteModel>(ObjectsToDelete);
	while (DeleteModel->GetState() != FAssetDeleteModel::Finished)
	{
		DeleteModel->Tick(0.f);
	}

	// SDeleteAssetsDialog::Delete and ::ForceDelete both reset the undo buffer first if it is what references the asset.
	if (DeleteModel->IsAnythingReferencedInMemoryByUndo())
	{
		GEditor->Trans->Reset(FText::FromString(TEXT("Delete Selected Item")));
	}
	// The dialog shows "Delete" when nothing else references the asset (CanDelete) and "Force Delete" when something does
	// (CanForceDelete); force delete closes every asset editor that references the asset before deleting it.
	const bool bForceDelete = DeleteModel->CanForceDelete();
	Test.AddMessage(FString::Printf(TEXT("Content Browser > Delete on %s: the dialog offers %s"), *LevelSequencePath.ToString(), bForceDelete ? TEXT("Force Delete (the asset is referenced)") : TEXT("Delete")));
	if (bForceDelete)
	{
		DeleteModel->DoForceDelete();
	}
	else
	{
		DeleteModel->DoDelete();
	}
	return DeleteModel->GetDeletedObjectCount();
}

void USequencerEditorTestSuite::DeleteCreatedContent(UModularTest& Test)
{
	if (EditorSuite::CVarKeepCreatedContent.GetValueOnGameThread())
	{
		Test.AddMessage(TEXT("Sequencer.Tests.KeepCreatedContent=1: leaving the level sequence and SM_Cube in place."));
		return;
	}

	if (GEditor)
	{
		GEditor->SelectNone(/*bNoteSelectionChange*/ true, /*bDeselectBSPSurfs*/ true);
	}
	if (Sequencer.IsValid())
	{
		// Closing the editor restores the pre-animated state of everything the sequence touched.
		ULevelSequenceEditorBlueprintLibrary::CloseLevelSequence();
		Sequencer.Reset();
	}
	if (AStaticMeshActor* Actor = Cube.Get())
	{
		if (UWorld* ActorWorld = Actor->GetWorld())
		{
			ActorWorld->EditorDestroyActor(Actor, /*bShouldModifyLevel*/ true);
		}
	}
	Cube.Reset();
	CubeBinding.Invalidate();
	if (LevelSequence.IsValid() && DeleteLevelSequenceFromContentBrowser(Test) == 0)
	{
		Test.AddError(FString::Printf(TEXT("Clean-up could not delete %s"), *LevelSequencePath.ToString()));
	}
	LevelSequencePath.Reset();
	if (UPackage* WorldPackage = EditorWorldPackage.Get())
	{
		WorldPackage->SetDirtyFlag(bEditorWorldWasDirty);
	}
	EditorWorldPackage.Reset();
}

bool USequencerEditorTestSuite::IsAssetEditorOpenOn(const FSoftObjectPath& Path)
{
	UAssetEditorSubsystem* AssetEditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
	if (!AssetEditorSubsystem)
	{
		return false;
	}
	return AssetEditorSubsystem->GetAllEditedAssets().ContainsByPredicate([&Path](const UObject* EditedAsset)
	{
		return EditedAsset && FSoftObjectPath(EditedAsset) == Path;
	});
}

ULevelSequence* USequencerEditorTestSuite::GetLevelSequence() const
{
	return LevelSequence.Get();
}

UMovieScene* USequencerEditorTestSuite::GetMovieScene() const
{
	return LevelSequence.IsValid() ? LevelSequence->GetMovieScene() : nullptr;
}

AStaticMeshActor* USequencerEditorTestSuite::GetCube() const
{
	return Cube.Get();
}

ISequencer* USequencerEditorTestSuite::GetSequencer() const
{
	// The Level Sequence editor keeps the Sequencer alive while it is open.
	return Sequencer.Pin().Get();
}

ISequencer* USequencerEditorTestSuite::RequireSequencer(UModularTest& Test) const
{
	ISequencer* OpenSequencer = GetSequencer();
	Test.RequireTrue(TEXT("Sequencer is open on the test's Level Sequence"), OpenSequencer != nullptr);
	return OpenSequencer;
}

int32 USequencerEditorTestSuite::GetCurrentDisplayFrame(UModularTest& Test) const
{
	ISequencer* OpenSequencer = RequireSequencer(Test);
	const UMovieScene* MovieScene = GetMovieScene();
	Test.RequireIsValid(TEXT("The test's Level Sequence has a movie scene"), MovieScene);
	if (!OpenSequencer || !MovieScene)
	{
		return INDEX_NONE;
	}
	return OpenSequencer->GetLocalTime().ConvertTo(MovieScene->GetDisplayRate()).RoundToFrame().Value;
}

void USequencerEditorTestSuite::ScrubToFrame(UModularTest& Test, int32 DisplayFrame)
{
	ISequencer* OpenSequencer = RequireSequencer(Test);
	const UMovieScene* MovieScene = GetMovieScene();
	Test.RequireIsValid(TEXT("The test's Level Sequence has a movie scene"), MovieScene);
	if (OpenSequencer && MovieScene)
	{
		OpenSequencer->SetLocalTime(DisplayFrameToTickTime(*MovieScene, DisplayFrame), ESnapTimeMode::STM_None, /*bEvaluate*/ true);
		OpenSequencer->ForceEvaluate();
	}
}

bool USequencerEditorTestSuite::ExecuteSequencerCommand(UModularTest& Test, const TSharedPtr<FUICommandInfo>& Command)
{
	ISequencer* OpenSequencer = RequireSequencer(Test);
	const TSharedPtr<FUICommandList> Bindings = OpenSequencer ? OpenSequencer->GetCommandBindings(ESequencerCommandBindings::Sequencer) : nullptr;
	return Bindings.IsValid() && Command.IsValid() && Bindings->ExecuteAction(Command.ToSharedRef());
}

bool USequencerEditorTestSuite::CanKeyProperty(UModularTest& Test, const UObject* Object, FName PropertyName) const
{
	ISequencer* OpenSequencer = RequireSequencer(Test);
	const FPropertyPath Path = EditorSuite::MakePropertyPath(Object, PropertyName);
	return OpenSequencer && Path.GetNumProperties() > 0 && OpenSequencer->CanKeyProperty(FCanKeyPropertyParams(Object->GetClass(), Path));
}

void USequencerEditorTestSuite::AddPropertyTrack(UModularTest& Test, UObject* Object, FName PropertyName)
{
	if (ISequencer* OpenSequencer = RequireSequencer(Test))
	{
		const ESequencerKeyMode Mode = OpenSequencer->GetAutoSetTrackDefaults() == false ? ESequencerKeyMode::ManualKeyForced : ESequencerKeyMode::ManualKey;
		OpenSequencer->KeyProperty(FKeyPropertyParams({ Object }, EditorSuite::MakePropertyPath(Object, PropertyName), Mode));
	}
}

void USequencerEditorTestSuite::KeyPropertyAtCurrentTime(UModularTest& Test, UObject* Object, FName PropertyName)
{
	if (ISequencer* OpenSequencer = RequireSequencer(Test))
	{
		OpenSequencer->KeyProperty(FKeyPropertyParams({ Object }, EditorSuite::MakePropertyPath(Object, PropertyName), ESequencerKeyMode::ManualKeyForced));
	}
}
