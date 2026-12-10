// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;

namespace UnrealBuildTool.Rules
{
	// N2IO, DNA3 and DNA3Algo compiled from source at the revisions DNA3VendoredRevisions.h records.
	public class DNA3Lib : ModuleRules
	{
		public DNA3Lib(ReadOnlyTargetRules Target) : base(Target)
		{
			Type = ModuleType.CPlusPlus;
			IWYUSupport = IWYUSupport.None;
			PCHUsage = PCHUsageMode.NoPCHs;
			// The schema instantiation TUs are the largest in the stack on their own; a unity merge multiplies peak compiler memory.
			bUseUnity = false;
			bDisableStaticAnalysis = true;

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"RigLogicLib"
				}
			);

			// The sources' own tier, then the extension root, which holds DNA3's extension-author tier and N2IO's internal headers: the library TUs' own,
			// and DNA3ToolsLib's.
			PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private", "src"));
			PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private", "extension"));
			PrivateDefinitions.Add("DNA3_EXTENSION_AUTHOR=1");

			if (Target.LinkType != TargetLinkType.Monolithic)
			{
				// TDM's polynomial knobs, the forms the standalone RigLogic 5 evaluates with, reach every module
				// of the plugin from here. A knob selects one inline body per program, so a monolithic target,
				// where the plugin shares that program with modules that define neither, defines neither as well.
				PublicDefinitions.Add("TDM_ENABLE_FAST_ASIN");
				PublicDefinitions.Add("TDM_ENABLE_FAST_ATAN2");

				PrivateDefinitions.Add("N2IO_BUILD_SHARED");
				PrivateDefinitions.Add("DNA3_BUILD_SHARED");
				PublicDefinitions.Add("DNA3_SHARED");
				PrivateDefinitions.Add("DNA3ALGO_BUILD_SHARED");
				PublicDefinitions.Add("DNA3ALGO_SHARED");
			}
		}
	}
}
