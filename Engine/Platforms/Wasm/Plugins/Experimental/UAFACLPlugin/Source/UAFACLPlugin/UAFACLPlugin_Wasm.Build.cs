// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using UnrealBuildTool;

namespace UnrealBuildTool.Rules
{
	public class UAFACLPlugin_Wasm : UAFACLPlugin
	{
		public UAFACLPlugin_Wasm(ReadOnlyTargetRules Target) : base(Target)
		{
			// this uses some intrinsics that are incompatible with Wasm
//			PublicDefinitions.Add("RTM_NO_INTRINSICS");
//			PublicDefinitions.Add("ENABLE_VECTORIZED_TRANSFORM=0");
			PublicDefinitions.Add("_MM_SET_EXCEPTION_STATE(...)");
			PublicDefinitions.Add("_MM_SET_EXCEPTION_MASK(...)");

		}
	}
}
