// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
