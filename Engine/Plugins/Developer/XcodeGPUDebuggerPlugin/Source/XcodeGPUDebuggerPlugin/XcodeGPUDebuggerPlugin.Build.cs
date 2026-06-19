// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;

namespace UnrealBuildTool.Rules
{
	public class XcodeGPUDebuggerPlugin : ModuleRules
	{
		public XcodeGPUDebuggerPlugin(ReadOnlyTargetRules Target) : base(Target)
		{
			bRequiresPlatformSDK = true;
			
			PrivateDependencyModuleNames.AddRange(new string[] { });
			PublicDependencyModuleNames.AddRange(new string[]
			{
				  "Core"
				, "CoreUObject"
				, "Engine"
				, "InputCore"
				, "DesktopPlatform"
				, "Projects"
				, "RenderCore"
				, "InputDevice"
				, "RHI"
				, "DeveloperSettings"
				, "MetalRHI"
			});

			AddEngineThirdPartyPrivateStaticDependencies(Target, "MetalCPP");
			PublicWeakFrameworks.Add("Metal");

			if (Target.bBuildEditor == true)
			{
				DynamicallyLoadedModuleNames.AddRange(new string[] { "LevelEditor" });
				PublicDependencyModuleNames.AddRange(new string[]
				{
					  "Slate"
					, "SlateCore"
					, "UnrealEd"
					, "MainFrame"
					, "GameProjectGeneration"
					, "ToolMenus"
				});

				PrivateIncludePathModuleNames.AddRange([
					"LevelEditor",
				]);
			}
		}
	}
}
