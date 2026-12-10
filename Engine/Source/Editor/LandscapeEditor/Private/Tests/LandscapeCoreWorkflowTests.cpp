// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#if WITH_EDITOR

#include "CoreMinimal.h"
#include "Engine/World.h"
#include "CQTest.h"
#include "EditorWorldUtils.h"
#include "EngineUtils.h"
#include "Editor.h"
#include "EditorModes.h"
#include "EditorModeManager.h"
#include "Modules/ModuleManager.h"
#include "HAL/IConsoleManager.h"
#include "Landscape.h"
#include "LandscapeComponent.h"
#include "LandscapeDataAccess.h"
#include "LandscapeEditLayer.h"
#include "LandscapeInfo.h"
#include "LandscapeProxy.h"
#include "LandscapeEdMode.h"
#include "EditorModeTools.h"
#include "IAssetViewport.h"
#include "LandscapeEditorDetailCustomization_NewLandscape.h"
#include "LandscapeEditorObject.h"
#include "LandscapeEditorPrivate.h"
#include "LandscapeEdModeTools.h"
#include "LandscapeSettings.h"
#include "LandscapeSplineControlPoint.h"
#include "LandscapeSplineSelection.h"
#include "LandscapeSplinesComponent.h"
#include "LevelEditor.h"
#include "LevelInstance/LevelInstanceActor.h"
#include "LevelInstance/LevelInstanceSubsystem.h"
#include "Layers/LayersSubsystem.h"
#include "Tests/AutomationEditorCommon.h"
#include "Framework/Application/SlateApplication.h"

DEFINE_LOG_CATEGORY_STATIC(LandscapeTestsLog, Log, All);

