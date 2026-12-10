// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InstancedActorsDebug.h"
#include "VisualLogger/VisualLogger.h"
#include "VisualLogger/VisualLoggerDefines.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && UE_DEBUG_RECORDING_USING_VLOG

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "InstancedActorsModifierVolume.h"
#include "InstancedActorsModifierVolumeComponent.h"
#include "InstancedActorsScriptingTestTypes.h"
#include "InstancedActorsSubsystem.h"
#include "InstancedActorsTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/StringOutputDevice.h"
#include "Tests/AutomationCommon.h"
#include "UObject/ObjectKey.h"
#include "UObject/Package.h"
#include "VisualLogger/VisualLoggerCategoryFilter.h"
#include "VisualLogger/VisualLoggerTypes.h"

namespace UE::InstancedActorsTestSuite::Diagnostics
{
	// Collects every Visual Logger text line the logger flushes while it is added.
	class FLineCaptureDevice : public FVisualLogDevice
	{
	public:
		struct FCapturedLine
		{
			FObjectKey Owner;
			FName Category;
			ELogVerbosity::Type Verbosity = ELogVerbosity::NoLogging;
			FString Line;
		};

		virtual void Serialize(const UObject* LogOwner, const FName& InOwnerName, const FName& InOwnerDisplayName, const FName& InOwnerClassName
			, const FVisualLogEntry& InLogEntry) override
		{
			for (const FVisualLogLine& LogLine : InLogEntry.LogLines)
			{
				Lines.Add({ FObjectKey(LogOwner), LogLine.Category, LogLine.Verbosity.GetValue(), LogLine.Line });
			}
		}

		TArray<FCapturedLine> Lines;
	};

	/**
	 * Records LogInstancedActors into a capture device for the scope, set up the way the Log Visualizer's own spec does: recording on, AI logging
	 * enabled, no block list, no verbosity filter, the category allowed to record. Restores all of it on destruction.
	 */
	class FScopedRecordingCapture
	{
	public:
		explicit FScopedRecordingCapture(bool bRecord = true)
		{
			FVisualLogger& Logger = FVisualLogger::Get();
			bWasRecording = FVisualLogger::IsRecording();
			bWasRecordingToFile = Logger.IsRecordingToFile();
			bWasLoggingDisabled = GEngine->bDisableAILogging;
			bWasBlockingAllCategories = Logger.IsBlockedForAllCategories();
			bWasUsingVerbosityFilter = FVisualLogger::IsUsingVerbosityFilterWhenRecording();
			// registered with the verbosity seed of the category's first VLog, so the saved state is the one the category would have had
			UE::VisualLogger::FCategoryFilterRegistry::Get().ResolveOrRegisterFilter(LogInstancedActors.GetCategoryName()
				, LogInstancedActors.GetVerbosity());
			FVisualLogger::ReadCategoryFilterPackedState(LogInstancedActors.GetCategoryName(), SavedCategoryState);

			// entries pending from before the scope go to the devices that are already there
			Logger.Flush();
			GEngine->bDisableAILogging = false;
			Logger.BlockAllCategories(false);
			FVisualLogger::SetUseVerbosityFilterWhenRecordingState(false);
			FVisualLogger::SetCategoryShouldRecord(LogInstancedActors.GetCategoryName(), true);
			FVisualLogger::SetCategoryRecordLabel(LogInstancedActors.GetCategoryName(), true);
			Logger.AddDevice(&Device);
			// SetIsRecording stops a file recording even when the recording state does not change
			if (bRecord != bWasRecording)
			{
				Logger.SetIsRecording(bRecord);
			}
		}

