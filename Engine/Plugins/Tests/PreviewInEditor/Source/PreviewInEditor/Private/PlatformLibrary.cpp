// Copyright Epic Games, Inc. All Rights Reserved.
// Platform Preview v2.0 Automation Tests

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CoreMinimal.h"
#include "Logging/LogMacros.h"
#include "Engine/PlatformSettings.h"
#include "Engine/PlatformSettingsManager.h"
#include "LevelEditor.h"
#include "Subsystems/EditorSubsystemBlueprintLibrary.h"
#include "Subsystems/UnrealEditorSubsystem.h"
#include "Misc/OutputDeviceNull.h"
#include "Editor.h"
#include "UObject/Package.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Modules/ModuleManager.h"
#include "LevelEditorActions.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Tests/AutomationCommon.h"
#include "Tests/AutomationEditorCommon.h"
#include "Misc/DateTime.h"
#include "LevelEditorViewport.h"
#include "UnrealEdGlobals.h"
#include "Editor/UnrealEdEngine.h"
#include <AutomationBlueprintFunctionLibrary.h>

namespace PreviewPlatformLibrary
{
	DEFINE_LOG_CATEGORY_STATIC(LogPreviewPlatformLibrary, Log, All);
	constexpr EAutomationTestFlags ChangeViewportTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter;
	const FString ChangeViewportDailyTestTags = TEXT("[Rendering][Viewport][PIE]");

	/*
	* Sets the preview platform and waits for the PIE session to end
	*/
	struct FApplyPreviewBase : public IAutomationLatentCommand
	{
		enum class EState : uint8
		{
			SettingPreview,
			WaitingForPreviewReady,
			StartingPIE,
			WaitingForPIEStart,
			EndingPIE,
			WaitingForScreenshot,
			WaitingForPIEEnd,
			Finished
		};

		FName PreviewName;
		EState CurrentState = EState::SettingPreview;
		FDelegateHandle PreviewPlatformChangedHandle;
		FDelegateHandle EndPIEHandle;
		FDelegateHandle PostPIEStartedHandle;
		FDateTime StartedRunning;
		FDateTime PIEStartedTime;
		static constexpr double TimeoutSeconds = 120.0;
		static constexpr double PIERunSeconds = 5.0;
		TWeakObjectPtr<UAutomationEditorTask> ScreenshotTask;

		FApplyPreviewBase(const FName& InPreviewName)
			: PreviewName(InPreviewName)
		{
		}

		virtual ~FApplyPreviewBase()
		{
			CleanupDelegates();
		}
		// --- Configuration virtuals ---
		virtual double GetTimeoutSeconds() const { return 600.0; }
		virtual double GetPIERunSeconds() const { return 5.0; }
		virtual bool ShouldRunPIE() const { return false; }
		// --- Callback virtuals ---
		virtual void OnPreviewActivated(double ElapsedSeconds) {}
		virtual void OnPIEStarted() {}
		virtual void OnPIEEnded() {}
		virtual void OnTimeout(double ElapsedSeconds, EState TimedOutState) {}
		virtual void OnFinished() {}

		void CleanupDelegates()
		{
			if (PreviewPlatformChangedHandle.IsValid() && GEditor)
			{
				GEditor->OnPreviewShaderPlatformChanged().Remove(PreviewPlatformChangedHandle);
				PreviewPlatformChangedHandle.Reset();
			}
			if (PostPIEStartedHandle.IsValid())
			{
				FEditorDelegates::PostPIEStarted.Remove(PostPIEStartedHandle);
				PostPIEStartedHandle.Reset();
			}
			if (EndPIEHandle.IsValid())
			{
				FEditorDelegates::EndPIE.Remove(EndPIEHandle);
				EndPIEHandle.Reset();
			}
		}