TEST_CLASS_WITH_FLAGS(LandscapeCoreWorkflow, "Editor.Landscape", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
{
	TUniquePtr<FScopedEditorWorld> ScopedEditorWorld;
	UWorld* World = nullptr;
	const FEditorModeID LandscapeMode = FBuiltinEditorModes::EM_Landscape;
	FEdModeLandscape* LandscapeEditMode = nullptr;
	FModeTool* ActiveTool = nullptr;
	bool bPrevUseInProcessClipboard = false;

	BEFORE_EACH()
	{
		// Force the in-process clipboard for the duration of the test so headless Horde workers don't hit
		// "LogWindows: OpenClipboard failed with error code 5" from Slate's per-frame paste-enablement checks.
		if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Platform.UseInProcessClipboard")))
		{
			bPrevUseInProcessClipboard = CVar->GetBool();
			CVar->Set(true, ECVF_SetByConsole);
		}

		// Initialize world creation values.
		FWorldInitializationValues InitializationValues = {};

		// Define the level template to use ("Basic" template).
		const FString TemplateMap = TEXT("Basic");

		// Set up world partition and streaming properties for the world creation.
		InitializationValues.CreateWorldPartition(false);
		InitializationValues.EnableWorldPartitionStreaming(false);

		// Create a scoped editor world using the specified template and initialization values.
		ScopedEditorWorld = FAutomationEditorCommonUtils::CreateScopedEditorWorld(TemplateMap, InitializationValues);

		// Retrieve the created world's pointer and ensure it is valid.
		World = ScopedEditorWorld->GetWorld();
		ASSERT_THAT(IsNotNull(World, TEXT("World in invalid")));

		// Remove any existing static mesh actors labeled "Floor" from the world to maintain a clean slate.
		CleanupActorsByLabel(TEXT("Floor"));
	}

	// Test verifies Landscape Mode is visible in the selection mode.
	TEST_METHOD(Verify_Landscape_Mode_Is_Visible_In_SelectionPanel)
	{
		bool bIsModeVisible = false;
		// Retrieve the Editor's Asset Editor Subsystem.
		if (const UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
		{
			// Check if the Landscape Mode is registered and retrieve its visibility status.
			FEditorModeInfo ModeInfo;
			if (AssetEditorSubsystem->FindEditorModeInfo(LandscapeMode, ModeInfo))
			{
				bIsModeVisible = ModeInfo.IsVisible();
			}
		}
		// Assert that Landscape Mode is visible in the selection panel.
		ASSERT_THAT(IsTrue(bIsModeVisible, TEXT("Landscape Mode is not visible in the mode selection panel.")));
	}

	// Test verifies that pressing the hotkey (Shift + 2) correctly exposes the Landscape Mode panel in the Unreal Editor.
	TEST_METHOD(Verify_Activate_Landscape_Mode_With_Hotkey)
	{
		// Ensure the Slate Application is initialized
		ASSERT_THAT(IsTrue(FSlateApplication::IsInitialized(), TEXT("SlateApplication should be initialized before proceeding.")));

		FSlateApplication& Slate = FSlateApplication::Get();

		// Define the modifier key states for pressing and releasing the "2" key (Shift + 2)
		const FModifierKeysState KeyTwoDown = {
			true, // Shift is held down
			false, false, false,
			false, false, false, false, false
		};
		const FModifierKeysState KeyTwoRelease = {
			false, // Shift is released
			false, false, false,
			false, false, false, false, false
		};

		// Create key events for pressing and releasing the "2" key with LeftShift as a modifier
		const FKeyEvent HotkeyDownEvent = FKeyEvent(EKeys::Two, KeyTwoDown, 0, false, 0, 0);
		const FKeyEvent HotkeyUpEvent = FKeyEvent(EKeys::Two, KeyTwoRelease, 0, false, 0, 0);

		// Load the Level Editor module and get the active viewport
		FLevelEditorModule* LevelEditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>("LevelEditor");
		ASSERT_THAT(IsNotNull(LevelEditorModule, TEXT("Failed to load LevelEditor module.")));

		const TSharedPtr<IAssetViewport> ActiveViewport = LevelEditorModule->GetFirstActiveViewport();
		ASSERT_THAT(IsNotNull(ActiveViewport, TEXT("Failed to find active Level Editor viewport.")));

		// Set keyboard focus to the active viewport to ensure it receives input
		Slate.ClearAllUserFocus(EFocusCause::SetDirectly);
		const bool bFocusSet = Slate.SetKeyboardFocus(ActiveViewport->AsWidget(), EFocusCause::SetDirectly);
		ASSERT_THAT(IsTrue(bFocusSet, TEXT("Failed to set keyboard focus to the active viewport.")));

		// Simulate the pressing and releasing of the hotkey (Shift + 2)
		Slate.ProcessKeyDownEvent(HotkeyDownEvent);
		Slate.ProcessKeyUpEvent(HotkeyUpEvent);

		// Check if the Landscape Mode panel is activated after the hotkey is pressed
		LandscapeEditMode = static_cast<FEdModeLandscape*>(GLevelEditorModeTools().
			GetActiveMode(FBuiltinEditorModes::EM_Landscape));

		ASSERT_THAT(IsNotNull(LandscapeEditMode, TEXT("Landscape Mode panel is not properly exposed after pressing the hotkey (Shift + 2).")));
	}

	// Test verifies that Landscape Creation is successful and default material is WorldGridMaterial.
	TEST_METHOD(Verify_Landscape_Creation_In_Viewport)
	{
		// Access the Editor Mode Tools to activate Landscape Mode
		FEditorModeTools& EditorModeTools = GLevelEditorModeTools();
		EditorModeTools.ActivateMode(LandscapeMode);
		ASSERT_THAT(IsTrue(EditorModeTools.IsModeActive(LandscapeMode), TEXT("Failed to activate Landscape Mode.")));

		LandscapeEditMode = static_cast<FEdModeLandscape*>(EditorModeTools.GetActiveMode(LandscapeMode));
		ASSERT_THAT(IsNotNull(LandscapeEditMode, TEXT("Failed to retrieve the Landscape Edit Mode.")));

		// Create the landscape using predefined settings
		ALandscape* CreatedLandscape = CreateLandscape();

		// Assert that a landscape object exists in the world after creation
		ASSERT_THAT(IsNotNull(CreatedLandscape, TEXT("Failed to create a landscape in the viewport.")));

		// Verify that the default WorldGridMaterial is applied as the landscape material
		const UMaterialInterface* LandscapeMaterial = CreatedLandscape->GetLandscapeMaterial();
		const FString MaterialName = LandscapeMaterial->GetName();
		ASSERT_THAT(IsTrue(MaterialName.Contains(TEXT("WorldGridMaterial")),
			TEXT("WorldGridMaterial is not applied by default as a landscape material")));
	}

	// Test verifies that when a new landscape is created in the editor, the Sculpt tool is activated by default.
	TEST_METHOD(Verify_Creating_Landscape_Activates_Sculpt_Tool_By_Default)
	{
		// Access the Editor Mode Tools to activate Landscape Mode
		FEditorModeTools& EditorModeTools = GLevelEditorModeTools();
		EditorModeTools.ActivateMode(LandscapeMode);
		ASSERT_THAT(IsTrue(EditorModeTools.IsModeActive(LandscapeMode), TEXT("Failed to activate Landscape Mode.")));

		LandscapeEditMode = static_cast<FEdModeLandscape*>(EditorModeTools.GetActiveMode(LandscapeMode));
		ASSERT_THAT(IsNotNull(LandscapeEditMode, TEXT("Failed to retrieve the Landscape Edit Mode.")));

		// Create the landscape using predefined settings
		ALandscape* CreatedLandscape = CreateLandscape();
		// Assert that a landscape object exists in the world after creation
		ASSERT_THAT(IsNotNull(CreatedLandscape, TEXT("Failed to create a landscape in the viewport.")));

		// Verify that the Sculpt tool is activated by default
		FLandscapeToolMode* ToolMode = LandscapeEditMode->CurrentToolMode;
		ASSERT_THAT(IsNotNull(ToolMode, TEXT("Failed to retrieve current tool for landscape mode.")));

		// Compare the current tool name with the Sculpt tool
		const FName SculptToolName = TEXT("Sculpt");
		const FName ToolName = ToolMode->CurrentToolName;
		ASSERT_THAT(IsTrue(ToolName == SculptToolName, TEXT("Sculpt tool is not activated by default.")));
	}

	// Test verifies that the Sculpt Brush Gizmo is enabled by default when Landscape Mode is activated.
	TEST_METHOD(Verify_Landscape_Sculpt_Brush_Gizmo_Enabled_By_Default)
	{
		// Access the Editor Mode Tools to activate Landscape Mode
		FEditorModeTools& EditorModeTools = GLevelEditorModeTools();
		EditorModeTools.ActivateMode(LandscapeMode);
		ASSERT_THAT(IsTrue(EditorModeTools.IsModeActive(LandscapeMode), TEXT("Failed to activate Landscape Mode.")));

		LandscapeEditMode = static_cast<FEdModeLandscape*>(EditorModeTools.GetActiveMode(LandscapeMode));
		ASSERT_THAT(IsNotNull(LandscapeEditMode, TEXT("Failed to retrieve the Landscape Edit Mode.")));

		// Create the landscape using predefined settings
		ALandscape* CreatedLandscape = CreateLandscape();
		// Assert that a landscape object exists in the world after creation
		ASSERT_THAT(IsNotNull(CreatedLandscape, TEXT("Failed to create a landscape in the viewport.")));

		// Retrieve the current tool mode in Landscape Edit Mode
		FLandscapeToolMode* ToolMode = LandscapeEditMode->CurrentToolMode;
		ASSERT_THAT(IsNotNull(ToolMode, TEXT("Failed to retrieve current tool for landscape mode.")));

		// Retrieve the current landscape brush (gizmo) being used
		FLandscapeBrush* SculptBrush = LandscapeEditMode->CurrentBrush;
		ASSERT_THAT(IsNotNull(SculptBrush, TEXT("Failed to retrieve the active landscape sculpt brush.")));

		// Get the name of the active brush
		const FString ActiveBrushName = FString(SculptBrush->GetBrushName());
		const FString ExpectedBrushName = TEXT("Circle_Smooth");

		ASSERT_THAT(IsTrue(ActiveBrushName == ExpectedBrushName, TEXT("The default landscape sculpt brush is not 'Circle_Smooth'.")));
	}

	// ULandscapeInfo maps a component key to only the first component registered for it, so when two components overlap the merge can
	// never resolve the second one.
	TEST_METHOD(Verify_Landscape_EditLayers_Update_With_Overlapping_Component)
	{
		FEditorModeTools& EditorModeTools = GLevelEditorModeTools();
		EditorModeTools.ActivateMode(LandscapeMode);
		ASSERT_THAT(IsTrue(EditorModeTools.IsModeActive(LandscapeMode), TEXT("Failed to activate Landscape Mode.")));

		LandscapeEditMode = static_cast<FEdModeLandscape*>(EditorModeTools.GetActiveMode(LandscapeMode));
		ASSERT_THAT(IsNotNull(LandscapeEditMode, TEXT("Failed to retrieve the Landscape Edit Mode.")));

		ALandscape* CreatedLandscape = CreateLandscape();
		ASSERT_THAT(IsNotNull(CreatedLandscape, TEXT("Failed to create a landscape in the viewport.")));

		ULandscapeInfo* LandscapeInfo = CreatedLandscape->GetLandscapeInfo();
		ASSERT_THAT(IsNotNull(LandscapeInfo, TEXT("Failed to retrieve the landscape info.")));

		const FIntPoint OverlappedComponentKey(0, 0);
		ULandscapeComponent* ExistingComponent = LandscapeInfo->XYtoComponentMap.FindRef(OverlappedComponentKey);
		ASSERT_THAT(IsNotNull(ExistingComponent, TEXT("Failed to retrieve the landscape component to overlap.")));

		ULandscapeComponent* OverlappingComponent = AddOverlappingComponent(*CreatedLandscape, *ExistingComponent);
		ASSERT_THAT(IsNotNull(OverlappingComponent, TEXT("Failed to add a component overlapping an existing one.")));

		// The test only means anything while the original component is still the one mapped to the key :
		ASSERT_THAT(AreEqual(ExistingComponent, LandscapeInfo->XYtoComponentMap.FindRef(OverlappedComponentKey),
			TEXT("The overlapping component unexpectedly replaced the already-registered one.")));

		CreatedLandscape->RequestLayersContentUpdateForceAll(ELandscapeLayerUpdateMode::Update_All, /*bInUserTriggered = */true);

		// A user triggered change is only reconciled on the update that follows the one processing it, so tick twice :
		CreatedLandscape->ForceUpdateLayersContent();
		CreatedLandscape->ForceUpdateLayersContent();

		// The overlapping component takes no part in the merge, so only the mapped components are expected to be up to date :
		bool bAllMappedComponentsUpdated = true;
		LandscapeInfo->ForAllLandscapeComponents([OverlappingComponent, &bAllMappedComponentsUpdated](ULandscapeComponent* Component)
		{
			if ((Component != OverlappingComponent)
				&& ((Component->GetLayerUpdateFlagPerMode() != 0) || Component->GetUserTriggeredChangeRequested()))
			{
				bAllMappedComponentsUpdated = false;
			}
		});
		ASSERT_THAT(IsTrue(bAllMappedComponentsUpdated, TEXT("The edit layers update left pending update flags on a mapped landscape component.")));
		ASSERT_THAT(IsTrue(CreatedLandscape->IsUpToDate(), TEXT("The landscape still has pending edit layers updates.")));
		ASSERT_THAT(AreEqual(ExistingComponent, LandscapeInfo->XYtoComponentMap.FindRef(OverlappedComponentKey),
			TEXT("The overlapping component unexpectedly got mapped.")));
	}

	// Test verifies that a spline selection inside a Level Instance doesn't keep the Level Instance's level alive once its edit ends
	TEST_METHOD(Verify_Spline_Selection_Is_Released_With_Its_Level)
	{
		ULevelInstanceSubsystem* LevelInstanceSubsystem = World->GetSubsystem<ULevelInstanceSubsystem>();
		ASSERT_THAT(IsNotNull(LevelInstanceSubsystem, TEXT("The world has no Level Instance subsystem.")));

		FEditorModeTools& EditorModeTools = GLevelEditorModeTools();
		EditorModeTools.ActivateMode(LandscapeMode);
		LandscapeEditMode = static_cast<FEdModeLandscape*>(EditorModeTools.GetActiveMode(LandscapeMode));
		ASSERT_THAT(IsNotNull(LandscapeEditMode, TEXT("Landscape Mode is not active.")));

		// A landscape in the persistent level keeps the mode targeting a landscape, and so the Splines tool active, once the Level Instance's
		// landscape is gone
		ASSERT_THAT(IsNotNull(CreateLandscape(), TEXT("Failed to create the persistent level's landscape.")));

		// Instance an engine level so the test doesn't depend on project content. The edit is discarded, so nothing is saved.
		ALevelInstance* LevelInstance = World->SpawnActor<ALevelInstance>();
		ASSERT_THAT(IsNotNull(LevelInstance, TEXT("Failed to spawn the Level Instance.")));
		const TSoftObjectPtr<UWorld> LevelInstanceWorld(FSoftObjectPath(TEXT("/Engine/Maps/Entry.Entry")));
		ASSERT_THAT(IsTrue(LevelInstance->SetWorldAsset(LevelInstanceWorld), TEXT("Failed to set the Level Instance's level.")));

		FText CannotEditReason;
		ASSERT_THAT(IsTrue(LevelInstanceSubsystem->CanEditLevelInstance(LevelInstance, &CannotEditReason), CannotEditReason.ToString()));
		LevelInstanceSubsystem->EditLevelInstance(LevelInstance);
		ASSERT_THAT(IsTrue(LevelInstanceSubsystem->IsEditingLevelInstance(LevelInstance), TEXT("The Level Instance is not being edited.")));
		ULevel* EditLevel = LevelInstanceSubsystem->GetLevelInstanceLevel(LevelInstance);
		ASSERT_THAT(IsNotNull(EditLevel, TEXT("The Level Instance has no edit level.")));
		ASSERT_THAT(AreEqual(EditLevel, World->GetCurrentLevel(), TEXT("The edit level is not the current level.")));

		// Editing the Level Instance deactivates the other modes. New landscapes are created in the current level, i.e. inside the Level Instance
		EditorModeTools.ActivateMode(LandscapeMode);
		LandscapeEditMode = static_cast<FEdModeLandscape*>(EditorModeTools.GetActiveMode(LandscapeMode));
		ASSERT_THAT(IsNotNull(LandscapeEditMode, TEXT("Landscape Mode is not active while editing the Level Instance.")));
		ALandscape* Landscape = CreateLandscape();
		ASSERT_THAT(IsNotNull(Landscape, TEXT("Failed to create the Level Instance's landscape.")));
		ASSERT_THAT(AreEqual(EditLevel, Landscape->GetLevel(), TEXT("The landscape was not created inside the Level Instance.")));

		Landscape->CreateSplineComponent();
		ULandscapeSplinesComponent* SplinesComponent = Landscape->GetSplinesComponent();
		ASSERT_THAT(IsNotNull(SplinesComponent, TEXT("The landscape has no splines component.")));
		ULandscapeSplineControlPoint* ControlPoint = NewObject<ULandscapeSplineControlPoint>(SplinesComponent, NAME_None, RF_Transactional);
		SplinesComponent->GetControlPoints().Add(ControlPoint);

		LandscapeEditMode->SetCurrentTool(UE::Landscape::Editor::Private::Tool::Splines);
		ASSERT_THAT(IsTrue(LandscapeEditMode->IsToolActive(UE::Landscape::Editor::Private::Tool::Splines), TEXT("The Splines tool is not active.")));
		LandscapeEditMode->SelectAllSplineControlPoints(ESplineNavigationFlags::None);
		ASSERT_THAT(IsTrue(ControlPoint->IsSplineSelected(), TEXT("The control point was not selected.")));

		// Ending the edit removes the level from the world and garbage collects it right away. A spline selection still referencing it
		// keeps it alive, which is reported as a leak.
		const TWeakObjectPtr<ULevel> WeakEditLevel(EditLevel);
		ASSERT_THAT(IsTrue(LevelInstanceSubsystem->CommitLevelInstance(LevelInstance, /*bDiscardEdits =*/true),
			TEXT("Failed to discard the Level Instance edit.")));
		ASSERT_THAT(IsFalse(WeakEditLevel.IsValid(/*bEvenIfGarbage =*/true), TEXT("The Level Instance's level was not garbage collected.")));
		ASSERT_THAT(IsTrue(LandscapeEditMode->IsToolActive(UE::Landscape::Editor::Private::Tool::Splines),
			TEXT("The Splines tool is no longer active.")));
		TSet<AActor*> SelectedSplineOwners;
		LandscapeEditMode->GetSelectedSplineOwners(SelectedSplineOwners);
		ASSERT_THAT(IsTrue(SelectedSplineOwners.IsEmpty(), TEXT("The spline selection is not empty.")));
	}

	AFTER_EACH()
	{
		// Restore the clipboard CVar to its pre-test value.
		if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Platform.UseInProcessClipboard")))
		{
			CVar->Set(bPrevUseInProcessClipboard, ECVF_SetByConsole);
		}

		FEditorModeTools& EditorModeTools = GLevelEditorModeTools();
		// Reset the EditorMode to Default
		const FEditorModeID DefaultMode = FBuiltinEditorModes::EM_Default;
		if (!EditorModeTools.IsModeActive(DefaultMode))
		{
			EditorModeTools.ActivateMode(DefaultMode);
		}
		ON_SCOPE_EXIT
		{
			ScopedEditorWorld.Reset();
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		};
	}

	void CleanupActorsByLabel(const FString& ActorLabel) const
	{
		const FString ActorName = ActorLabel;
		for (AActor* Actor : TActorRange<AActor>(World))
		{
			if (Actor->GetActorLabel() == ActorName)
			{
				ULayersSubsystem* Layers = GEditor->GetEditorSubsystem<ULayersSubsystem>();
				if (Actor->CanModify())
				{
					GEditor->SelectActor(Actor, false, false);
					Layers->DisassociateActorFromLayers(Actor);
					World->EditorDestroyActor(Actor, true);
					break;
				}
			}
		}
	}

	// Adds a second component covering InExistingComponent's section
	static ULandscapeComponent* AddOverlappingComponent(ALandscape& InLandscape, const ULandscapeComponent& InExistingComponent)
	{
		ALandscapeProxy* LandscapeProxy = InExistingComponent.GetLandscapeProxy();
		if (LandscapeProxy == nullptr)
		{
			UE_LOGF(LandscapeTestsLog, Error, "Failed to retrieve the landscape proxy of the component to overlap.");
			return nullptr;
		}

		ULandscapeComponent* OverlappingComponent = NewObject<ULandscapeComponent>(LandscapeProxy, NAME_None, RF_Transactional);
		const FIntPoint SectionBase = InExistingComponent.GetSectionBase();
		OverlappingComponent->Init(
			SectionBase.X, SectionBase.Y,
			LandscapeProxy->ComponentSizeQuads,
			LandscapeProxy->NumSubsections,
			LandscapeProxy->SubsectionSizeQuads
		);

		// The final heightmap has to exist before the edit layer data can be added on top of it :
		TArray<FColor> HeightData;
		const int32 ComponentVerts = (OverlappingComponent->SubsectionSizeQuads + 1) * OverlappingComponent->NumSubsections;
		HeightData.Init(LandscapeDataAccess::GetDefaultPackedHeightColor(), FMath::Square(ComponentVerts));
		OverlappingComponent->InitHeightmapData(HeightData, /*bUpdateCollision = */false);

		for (const ULandscapeEditLayerBase* EditLayer : InLandscape.GetEditLayersConst())
		{
			if (EditLayer != nullptr)
			{
				TMap<UTexture2D*, UTexture2D*> CreatedHeightmapTextures;
				OverlappingComponent->AddDefaultLayerData(EditLayer->GetGuid(), { OverlappingComponent }, CreatedHeightmapTextures);
			}
		}

		OverlappingComponent->UpdateMaterialInstances();
		OverlappingComponent->RegisterComponent();

		return OverlappingComponent;
	}

	static ALandscape* CreateLandscape()
	{
		// Access the Editor Mode Tools to activate Landscape Mode
		FEditorModeTools& EditorModeTools = GLevelEditorModeTools();
		// Retrieve the active Landscape Edit Mode and ensure it's not null
		const FEdModeLandscape* LandscapeEditMode = static_cast<FEdModeLandscape*>(EditorModeTools.GetActiveMode(FBuiltinEditorModes::EM_Landscape));
		if (!LandscapeEditMode)
		{
			UE_LOGF(LandscapeTestsLog, Error, "Failed to retrieve the Landscape Edit Mode.");
			return nullptr;
		}

		// Set up the necessary UISettings for landscape creation
		LandscapeEditMode->UISettings->NewLandscape_QuadsPerSection = 63;
		LandscapeEditMode->UISettings->NewLandscape_SectionsPerComponent = 1;
		LandscapeEditMode->UISettings->NewLandscape_ComponentCount.X = 8;
		LandscapeEditMode->UISettings->NewLandscape_ComponentCount.Y = 8;
		LandscapeEditMode->UISettings->NewLandscape_ClampSize();

		// The tests expect the default landscape material, not the cached material from the editor ini.
		if (const ULandscapeSettings* LandscapeSettings = GetDefault<ULandscapeSettings>())
		{
			LandscapeEditMode->UISettings->NewLandscape_Material = LandscapeSettings->GetDefaultLandscapeMaterial().LoadSynchronous();
		}

		// Call the function that triggers the landscape creation
		const TSharedPtr<FLandscapeEditorDetailCustomization_NewLandscape> Customization = MakeShareable(new FLandscapeEditorDetailCustomization_NewLandscape);
		const FReply Reply = Customization->OnCreateButtonClicked();

		// Ensure that the function executed successfully
		if (!Reply.IsEventHandled())
		{
			UE_LOGF(LandscapeTestsLog, Error, "Create button click event was not handled successfully.");
			return nullptr;
		}

		// Verify that the landscape has been created in the viewport
		UWorld* EditorWorld = EditorModeTools.GetWorld();
		for (ALandscape* Landscape : TActorRange<ALandscape>(EditorWorld))
		{
			if (LandscapeEditMode->GetLandscape()->GetActorNameOrLabel() == Landscape->GetActorNameOrLabel())
			{
				return Landscape;
			}
		}

		// If no landscape was found, log the failure and return nullptr
		UE_LOGF(LandscapeTestsLog, Error, "No landscape was created in the viewport.");
		return nullptr;
	}
};

#endif

#endif
