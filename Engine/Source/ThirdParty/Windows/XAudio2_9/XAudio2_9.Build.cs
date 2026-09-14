// Copyright Epic Games, Inc. All Rights Reserved.
using UnrealBuildTool;

public class XAudio2_9 : ModuleRules
{
	public XAudio2_9(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		if (Target.Platform.IsInGroup(UnrealPlatformGroup.Windows))
		{
			string XAudio2_9Dir = Target.UEThirdPartySourceDirectory + "Windows/XAudio2_9";
			PublicSystemIncludePaths.Add(XAudio2_9Dir + "/Include");
			PublicDelayLoadDLLs.Add("XAudio2_9redist.dll");
			PublicAdditionalLibraries.Add(XAudio2_9Dir + $"/Lib/{Target.Architecture.WindowsLibDir}/xaudio2_9redist.lib");
			RuntimeDependencies.Add($"$(EngineDir)/Binaries/ThirdParty/Windows/XAudio2_9/{Target.Architecture.WindowsLibDir}/xaudio2_9redist.dll");
		}
	}
}

