// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class OodleNetworkHandlerComponent_Wasm : OodleNetworkHandlerComponent
{
	protected override string LibRootDirectory { get { return GetModuleDirectoryForSubClass(GetType()).FullName; } }
	protected override string ReleaseLibraryName { get { return "liboo2netwasm64.a"; } }
	protected override string DebugLibraryName { get { return "liboo2netwasm64_dbg.a"; } }

	public OodleNetworkHandlerComponent_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
	}
}
