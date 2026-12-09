// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class UEOgg_Wasm : UEOgg
{
	public UEOgg_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicAdditionalLibraries.Add(Path.Combine(OggLibPath, "libogg.a"));
	}
}
