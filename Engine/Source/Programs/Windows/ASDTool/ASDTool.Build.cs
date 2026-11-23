// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class ASDTool : ModuleRules
{
	public ASDTool(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.Add("MainLoop");
		bTreatAsEngineModule = true;

		PrivateIncludePathModuleNames.AddRange(new string[] {
			"Launch",
			"TargetPlatform"
		});

		PrivateDependencyModuleNames.AddRange(new string[] {
			"Core",
			"CoreUObject",
			"Json",
			"ApplicationCore",
			"Projects",
			"ShaderCompilerCommon",
			"IoStoreUtilities",
			"RenderCore",
			"RHI",
			"RHICore",
			"PakFile",
			"PakFileUtilities",
			"SQLiteCore",
			"ASDCore",
			"DerivedDataCache",
			"DistributedBuildInterface",
			"UbaController",
			"S3Client",
			"SSL",
			"BuildPatchServices"
		});

		bEnableExceptions = true;

		if (Target.Platform.IsInGroup(UnrealPlatformGroup.Microsoft))
		{
			PrivateDependencyModuleNames.Add("D3D12RHI");
		}

		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			AddEngineThirdPartyPrivateStaticDependencies(Target, "AgilitySDK");
			PublicSystemLibraries.AddRange(new string[] { "d3d12.lib", "dxgi.lib" });

			// Expose the AgilitySDK version string as a preprocessor define so runtime code
			// can locate compiler binaries without hardcoding the version.
			PrivateDefinitions.Add($"AGILITY_SDK_VERSION_STRING=\"{AgilitySDK.DefaultVersion}\"");
		}
	}
}
