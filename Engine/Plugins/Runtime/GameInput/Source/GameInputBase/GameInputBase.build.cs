// Copyright Epic Games, Inc. All Rights Reserved.

using System.Linq;

namespace UnrealBuildTool.Rules
{
	public class GameInputBase : ModuleRules
	{
		// If true, then we will use the dynamic GameInput.dll file instead of a statically linked GameInput library.
		protected virtual bool bRequiresDynamicCreation => false;

		/**
		 * Conditions which are required for this build target to have support for the GameInput library.
		 */
		protected virtual bool HasGameInputSupport => Target.Platform.IsInGroup(UnrealPlatformGroup.Windows);

		/**
		 * Array of required module names to be added to PublicDependencyModuleNames
		 * if the target supports game input
		 */
		protected virtual string[] RequiredModuleDepNames => ["GameInputWindowsLibrary"];

		public GameInputBase(ReadOnlyTargetRules Target) : base(Target)
		{
			// Enable truncation warnings in this plugin
			CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

			// Uncomment this line to make for easier debugging
			//OptimizeCode = CodeOptimization.Never;

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"ApplicationCore",
					"SlateCore",
					"Slate",
					"Engine",
					"InputCore",
					"InputDevice",				
					"CoreUObject",
					"DeveloperSettings",
				}
			);
			
			// Define this as 0 in the base module to avoid compilation errors when building
			// without any Game Input support. It is up to the platform-specific submodules to define 
			PublicDefinitions.Add("GAME_INPUT_SUPPORT=" + (HasGameInputSupport ? "1" : "0"));
			
			// Some targets may want to disable this plugin entirely
			bool bShouldForceDynamicCreation = Target.GlobalDefinitions.Contains("UE_GAME_INPUT_FORCE_DYNAMIC_CREATION=1");
			
			PublicDefinitions.Add("UE_GAMEINPUT_REQUIRES_DYNAMIC_CREATION=" + (bShouldForceDynamicCreation || bRequiresDynamicCreation ? "1" : "0"));

			// Give platforms extensions a chance to add any required dependencies that may be necessary to compile game input
			if (HasGameInputSupport)
			{
				PublicDependencyModuleNames.AddRange(RequiredModuleDepNames);
			}
		}
	}
}
