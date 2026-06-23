// Copyright Epic Games, Inc. All Rights Reserved.

#include "CrashDiagnosticsToolsetModule.h"

#include "CrashDiagnosticsToolset.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

namespace UE::Editor::CrashDiagnostics::Toolset
{
	void FCrashDiagnosticsToolsetModule::StartupModule()
	{
		UToolsetRegistry::RegisterToolsetClass(UCrashDiagnosticsToolset::StaticClass());
	}

	void FCrashDiagnosticsToolsetModule::ShutdownModule()
	{
		UToolsetRegistry::UnregisterToolsetClass(UCrashDiagnosticsToolset::StaticClass());
	}
}

IMPLEMENT_MODULE(UE::Editor::CrashDiagnostics::Toolset::FCrashDiagnosticsToolsetModule, CrashDiagnosticsToolset)