// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;

namespace UnrealBuildTool.Rules
{
	public class GameInputLibrary : ModuleRules
	{
		/**
		 * Non-Arm64 windows platforms have support for the GameInput nuget library package.
		 */
		protected virtual bool HasGameInputSupport => 
			(Target.Platform.IsInGroup(UnrealPlatformGroup.Windows) || Target.Platform.IsInGroup(UnrealPlatformGroup.Microsoft)) &&
		 	Target.Architecture != UnrealArch.Arm64;

		public GameInputLibrary(ReadOnlyTargetRules Target) : base(Target)
		{
			Type = ModuleType.External;

			// This is the third party library provided by Microsoft for GameInput on Windows.
			// It comes from their NuGet repository: https://www.nuget.org/packages/Microsoft.GameInput/
			// Current version is: 3.1.26100.6879
			
			if (HasGameInputSupport)
			{
				// Add the third party include folders so that we can include GameInput.h and its other versions
				PublicSystemIncludePaths.Add(Path.Combine(ModuleDirectory, "ThirdParty"));

				// Add the GameInput.lib as a dependency.
				string LibPath = Path.GetFullPath(Path.Combine(ModuleDirectory, "ThirdParty/Binaries/x64"));

				PublicAdditionalLibraries.Add(Path.Combine(LibPath, "GameInput.lib"));
			}
		}
	}
}
