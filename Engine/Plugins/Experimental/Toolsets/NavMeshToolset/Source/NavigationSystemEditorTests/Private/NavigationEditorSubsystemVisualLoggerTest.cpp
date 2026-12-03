// Copyright Epic Games, Inc. All Rights Reserved.

#include "EngineDefines.h"
#include "Misc/AutomationTest.h"
#include "VisualLogger/VisualLoggerDefines.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

#include "AI/NavigationSystemBase.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "NavigationEditorTestEnvironment.h"
#include "NavigationScriptingTestUtils.h"
#include "NavigationSystem.h"
#include "Scripting/NavigationEditorSubsystem.h"
#include "Templates/UnrealTemplate.h"
#include "VisualLogger/VisualLogger.h"

using UE::Navigation::ScriptingTestUtils::CaptureScriptError;
using UE::Navigation::ScriptingTestUtils::EPythonTestOutcome;
using UE::Navigation::ScriptingTestUtils::RunPython;

//----------------------------------------------------------------------//
// SetCrowdVisualLoggingEnabled, IsCrowdVisualLoggingEnabled
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_CrowdVisualLogging,
	"System.Navigation.Scripting.Debug.CrowdVisualLoggingSwitch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_CrowdVisualLogging::RunTest(const FString& Parameters)
{
	IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.crowd.DebugVisLog"));
	if (!TestNotNull(TEXT("ai.crowd.DebugVisLog is registered"), CVar))
	{
		return false;
	}
	const int32 SavedValue = CVar->GetInt();
	const bool bWasSetByConsole = (CVar->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;
	// dropping the console layer recomputes the value from the lower layers, which still hold SavedValue
	ON_SCOPE_EXIT
	{
		if (bWasSetByConsole)
		{
			CVar->Set(SavedValue, ECVF_SetByConsole);
		}
		else
		{
			CVar->Unset(ECVF_SetByConsole);
		}
	};

	bool bEnabledAfterOn = false;
	bool bEnabledAfterOff = true;
	int32 ValueAfterOn = 0;
	int32 ValueAfterOff = 1;
	const FString Error = CaptureScriptError([CVar, &bEnabledAfterOn, &bEnabledAfterOff, &ValueAfterOn, &ValueAfterOff]()
	{
		UNavigationEditorSubsystem::SetCrowdVisualLoggingEnabled(true);
		ValueAfterOn = CVar->GetInt();
		bEnabledAfterOn = UNavigationEditorSubsystem::IsCrowdVisualLoggingEnabled();
		UNavigationEditorSubsystem::SetCrowdVisualLoggingEnabled(false);
		ValueAfterOff = CVar->GetInt();
		bEnabledAfterOff = UNavigationEditorSubsystem::IsCrowdVisualLoggingEnabled();
	});
	TestTrue(TEXT("Switching raises nothing"), Error.IsEmpty());
	TestEqual(TEXT("On sets the console variable to 1"), ValueAfterOn, 1);
	TestTrue(TEXT("On reads back as enabled"), bEnabledAfterOn);
	TestEqual(TEXT("Off sets the console variable to 0"), ValueAfterOff, 0);
	TestFalse(TEXT("Off reads back as disabled"), bEnabledAfterOff);

	// a value typed in the console has the highest priority; the script's write must still take
	CVar->Set(1, ECVF_SetByConsole);
	const FString OffError = CaptureScriptError([]()
	{
		UNavigationEditorSubsystem::SetCrowdVisualLoggingEnabled(false);
	});
	TestTrue(TEXT("A write after a console write raises nothing"), OffError.IsEmpty());
	TestEqual(TEXT("A write after a console write takes"), CVar->GetInt(), 0);
	CVar->Set(0, ECVF_SetByConsole);
	const FString OnError = CaptureScriptError([]()
	{
		UNavigationEditorSubsystem::SetCrowdVisualLoggingEnabled(true);
	});
	TestTrue(TEXT("A write after a console write of 0 raises nothing"), OnError.IsEmpty());
	TestEqual(TEXT("A write after a console write of 0 takes"), CVar->GetInt(), 1);

	RunPython(*this, TEXT(
		"nav = unreal.NavigationEditorSubsystem\n"
		"nav.set_crowd_visual_logging_enabled(False)\n"
		"assert nav.is_crowd_visual_logging_enabled() is False\n"
		"nav.set_crowd_visual_logging_enabled(True)\n"
		"assert nav.is_crowd_visual_logging_enabled() is True\n"));

	return !HasAnyErrors();
}

#if WITH_RECAST && ENABLE_VISUAL_LOG && UE_DEBUG_RECORDING_USING_VLOG

using UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment;
using UE::Navigation::ScriptingTestUtils::FScopedBlankWorld;

namespace UE::Navigation::NavigationEditorVisualLoggerTests
{

// Counts the LogNavigation shapes written on Owner's row.
class FNavigationDumpTestDevice : public FVisualLogDevice
{
public:
	explicit FNavigationDumpTestDevice(const UObject* InOwner)
		: Owner(InOwner)
	{
	}

	virtual void Serialize(const UObject* LogOwner, const FName& OwnerName, const FName& OwnerDisplayName, const FName& OwnerClassName
		, const FVisualLogEntry& LogEntry) override
	{
		if (LogOwner != Owner)
		{
			return;
		}
		++NumOwnerEntries;
		for (const FVisualLogShapeElement& Element : LogEntry.ElementsToDraw)
		{
			NumNavigationShapes += Element.Category == LogNavigation.GetCategoryName() ? 1 : 0;
		}
	}

	const UObject* Owner = nullptr;
	int32 NumOwnerEntries = 0;
	int32 NumNavigationShapes = 0;
};

// Visual Logger recording with LogNavigation recorded and nothing blocking it; restores the recording, AI logging, block-all and verbosity
// filter flags and LogNavigation's filter state. A LogNavigation filter state that did not exist before stays registered, with recording
// verbosity All. A running file recording survives unless recording is stopped inside the scope, which ends it.
class FScopedNavigationRecording
{
public:
	FScopedNavigationRecording()
	{
		FVisualLogger& Logger = FVisualLogger::Get();
		bWasRecording = FVisualLogger::IsRecording();
		bWasLoggingDisabled = GEngine->bDisableAILogging;
		bWasBlockingAllCategories = Logger.IsBlockedForAllCategories();
		bWasUsingVerbosityFilter = FVisualLogger::IsUsingVerbosityFilterWhenRecording();
		bHadCategoryState = FVisualLogger::ReadCategoryFilterPackedState(LogNavigation.GetCategoryName(), SavedCategoryState);

		GEngine->bDisableAILogging = false;
		Logger.BlockAllCategories(false);
		FVisualLogger::SetUseVerbosityFilterWhenRecordingState(false);
		FVisualLogger::SetCategoryShouldRecord(LogNavigation.GetCategoryName(), true);
		// SetIsRecording ends a file recording whatever the new value
		if (!bWasRecording)
		{
			Logger.SetIsRecording(true);
		}
	}

	~FScopedNavigationRecording()
	{
		FVisualLogger& Logger = FVisualLogger::Get();
		Logger.Flush();
		if (FVisualLogger::IsRecording() != bWasRecording)
		{
			Logger.SetIsRecording(bWasRecording);
		}
		GEngine->bDisableAILogging = bWasLoggingDisabled;
		Logger.BlockAllCategories(bWasBlockingAllCategories);
		FVisualLogger::SetUseVerbosityFilterWhenRecordingState(bWasUsingVerbosityFilter);
		if (bHadCategoryState)
		{
			FVisualLogger::ApplyFilterToCategory(LogNavigation.GetCategoryName(), SavedCategoryState
				, static_cast<uint16>(UE::VisualLogger::EFilterField::All));
		}
	}

	FScopedNavigationRecording(const FScopedNavigationRecording&) = delete;
	FScopedNavigationRecording& operator=(const FScopedNavigationRecording&) = delete;

private:
	uint32 SavedCategoryState = 0;
	bool bWasRecording = false;
	bool bWasLoggingDisabled = false;
	bool bWasBlockingAllCategories = false;
	bool bWasUsingVerbosityFilter = false;
	bool bHadCategoryState = false;
};

// Registers Device with the Visual Logger for the scope.
struct FScopedVisualLogDevice
{
	explicit FScopedVisualLogDevice(FVisualLogDevice& InDevice)
		: Device(InDevice)
	{
		FVisualLogger::Get().AddDevice(&Device);
	}

	~FScopedVisualLogDevice()
	{
		FVisualLogger::Get().RemoveDevice(&Device);
	}

	FScopedVisualLogDevice(const FScopedVisualLogDevice&) = delete;
	FScopedVisualLogDevice& operator=(const FScopedVisualLogDevice&) = delete;

	FVisualLogDevice& Device;
};

} // namespace UE::Navigation::NavigationEditorVisualLoggerTests

using UE::Navigation::NavigationEditorVisualLoggerTests::FNavigationDumpTestDevice;
using UE::Navigation::NavigationEditorVisualLoggerTests::FScopedNavigationRecording;
using UE::Navigation::NavigationEditorVisualLoggerTests::FScopedVisualLogDevice;

//----------------------------------------------------------------------//
// DumpNavigationDataToVisualLogger
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_DumpNavigationData,
	"System.Navigation.Scripting.Debug.DumpNavigationDataWritesOctreeShapes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_DumpNavigationData::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	UWorld* World = Environment.World;
	Environment.NavSys->Build();

	FNavigationDumpTestDevice Device(World);
	{
		const FScopedNavigationRecording Recording;
		const FScopedVisualLogDevice DeviceScope(Device);
		const FString Error = CaptureScriptError([World]()
		{
			UNavigationEditorSubsystem::DumpNavigationDataToVisualLogger(World);
		});
		TestTrue(TEXT("Dumping raises nothing"), Error.IsEmpty());
		FVisualLogger::Get().Flush();
		TestTrue(TEXT("The dump writes an entry on the world's row"), Device.NumOwnerEntries > 0);
		TestTrue(TEXT("The entry holds LogNavigation shapes of the floor geometry"), Device.NumNavigationShapes > 0);

		// the Python surface: the editor world is the environment's
		const int32 NumShapesBeforePython = Device.NumNavigationShapes;
		const EPythonTestOutcome Outcome = RunPython(*this, TEXT(
			"world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()\n"
			"unreal.NavigationEditorSubsystem.dump_navigation_data_to_visual_logger(world)\n"));
		FVisualLogger::Get().Flush();
		if (Outcome == EPythonTestOutcome::Passed)
		{
			TestTrue(TEXT("The Python dump writes LogNavigation shapes"), Device.NumNavigationShapes > NumShapesBeforePython);
		}
		else if (Outcome == EPythonTestOutcome::Skipped)
		{
			AddWarning(TEXT("Python did not run, so the dump's Python surface was not exercised"));
		}
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_DumpNavigationDataRaises,
	"System.Navigation.Scripting.Debug.DumpNavigationDataRaises",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_DumpNavigationDataRaises::RunTest(const FString& Parameters)
{
	{
		const FScopedNavigationRecording Recording;
		const FString Error = CaptureScriptError([]()
		{
			UNavigationEditorSubsystem::DumpNavigationDataToVisualLogger(nullptr);
		});
		TestTrue(TEXT("A null world raises"), Error.Contains(TEXT("World must not be null")));
	}
	{
		const FScopedBlankWorld Blank(TEXT("NavigationEditorSubsystemDumpBlankWorld"));
		UWorld* World = Blank.World;
		const FScopedNavigationRecording Recording;
		const FString Error = CaptureScriptError([World]()
		{
			UNavigationEditorSubsystem::DumpNavigationDataToVisualLogger(World);
		});
		TestTrue(TEXT("No navigation system raises"), Error.Contains(TEXT("has no navigation system")));
	}

	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	UWorld* World = Environment.World;
	Environment.NavSys->Build();

	FNavigationDumpTestDevice Device(World);
	const FScopedVisualLogDevice DeviceScope(Device);
	{
		const FScopedNavigationRecording Recording;
		FVisualLogger::Get().SetIsRecording(false);
		const FString Error = CaptureScriptError([World]()
		{
			UNavigationEditorSubsystem::DumpNavigationDataToVisualLogger(World);
		});
		TestTrue(TEXT("Not recording raises"), Error.Contains(TEXT("not recording")));
	}
	{
		const FScopedNavigationRecording Recording;
		GEngine->bDisableAILogging = true;
		const FString Error = CaptureScriptError([World]()
		{
			UNavigationEditorSubsystem::DumpNavigationDataToVisualLogger(World);
		});
		TestTrue(TEXT("Disabled AI logging raises"), Error.Contains(TEXT("AI logging is disabled")));
	}
	{
		const FScopedNavigationRecording Recording;
		FVisualLogger::SetCategoryShouldRecord(LogNavigation.GetCategoryName(), false);
		const FString Error = CaptureScriptError([World]()
		{
			UNavigationEditorSubsystem::DumpNavigationDataToVisualLogger(World);
		});
		TestTrue(TEXT("A LogNavigation category that is not recorded raises"), Error.Contains(TEXT("did not take the dump")));
	}
	{
		// a Static navmesh drops its generator in a game world; it is not rebuilt, so this runs after the cases that need one
		const FScopedNavigationRecording Recording;
		const FProperty* RuntimeGenerationProperty = ANavigationData::StaticClass()->FindPropertyByName(TEXT("RuntimeGeneration"));
		if (TestNotNull(TEXT("RuntimeGeneration is a reflected property"), RuntimeGenerationProperty)
			&& TestNotNull(TEXT("The navmesh takes Static runtime generation")
				, RuntimeGenerationProperty->ImportText_InContainer(TEXT("Static"), Environment.NavMesh, Environment.NavMesh, PPF_None)))
		{
			{
				TGuardValue<TEnumAsByte<EWorldType::Type>> GameWorld(World->WorldType, EWorldType::Game);
				Environment.NavMesh->ConditionalConstructGenerator();
			}
			if (TestNull(TEXT("A Static navmesh in a game world has no generator"), Environment.NavMesh->GetGenerator()))
			{
				const FString Error = CaptureScriptError([World]()
				{
					UNavigationEditorSubsystem::DumpNavigationDataToVisualLogger(World);
				});
				TestTrue(TEXT("Navigation data with no generator raises"), Error.Contains(TEXT("has no generator")));
			}
		}
	}
	{
		// a destroyed navmesh leaves no valid default navigation data; last, since the environment has no navmesh after it
		const FScopedNavigationRecording Recording;
		World->DestroyActor(Environment.NavMesh);
		const FString Error = CaptureScriptError([World]()
		{
			UNavigationEditorSubsystem::DumpNavigationDataToVisualLogger(World);
		});
		TestTrue(TEXT("No default navigation data raises"), Error.Contains(TEXT("no default navigation data")));
	}
	FVisualLogger::Get().Flush();
	if (FParse::Param(FCommandLine::Get(), TEXT("LogNavOctree")))
	{
		AddWarning(TEXT("-LogNavOctree dumps the navigation data whenever recording stops, so the refused dumps' shape count is not checked"));
	}
	else
	{
		TestEqual(TEXT("No refused dump wrote a LogNavigation shape"), Device.NumNavigationShapes, 0);
	}

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// FVisualLogger::NavigationDataDump
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationSystem_NavigationDataDumpWithoutNavigationSystem,
	"System.Navigation.VisualLogger.NavigationDataDumpWithoutNavigationSystem",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationSystem_NavigationDataDumpWithoutNavigationSystem::RunTest(const FString& Parameters)
{
	// the dump goes straight to FVisualLogger, past the scripted entry point's refusal of a world without a navigation system
	const FScopedBlankWorld Blank(TEXT("NavigationDataDumpNoNavSysWorld"));
	UWorld* World = Blank.World;
	if (!TestNull(TEXT("The blank world has no navigation system"), FNavigationSystem::GetCurrent<UNavigationSystemV1>(World)))
	{
		return false;
	}

	FNavigationDumpTestDevice Device(World);
	{
		const FScopedNavigationRecording Recording;
		const FScopedVisualLogDevice DeviceScope(Device);
		FVisualLogger::NavigationDataDump(World, LogNavigation, ELogVerbosity::Log, FBox(ForceInit));
		FVisualLogger::Get().Flush();
	}
	TestEqual(TEXT("A world without a navigation system dumps no LogNavigation shape"), Device.NumNavigationShapes, 0);

	return !HasAnyErrors();
}

#endif // WITH_RECAST && ENABLE_VISUAL_LOG && UE_DEBUG_RECORDING_USING_VLOG

#endif // WITH_AUTOMATION_TESTS && WITH_EDITOR
