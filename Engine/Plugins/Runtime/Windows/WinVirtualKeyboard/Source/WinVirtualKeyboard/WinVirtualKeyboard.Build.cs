// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;

namespace UnrealBuildTool.Rules
{
	public class WinVirtualKeyboard : ModuleRules
	{
		public WinVirtualKeyboard(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.Add("SlateCore");
			PrivateDependencyModuleNames.Add("Slate");
			PublicDependencyModuleNames.Add("Core");
			PublicSystemLibraries.Add("WindowsApp.lib");
		}
	}
}
