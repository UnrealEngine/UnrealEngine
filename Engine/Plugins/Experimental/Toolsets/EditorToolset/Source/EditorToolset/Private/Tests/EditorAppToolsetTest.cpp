// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "CollectionManagerModule.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "EditorActorFolders.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "FolderTreeItem.h"
#include "ILevelEditor.h"
#include "ISceneOutliner.h"
#include "LevelEditor.h"
#include "LevelEditorViewport.h"
#include "Misc/Guid.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Misc/App.h"
#include "Misc/CoreMiscDefines.h"
#include "Subsystems/UnrealEditorSubsystem.h"
#include "UObject/StrongObjectPtr.h"
#include "EditorAppToolset.h"
#include "EditorAppToolsetTestUtilities.h"
#include "ToolsetRegistry/ToolCallAsyncResultVoid.h"
#include "ToolsetRegistry/ToolCallAsyncResultImage.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"


#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	TSharedPtr<FJsonObject> ParseJsonObject(const FString& JsonString)
	{
		TSharedPtr<FJsonObject> JsonObject;
		if (JsonString.IsEmpty())
		{
			return nullptr;
		}
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonString);
		FJsonSerializer::Deserialize(Reader, JsonObject);
		return JsonObject;
	}

	template<typename CVarTypeT>
	struct FCVarTestFixture
	{
		FCVarTestFixture(const CVarTypeT& InitialValue) :
			CVarNamespace(TEXT("toolset.")),
			CVarName(FString::Printf(TEXT("%stest.Test%s"), *CVarNamespace, GetTypeSuffix())),
			CVar(*CVarName, InitialValue, TEXT("A test cvar."))
		{
			// TAutoConsoleVariable destruction leaves the object in the registry with
			// ECVF_Unregistered set, and re-registration of the same name/type keeps
			// the previous value (see FConsoleManager::AddConsoleObject). Force the
			// requested initial value so each test starts from a known state.
			CVar->AsVariable()->Set(*LexToString(InitialValue), ECVF_SetByConsole);
		}

		// Per-type suffix so fixtures of different types don't collide on the same name.
		// TAutoConsoleVariable's destructor leaves the object in the registry with
		// ECVF_Unregistered (bKeepCVarObject=true), and a same-name re-registration
		// with a different type returns the original — clobbering the new type.
		static const TCHAR* GetTypeSuffix()
		{
			if constexpr (std::is_same_v<CVarTypeT, bool>)    return TEXT("Bool");
			else if constexpr (std::is_same_v<CVarTypeT, int>)     return TEXT("Int");
			else if constexpr (std::is_same_v<CVarTypeT, float>)   return TEXT("Float");
			else if constexpr (std::is_same_v<CVarTypeT, FString>) return TEXT("String");
			else return TEXT("Other");
		}

		TSharedPtr<FJsonObject> FindCVarJsonData() const
		{
			TSharedPtr<FJsonObject> CVarJsonData =
				ParseJsonObject(UEditorAppToolset::SearchCVars(CVarNamespace));
			if (!CVarJsonData)
			{
				return nullptr;
			}
			const TSharedPtr<FJsonObject>* CommandJson = nullptr;
			CVarJsonData->TryGetObjectField(CVarName, CommandJson);
			return CommandJson ? *CommandJson : nullptr;
		}

		FString CVarNamespace;
		FString CVarName;
		TAutoConsoleVariable<CVarTypeT> CVar;
	};
}

