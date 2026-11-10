// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

// Stages the ShaderConductor and DXC binaries that ShaderCompilerCommon loads at runtime.
// A shader format that compiles through ShaderConductor or DXC depends on this.
// A target with none of those shader formats avoids pulling in these heavy dependencies.
public class ShaderConductorBinaries : ModuleRules
{
	public ShaderConductorBinaries(ReadOnlyTargetRules Target) : base(Target)
	{
		bRequiresPlatformSDK = true;

		Type = ModuleType.External;

		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			string SCBinariesDir = ShaderConductor.GetWindowsBinariesDir(Target);
			RuntimeDependencies.Add(Path.Combine(SCBinariesDir, "dxcompiler.dll"), StagedFileType.NonUFS);
			RuntimeDependencies.Add(Path.Combine(SCBinariesDir, "ShaderConductor.dll"), StagedFileType.NonUFS);
			RuntimeDependencies.Add(Path.Combine(SCBinariesDir, "ShaderConductor.pdb"), StagedFileType.DebugNonUFS);
			// Not linked, but FDxcModuleWrapper loads it beside dxcompiler.dll for validation and signing.
			RuntimeDependencies.Add(Path.Combine(SCBinariesDir, "dxil.dll"), StagedFileType.NonUFS);
			ShaderConductor.AddVersionDependency(this, SCBinariesDir, "dxcompiler.dll");
		}
	}
}
