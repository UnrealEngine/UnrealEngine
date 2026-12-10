// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
	public class Documentation : ModuleRules
	{
		public Documentation(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					// ... add private dependencies that you statically link with here ...
                    "CoreUObject",
                    "Engine",
                    "InputCore",
                    "Slate",
					"SlateCore",
					"DeveloperSettings",
					"Projects",
					"EditorFramework",
					"Analytics",
					"SourceCodeAccess",
					"SourceControl",
					"DesktopPlatform",
					"ToolWidgets",
				}
			);

			DynamicallyLoadedModuleNames.AddRange(
				new string[]
				{
                    "MessageLog"
				}
			);

			PrivateIncludePathModuleNames.AddRange([
				"MainFrame", // IMainFrameModule
				"MessageLog"
			]);
		}
	}
}
