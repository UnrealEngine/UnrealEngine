// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatformGroups("Desktop")]
public class ShaderSymbolTool : ModuleRules
{
	public ShaderSymbolTool(ReadOnlyTargetRules Target) : base(Target)
	{
		bTreatAsEngineModule = true;

		// RenderCore is referenced for include paths only (the header-only shader symbol key/info helpers);
		// it is not linked.
		PublicIncludePathModuleNames.Add("RenderCore");

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"ApplicationCore",
			"Core",
			"DerivedDataCache",
			"MainLoop",
			"NetworkCacheStores",
			"Projects",
		});
	}
}
