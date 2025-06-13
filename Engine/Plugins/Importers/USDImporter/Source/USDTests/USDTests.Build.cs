// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;

namespace UnrealBuildTool.Rules
{
	public class USDTests : ModuleRules
	{
		public USDTests(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"UnrealUSDWrapper",
					"USDClasses",
					"USDSchemas",
					"USDStage",
					"USDUtilities",
				}
			);

			if (Target.bBuildEditor)
			{
				PrivateDependencyModuleNames.AddRange(
					new string[]
					{
						"BlueprintGraph",
						"UnrealEd",
					}
				);
			}

			bool bUseUsdMemoryOverloadsIfSupported = true;
			bool bEnableUsdMemoryOverloads = bUseUsdMemoryOverloadsIfSupported && Target.Platform == UnrealTargetPlatform.Win64 && Target.Architecture == UnrealArch.X64;
			if (!bEnableUsdMemoryOverloads)
			{
				PrivateDefinitions.Add("SUPPRESS_PER_MODULE_INLINE_FILE"); // This module does not use core's standard operator new/delete overloads
			}
		}
	}
}
