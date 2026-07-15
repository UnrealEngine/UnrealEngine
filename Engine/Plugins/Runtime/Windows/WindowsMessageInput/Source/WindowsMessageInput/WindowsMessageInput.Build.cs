// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class WindowsMessageInput : ModuleRules
	{
		public WindowsMessageInput(ReadOnlyTargetRules Target) : base(Target)
		{
			// Enable cast warnings as errors
			CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

			// Nothing is exported from this module, so all dependencies are private.
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"ApplicationCore",
					"InputDevice",
					"Slate",
					"SlateCore",
				}
			);
		}
	}
}
