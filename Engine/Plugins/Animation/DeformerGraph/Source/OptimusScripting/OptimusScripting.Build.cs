// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class OptimusScripting : ModuleRules
	{
		public OptimusScripting(ReadOnlyTargetRules Target) : base(Target)
		{
			IWYUSupport = IWYUSupport.Full;

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"AsyncFunctionResult",
					"Core",
					"CoreUObject",
					"EditorSubsystem",
					"ToolsetCore",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"AssetRegistry",
					"AssetTools",
					"ComputeFramework",
					"Engine",
					"OptimusCore",
					"UnrealEd",
				}
			);
		}
	}
}