		virtual bool Update() override
		{
			switch (CurrentState)
			{
			case EState::SettingPreview:
			{
				StartedRunning = FDateTime::UtcNow();

				PreviewPlatformChangedHandle = GEditor->OnPreviewShaderPlatformChanged().AddLambda([this](EShaderPlatform)
					{
						const double Elapsed = (FDateTime::UtcNow() - StartedRunning).GetTotalSeconds();
						OnPreviewActivated(Elapsed);
						CurrentState = ShouldRunPIE() ? EState::StartingPIE : EState::Finished;
					});

				CurrentState = EState::WaitingForPreviewReady;
				UEditorSubsystemBlueprintLibrary::SetPreviewPlatform(PreviewName);
				break;
			}

			case EState::WaitingForPreviewReady:
				break;

			case EState::StartingPIE:
			{
				CleanupDelegates();

				PostPIEStartedHandle = FEditorDelegates::PostPIEStarted.AddLambda([this](bool)
					{
						PIEStartedTime = FDateTime::UtcNow();
						OnPIEStarted();
						CurrentState = EState::EndingPIE;
					});

				EndPIEHandle = FEditorDelegates::EndPIE.AddLambda([this](bool)
					{
						OnPIEEnded();
						CurrentState = EState::Finished;
					});

				FLevelEditorModule& LevelEditorModule = FModuleManager::Get().GetModuleChecked<FLevelEditorModule>(TEXT("LevelEditor"));

				FRequestPlaySessionParams Params;
				Params.DestinationSlateViewport = LevelEditorModule.GetFirstActiveViewport();

				if (GUnrealEd->CheckForPlayerStart() == nullptr)
				{
					FAutomationEditorCommonUtils::SetPlaySessionStartToActiveViewport(Params);
				}

				GUnrealEd->RequestPlaySession(Params);
				CurrentState = EState::WaitingForPIEStart;

				break;
			}

			case EState::WaitingForPIEStart:
				break;

			case EState::EndingPIE:
			{
				if (PIEStartedTime.GetTicks() != 0
					&& (FDateTime::UtcNow() - PIEStartedTime).GetTotalSeconds() >= GetPIERunSeconds())
				{
					PIEStartedTime = FDateTime::UtcNow();
					UE_LOG(LogPreviewPlatformLibrary, Log, TEXT("FApplyPreviewAndWaitForEnd: PIE started for preview %s, waiting %.0fs before ending"), *PreviewName.ToString(), PIERunSeconds);
				}

				if ((FDateTime::UtcNow() - PIEStartedTime).GetTotalSeconds() >= PIERunSeconds)
				{
					UAutomationEditorTask* Task = UAutomationBlueprintFunctionLibrary::TakeHighResScreenshot(
						3000,
						2000,
						PreviewName.ToString()
					);
					if (Task != nullptr && Task->IsValidTask())
					{
						UE_LOG(LogPreviewPlatformLibrary, Log, TEXT("FApplyPreview: Screenshot requested for preview %s (task stored)"), *PreviewName.ToString());
						CurrentState = EState::WaitingForScreenshot;
					}
					else
					{
						UE_LOG(LogPreviewPlatformLibrary, Warning, TEXT("FApplyPreview: TakeHighResScreenshot returned null for preview %s — will end PIE immediately."), *PreviewName.ToString());
						if (GEditor)
						{
							GEditor->RequestEndPlayMap();
							CurrentState = EState::WaitingForPIEEnd;
						}
					}
				}
				break;
			}

			case EState::WaitingForScreenshot:
			{
				if (ScreenshotTask.IsValid() && ScreenshotTask.Get()->IsTaskDone())
				{
					UE_LOG(LogPreviewPlatformLibrary, Log, TEXT("FApplyPreviewAndWaitForEnd: Screenshot task completed for preview %s, requesting end PIE"), *PreviewName.ToString());
					if (GEditor)
					{
						GEditor->RequestEndPlayMap();
						CurrentState = EState::WaitingForPIEEnd;
					}
				}
				break;
			}

			case EState::WaitingForPIEEnd:
				break;

			case EState::Finished:
				break;
			}

			if (CurrentState != EState::Finished && (FDateTime::UtcNow() - StartedRunning).GetTotalSeconds() > GetTimeoutSeconds())
			{
				OnTimeout((FDateTime::UtcNow() - StartedRunning).GetTotalSeconds(), CurrentState);
				CurrentState = EState::Finished;
			}

			if (CurrentState == EState::Finished)
			{
				CleanupDelegates();
				OnFinished();
				return true;
			}

			return false;
		}
	};

