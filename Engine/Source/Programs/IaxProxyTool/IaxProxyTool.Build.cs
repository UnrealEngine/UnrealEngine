// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
