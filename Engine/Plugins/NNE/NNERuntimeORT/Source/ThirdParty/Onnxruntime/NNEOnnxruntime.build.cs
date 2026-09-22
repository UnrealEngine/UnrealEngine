// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using UnrealBuildTool;

public class NNEOnnxruntime : ModuleRules
{
	public NNEOnnxruntime(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		PublicIncludePaths.Add(Path.Combine(ModuleDirectory, "Internal"));
		
		string OrtPlatformRelativePath = Path.Combine("Binaries", "ThirdParty", "Onnxruntime");
		string SharedLibFileName = "UNSUPPORTED_PLATFORM";

		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			OrtPlatformRelativePath = Path.Combine(OrtPlatformRelativePath, Target.Architecture == UnrealArch.Arm64 ? "WinArm64" : "Win64");
			string OrtPlatformPath = Path.Combine(PluginDirectory, OrtPlatformRelativePath);

			SharedLibFileName = "onnxruntime.dll";

			PublicDelayLoadDLLs.Add(SharedLibFileName);
			
			RuntimeDependencies.Add(Path.Combine(OrtPlatformPath, SharedLibFileName));
		}
		else if (Target.Platform == UnrealTargetPlatform.Linux || Target.Platform == UnrealTargetPlatform.LinuxArm64)
		{
			OrtPlatformRelativePath = Path.Combine(OrtPlatformRelativePath, Target.Platform.ToString());
			string OrtPlatformPath = Path.Combine(PluginDirectory, OrtPlatformRelativePath);

			SharedLibFileName = "libonnxruntime.so.1.24";
			string SharedLibFileNameWithoutVersion = "libonnxruntime.so";

			RuntimeDependencies.Add(Path.Combine(OrtPlatformPath, SharedLibFileNameWithoutVersion));
			RuntimeDependencies.Add(Path.Combine(OrtPlatformPath, SharedLibFileName));
		}
		else if (Target.Platform == UnrealTargetPlatform.Mac)
		{
			OrtPlatformRelativePath = Path.Combine(OrtPlatformRelativePath, Target.Platform.ToString());
			string OrtPlatformPath = Path.Combine(PluginDirectory, OrtPlatformRelativePath);

			SharedLibFileName = "libonnxruntime.1.24.dylib";
			string SharedLibFileNameWithoutVersion = "libonnxruntime.dylib";

			PublicDelayLoadDLLs.Add(Path.Combine(OrtPlatformPath, SharedLibFileNameWithoutVersion));
			PublicDelayLoadDLLs.Add(Path.Combine(OrtPlatformPath, SharedLibFileName));

			RuntimeDependencies.Add(Path.Combine(OrtPlatformPath, SharedLibFileNameWithoutVersion));
			RuntimeDependencies.Add(Path.Combine(OrtPlatformPath, SharedLibFileName));
		}
		else if (Target.Platform == UnrealTargetPlatform.IOS)
		{
			OrtPlatformRelativePath = Path.Combine(OrtPlatformRelativePath, Target.Platform.ToString());
			string OrtPlatformPath = Path.Combine(PluginDirectory, OrtPlatformRelativePath);

			PublicAdditionalFrameworks.Add(new Framework(
				"onnxruntime",
				Path.Combine(OrtPlatformPath, "onnxruntime.xcframework.zip"),
				Framework.FrameworkMode.Link));
		}
		else if (Target.Platform == UnrealTargetPlatform.Android)
		{
			OrtPlatformRelativePath = Path.Combine(OrtPlatformRelativePath, "Android");
			SharedLibFileName = "libonnxruntime.so";

			foreach (UnrealArch Architecture in Target.Architectures.Architectures)
			{
				string Abi = Architecture == UnrealArch.Arm64 ? "arm64-v8a" :
					Architecture == UnrealArch.X64 ? "x86_64" : throw new BuildException("Unsupported ONNX Runtime Android architecture: {0}", Architecture);
				RuntimeDependencies.Add(Path.Combine(PluginDirectory, OrtPlatformRelativePath, Abi, SharedLibFileName));
			}

			string ModulePathRelative = Utils.MakePathRelativeTo(ModuleDirectory, Target.RelativeEnginePath);
			AdditionalPropertiesForReceipt.Add("AndroidPlugin", Path.Combine(ModulePathRelative, "NNEOnnxruntime_UPL.xml"));
		}

		PublicDefinitions.Add("UE_ORT_USE_INLINE_NAMESPACE = 1");
		PublicDefinitions.Add("UE_ORT_INLINE_NAMESPACE_NAME = Ort01243");

		if (Target.Type == TargetType.Editor)
		{
			bEnableExceptions = true;
			AutoRTFM.DefaultMode = AutoRTFMMode.Uninstrumented;
		}
		else
		{
			PublicDefinitions.Add("ORT_NO_EXCEPTIONS");
		}

		PublicDefinitions.Add("ORT_API_MANUAL_INIT");
		PublicDefinitions.Add("ONNXRUNTIME_SHAREDLIB_PATH=" + Path.Combine(OrtPlatformRelativePath, SharedLibFileName).Replace('\\', '/'));
	}
}