// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using EpicGames.Core;

namespace UnrealBuildTool.Rules
{
	public class DNACalib2LibTest : ModuleRules
	{
		public DNACalib2LibTest(ReadOnlyTargetRules Target) : base(Target)
		{
			bUseUnity = false; // A windows include is preprocessing some method names causing compile failures.

			if (Target.Platform == UnrealTargetPlatform.Win64)
			{
				PublicDefinitions.Add("GTEST_OS_WINDOWS=1");
			}

			string DNACalib2LibPath = Path.GetFullPath(Path.Combine(ModuleDirectory, "../DNACalib2Lib"));

			if (Target.LinkType == TargetLinkType.Monolithic || Target.bMergeModules)
			{
				PublicDependencyModuleNames.Add("DNACalib2Lib");
				// Only tests (this module) should have access to Lib module's Private directory, so that's why Private was not made Internal.
				CppCompileWarningSettings.ModuleIncludePrivateWarningLevel = WarningLevel.Off;
				PrivateIncludePaths.Add(Path.Combine(DNACalib2LibPath, "Private"));
			}
			else
			{
				PrivateDefinitions.Add("DNACALIB2_MODULE_DISCARD");
				ConditionalAddModuleDirectory(new DirectoryReference(DNACalib2LibPath));
			}

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"GoogleTest",
					"RigLogicLib"
				}
			);
		}
	}
}
