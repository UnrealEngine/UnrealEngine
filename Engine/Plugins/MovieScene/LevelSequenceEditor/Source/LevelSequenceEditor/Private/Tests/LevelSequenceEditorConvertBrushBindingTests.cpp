// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "ActorFactories/ActorFactoryBoxVolume.h"
#include "Components/BrushComponent.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/Polys.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "LevelSequence.h"
#include "LevelSequenceEditorBlueprintLibrary.h"
#include "LevelSequenceEditorSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDevice.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Model.h"
#include "MovieScene.h"
#include "MovieSceneBindingProxy.h"
#include "PhysicsEngine/BodySetup.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::LevelSequenceEditor::Tests
{
	/** Collects the messages a save reports so the test can show why it failed. */
	class FConvertBrushSaveErrors : public FOutputDevice
	{
	public:
		virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			Messages.Add(Message);
		}

		TArray<FString> Messages;
	};

	enum class EConvertBrushSource : uint8
	{
		/** The brush has a model, as every placed volume does. */
		WithModel,
		/** The brush has collision but no model, as volumes built from a body setup at runtime do. */
		BodySetupOnly,
	};

	/** Converts a placed Post Process Volume's binding to spawnable and back, and checks that the level actor owns its brush data and saves. */
	bool RunConvertBrushSpawnableToPossessable(FAutomationTestBase& Test, EConvertBrushSource Source)
	{
		ULevelSequenceEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<ULevelSequenceEditorSubsystem>() : nullptr;
		UAssetEditorSubsystem* AssetEditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
		if (!Test.TestNotNull(TEXT("Level sequence editor subsystem"), Subsystem) || !Test.TestNotNull(TEXT("Asset editor subsystem"), AssetEditorSubsystem))
		{
			return false;
		}

		// The subsystem acts on the first open level sequence editor, so this test needs to own the only one.
		for (const UObject* EditedAsset : AssetEditorSubsystem->GetAllEditedAssets())
		{
			if (EditedAsset && EditedAsset->IsA<ULevelSequence>())
			{
				Test.AddError(FString::Printf(TEXT("Close the level sequence editor for '%s' before running this test"), *EditedAsset->GetPathName()));
				return false;
			}
		}

		UWorld* EditorWorld = GEditor->GetEditorWorldContext().World();
		UActorFactory* VolumeFactory = GEditor->FindActorFactoryByClassForActorClass(UActorFactoryBoxVolume::StaticClass(), APostProcessVolume::StaticClass());
		if (!Test.TestNotNull(TEXT("Editor world"), EditorWorld) || !Test.TestNotNull(TEXT("Box volume factory"), VolumeFactory))
		{
			return false;
		}

		// The conversion spawns into the current level, so the persistent level the test checks against is made current.
		ULevel* PreviousCurrentLevel = EditorWorld->GetCurrentLevel();
		EditorWorld->SetCurrentLevel(EditorWorld->PersistentLevel);
		UPackage* WorldPackage = EditorWorld->GetPackage();
		const bool bWorldWasDirty = WorldPackage->IsDirty();
		ON_SCOPE_EXIT
		{
			EditorWorld->SetCurrentLevel(PreviousCurrentLevel);
			WorldPackage->SetDirtyFlag(bWorldWasDirty);
		};

		// Placing through the box volume factory, as Add > Volumes does, gives the volume its own cube brush, model and collision.
		APostProcessVolume* SourceVolume = Cast<APostProcessVolume>(VolumeFactory->CreateActor(APostProcessVolume::StaticClass(), EditorWorld->PersistentLevel, FTransform::Identity));
		if (!Test.TestNotNull(TEXT("Post process volume placed"), SourceVolume))
		{
			return false;
		}
		UBrushComponent* SourceBrushComponent = SourceVolume->GetBrushComponent();
		if (!Test.TestNotNull(TEXT("Placed volume has a brush"), SourceVolume->Brush.Get())
			|| !Test.TestNotNull(TEXT("Placed volume has a brush component"), SourceBrushComponent)
			|| !Test.TestNotNull(TEXT("Placed volume has collision"), SourceBrushComponent->BrushBodySetup.Get()))
		{
			EditorWorld->DestroyActor(SourceVolume);
			return false;
		}

		if (Source == EConvertBrushSource::BodySetupOnly)
		{
			SourceVolume->Brush = nullptr;
			SourceBrushComponent->Brush = nullptr;
		}

		UPackage* SequencePackage = CreatePackage(TEXT("/Temp/LevelSequenceEditorConvertBrushBindingTests/TestSequence"));
		TStrongObjectPtr<ULevelSequence> LevelSequence(NewObject<ULevelSequence>(SequencePackage, MakeUniqueObjectName(SequencePackage, ULevelSequence::StaticClass(), TEXT("TestSequence")), RF_Public | RF_Transactional));
		LevelSequence->Initialize();
		LevelSequence->GetMovieScene()->SetPlaybackRange(0, 120);

		APostProcessVolume* PossessedVolume = nullptr;
		ON_SCOPE_EXIT
		{
			AssetEditorSubsystem->CloseAllEditorsForAsset(LevelSequence.Get());
			for (APostProcessVolume* Volume : { SourceVolume, PossessedVolume })
			{
				if (IsValid(Volume))
				{
					EditorWorld->DestroyActor(Volume);
				}
			}
			LevelSequence->ClearFlags(RF_Public);
			SequencePackage->SetDirtyFlag(false);
		};

		ULevelSequenceEditorBlueprintLibrary::OpenLevelSequence(LevelSequence.Get());

		TArray<FMovieSceneBindingProxy> Bindings = Subsystem->AddActors({ SourceVolume });
		if (!Test.TestEqual(TEXT("Volume is bound"), Bindings.Num(), 1))
		{
			return false;
		}

		TArray<FMovieSceneBindingProxy> SpawnableBindings = Subsystem->ConvertToSpawnable(Bindings[0]);
		if (!Test.TestEqual(TEXT("Binding converted to spawnable"), SpawnableBindings.Num(), 1))
		{
			return false;
		}

		FMovieSceneBindingProxy PossessableBinding = Subsystem->ConvertToPossessable(SpawnableBindings[0]);
		if (!Test.TestTrue(TEXT("Binding converted back to possessable"), PossessableBinding.BindingID.IsValid()))
		{
			return false;
		}

		TArray<UObject*> BoundObjects = Subsystem->GetBoundObjectsForBinding(PossessableBinding);
		PossessedVolume = BoundObjects.Num() == 1 ? Cast<APostProcessVolume>(BoundObjects[0]) : nullptr;
		if (!Test.TestNotNull(TEXT("Possessable is bound to a post process volume"), PossessedVolume))
		{
			return false;
		}
		Test.TestEqual(TEXT("Possessed volume is in the map"), PossessedVolume->GetLevel(), EditorWorld->PersistentLevel.Get());

		const UBrushComponent* BrushComponent = PossessedVolume->GetBrushComponent();
		if (!Test.TestNotNull(TEXT("Possessed volume has a brush component"), BrushComponent))
		{
			return false;
		}

		if (Source == EConvertBrushSource::WithModel)
		{
			UModel* Model = PossessedVolume->Brush;
			if (!Test.TestNotNull(TEXT("Possessed volume has a brush model"), Model))
			{
				return false;
			}
			Test.TestTrue(TEXT("Brush model is owned by the possessed volume"), Model->IsIn(PossessedVolume));
			Test.TestEqual(TEXT("Brush component uses the volume's model"), BrushComponent->Brush.Get(), Model);
			if (Test.TestNotNull(TEXT("Brush model has polygons"), Model->Polys.Get()))
			{
				Test.TestEqual(TEXT("Brush model has the cube's polygons"), Model->Polys->Element.Num(), 6);
				Test.TestTrue(TEXT("Brush polygons are owned by the possessed volume"), Model->Polys->IsIn(PossessedVolume));
			}
			Test.TestEqual(TEXT("Brush model has the cube's BSP nodes"), Model->Nodes.Num(), 6);
		}
		else
		{
			Test.TestNull(TEXT("Possessed volume has no brush model"), PossessedVolume->Brush.Get());
			Test.TestNull(TEXT("Brush component has no model"), BrushComponent->Brush.Get());
		}

		const UBodySetup* BodySetup = BrushComponent->BrushBodySetup;
		if (Test.TestNotNull(TEXT("Brush component has a body setup"), BodySetup))
		{
			Test.TestTrue(TEXT("Body setup is owned by the possessed volume"), BodySetup->IsIn(PossessedVolume));
			Test.TestTrue(TEXT("Body setup has collision"), BodySetup->AggGeom.GetElementCount() > 0);
		}
		Test.TestTrue(TEXT("Brush component has bounds"), BrushComponent->Bounds.SphereRadius > 0.0);

		// The package holding the volume must save without referencing objects private to the spawnable template's package.
		UPackage* VolumePackage = PossessedVolume->GetPackage();
		UObject* SaveAsset = VolumePackage == EditorWorld->GetPackage() ? static_cast<UObject*>(EditorWorld) : static_cast<UObject*>(PossessedVolume);
		const FString SaveFilename = FPaths::AutomationTransientDir() / TEXT("LevelSequenceEditorConvertBrushBindingTests") + FPackageName::GetMapPackageExtension();
		ON_SCOPE_EXIT
		{
			IFileManager::Get().Delete(*SaveFilename, false, true, true);
		};

		// The copy goes to a temporary file, so the open map keeps its dirty state, GUID and newly created flag.
		const bool bWasNewlyCreated = VolumePackage->HasAnyPackageFlags(PKG_NewlyCreated);
		ON_SCOPE_EXIT
		{
			if (bWasNewlyCreated)
			{
				VolumePackage->SetPackageFlags(PKG_NewlyCreated);
			}
		};

		FConvertBrushSaveErrors SaveErrors;
		FSavePackageArgs SaveArgs;
		SaveArgs.SaveFlags = SAVE_KeepDirty | SAVE_KeepPersistentGUID;
		// The startup map is untitled and its world is not RF_Standalone, so the world is passed as the only root.
		SaveArgs.TopLevelFlags = RF_NoFlags;
		SaveArgs.Error = &SaveErrors;
		const bool bSaved = UPackage::SavePackage(VolumePackage, SaveAsset, *SaveFilename, SaveArgs);
		Test.TestTrue(FString::Printf(TEXT("The map saves (%s)"), *FString::Join(SaveErrors.Messages, TEXT("; "))), bSaved);

		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelSequenceEditorConvertBrushBindingTests,
	"AI.Sequencer.LevelSequenceEditorTools.ConvertBrushSpawnableToPossessable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FLevelSequenceEditorConvertBrushBindingTests::RunTest(const FString& Parameters)
{
	using namespace UE::LevelSequenceEditor::Tests;
	return RunConvertBrushSpawnableToPossessable(*this, EConvertBrushSource::WithModel);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelSequenceEditorConvertBodySetupBrushBindingTests,
	"AI.Sequencer.LevelSequenceEditorTools.ConvertBodySetupOnlyBrushSpawnableToPossessable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FLevelSequenceEditorConvertBodySetupBrushBindingTests::RunTest(const FString& Parameters)
{
	using namespace UE::LevelSequenceEditor::Tests;
	return RunConvertBrushSpawnableToPossessable(*this, EConvertBrushSource::BodySetupOnly);
}

#endif
