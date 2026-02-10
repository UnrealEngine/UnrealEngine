// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class GDKRuntime : ModuleRules
{
	public GDKRuntime(ReadOnlyTargetRules Target) : base(Target)
	{
		BinariesSubFolder = "GDK";

		PrivateDependencyModuleNames.Add("Core");
		PrivateDependencyModuleNames.Add("GRDK");
	}
}