BEGIN_DEFINE_SPEC(FEditorAppToolsetSpec, "AIAssistant.Toolsets.EditorToolset.EditorAppToolsetSpec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FEditorAppToolsetSpec)

void FEditorAppToolsetSpec::Define()
{
	It(TEXT("Can find a bool cvar"), [this]()
	{
		FCVarTestFixture<bool> Fixture(true);
		TSharedPtr<FJsonObject> CommandJson = Fixture.FindCVarJsonData();
		TestTrue("CVar", CommandJson.IsValid());
		if (!CommandJson)
		{
			return;
		}
		TestEqual("CVar", CommandJson->GetStringField(
			FString(TEXT("help"))), Fixture.CVar->GetHelp());
		bool Value = false;
		TestTrue("CVar", CommandJson->TryGetBoolField(
			FString(TEXT("value")), Value));
		TestEqual("CVar", Value, Fixture.CVar->AsVariable()->GetBool());
	});

	It(TEXT("Can find an int cvar"), [this]()
	{
		FCVarTestFixture<int> Fixture(5);
		TSharedPtr<FJsonObject> CommandJson = Fixture.FindCVarJsonData();
		TestTrue("CVar", CommandJson.IsValid());
		if (!CommandJson)
		{
			return;
		}
		TestEqual("CVar", CommandJson->GetStringField(
			FString(TEXT("help"))), Fixture.CVar->GetHelp());
		int32 Value = 0;
		TestTrue("CVar", CommandJson->TryGetNumberField(FString(TEXT("value")), Value));
		TestEqual("CVar", Value, Fixture.CVar->AsVariable()->GetInt());
	});

	It(TEXT("Can find an float cvar"), [this]()
	{
		FCVarTestFixture<float> Fixture(5.0);
		TSharedPtr<FJsonObject> CommandJson = Fixture.FindCVarJsonData();
		TestTrue("CVar", CommandJson.IsValid());
		if (!CommandJson)
		{
			return;
		}
		TestEqual("CVar", CommandJson->GetStringField(
			FString(TEXT("help"))), Fixture.CVar->GetHelp());
		float Value = 0;
		TestTrue("CVar", CommandJson->TryGetNumberField(
			FString(TEXT("value")), Value));
		TestEqual("CVar", Value, Fixture.CVar->AsVariable()->GetFloat());
	});

	It(TEXT("Can find an string cvar"), [this]()
	{
		FCVarTestFixture<FString> Fixture(TEXT("testy"));
		TSharedPtr<FJsonObject> CommandJson = Fixture.FindCVarJsonData();
		TestTrue("CVar", CommandJson.IsValid());
		if (!CommandJson)
		{
			return;
		}
		TestEqual("CVar", CommandJson->GetStringField(
			FString(TEXT("help"))), Fixture.CVar->GetHelp());
		FString Value;
		TestTrue("CVar", CommandJson->TryGetStringField(
			FString(TEXT("value")), Value));
		TestEqual("CVar", Value, Fixture.CVar->AsVariable()->GetString());
	});

	It(TEXT("Can get default values from cvars"), [this]()
	{
		IConsoleManager& ConsoleManager = IConsoleManager::Get();
		FString CVarName(TEXT("toolset.test.TestBit"));
		static uint8 Force0Mask[1] = { 0 };
		static uint8 Force1Mask[1] = { 0 };
		const uint32 BitNumber = 0;
		IConsoleVariable* CVar = ConsoleManager.RegisterConsoleVariableBitRef(
			*CVarName, TEXT("MyFlag"), BitNumber, Force0Mask, Force1Mask, TEXT("Test"));
		TestTrue("CVar", !UEditorAppToolset::SearchCVars(CVarName).IsEmpty());
		ConsoleManager.UnregisterConsoleObject(CVar);
	});


	It(TEXT("Skips disabled cvar"), [this]()
	{
		FString CVarName(TEXT("toolset.test.TestDisabled"));
		TAutoConsoleVariable<bool> CVar(*CVarName, true, TEXT("A disabled cvar."), ECVF_Unregistered);
		FString CVarJsonString = UEditorAppToolset::SearchCVars(CVarName);
		TSharedPtr<FJsonObject> CVarJsonData = ParseJsonObject(CVarJsonString);
		TestTrue("CVar", CVarJsonData.IsValid());
		TestEqual("CVar", CVarJsonData->Values.Num(), 0);
	});

	It(TEXT("GetCVarValue returns the value of a bool cvar"), [this]()
	{
		FCVarTestFixture<bool> Fixture(true);
		TestEqual("Value", UEditorAppToolset::GetCVarValue(Fixture.CVarName), FString(TEXT("true")));
	});

	It(TEXT("GetCVarValue returns the value of an int cvar"), [this]()
	{
		FCVarTestFixture<int> Fixture(42);
		TestEqual("Value", UEditorAppToolset::GetCVarValue(Fixture.CVarName), FString(TEXT("42")));
	});

	It(TEXT("GetCVarValue returns the value of a float cvar"), [this]()
	{
		FCVarTestFixture<float> Fixture(1.5f);
		TestEqual("Value", UEditorAppToolset::GetCVarValue(Fixture.CVarName), FString(TEXT("1.5")));
	});

	It(TEXT("GetCVarValue returns the value of a string cvar"), [this]()
	{
		FCVarTestFixture<FString> Fixture(TEXT("hello"));
		TestEqual("Value", UEditorAppToolset::GetCVarValue(Fixture.CVarName), FString(TEXT("hello")));
	});

	It(TEXT("GetCVarValue raises a script error for a non-existent cvar"), [this]()
	{
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		Handler.CaptureErrorsIn([]
		{
			UEditorAppToolset::GetCVarValue(TEXT("toolset.test.DoesNotExist"));
		});
		TestTrue("Script error raised", Handler.GetException().Contains(TEXT("not found")));
	});

	It(TEXT("SetCVarValue updates a bool cvar"), [this]()
	{
		FCVarTestFixture<bool> Fixture(false);
		UEditorAppToolset::SetCVarValue(Fixture.CVarName, TEXT("true"));
		TestEqual("Value", Fixture.CVar->AsVariable()->GetBool(), true);
	});

	It(TEXT("SetCVarValue updates an int cvar"), [this]()
	{
		FCVarTestFixture<int> Fixture(0);
		UEditorAppToolset::SetCVarValue(Fixture.CVarName, TEXT("123"));
		TestEqual("Value", Fixture.CVar->AsVariable()->GetInt(), 123);
	});

	It(TEXT("SetCVarValue updates a float cvar"), [this]()
	{
		FCVarTestFixture<float> Fixture(0.f);
		UEditorAppToolset::SetCVarValue(Fixture.CVarName, TEXT("2.5"));
		TestEqual("Value", Fixture.CVar->AsVariable()->GetFloat(), 2.5f);
	});

	It(TEXT("SetCVarValue updates a string cvar"), [this]()
	{
		FCVarTestFixture<FString> Fixture(TEXT("before"));
		UEditorAppToolset::SetCVarValue(Fixture.CVarName, TEXT("after"));
		TestEqual("Value", Fixture.CVar->AsVariable()->GetString(), FString(TEXT("after")));
	});

	It(TEXT("SetCVarValue raises a script error for a non-existent cvar"), [this]()
	{
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		Handler.CaptureErrorsIn([]
		{
			UEditorAppToolset::SetCVarValue(TEXT("toolset.test.DoesNotExist"), TEXT("1"));
		});
		TestTrue("Script error raised", Handler.GetException().Contains(TEXT("not found")));
	});

	It(TEXT("SetCVarValue raises a script error for a read-only cvar"), [this]()
	{
		FString CVarName(TEXT("toolset.test.TestReadOnly"));
		TAutoConsoleVariable<int> CVar(*CVarName, 7, TEXT("A read-only cvar."), ECVF_ReadOnly);
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		Handler.CaptureErrorsIn([&CVarName]
		{
			UEditorAppToolset::SetCVarValue(CVarName, TEXT("9"));
		});
		TestTrue("Script error raised", Handler.GetException().Contains(TEXT("read-only")));
		// Underlying value is unchanged.
		TestEqual("Value", CVar->AsVariable()->GetInt(), 7);
	});

	It(TEXT("SetCVarValue rejects non-bool input for a bool cvar"), [this]()
	{
		FCVarTestFixture<bool> Fixture(true);
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		Handler.CaptureErrorsIn([&Fixture]
		{
			UEditorAppToolset::SetCVarValue(Fixture.CVarName, TEXT("yes"));
		});
		TestTrue("Script error mentions bool", Handler.GetException().Contains(TEXT("bool")));
		// Underlying value is unchanged.
		TestEqual("Value", Fixture.CVar->AsVariable()->GetBool(), true);
	});

	It(TEXT("SetCVarValue accepts numeric forms for a bool cvar"), [this]()
	{
		FCVarTestFixture<bool> Fixture(true);
		UEditorAppToolset::SetCVarValue(Fixture.CVarName, TEXT("0"));
		TestEqual("0 sets false", Fixture.CVar->AsVariable()->GetBool(), false);
		UEditorAppToolset::SetCVarValue(Fixture.CVarName, TEXT("1"));
		TestEqual("1 sets true", Fixture.CVar->AsVariable()->GetBool(), true);
	});

	It(TEXT("SetCVarValue rejects non-int input for an int cvar"), [this]()
	{
		FCVarTestFixture<int> Fixture(42);
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		Handler.CaptureErrorsIn([&Fixture]
		{
			UEditorAppToolset::SetCVarValue(Fixture.CVarName, TEXT("abc"));
		});
		TestTrue("Script error mentions int", Handler.GetException().Contains(TEXT("int")));
		// Underlying value is unchanged (would silently coerce to 0 without validation).
		TestEqual("Value", Fixture.CVar->AsVariable()->GetInt(), 42);
	});

	It(TEXT("SetCVarValue rejects non-float input for a float cvar"), [this]()
	{
		FCVarTestFixture<float> Fixture(1.5f);
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		Handler.CaptureErrorsIn([&Fixture]
		{
			UEditorAppToolset::SetCVarValue(Fixture.CVarName, TEXT("abc"));
		});
		TestTrue("Script error mentions float", Handler.GetException().Contains(TEXT("float")));
		// Underlying value is unchanged.
		TestEqual("Value", Fixture.CVar->AsVariable()->GetFloat(), 1.5f);
	});

	// CaptureAssetImage tests

	It(TEXT("CaptureAssetImage returns an error for a non-existent asset"), [this]()
	{
		UToolCallAsyncResultImage* Result = UEditorAppToolset::CaptureAssetImage(
			TEXT("/Game/NonExistent/DoesNotExist.DoesNotExist"));
		if (TestNotNull(TEXT("Result"), Result) || !Result) return;
		// Error is set synchronously before CaptureAssetImage returns.
		TestTrue("Complete", Result->bIsComplete);
		TestFalse("Error is set", Result->Error.IsEmpty());
	});

	It(TEXT("CaptureAssetImage renders a thumbnail for a static mesh"), [this]()
	{
		if (!FApp::CanEverRender())
		{
			// Rendering is disabled; skipping thumbnail test.
			return;
		}

		UToolCallAsyncResultImage* Result = UEditorAppToolset::CaptureAssetImage(
			TEXT("/Engine/BasicShapes/Cube.Cube"));
		if (!TestNotNull("Result", Result))
		{
			return;
		}

		TStrongObjectPtr<UToolCallAsyncResultImage> StrongResult(Result);

		AddCommand(new FFunctionLatentCommand(
			[this, StrongResult]() mutable -> bool
			{
				if (!StrongResult->bIsComplete)
				{
					return false; // not done yet
				}
				TestTrue("No error", StrongResult->Error.IsEmpty());
				TestFalse("Has image data", StrongResult->Value.Data.IsEmpty());
				TestEqual("MIME type",
					StrongResult->Value.MimeType, FString(TEXT("image/png")));
				return true; // done
			}));
	});

	It(TEXT("CaptureAssetImage errors when given the current level path"), [this]()
	{
		UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!EditorWorld)
		{
			AddInfo(TEXT("Skipped: no editor world available."));
			return;
		}

		const FString CurrentLevelPath = EditorWorld->GetOutermost()->GetName();
		UToolCallAsyncResultImage* Result =
			UEditorAppToolset::CaptureAssetImage(CurrentLevelPath);
		if (!TestNotNull("Result", Result))
		{
			return;
		}
		// Error is set synchronously: levels are not supported by CaptureAssetImage.
		TestTrue("Complete", Result->bIsComplete);
		TestTrue(
			FString::Printf(TEXT("Error mentions CaptureViewport: '%s'"), *Result->Error),
			Result->Error.Contains(TEXT("CaptureViewport")));
	});

	It(TEXT("CaptureEditorImage screenshots the entire editor window"), [this]()
	{
		if (GIsBuildMachine || !FApp::CanEverRender() || !GCurrentLevelEditingViewportClient)
		{
			AddInfo(TEXT("Skipped: requires an interactive level viewport (GCurrentLevelEditingViewportClient)."));
			return;
		}

		FToolsetImage Result = UEditorAppToolset::CaptureEditorImage();
		TestFalse("Has image data", Result.Data.IsEmpty());
		TestEqual("MIME type", Result.MimeType, FString(TEXT("image/png")));
	});

	It(TEXT("CaptureViewport returns a PNG with no annotations when no config is provided"), [this]()
	{
		// Reads from the current level viewport client. Skip on build machines / headless
		// runs where GCurrentLevelEditingViewportClient is not set up.
		if (GIsBuildMachine || !FApp::CanEverRender() || !GCurrentLevelEditingViewportClient)
		{
			AddInfo(TEXT("Skipped: requires an interactive level viewport (GCurrentLevelEditingViewportClient)."));
			return;
		}

		FViewportCapture Result = UEditorAppToolset::CaptureViewport({}, {});

		TestFalse("Has image data", Result.Image.Data.IsEmpty());
		TestEqual("MIME type", Result.Image.MimeType, FString(TEXT("image/png")));
		TestTrue("Camera FOV populated", Result.CameraFOV > 0.f);
		// Annotation fields stay at their defaults when no config was provided.
		TestEqual("Grid spacing default", Result.Grid.SpacingCm, 0.f);
		TestEqual("Grid extent default", Result.Grid.ExtentCm, 0.f);
		TestEqual("LabeledActors empty", Result.LabeledActors.Num(), 0);
	});

	It(TEXT("CaptureViewport echoes grid metadata when annotations are configured"), [this]()
	{
		// Reads from the current level viewport client. Skip on build machines / headless
		// runs where GCurrentLevelEditingViewportClient is not set up.
		if (GIsBuildMachine || !FApp::CanEverRender() || !GCurrentLevelEditingViewportClient)
		{
			AddInfo(TEXT("Skipped: requires an interactive level viewport (GCurrentLevelEditingViewportClient)."));
			return;
		}

		FViewportAnnotationConfig Config;
		Config.GridSpacing = 500.f;
		Config.GridExtent = 5000.f;
		Config.GridHeight = 0.f;
		Config.MaxLabelDistance = 5000.f;

		FViewportCapture Result = UEditorAppToolset::CaptureViewport({}, Config);

		TestFalse("Has image data", Result.Image.Data.IsEmpty());
		TestEqual("MIME type", Result.Image.MimeType, FString(TEXT("image/png")));
		// Grid parameters are echoed back unchanged.
		TestEqual("Grid spacing echoed", Result.Grid.SpacingCm, 500.f);
		TestEqual("Grid extent echoed", Result.Grid.ExtentCm, 5000.f);
		TestEqual("Grid Height echoed", Result.Grid.Height, 0.f);
	});

	It(TEXT("CaptureViewport with CaptureTransform reflects the requested pose and restores the viewport camera"), [this]()
	{
		// Reads from the current level viewport client. Skip on build machines / headless
		// runs where GCurrentLevelEditingViewportClient is not set up.
		if (GIsBuildMachine || !FApp::CanEverRender() || !GCurrentLevelEditingViewportClient)
		{
			AddInfo(TEXT("Skipped: requires an interactive level viewport (GCurrentLevelEditingViewportClient)."));
			return;
		}

		const FVector OriginalLocation = GCurrentLevelEditingViewportClient->GetViewLocation();
		const FRotator OriginalRotation = GCurrentLevelEditingViewportClient->GetViewRotation();

		const FVector RequestedLocation(1234.5f, -678.9f, 250.f);
		const FRotator RequestedRotation(-15.f, 45.f, 0.f);

		FViewportCapture Result = UEditorAppToolset::CaptureViewport(
			FTransform(RequestedRotation, RequestedLocation), {});

		// The captured image reports the requested pose, not the original viewport pose.
		TestFalse("Has image data", Result.Image.Data.IsEmpty());
		TestEqual("CameraLocation reflects requested pose", Result.CameraLocation, RequestedLocation);
		TestEqual("CameraRotation pitch reflects requested pose", Result.CameraRotation.Pitch, RequestedRotation.Pitch);
		TestEqual("CameraRotation yaw reflects requested pose", Result.CameraRotation.Yaw, RequestedRotation.Yaw);

		// The live viewport camera is restored on the way out.
		TestEqual("Live ViewLocation restored", GCurrentLevelEditingViewportClient->GetViewLocation(), OriginalLocation);
		const FRotator RestoredRotation = GCurrentLevelEditingViewportClient->GetViewRotation();
		TestEqual("Live ViewRotation pitch restored", RestoredRotation.Pitch, OriginalRotation.Pitch);
		TestEqual("Live ViewRotation yaw restored", RestoredRotation.Yaw, OriginalRotation.Yaw);
	});

	// Actor selection tests

	It(TEXT("GetSelectedActors and SelectActors round-trip"), [this]()
	{
		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!World)
		{
			return;
		}

		TArray<AActor*> OriginalSelection = UEditorAppToolset::GetSelectedActors();

		AActor* TempActor = World->SpawnActor<AActor>(AActor::StaticClass());
		if (!TestNotNull("TempActor", TempActor)) return;

		ON_SCOPE_EXIT
		{
			UEditorAppToolset::SelectActors(OriginalSelection);
			TempActor->Destroy();
		};

		UEditorAppToolset::SelectActors({TempActor});
		TestTrue("TempActor is selected",
			UEditorAppToolset::GetSelectedActors().Contains(TempActor));
	});

	It(TEXT("SelectOutlinerFolders and GetSelectedOutlinerFolders round-trip"), [this]()
	{
		if (FApp::IsUnattended())
		{
			AddInfo(TEXT("Skipping: outliner selection requires an active editor UI."));
			return;
		}
		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!World)
		{
			AddInfo(TEXT("Skipping: outliner selection requires an active world."));
			return;
		}

		FLevelEditorModule* LevelEditorModule =
			FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor"));
		TSharedPtr<ILevelEditor> LevelEditor =
			LevelEditorModule ? LevelEditorModule->GetFirstLevelEditor() : nullptr;
		if (!LevelEditor.IsValid())
		{
			AddInfo(TEXT("Skipping: no level editor available."));
			return;
		}

		const FFolder NewFolder = FActorFolders::Get().GetDefaultFolderName(
			*World, FFolder::GetInvalidFolder());
		if (!FActorFolders::Get().CreateFolder(*World, NewFolder)) return;
		const FString ExpectedPath = NewFolder.GetPath().ToString();

		// FullRefresh repopulates each outliner on the next tick; the folder won't
		// be in any tree until the refresh runs, so we poll via FUntilCommand and
		// suppress the not-found error until the trees catch up.
		for (const TWeakPtr<ISceneOutliner>& WeakOutliner : LevelEditor->GetAllSceneOutliners())
		{
			if (TSharedPtr<ISceneOutliner> Outliner = WeakOutliner.Pin())
			{
				Outliner->FullRefresh();
			}
		}

		AddCommand(new FUntilCommand(
			[ExpectedPath, World, NewFolder]() -> bool
			{
				UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
				Handler.CaptureErrorsIn([&ExpectedPath]
				{
					UEditorAppToolset::SelectOutlinerFolders({ExpectedPath});
				});
				if (!UEditorAppToolset::GetSelectedOutlinerFolders().Contains(ExpectedPath))
				{
					return false;
				}
				FActorFolders::Get().DeleteFolder(*World, NewFolder);
				return true;
			},
			[this, World, NewFolder]() -> bool
			{
				AddError(TEXT("Timed out waiting for selected folder to round-trip via outliner."));
				FActorFolders::Get().DeleteFolder(*World, NewFolder);
				return true;
			}));
	});

	It(TEXT("SelectOutlinerFolders raises a script error for a non-existent folder"), [this]()
	{
		if (FApp::IsUnattended())
		{
			AddInfo(TEXT("Skipping: outliner selection requires an active editor UI."));
			return;
		}
		FLevelEditorModule* LevelEditorModule =
			FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor"));
		TSharedPtr<ILevelEditor> LevelEditor =
			LevelEditorModule ? LevelEditorModule->GetFirstLevelEditor() : nullptr;
		if (!LevelEditor.IsValid())
		{
			AddInfo(TEXT("Skipping: no level editor available."));
			return;
		}

		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		Handler.CaptureErrorsIn([]
		{
			UEditorAppToolset::SelectOutlinerFolders({TEXT("EditorToolsetTest/NotARealFolder")});
		});
		TestTrue(FString::Printf(TEXT("Script error mentions 'not found' (got '%s')"), *Handler.GetException()),
			Handler.GetException().Contains(TEXT("not found")));
	});

	// Viewport camera tests

	It(TEXT("GetCameraTransform and SetCameraTransform round-trip"), [this]()
	{
		UUnrealEditorSubsystem* Subsystem = GEditor
			? GEditor->GetEditorSubsystem<UUnrealEditorSubsystem>() : nullptr;
		if (!Subsystem)
		{
			return;
		}
		FVector OriginalLocation;
		FRotator OriginalRotation;
		if (!Subsystem->GetLevelViewportCameraInfo(OriginalLocation, OriginalRotation))
		{
			// No viewport available; skip.
			return;
		}

		const FVector TestLocation(100.f, 200.f, 300.f);
		const FRotator TestRotation(10.f, 20.f, 0.f);
		UEditorAppToolset::SetCameraTransform(FTransform(TestRotation, TestLocation));

		FTransform Result = UEditorAppToolset::GetCameraTransform();
		TestEqual("Camera location X", Result.GetLocation().X, TestLocation.X);
		TestEqual("Camera location Y", Result.GetLocation().Y, TestLocation.Y);
		TestEqual("Camera location Z", Result.GetLocation().Z, TestLocation.Z);
		TestEqual("Camera rotation pitch", Result.Rotator().Pitch, TestRotation.Pitch);
		TestEqual("Camera rotation yaw", Result.Rotator().Yaw, TestRotation.Yaw);

		// Restore original camera position.
		Subsystem->SetLevelViewportCameraInfo(OriginalLocation, OriginalRotation);
	});

	It(TEXT("FocusOnActors makes actor visible to GetVisibleActors"), [this]()
	{
		if (!GEditor || GEditor->PlayWorld) return;
		UWorld* World = GEditor->GetEditorWorldContext().World();
		if (!World) return;
		UUnrealEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UUnrealEditorSubsystem>();
		if (!Subsystem) return;

		FVector OriginalLocation;
		FRotator OriginalRotation;
		if (!Subsystem->GetLevelViewportCameraInfo(OriginalLocation, OriginalRotation))
		{
			return;
		}

		// Single cleanup definition; called from ON_SCOPE_EXIT for early returns
		// and from both FUntilCommand callbacks after the deferred poll resolves.
		auto Cleanup = [OriginalLocation, OriginalRotation](AActor* InActor)
		{
			// FocusOnActors leaves an in-flight camera transition. SetLevelViewportCameraInfo
			// just sets ViewLocation/ViewRotation but doesn't cancel the curve, so the next
			// tick's UpdateTransition continues lerping toward the focused position. Use the
			// instant variant of TransitionToLocation which calls SetLocation + JumpToEnd
			// to settle DesiredLocation and stop the curve.
			if (FLevelEditorViewportClient* VC = GCurrentLevelEditingViewportClient)
			{
				VC->GetViewTransform().TransitionToLocation(OriginalLocation, nullptr, /*bInstant=*/true);
				VC->SetViewRotation(OriginalRotation);
			}
			if (InActor) InActor->Destroy();
		};

		bool bLatentCommandQueued = false;
		AActor* TempActor = nullptr;
		ON_SCOPE_EXIT
		{
			if (!bLatentCommandQueued) Cleanup(TempActor);
		};

		// Pin the camera far from the spawn point so a successful focus is
		// observable rather than coincidental.
		Subsystem->SetLevelViewportCameraInfo(
			FVector(-50000.f, -50000.f, 5000.f),
			FRotator(-15.f, 45.f, 0.f));

		UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		if (!TestNotNull(TEXT("Cube mesh loaded"), CubeMesh)) return;

		TempActor = World->SpawnActor<AActor>(AActor::StaticClass());
		if (!TestNotNull(TEXT("TempActor"), TempActor)) return;

		// SetRootComponent adopts the component's identity transform, so the actor
		// location has to be set after the root is in place.
		UStaticMeshComponent* MeshComp = NewObject<UStaticMeshComponent>(TempActor);
		MeshComp->SetStaticMesh(CubeMesh);
		TempActor->SetRootComponent(MeshComp);
		MeshComp->RegisterComponent();
		TempActor->SetActorLocation(FVector(10000.f, 10000.f, 0.f));

		UEditorAppToolset::FocusOnActors({TempActor});

		AddCommand(new FUntilCommand(
			[TempActor, Cleanup]() -> bool
			{
				if (!UEditorAppToolset::GetVisibleActors().Contains(TempActor)) return false;
				Cleanup(TempActor);
				return true;
			},
			[this, TempActor, Cleanup]() -> bool
			{
				AddError(TEXT("Timed out waiting for actor to become visible after FocusOnActors."));
				Cleanup(TempActor);
				return true;
			}));
		bLatentCommandQueued = true;
	});

	// Content browser tests

	It(TEXT("GetContentBrowserPath and SetContentBrowserPath round-trip"), [this]()
	{
		FString OriginalPath = UEditorAppToolset::GetContentBrowserPath();

		ON_SCOPE_EXIT
		{
			if (!OriginalPath.IsEmpty())
			{
				UEditorAppToolset::SetContentBrowserPath(OriginalPath);
			}
		};

		UEditorAppToolset::SetContentBrowserPath(TEXT("/Game"));
		TestEqual("Path is set", UEditorAppToolset::GetContentBrowserPath(), FString(TEXT("/Game")));
	});

	It(TEXT("SetContentBrowserPath raises a script error for an invalid path"), [this]()
	{
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		Handler.CaptureErrorsIn([]
		{
			UEditorAppToolset::SetContentBrowserPath(TEXT("/InvalidPath/DoesNotExist"));
		});
		TestTrue("Script error raised", Handler.GetException().Contains(TEXT("Failed to navigate")));
	});

	It(TEXT("GetSelectedAssets and SelectAssets round-trip"), [this]()
	{
		if (FApp::IsUnattended())
		{
			AddInfo(TEXT("Skipping: content browser selection requires an active editor UI."));
			return;
		}

		IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
		AssetRegistry.WaitForCompletion(); // ensure background scan is done before lookup
		TArray<FAssetData> GameAssets;
		AssetRegistry.GetAssetsByPath(
			TEXT("/Game"), GameAssets, /*bRecursive=*/true);
		if (GameAssets.IsEmpty())
		{
			// No game assets available to select; skip.
			return;
		}
		const FString TestAsset = GameAssets[0].GetSoftObjectPath().ToString();
		TArray<FString> OriginalSelection = UEditorAppToolset::GetSelectedAssets();

		UToolCallAsyncResultVoid* Result = UEditorAppToolset::SelectAssets({TestAsset});
		if (!TestNotNull(TEXT("Result"), Result)) return;

		TStrongObjectPtr<UToolCallAsyncResultVoid> StrongResult(Result);
		AddCommand(new FFunctionLatentCommand(
			[this, StrongResult, TestAsset, OriginalSelection]() mutable -> bool
			{
				if (!StrongResult->bIsComplete) return false;
				TestEqual(TEXT("No error"), StrongResult->Error, TEXT(""));
				TArray<FString> SelectedAssets = UEditorAppToolset::GetSelectedAssets();
				TestTrue(
					FString::Printf(
						TEXT("Asset '%s' is selected in [%s]"),
						*TestAsset,
						*FString::Join(SelectedAssets, TEXT(", "))),
					SelectedAssets.Contains(TestAsset));
				UEditorAppToolset::SelectAssets(OriginalSelection);
				StrongResult.Reset();
				return true;
			}));
	});

	It(TEXT("GetOpenAssets returns assets open in asset editors"), [this]()
	{
		if (FApp::IsUnattended())
		{
			AddInfo(TEXT("Skipping: opening asset editors requires an active editor UI."));
			return;
		}

		// Open a known engine asset, verify it appears in GetOpenAssets, then close it.
		// GetOpenAssets returns full object paths, so assert against that form.
		const FString AssetPath = TEXT("/Engine/BasicShapes/Cube.Cube");
		UObject* Asset = StaticLoadObject(UObject::StaticClass(), nullptr, *AssetPath);
		if (!TestNotNull("Cube asset", Asset)) return;

		UAssetEditorSubsystem* Subsystem = GEditor
			? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
		if (!TestNotNull("AssetEditorSubsystem", Subsystem)) return;

		Subsystem->OpenEditorForAsset(Asset);

		ON_SCOPE_EXIT { Subsystem->CloseAllEditorsForAsset(Asset); };

		TestTrue("Cube is listed",
			UEditorAppToolset::GetOpenAssets().Contains(AssetPath));
	});

	It(TEXT("OpenEditorForAsset raises a script error for a non-existent asset"), [this]()
	{
		if (FApp::IsUnattended())
		{
			AddInfo(TEXT("Skipping: opening asset editors requires an active editor UI."));
			return;
		}
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		Handler.CaptureErrorsIn([]
		{
			UEditorAppToolset::OpenEditorForAsset(TEXT("/Game/NonExistent/DoesNotExist"));
		});
		TestTrue("Script error raised", Handler.GetException().Contains(TEXT("is not a valid asset path")));
	});

	It(TEXT("OpenEditorForAsset accepts a bare package path"), [this]()
	{
		if (FApp::IsUnattended())
		{
			AddInfo(TEXT("Skipping: opening asset editors requires an active editor UI."));
			return;
		}

		// A bare /Pkg path (no .Asset suffix) must resolve, like SelectAssets.
		// GetOpenAssets reports the full object path, so verify against that form.
		const FString BarePath = TEXT("/Engine/BasicShapes/Cube");
		const FString ObjectPath = TEXT("/Engine/BasicShapes/Cube.Cube");

		UAssetEditorSubsystem* Subsystem = GEditor
			? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
		if (!TestNotNull("AssetEditorSubsystem", Subsystem)) return;

		UObject* Asset = StaticLoadObject(UObject::StaticClass(), nullptr, *ObjectPath);
		if (!TestNotNull("Cube asset", Asset)) return;
		ON_SCOPE_EXIT { Subsystem->CloseAllEditorsForAsset(Asset); };

		UEditorAppToolset::OpenEditorForAsset(BarePath);

		TestTrue("Bare path opened the asset",
			UEditorAppToolset::GetOpenAssets().Contains(ObjectPath));
	});

	// Collection tests

	It(TEXT("Collection lifecycle: Create, List, Destroy"), [this]()
	{
		if (!FCollectionManagerModule::IsModuleAvailable())
		{
			AddInfo(TEXT("Skipping: CollectionManager module not loaded."));
			return;
		}
		FContentBrowserCollectionInfo TestCollection;
		TestCollection.Name = FString::Printf(TEXT("EditorAppToolsetTest_%s"),
			*FGuid::NewGuid().ToString(EGuidFormats::Short));
		TestCollection.ShareType = ECollectionScriptingShareType::Local;

		ON_SCOPE_EXIT
		{
			UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
			Handler.CaptureErrorsIn([&TestCollection]
			{
				UEditorAppToolset::DestroyCollection(TestCollection);
			});
		};

		UEditorAppToolset::CreateCollection(TestCollection.Name, TestCollection.ShareType);
		const auto Matches = [&](const FContentBrowserCollectionInfo& Info)
		{
			return Info.Name == TestCollection.Name && Info.ShareType == TestCollection.ShareType;
		};
		TestTrue(TEXT("New collection appears in ListCollections"),
			UEditorAppToolset::ListCollections().ContainsByPredicate(Matches));

		UEditorAppToolset::DestroyCollection(TestCollection);
		TestFalse(TEXT("Destroyed collection no longer in ListCollections"),
			UEditorAppToolset::ListCollections().ContainsByPredicate(Matches));
	});

	It(TEXT("Collection assets: Add, Get, Remove round-trip"), [this]()
	{
		if (!FCollectionManagerModule::IsModuleAvailable())
		{
			AddInfo(TEXT("Skipping: CollectionManager module not loaded."));
			return;
		}
		FContentBrowserCollectionInfo TestCollection;
		TestCollection.Name = FString::Printf(TEXT("EditorAppToolsetTest_%s"),
			*FGuid::NewGuid().ToString(EGuidFormats::Short));
		TestCollection.ShareType = ECollectionScriptingShareType::Local;
		// Add accepts package paths (normalized internally); Get returns full object paths.
		const FString TestAssetPackage(TEXT("/Engine/BasicShapes/Cube"));
		const FString TestAssetObject(TEXT("/Engine/BasicShapes/Cube.Cube"));

		UEditorAppToolset::CreateCollection(TestCollection.Name, TestCollection.ShareType);
		ON_SCOPE_EXIT
		{
			UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
			Handler.CaptureErrorsIn([&TestCollection]
			{
				UEditorAppToolset::DestroyCollection(TestCollection);
			});
		};

		UEditorAppToolset::AddAssetsToCollection(TestCollection, {TestAssetPackage});
		TArray<FString> Assets = UEditorAppToolset::GetCollectionAssets(TestCollection);
		TestTrue(FString::Printf(TEXT("Asset added (got [%s])"), *FString::Join(Assets, TEXT(", "))),
			Assets.Contains(TestAssetObject));

		UEditorAppToolset::RemoveAssetsFromCollection(TestCollection, {TestAssetPackage});
		TestFalse(TEXT("Asset removed"),
			UEditorAppToolset::GetCollectionAssets(TestCollection).Contains(TestAssetObject));
	});

	It(TEXT("Collection asset Add/Remove are idempotent when state already matches"), [this]()
	{
		if (!FCollectionManagerModule::IsModuleAvailable())
		{
			AddInfo(TEXT("Skipping: CollectionManager module not loaded."));
			return;
		}
		FContentBrowserCollectionInfo TestCollection;
		TestCollection.Name = FString::Printf(TEXT("EditorAppToolsetTest_%s"),
			*FGuid::NewGuid().ToString(EGuidFormats::Short));
		TestCollection.ShareType = ECollectionScriptingShareType::Local;
		const FString TestAsset(TEXT("/Engine/BasicShapes/Cube"));

		UEditorAppToolset::CreateCollection(TestCollection.Name, TestCollection.ShareType);
		ON_SCOPE_EXIT
		{
			UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
			Handler.CaptureErrorsIn([&TestCollection]
			{
				UEditorAppToolset::DestroyCollection(TestCollection);
			});
		};

		// Remove on an empty collection: no items match, should no-op silently.
		{
			UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
			Handler.CaptureErrorsIn([&TestCollection, &TestAsset]
			{
				UEditorAppToolset::RemoveAssetsFromCollection(TestCollection, {TestAsset});
			});
			TestEqual(TEXT("Remove on empty raises no error"), Handler.GetException(), FString());
		}

		UEditorAppToolset::AddAssetsToCollection(TestCollection, {TestAsset});

		// Add of an item already present: no-op.
		{
			UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
			Handler.CaptureErrorsIn([&TestCollection, &TestAsset]
			{
				UEditorAppToolset::AddAssetsToCollection(TestCollection, {TestAsset});
			});
			TestEqual(TEXT("Re-add raises no error"), Handler.GetException(), FString());
		}
	});

	It(TEXT("GetCollectionAssets raises a script error for a non-existent collection"), [this]()
	{
		if (!FCollectionManagerModule::IsModuleAvailable())
		{
			AddInfo(TEXT("Skipping: CollectionManager module not loaded."));
			return;
		}
		FContentBrowserCollectionInfo Missing;
		Missing.Name = TEXT("EditorAppToolsetTestNotARealCollection");
		Missing.ShareType = ECollectionScriptingShareType::Local;
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		Handler.CaptureErrorsIn([&Missing]
		{
			UEditorAppToolset::GetCollectionAssets(Missing);
		});
		TestTrue(FString::Printf(TEXT("Script error mentions 'not found' (got '%s')"), *Handler.GetException()),
			Handler.GetException().Contains(TEXT("not found")));
	});

	// PIE tests

	It(TEXT("StartPIE and StopPIE round-trip, IsPIERunning reflects state"), [this]()
	{
		FPIESessionOptions Options;
		Options.WarmupSeconds = 0.1f;
		UE::EditorToolset::Testing::RunPlaySessionTest(*this,
			[Options]() { return UEditorAppToolset::StartPIE(Options); },
			[]() { /* helper already asserts no error + IsPIERunning */ });
	});

	It(TEXT("StopPIE errors synchronously when no session is running"), [this]()
	{
		if (UEditorAppToolset::IsPIERunning())
		{
			AddInfo(TEXT("Skipped: PIE is already running from a prior test."));
			return;
		}

		UToolCallAsyncResultVoid* Result = UEditorAppToolset::StopPIE();
		if (!TestNotNull("Result", Result))
		{
			return;
		}
		TestTrue("Complete synchronously", Result->bIsComplete);
		TestTrue(FString::Printf(TEXT("Error mentions 'not currently running': '%s'"), *Result->Error),
		Result->Error.Contains(TEXT("not currently running")));
	});

	It(TEXT("StartPIE in Simulate mode reflects IsSimulatingInEditor"), [this]()
	{
		FPIESessionOptions Options;
		Options.bSimulate = true;
		Options.WarmupSeconds = 0.1f;
		UE::EditorToolset::Testing::RunPlaySessionTest(*this,
			[Options]() { return UEditorAppToolset::StartPIE(Options); },
			[this]()
			{
				TestTrue("GEditor reports Simulate mode", GEditor && GEditor->IsSimulatingInEditor());
			});
	});

	It(TEXT("StartPIE with StartTransform spawns the player pawn at the requested transform"), [this]()
	{
		const FVector ExpectedLocation(1234.5f, 6789.0f, 500.0f);
		const FRotator ExpectedRotation(0.f, 90.f, 0.f);
		const FTransform ExpectedTransform(ExpectedRotation, ExpectedLocation);

		FPIESessionOptions Options;
		Options.StartTransform = ExpectedTransform;
		Options.WarmupSeconds = 0.1f;

		UE::EditorToolset::Testing::RunPlaySessionTest(*this,
			[Options]() { return UEditorAppToolset::StartPIE(Options); },
			[this, ExpectedLocation]()
			{
				// Verify the pawn spawned at (or very near) the requested location.
				// XY drift shouldn't happen; Z may drift within ~0.1s of gravity.
				// Tolerance is deliberately generous to catch "transform ignored entirely"
				// without being fragile to physics settling.
				// Guard chain instead of chained ternaries to avoid PVS V623 (GEditor->PlayWorld
				// is TObjectPtr<UWorld>; ?: would construct/destruct a TObjectPtr temporary).
				APawn* Pawn = nullptr;
				if (GEditor && GEditor->PlayWorld)
				{
					if (APlayerController* PC = GEditor->PlayWorld->GetFirstPlayerController())
					{
						Pawn = PC->GetPawn();
					}
				}
					
				if (Pawn == nullptr)
				{
					AddInfo(TEXT("No player pawn spawned in this level; skipping location check."));
					return;
				}

				const FVector Actual = Pawn->GetActorLocation();
				const float HorizontalDist = FVector::Dist2D(Actual, ExpectedLocation);
				const float VerticalDist = FMath::Abs(Actual.Z - ExpectedLocation.Z);
				TestTrue(FString::Printf(TEXT("Pawn XY within 10cm of requested (actual=%s, expected=%s)"),
						*Actual.ToString(), *ExpectedLocation.ToString()),
					HorizontalDist < 10.f);
				TestTrue(TEXT("Pawn Z within 200cm of requested (gravity tolerance)"),VerticalDist < 200.f);
			});
	});
}

#endif
