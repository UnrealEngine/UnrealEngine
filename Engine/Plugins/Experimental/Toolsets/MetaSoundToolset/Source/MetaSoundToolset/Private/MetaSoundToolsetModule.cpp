// Copyright Epic Games, Inc. All Rights Reserved.

#include "IPythonScriptPlugin.h"
#include "MetaSoundAuthoringToolset.h"
#include "MetaSoundDiscoveryToolset.h"
#include "MetaSoundInspectionToolset.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

namespace UE::MetaSoundToolset::Private
{
	const FName PythonStartupScriptOwnerName("MetaSoundToolset");
}

// Carries the MetaSound toolsets and the Frontend access layer they call into.
class FMetaSoundToolsetModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UToolsetRegistry::RegisterToolsetClass(UMetaSoundDiscoveryToolset::StaticClass());
		UToolsetRegistry::RegisterToolsetClass(UMetaSoundInspectionToolset::StaticClass());
		UToolsetRegistry::RegisterToolsetClass(UMetaSoundAuthoringToolset::StaticClass());

		// Lets the skills under Content/Python load when Python runs in restrictive mode, as in UEFN.
		// These scripts ship as plain text in public UEFN builds.
		// ToolsetRegistry is granted too: the skills import it, and it must be admitted before the grant runs init_unreal.py.
		IPythonScriptPlugin& Python = FModuleManager::LoadModuleChecked<IPythonScriptPlugin>("PythonScriptPlugin");
		const TArray<FString> StartupScriptPaths =
		{
			TEXT("/ToolsetRegistry/Python/"),
			TEXT("/MetaSoundToolset/Python/"),
		};
		Python.AddStartupScriptAllowPaths(UE::MetaSoundToolset::Private::PythonStartupScriptOwnerName, StartupScriptPaths);
	}

	virtual void ShutdownModule() override
	{
		if (IPythonScriptPlugin* Python = IPythonScriptPlugin::Get())
		{
			Python->RemoveStartupScriptAllowPath(UE::MetaSoundToolset::Private::PythonStartupScriptOwnerName);
		}

		UToolsetRegistry::UnregisterToolsetClass(UMetaSoundAuthoringToolset::StaticClass());
		UToolsetRegistry::UnregisterToolsetClass(UMetaSoundInspectionToolset::StaticClass());
		UToolsetRegistry::UnregisterToolsetClass(UMetaSoundDiscoveryToolset::StaticClass());
	}
};

IMPLEMENT_MODULE(FMetaSoundToolsetModule, MetaSoundToolset)