	/*
	* Applies preview platform, runs PIE, waits for PIE to end.
	*/
	struct FApplyPreviewAndWaitForEnd : public FApplyPreviewBase
	{
		FApplyPreviewAndWaitForEnd(const FName& InPreviewName)
			: FApplyPreviewBase(InPreviewName)
		{
		}
		virtual bool ShouldRunPIE() const override { return true; }
		virtual void OnPreviewActivated(double ElapsedSeconds) override
		{
			UE_LOG(LogPreviewPlatformLibrary, Log, TEXT("FApplyPreviewAndWaitForEnd: Preview %s activated in %.2fs, starting PIE"), *PreviewName.ToString(), ElapsedSeconds);
		}
		virtual void OnPIEStarted() override
		{
			UE_LOG(LogPreviewPlatformLibrary, Log, TEXT("FApplyPreviewAndWaitForEnd: PIE started for preview %s"), *PreviewName.ToString());
		}
		virtual void OnPIEEnded() override
		{
			UE_LOG(LogPreviewPlatformLibrary, Log, TEXT("FApplyPreviewAndWaitForEnd: PIE ended for preview %s"), *PreviewName.ToString());
		}
		virtual void OnTimeout(double ElapsedSeconds, EState TimedOutState) override
		{
			UE_LOG(LogPreviewPlatformLibrary, Error, TEXT("FApplyPreviewAndWaitForEnd: Timed out in state %d for preview %s (%.2fs)"), (int32)TimedOutState, *PreviewName.ToString(), ElapsedSeconds);
		}
	};

	/*
	* Measures how long preview platform activation takes.
	* Fails the test if activation exceeds timeout.
	*/
	struct FApplyPreviewAndMeasureTime : public FApplyPreviewBase
	{
		FApplyPreviewAndMeasureTime(const FName& InPreviewName)
			: FApplyPreviewBase(InPreviewName)
		{
		}
		virtual double GetTimeoutSeconds() const override { return 1.0; }
		virtual void OnPreviewActivated(double ElapsedSeconds) override
		{
			UE_LOG(LogPreviewPlatformLibrary, Log, TEXT("FApplyPreviewAndMeasureTime: Preview %s activated in %.2fs"), *PreviewName.ToString(), ElapsedSeconds);
		}
		virtual void OnTimeout(double ElapsedSeconds, EState TimedOutState) override
		{
			UE_LOG(LogPreviewPlatformLibrary, Error, TEXT("FApplyPreviewAndMeasureTime: Preview %s activation timed out (%.2fs > %.0fs limit)"), *PreviewName.ToString(), ElapsedSeconds, GetTimeoutSeconds());
			if (FAutomationTestBase* CurrentTest = FAutomationTestFramework::Get().GetCurrentTest())
			{
				CurrentTest->AddError(FString::Printf(TEXT("Preview %s activation timed out (%.2fs > %.0fs limit)"), *PreviewName.ToString(), ElapsedSeconds, GetTimeoutSeconds()));
			}
		}
	};

	/*
	* Applies a preview platform to warm the DDC.
	* No test failure on timeout.
	*/
	struct FWarmPreviewCommand : public FApplyPreviewBase
	{
		FWarmPreviewCommand(const FName& InPreviewName)
			: FApplyPreviewBase(InPreviewName)
		{
		}
		virtual void OnPreviewActivated(double ElapsedSeconds) override
		{
			UE_LOG(LogPreviewPlatformLibrary, Log, TEXT("FWarmPreviewCommand: Preview %s warmed in %.2fs"), *PreviewName.ToString(), ElapsedSeconds);
		}
		virtual void OnTimeout(double ElapsedSeconds, EState TimedOutState) override
		{
			UE_LOG(LogPreviewPlatformLibrary, Warning, TEXT("FWarmPreviewCommand: Preview %s warm-up timed out (%.0fs limit)"), *PreviewName.ToString(), GetTimeoutSeconds());
		}
	};

	/*
	* Disables the preview platform
	*/
	struct FDisablePreviewCommand : public IAutomationLatentCommand
	{
		virtual bool Update() override
		{
			UE_LOG(LogPreviewPlatformLibrary, Log, TEXT("FDisablePreviewCommand: Disabling preview platform."));
			UEditorSubsystemBlueprintLibrary::DisablePreviewPlatform();
			return true;
		}
	};

