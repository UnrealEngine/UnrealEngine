// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using UnrealBuildTool;

public class FabToolset : ModuleRules
{
	public FabToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
			}
			);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AsyncFunctionResult",
				"CoreUObject",
				"Engine",
				"Json",
				"ToolsetRegistry",
			}
			);

		// Whether Fab's source is present, not whether the project enables it. Where a project disables
		// Fab, the reference below still compiles Fab's module, but nothing loads it: IFabModule::GetPtr
		// returns null and every tool reports Fab as unavailable. WITH_FAB=0 is for an engine with no Fab
		// source to compile against.
		bool bHasFab = File.Exists(Path.Combine(EngineDirectory, "Plugins", "Fab", "Source", "Fab", "Fab.Build.cs"));
		PrivateDefinitions.Add("WITH_FAB=" + (bHasFab ? "1" : "0"));

		if (bHasFab)
		{
			PrivateIncludePathModuleNames.Add("Fab");

			// Not loaded from here: the toolset reaches Fab through IFabModule::GetPtr. Listing it makes
			// UBT give Fab a binary and run UHT for it in every target that builds this module, which
			// FabModule.h needs because it pulls in FabWorkflow.generated.h. FabToolset.uplugin's
			// dependency already enables Fab wherever it is present, so this only matters if a target
			// filters that dependency out. That dependency must stay Optional: a required one fails to
			// load this plugin where Fab is absent, which is the configuration WITH_FAB=0 exists for.
			DynamicallyLoadedModuleNames.Add("Fab");
		}
	}
}