		~FScopedRecordingCapture()
		{
			FVisualLogger& Logger = FVisualLogger::Get();
			Logger.Flush();
			Logger.RemoveDevice(&Device);
			if (FVisualLogger::IsRecording() != bWasRecording)
			{
				Logger.SetIsRecording(bWasRecording);
			}
			// a file recording stopped by the scope restarts in a new file
			if (Logger.IsRecordingToFile() != bWasRecordingToFile)
			{
				Logger.SetIsRecordingToFile(bWasRecordingToFile);
			}
			GEngine->bDisableAILogging = bWasLoggingDisabled;
			Logger.BlockAllCategories(bWasBlockingAllCategories);
			FVisualLogger::SetUseVerbosityFilterWhenRecordingState(bWasUsingVerbosityFilter);
			FVisualLogger::ApplyFilterToCategory(LogInstancedActors.GetCategoryName(), SavedCategoryState
				, static_cast<uint16>(UE::VisualLogger::EFilterField::All));
		}

		// The LogInstancedActors Error lines recorded on Owner's row that contain Text, after flushing what is pending.
		int32 CountErrors(const UObject* Owner, const FString& Text)
		{
			FVisualLogger::Get().Flush();
			int32 Count = 0;
			for (const FLineCaptureDevice::FCapturedLine& Captured : Device.Lines)
			{
				if (Captured.Owner == FObjectKey(Owner) && Captured.Category == LogInstancedActors.GetCategoryName()
					&& Captured.Verbosity == ELogVerbosity::Error && Captured.Line.Contains(Text))
				{
					++Count;
				}
			}
			return Count;
		}

	private:
		FLineCaptureDevice Device;
		bool bWasRecording = false;
		bool bWasRecordingToFile = false;
		bool bWasLoggingDisabled = false;
		bool bWasBlockingAllCategories = false;
		bool bWasUsingVerbosityFilter = false;
		uint32 SavedCategoryState = 0;
	};

	// Tolerates every line an ensure with Message reports (condition, message, banner, call stack, separators), however often.
	void ExpectEnsure(FAutomationTestBase& Test, const FString& Message)
	{
		Test.AddExpectedError(TEXT("Ensure condition failed"), EAutomationExpectedErrorFlags::Contains, -1);
		Test.AddExpectedErrorPlain(Message, EAutomationExpectedErrorFlags::Contains, -1);
		Test.AddExpectedError(TEXT("Handled ensure"), EAutomationExpectedErrorFlags::Contains, -1);
		Test.AddExpectedError(TEXT("Stack:"), EAutomationExpectedErrorFlags::Contains, -1);
		Test.AddExpectedError(TEXT("\\[Callstack\\]"), EAutomationExpectedErrorFlags::Contains, -1);
		Test.AddExpectedError(TEXT("^$"), EAutomationExpectedErrorFlags::Contains, -1);
	}

	// An EditorPreview world, which is not a game world and needs no subsystems. Torn down with the scope.
	class FScopedPreviewWorld
	{
	public:
		FScopedPreviewWorld()
			: World(UWorld::CreateWorld(EWorldType::EditorPreview, /*bInformEngineOfWorld*/false
				, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("InstancedActorsDiagnosticsPreviewWorld"))))
		{
		}

		~FScopedPreviewWorld()
		{
			if (World)
			{
				World->DestroyWorld(/*bInformEngineOfWorld*/false);
				World->RemoveFromRoot();
			}
		}

		UWorld* Get() const
		{
			return World;
		}

	private:
		UWorld* World;
	};

	const TCHAR* const MissingSettingsText = TEXT("No instanced InstancedActorsClassSettings entry found in ActorClassSettingsRegistry for ");
}