	/*
	* Cycles through the supported provided preview options in the editor viewport
	*/
	bool CyclePreviewPlatforms(TArray<FName> PreviewOptions)
	{
		if (!GEditor)
		{
			UE_LOG(LogTemp, Warning, TEXT("GEditor is null, cannot cycle preview platforms."));
			return false;
		}

		if (PreviewOptions.Num() == 0)
		{
			UE_LOG(LogPreviewPlatformLibrary, Warning, TEXT("CyclePreviewPlatforms: No preview options to cycle."));
			return false;
		}

		/*
		* For each preview option, apply it and wait for the PIE session to end
		*/
		ADD_LATENT_AUTOMATION_COMMAND(FDisablePreviewCommand());

		for (const FName& PreviewName : PreviewOptions)
		{
			ADD_LATENT_AUTOMATION_COMMAND(FApplyPreviewAndWaitForEnd(PreviewName));
		}

		ADD_LATENT_AUTOMATION_COMMAND(FDisablePreviewCommand());

		return true;
	}

	/*
	* Warms DDC by cycling each preview (no PIE), then re-applies measuring activation time.
	*/
	bool MeasurePreviewPlatformActivation(TArray<FName> PreviewOptions)
	{
		if (!GEditor)
		{
			UE_LOG(LogTemp, Warning, TEXT("GEditor is null, cannot measure preview platform activation."));
			return false;
		}
		if (PreviewOptions.Num() == 0)
		{
			UE_LOG(LogPreviewPlatformLibrary, Warning, TEXT("MeasurePreviewPlatformActivation: No preview options to measure."));
			return false;
		}
		// First pass: warm the DDC by applying each preview (no PIE, no timing)
		ADD_LATENT_AUTOMATION_COMMAND(FDisablePreviewCommand());
		for (const FName& PreviewName : PreviewOptions)
		{
			ADD_LATENT_AUTOMATION_COMMAND(FWarmPreviewCommand(PreviewName));
		}
		ADD_LATENT_AUTOMATION_COMMAND(FDisablePreviewCommand());
		// Second pass: measure activation time with warm DDC
		for (const FName& PreviewName : PreviewOptions)
		{
			ADD_LATENT_AUTOMATION_COMMAND(FApplyPreviewAndMeasureTime(PreviewName));
		}
		ADD_LATENT_AUTOMATION_COMMAND(FDisablePreviewCommand());
		return true;
	}

