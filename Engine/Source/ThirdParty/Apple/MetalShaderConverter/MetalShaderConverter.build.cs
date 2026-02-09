// Copyright (C) 2022 Apple Inc. All Rights Reserved.
using UnrealBuildTool;
using System.IO;

public class MetalShaderConverter : ModuleRules
{
	public MetalShaderConverter(ReadOnlyTargetRules Target) : base(Target)
	{
		bRequiresPlatformSDK = true;
		
		string SourcePath = Path.Combine(Target.UEThirdPartySourceDirectory,"Apple", "MetalShaderConverter");
		string IncludePath = Path.Combine(SourcePath, "include");
		string BinariesPath = Path.Combine(Target.UEThirdPartyBinariesDirectory, "Apple", "MetalShaderConverter");

		Type = ModuleType.External;
		PCHUsage = PCHUsageMode.NoPCHs;
			
		PublicDependencyModuleNames.Add("Core");
			
		if (Target.Platform == UnrealTargetPlatform.Mac ||
			Target.Platform == UnrealTargetPlatform.IOS ||
			Target.Platform == UnrealTargetPlatform.TVOS ||
			Target.Platform == UnrealTargetPlatform.VisionOS)
		{
			Type = ModuleType.CPlusPlus;

			PublicIncludePaths.Add(Path.Combine(IncludePath, "metal_irconverter"));
			PublicIncludePaths.Add(Path.Combine(IncludePath, "metal_irconverter_runtime"));
			
			PublicDependencyModuleNames.Add("MetalCPP");
						
			PublicWeakFrameworks.Add("Metal");
		}
			
		if (Target.Platform == UnrealTargetPlatform.Mac)
		{
			PublicIncludePaths.Add(Path.Combine(IncludePath, "metal_irconverter_ext"));
			PublicIncludePaths.Add(Path.Combine(IncludePath, "mac"));		
			
			PublicFrameworks.Add("QuartzCore");
		
			string DylibPath = Path.Combine(BinariesPath, "Mac", "libmetalirconverter.dylib");
			PublicAdditionalLibraries.Add(DylibPath);
			RuntimeDependencies.Add(DylibPath);
		}
		else if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			PublicIncludePaths.Add(Path.Combine(IncludePath, "metal_irconverter"));
			PublicIncludePaths.Add(Path.Combine(IncludePath, "metal_irconverter_runtime"));
			PublicIncludePaths.Add(Path.Combine(IncludePath, "metal_irconverter_ext"));
			PublicAdditionalLibraries.Add(Path.Combine(SourcePath, "lib", "metalirconverter.lib"));

			string DynamicLibName = "metalirconverter.dll";
			RuntimeDependencies.Add(Path.Combine("$(TargetOutputDir)", DynamicLibName), Path.Combine(BinariesPath, "Windows", DynamicLibName));
		}
	}
}
