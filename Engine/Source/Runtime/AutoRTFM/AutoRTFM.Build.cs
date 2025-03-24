// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class AutoRTFM : ModuleRules
	{
		public AutoRTFM(ReadOnlyTargetRules Target) : base(Target)
		{
			// Header-only dependency on Core so that we can include HAL/Platform.h
			// to have a definition for DLLEXPORT / DLLIMPORT.
			PrivateIncludePathModuleNames.AddRange(
				new string[]
				{
					"Core"
				}
			);
			PrivateDefinitions.Add("SUPPRESS_PER_MODULE_INLINE_FILE"); // This module does not use core's standard operator new/delete overloads
		}
	}
}
