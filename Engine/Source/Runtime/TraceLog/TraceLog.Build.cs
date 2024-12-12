// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System;
using System.IO;

public class TraceLog : ModuleRules
{
	public TraceLog(ReadOnlyTargetRules Target) : base(Target)
	{
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

		bRequiresImplementModule = false;

		if (Target.bBuildEditor && Target.bUseAutoRTFMCompiler)
		{
			// Surgical hack to temporarily allow Tracelog to build with AutoRTFM
			// while the AutoRTFM team is working on a proper solution
			PublicDependencyModuleNames.Add("Core");
			CircularlyReferencedDependentModules.Add("Core");
		}
		else
		{
			PublicIncludePathModuleNames.Add("Core");
		}

		PrivateDefinitions.Add("SUPPRESS_PER_MODULE_INLINE_FILE"); // This module does not use core's standard operator new/delete overloads
	}
}
