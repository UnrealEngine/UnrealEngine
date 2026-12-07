// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;

namespace UnrealBuildTool.Rules
{
	// DNA3Tools' library compiled from source at the revision Source/vendor-libraries.sh pins.
	// Editor-only: conversion happens at import, never at runtime. RDF and RAF, which its converters and
	// comparisons read, are the DNACalib2 and GeneSplicer plugins', compiled into their library modules.
	public class DNA3ToolsLib : ModuleRules
	{
		public DNA3ToolsLib(ReadOnlyTargetRules Target) : base(Target)
		{
			Type = ModuleType.CPlusPlus;
			IWYUSupport = IWYUSupport.None;
			PCHUsage = PCHUsageMode.NoPCHs;
			bUseUnity = false;
			bDisableStaticAnalysis = true;

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"RigLogicLib",
					"DNA3Lib",
					"DNACalib2Lib",
					"GeneSplicerLib"
				}
			);

			// The format-order extension is authored against DNA3's extension tier, which reaches N2IO's internals.
			string DNA3LibPath = Path.GetFullPath(Path.Combine(ModuleDirectory, "../DNA3Lib"));
			CppCompileWarningSettings.ModuleIncludePrivateWarningLevel = WarningLevel.Off;
			PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private", "src"));
			PrivateIncludePaths.Add(Path.Combine(DNA3LibPath, "Private", "extension"));
			PrivateIncludePaths.Add(Path.Combine(DNA3LibPath, "Private", "n2io_internal"));
			PrivateDefinitions.Add("DNA3_EXTENSION_AUTHOR=1");

			if (Target.LinkType != TargetLinkType.Monolithic)
			{
				PrivateDefinitions.Add("DNA3TOOLS_BUILD_SHARED");
				PublicDefinitions.Add("DNA3TOOLS_SHARED");
			}
		}
	}
}