	/*
	* Discovers all valid preview platform options from the editor
	*/
	TArray<FName> GetPreviewPlatformOptions()
	{
		TArray<FName> PreviewOptions;
		for (const FPreviewPlatformMenuItem& Item : FDataDrivenPlatformInfoRegistry::GetAllPreviewPlatformMenuItems())
		{
			UE_LOG(LogPreviewPlatformLibrary, Log, TEXT("SetEditorSimulatedPlatformPreview: Checking preview option %s"), *Item.PreviewShaderPlatformName.ToString());

			const FDataDrivenPlatformInfo& Info = FDataDrivenPlatformInfoRegistry::GetPlatformInfo(Item.PlatformName);

			if (!Info.bEnabledForUse)
			{
				UE_LOG(LogPreviewPlatformLibrary, Warning, TEXT("SetEditorSimulatedPlatformPreview: Preview option %s is not enabled for use, skipping"), *Item.PreviewShaderPlatformName.ToString());
				continue;
			}
			else
			{
				UE_LOG(LogPreviewPlatformLibrary, Log, TEXT("SetEditorSimulatedPlatformPreview: Preview option %s is enabled for use"), *Item.PreviewShaderPlatformName.ToString());
			}

			EShaderPlatform ShaderPlatform = FDataDrivenShaderPlatformInfo::GetShaderPlatformFromName(Item.PreviewShaderPlatformName);
			if (ShaderPlatform == SP_NumPlatforms)
			{
				UE_LOG(LogPreviewPlatformLibrary, Warning, TEXT("SetEditorSimulatedPlatformPreview: Preview option %s has invalid ShaderPlatform, skipping"), *Item.PreviewShaderPlatformName.ToString());
				continue;
			}
			else
			{
				UE_LOG(LogPreviewPlatformLibrary, Log, TEXT("SetEditorSimulatedPlatformPreview: Preview option %s maps to ShaderPlatform %d"), *Item.PreviewShaderPlatformName.ToString(), (int32)ShaderPlatform);
			}

			ERHIFeatureLevel::Type LevelType = FDataDrivenShaderPlatformInfo::GetMaxFeatureLevel(ShaderPlatform);
			if (LevelType == ERHIFeatureLevel::Num)
			{
				UE_LOG(LogPreviewPlatformLibrary, Warning, TEXT("SetEditorSimulatedPlatformPreview: Preview option %s has invalid FeatureLevel, skipping"), *Item.PreviewShaderPlatformName.ToString());
				continue;
			}
			else
			{
				UE_LOG(LogPreviewPlatformLibrary, Log, TEXT("SetEditorSimulatedPlatformPreview: Preview option %s maps to FeatureLevel %d"), *Item.PreviewShaderPlatformName.ToString(), (int32)LevelType);
			}

			FPreviewPlatformInfo PreviewInfo = FPreviewPlatformInfo(LevelType, ShaderPlatform, Item.PlatformName, Item.ShaderFormat, Item.DeviceProfileName, true, Item.PreviewShaderPlatformName, Item.OptionalFriendlyNameOverride);
			if (FLevelEditorActionCallbacks::CanExecutePreviewPlatform(PreviewInfo))
			{
				UE_LOG(LogPreviewPlatformLibrary, Log, TEXT("SetEditorSimulatedPlatformPreview: Preview option %s is supported in the editor"), *Item.PreviewShaderPlatformName.ToString());
			}
			else
			{
				UE_LOG(LogPreviewPlatformLibrary, Warning, TEXT("SetEditorSimulatedPlatformPreview: Preview option %s is NOT supported in the editor, skipping"), *Item.PreviewShaderPlatformName.ToString());
				continue;
			}

			FString DropdownName = Item.PreviewShaderPlatformName.ToString();

			DropdownName.RemoveFromEnd(TEXT("_Preview"));
			DropdownName.RemoveFromStart(TEXT("SP_"));

			if (Item.DeviceProfileName != NAME_None)
			{
				DropdownName += TEXT(" ") + Item.DeviceProfileName.ToString();
			}
			PreviewOptions.Add(FName(*DropdownName));
		}

		for (const FName& Option : PreviewOptions)
		{
			UE_LOG(LogPreviewPlatformLibrary, Log, TEXT("SetEditorSimulatedPlatformPreview: Found preview option %s"), *Option.ToString());
		}

		return PreviewOptions;
	}
}

/*
* Automation test to change the editor viewport's simulated platform previews
* Subtests:
*   PIE    - Cycles through preview platforms with PIE sessions
*   Timing - Measures preview platform activation time (self-warming DDC)
*/
const FString ChangeViewportEditorTestName = TEXT("Editor.Viewport.ChangeShaderPlatformsInViewport");
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FChangeViewportTest, ChangeViewportEditorTestName, PreviewPlatformLibrary::ChangeViewportTestFlags)
REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(FChangeViewportTest, ChangeViewportEditorTestName, PreviewPlatformLibrary::ChangeViewportDailyTestTags)
void FChangeViewportTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	OutBeautifiedNames.Add(TEXT("PIE"));
	OutTestCommands.Add(TEXT("PIE"));
	OutBeautifiedNames.Add(TEXT("Timing"));
	OutTestCommands.Add(TEXT("Timing"));
}
bool FChangeViewportTest::RunTest(const FString& Parameters)
{
	AutomationOpenMap(TEXT("/Game/Tests/Rendering/CornellBox"));
	UE_LOG(PreviewPlatformLibrary::LogPreviewPlatformLibrary, Log, TEXT("---------->ChangeViewportTest: Starting subtest %s"), *Parameters);
	TArray<FName> PreviewOptions = PreviewPlatformLibrary::GetPreviewPlatformOptions();
	if (PreviewOptions.Num() == 0)
	{
		UE_LOG(PreviewPlatformLibrary::LogPreviewPlatformLibrary, Warning, TEXT("No preview options found."));
		return false;
	}
	if (Parameters == TEXT("PIE"))
	{
		return PreviewPlatformLibrary::CyclePreviewPlatforms(PreviewOptions);
	}
	else if (Parameters == TEXT("Timing"))
	{
		return PreviewPlatformLibrary::MeasurePreviewPlatformActivation(PreviewOptions);
	}
	AddError(FString::Printf(TEXT("Unknown subtest: %s"), *Parameters));
	return false;
}

#endif // WITH_DEV_AUTOMATION_TESTS


