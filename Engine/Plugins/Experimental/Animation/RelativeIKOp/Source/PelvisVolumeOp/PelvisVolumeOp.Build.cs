// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO; // for Path

namespace UnrealBuildTool.Rules
{
	public class PelvisVolumeOp : ModuleRules
	{
		public PelvisVolumeOp(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
			CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

			PublicIncludePaths.AddRange(
				new string[] {
				}
				);


			PrivateIncludePaths.AddRange(
				new string[] {
				}
				);


			PublicDependencyModuleNames.AddRange(
				new string[]
				{
				}
				);


			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
				"Core",
				"CoreUObject",
				"Engine",
				"AnimationCore",
				"IKRig"
				}
				);


			DynamicallyLoadedModuleNames.AddRange(
				new string[]
				{
				}
				);
		}
	}

}