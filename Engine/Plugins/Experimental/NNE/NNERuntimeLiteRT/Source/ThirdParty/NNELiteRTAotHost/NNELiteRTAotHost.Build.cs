// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class NNELiteRTAotHost : ModuleRules
{
	public NNELiteRTAotHost(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		PublicIncludePaths.Add(Path.Combine(ModuleDirectory, "Internal"));

		if (Target.Type == TargetType.Editor)
		{
			if (Target.Platform == UnrealTargetPlatform.Win64)
			{
				string BinariesPathWindows = Path.Combine(PluginDirectory, "Binaries", "ThirdParty", "NNELiteRTAotHost", "Win64");

				RuntimeDependencies.Add(Path.Combine(BinariesPathWindows, "LiteRt.dll"));
				RuntimeDependencies.Add(Path.Combine(BinariesPathWindows, "LiteRtAot.dll"));
			}
		}
	}
}
