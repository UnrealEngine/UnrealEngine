// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	public class CadenceInput : ModuleRules
	{
		public CadenceInput(ReadOnlyTargetRules Target) : base(Target)
		{
			// Uncomment this line to make for easier debugging
	        //OptimizeCode = CodeOptimization.Never;
			
			CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"EnhancedInput",
					"InputCore"
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"NetCore"
				}
			);

			SetupIrisSupport(Target);
		}
	}
}
