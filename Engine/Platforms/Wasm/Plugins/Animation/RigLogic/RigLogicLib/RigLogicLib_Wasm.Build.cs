// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class RigLogicLib_Wasm : RigLogicLib
	{
		public RigLogicLib_Wasm(ReadOnlyTargetRules Target) : base(Target)
		{
			//PrivateDefinitions.Add("RL_BUILD_WITH_NEON");
			//PrivateDefinitions.Add("RL_BUILD_WITH_HALF_FLOATS");
			//PrivateDefinitions.Add("RL_DISABLE_RUNTIME_FEATURE_DETECTION");
		}
	}
}
