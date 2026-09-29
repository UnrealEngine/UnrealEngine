// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class NNELiteRTNpuQualcomm : ModuleRules
{
	public NNELiteRTNpuQualcomm(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		if (Target.bBuildEditor && Target.Platform == UnrealTargetPlatform.Win64)
		{
			string BinariesPathWindows = Path.Combine(PluginDirectory, "Binaries", "ThirdParty", "NNELiteRTNpuQualcomm", "Win64");

			RuntimeDependencies.Add(Path.Combine(BinariesPathWindows, "HtpPrepare.dll"));
			RuntimeDependencies.Add(Path.Combine(BinariesPathWindows, "LiteRtCompilerPlugin_Qualcomm.dll"));
			RuntimeDependencies.Add(Path.Combine(BinariesPathWindows, "QnnHtp.dll"));
			RuntimeDependencies.Add(Path.Combine(BinariesPathWindows, "QnnSystem.dll"));
		}

		if (Target.Platform == UnrealTargetPlatform.Android && Target.Architectures.Contains(UnrealArch.Arm64))
		{
			// Installed-engine collection only: the UPL decides what enters the APK, and UAT keeps .so files out of the OBB.
			string BinariesPathAndroid = Path.Combine(PluginDirectory, "Binaries", "ThirdParty", "NNELiteRTNpuQualcomm", "Android", "arm64-v8a");
			foreach (string Library in Directory.EnumerateFiles(BinariesPathAndroid, "*.so"))
			{
				RuntimeDependencies.Add(Library);
			}

			// The UPL is the payload inventory; a change to it re-runs these rules so the receipt tracks the folder.
			ExternalDependencies.Add(Path.Combine(ModuleDirectory, "NNELiteRTNpuQualcomm_UPL.xml"));

			string ModulePathRelative = Utils.MakePathRelativeTo(ModuleDirectory, Target.RelativeEnginePath);
			AdditionalPropertiesForReceipt.Add("AndroidPlugin", Path.Combine(ModulePathRelative, "NNELiteRTNpuQualcomm_UPL.xml"));
		}
	}
}