BEGIN_DEFINE_SPEC(FInstancedActorsDiagnosticsSpec, "System.Mass.Scripting.InstancedActors.Diagnostics"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TUniquePtr<FTestWorldWrapper> Game;
	TUniquePtr<FTestConsoleVariable> SettingsPresence;

	UWorld* GameWorld() const
	{
		return Game ? Game->GetTestWorld() : nullptr;
	}

	UInstancedActorsSubsystem* Subsystem() const
	{
		return GameWorld() ? GameWorld()->GetSubsystem<UInstancedActorsSubsystem>() : nullptr;
	}

	// The missing class settings text for the test class, as the subsystem formats it.
	FString MissingSettingsMessage() const
	{
		return FString(UE::InstancedActorsTestSuite::Diagnostics::MissingSettingsText)
			+ AInstancedActorsScriptingTestEmptyActor::StaticClass()->GetPathName();
	}
END_DEFINE_SPEC(FInstancedActorsDiagnosticsSpec)

void FInstancedActorsDiagnosticsSpec::Define()
{
	using namespace UE::InstancedActorsTestSuite::Diagnostics;

	BeforeEach([this]()
	{
		Game = MakeUnique<FTestWorldWrapper>();
		TestTrue(TEXT("Game test world"), Game->CreateTestWorld(EWorldType::Game) && GameWorld() != nullptr);
		TestNotNull(TEXT("Game world has the Instanced Actors subsystem"), Subsystem());
		SettingsPresence = MakeUnique<FTestConsoleVariable>(TEXT("IA.RuntimeEnforceActorClassSettingsPresence"));
	});

	AfterEach([this]()
	{
		SettingsPresence.Reset();
		if (Game)
		{
			Game->DestroyTestWorld(/*bForceGarbageCollect*/false);
		}
		Game.Reset();
	});

	Describe(TEXT("MissingClassSettings"), [this]()
	{
		It(TEXT("logs and records the missing settings at level 1"), [this]()
		{
			if (!Subsystem())
			{
				return;
			}
			SettingsPresence->Set(TEXT("1"));
			AddExpectedErrorPlain(MissingSettingsMessage(), EAutomationExpectedErrorFlags::Contains, 1);
			FScopedRecordingCapture Capture;
			(void)Subsystem()->GetOrCompileSettingsForActorClass(AInstancedActorsScriptingTestEmptyActor::StaticClass());
			TestEqual(TEXT("One entry on the subsystem's row"), Capture.CountErrors(Subsystem(), MissingSettingsMessage()), 1);
		});

		It(TEXT("reports once per class"), [this]()
		{
			if (!Subsystem())
			{
				return;
			}
			SettingsPresence->Set(TEXT("1"));
			AddExpectedErrorPlain(MissingSettingsMessage(), EAutomationExpectedErrorFlags::Contains, 1);
			FScopedRecordingCapture Capture;
			(void)Subsystem()->GetOrCompileSettingsForActorClass(AInstancedActorsScriptingTestEmptyActor::StaticClass());
			(void)Subsystem()->GetOrCompileSettingsForActorClass(AInstancedActorsScriptingTestEmptyActor::StaticClass());
			TestEqual(TEXT("One entry for two calls"), Capture.CountErrors(Subsystem(), MissingSettingsMessage()), 1);
		});

		It(TEXT("is silent at level 0"), [this]()
		{
			if (!Subsystem())
			{
				return;
			}
			SettingsPresence->Set(TEXT("0"));
			FScopedRecordingCapture Capture;
			(void)Subsystem()->GetOrCompileSettingsForActorClass(AInstancedActorsScriptingTestEmptyActor::StaticClass());
			TestEqual(TEXT("No entry"), Capture.CountErrors(Subsystem(), MissingSettingsMessage()), 0);
		});

		It(TEXT("still logs while the Visual Logger does not record"), [this]()
		{
			if (!Subsystem())
			{
				return;
			}
			SettingsPresence->Set(TEXT("1"));
			AddExpectedErrorPlain(MissingSettingsMessage(), EAutomationExpectedErrorFlags::Contains, 1);
			FScopedRecordingCapture Capture(/*bRecord*/false);
			(void)Subsystem()->GetOrCompileSettingsForActorClass(AInstancedActorsScriptingTestEmptyActor::StaticClass());
			TestEqual(TEXT("No entry"), Capture.CountErrors(Subsystem(), MissingSettingsMessage()), 0);
		});

		It(TEXT("records the missing settings at the ensure level 2"), [this]()
		{
			if (!Subsystem())
			{
				return;
			}
			SettingsPresence->Set(TEXT("2"));
			ExpectEnsure(*this, MissingSettingsMessage());
			FScopedRecordingCapture Capture;
			(void)Subsystem()->GetOrCompileSettingsForActorClass(AInstancedActorsScriptingTestEmptyActor::StaticClass());
			TestEqual(TEXT("One entry on the subsystem's row"), Capture.CountErrors(Subsystem(), MissingSettingsMessage()), 1);
		});
	});

#if WITH_INSTANCEDACTORS_DEBUG
	Describe(TEXT("MovedVolume"), [this]()
	{
		// actors spawned before the world begins play are not initialized, so DestroyActor would skip their EndPlay
		BeforeEach([this]()
		{
			TestTrue(TEXT("Game world begins play"), Game && Game->BeginPlayInTestWorld());
		});

		// a begun-play volume registers with the subsystem; destroying it removes it, where the bounds are compared
		auto SpawnRegisteredVolume = [this]() -> AInstancedActorsModifierVolume*
		{
			AInstancedActorsModifierVolume* Volume = GameWorld()->SpawnActor<AInstancedActorsModifierVolume>(FVector::ZeroVector
				, FRotator::ZeroRotator);
			if (TestNotNull(TEXT("Volume"), Volume))
			{
				TestTrue(TEXT("Volume has begun play"), Volume->HasActorBegunPlay());
			}
			return Volume;
		};

		It(TEXT("records a moved volume at its removal"), [this, SpawnRegisteredVolume]()
		{
			if (!Subsystem())
			{
				return;
			}
			AInstancedActorsModifierVolume* Volume = SpawnRegisteredVolume();
			if (Volume == nullptr)
			{
				return;
			}
			const FString Text = FString::Printf(TEXT("Instanced Actor Modifier Volume (%s) has unexpectedly changed bounds")
				, *Volume->GetModifierVolumeComponent()->GetReadableName());
			ExpectEnsure(*this, Text);
			FScopedRecordingCapture Capture;
			Volume->SetActorLocation(FVector(1000.0, 0.0, 0.0));
			GameWorld()->DestroyActor(Volume);
			TestEqual(TEXT("One entry on the subsystem's row"), Capture.CountErrors(Subsystem(), Text), 1);
		});

		It(TEXT("records nothing for a volume that stayed put"), [this, SpawnRegisteredVolume]()
		{
			if (!Subsystem())
			{
				return;
			}
			AInstancedActorsModifierVolume* Volume = SpawnRegisteredVolume();
			if (Volume == nullptr)
			{
				return;
			}
			FScopedRecordingCapture Capture;
			GameWorld()->DestroyActor(Volume);
			TestEqual(TEXT("No entry"), Capture.CountErrors(Subsystem(), TEXT("Movable modifier volumes are not supported")), 0);
		});
	});

	Describe(TEXT("AuditPersistenceCommand"), [this]()
	{
		It(TEXT("records the refusal of a world that is not a game world"), [this]()
		{
			IConsoleObject* ConsoleObject = IConsoleManager::Get().FindConsoleObject(TEXT("IA.AuditPersistence"));
			IConsoleCommand* Command = ConsoleObject ? ConsoleObject->AsCommand() : nullptr;
			if (Command == nullptr)
			{
				AddInfo(TEXT("IA.AuditPersistence is not registered in this build (no text archive support)"));
				return;
			}
			FScopedPreviewWorld Preview;
			if (!TestNotNull(TEXT("Preview world"), Preview.Get()))
			{
				return;
			}
			const FString Text = TEXT("IA.AuditPersistence called for non-game world");
			ExpectEnsure(*this, Text);
			FScopedRecordingCapture Capture;
			FStringOutputDevice Output;
			Command->Execute(TArray<FString>(), Preview.Get(), Output);
			TestEqual(TEXT("One entry on the world's row"), Capture.CountErrors(Preview.Get(), Text), 1);
		});
	});
#endif // WITH_INSTANCEDACTORS_DEBUG
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && UE_DEBUG_RECORDING_USING_VLOG
