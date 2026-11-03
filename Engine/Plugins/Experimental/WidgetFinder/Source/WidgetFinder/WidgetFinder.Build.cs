// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class WidgetFinder : ModuleRules
{
	public WidgetFinder(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new[]
		{
			"Core",
			"CoreUObject",
			"WidgetFinderCore",
		});

		// Slate-only by design, so this module also runs under -game and in a packaged Development build.
		// Editor-only surfacing and traits live in WidgetFinderEditor, which depends on this module, never the
		// other way round.
		PrivateDependencyModuleNames.AddRange(new[]
		{
			"ApplicationCore",
			"InputCore",
			"Slate",
			"SlateCore",
		});
	}
}
