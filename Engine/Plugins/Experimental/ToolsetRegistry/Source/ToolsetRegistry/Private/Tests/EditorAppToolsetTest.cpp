// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"

#include "Editor.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "Misc/CoreMiscDefines.h"
#include "UObject/StrongObjectPtr.h"
#include "ToolsetRegistry/EditorAppToolset.h"
#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/ToolCallAsyncResultImage.h"


#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	template<typename CVarTypeT>
	struct FCVarTestFixture
	{
		FCVarTestFixture(const CVarTypeT& InitialValue) :
			CVarNamespace(TEXT("toolset.")),
			CVarName(FString::Printf(TEXT("%stest.TestString"), *CVarNamespace)),
			CVar(*CVarName, InitialValue, TEXT("A test cvar."))
		{
		}

		TSharedPtr<FJsonObject> FindCVarJsonData() const
		{
			TSharedPtr<FJsonObject> CVarJsonData =
				UE::ToolsetRegistry::Internal::JsonStringToJsonObject(
					UEditorAppToolset::SearchCVars(CVarNamespace));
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

BEGIN_DEFINE_SPEC(FEditorAppToolsetSpec, "AI.ToolsetRegistry.EditorAppToolsetSpec",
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
		TSharedPtr<FJsonObject> CVarJsonData = UE::ToolsetRegistry::Internal::JsonStringToJsonObject(CVarJsonString);
		TestTrue("CVar", CVarJsonData.IsValid());
		TestEqual("CVar", CVarJsonData->Values.Num(), 0);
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

	It(TEXT("CaptureAssetImage renders a thumbnail for a static mesh"),
		[this]()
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

	It(TEXT("CaptureAssetImage screenshots the viewport for the current level"),
		[this]()
		{
			// TODO: We still need to root cause why this hangs indefinitely on build machines.
			// Viewport screenshots are performed in the editor viewport render method so it's
			// possible that is being disabled - somehow - when running on the build machine.
			if (GIsBuildMachine || !FApp::CanEverRender())
			{
				// Rendering is disabled; skipping thumbnail test.
				return;
			}

			UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
			if (!EditorWorld)
			{
				// No editor world available; skipping viewport screenshot test.
				return;
			}

			FString CurrentLevelPath = EditorWorld->GetOutermost()->GetName();
			UToolCallAsyncResultImage* Result =
				UEditorAppToolset::CaptureAssetImage(CurrentLevelPath);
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
}

#endif
