// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_PYTHON && WITH_EDITOR

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Engine/Engine.h"
#include "IPythonScriptPlugin.h"
#include "PythonScriptTypes.h"
#include "Subsystems/EngineSubsystem.h"

// Runs in the editor and in -game, where there is no editor engine (e.g. -ExecCmds="Automation RunTests Python.EngineSubsystems")
BEGIN_DEFINE_SPEC(
	FPythonEngineSubsystemSpec,
	"Python.EngineSubsystems",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
END_DEFINE_SPEC(FPythonEngineSubsystemSpec)

void FPythonEngineSubsystemSpec::Define()
{
	It(TEXT("returns the engine's subsystem instance from get_engine_subsystem, with or without the editor"), [this]()
	{
		IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
		if (Python == nullptr || !Python->IsPythonInitialized())
		{
			AddWarning(TEXT("Python isn't initialized; skipped"));
			return;
		}

		if (GEngine == nullptr)
		{
			AddError(TEXT("The test needs the engine"));
			return;
		}

		const TArray<UEngineSubsystem*> Subsystems = GEngine->GetEngineSubsystemArrayCopy<UEngineSubsystem>();
		if (Subsystems.IsEmpty())
		{
			AddWarning(TEXT("The engine has no subsystems; skipped"));
			return;
		}

		const UEngineSubsystem* Subsystem = Subsystems[0];
		FPythonCommandEx Command;
		Command.ExecutionMode = EPythonCommandExecutionMode::EvaluateStatement;
		Command.Flags = EPythonCommandFlags::Unattended;
		Command.Command = FString::Printf(TEXT("unreal.get_engine_subsystem(unreal.load_class(None, '%s')).get_path_name()"), *Subsystem->GetClass()->GetPathName());
		if (!TestTrue(FString::Printf(TEXT("Python evaluated '%s'"), *Command.Command), Python->ExecPythonCommandEx(Command)))
		{
			AddError(Command.CommandResult);
			return;
		}

		TestEqual(TEXT("unreal.get_engine_subsystem returns the engine's instance"), Command.CommandResult, FString::Printf(TEXT("'%s'"), *Subsystem->GetPathName()));
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_PYTHON && WITH_EDITOR
