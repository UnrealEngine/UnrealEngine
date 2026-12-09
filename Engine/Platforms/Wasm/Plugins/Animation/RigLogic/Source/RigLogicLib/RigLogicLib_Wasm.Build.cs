// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class RigLogicLib_Wasm : RigLogicLib
	{
		public RigLogicLib_Wasm(ReadOnlyTargetRules Target) : base(Target)
		{
			// trimd probes CPU features on x86 and ARM only; Wasm takes its scalar path
			PrivateDefinitions.Add("RL_DISABLE_RUNTIME_FEATURE_DETECTION");
		}
	}
}
