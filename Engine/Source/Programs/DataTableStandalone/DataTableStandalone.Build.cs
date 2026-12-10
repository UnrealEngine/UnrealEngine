// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using UnrealBuildTool;

// How the export of a data table lays out its rows, for programs that read packages without
// Engine.
public class DataTableStandalone : ModuleRules
{
	public DataTableStandalone(ReadOnlyTargetRules Target) : base(Target)
	{
		// For the Internal headers of CoreUObject and JsonObjectGraph.
		bTreatAsEngineModule = true;

		// EdGraphStandalone has FObjectDataLayout, which the layout of a table derives from.
		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"EdGraphStandalone",
				"JsonObjectGraph"
			}
		);

		// How a table stores its rows is Engine's, in a header of its Classes that needs only
		// Core and CoreUObject.
		PrivateIncludePaths.Add(Path.Combine(GetModuleDirectory("Engine"), "Classes"));
	}
}
