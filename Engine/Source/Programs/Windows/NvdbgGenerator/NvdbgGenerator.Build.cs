// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms("Win64")]
public class NvdbgGenerator : ModuleRules
{
	public NvdbgGenerator(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.Add("MainLoop");
		bTreatAsEngineModule = true;

		PrivateIncludePathModuleNames.AddRange(new string[] {
			"Launch",
			"RHICore",   // ShaderBinaryUtilities.h (DXC PDB hash extraction)
			"D3D12RHI",  // D3D12ShaderUtils.h (BuildComputeShaderRootSignature)
		});

		PrivateDependencyModuleNames.AddRange(new string[] {
			"ApplicationCore",
			"Core",
			"CoreUObject",
			"D3D12RHI",
			"NVAftermath",
			"Projects",
			"RenderCore",
			"RHI",
			"RHICore",
		});

		AddEngineThirdPartyPrivateStaticDependencies(Target, "AgilitySDK");
		PublicSystemLibraries.AddRange(new string[] { "d3d12.lib", "dxgi.lib" });
	}
}
