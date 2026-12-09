// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class IaxProxyTool : ModuleRules
{
	public IaxProxyTool(ReadOnlyTargetRules Target) : base(Target)
	{
		/** Needed to see the Internal header of IoStoreProxy. */
		bTreatAsEngineModule = true;

		PublicIncludePathModuleNames.Add("Launch");

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"ApplicationCore",
				"Core",
				"InputCore",
				"IoStoreProxy",
				"MainLoop",
				"Projects",
				"Slate",
				"SlateCore",
				"StandaloneRenderer",
			}
		);

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
