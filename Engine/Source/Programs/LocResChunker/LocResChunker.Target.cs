// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;
using System.Collections.Generic;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public class LocResChunkerTarget : TargetRules
{
	public LocResChunkerTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Program;
		LinkType = TargetLinkType.Monolithic;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		LaunchModuleName = "LocResChunker";

		bBuildDeveloperTools			= false;
		// FLocalizationChunkDataGenerator derives the set of potential content roots from IPluginManager, and
		// FPluginManager::ReadAllPlugins is compiled out unless WITH_ENGINE (off here) or WITH_PLUGIN_SUPPORT is set.
		bCompileWithPluginSupport		= true;
		// IoStoreUtilities (FChunkAssignment) references editor-only-data types (e.g. FShaderMapAssetAssociations
		// in IoStoreShaderLibraryProcessor) unconditionally, so this tool only compiles with editor-only data on.
		bBuildWithEditorOnlyData		= true;
		bCompileAgainstEngine			= false;
		bCompileAgainstCoreUObject		= true;
		bCompileAgainstApplicationCore	= true;
		// Kept: FTextLocalizationResourceGenerator::GenerateLocRes resolves the parent-culture chain via ICU.
		bCompileICU						= true;
		bUsesSlate						= false;
		bIsBuildingConsoleApplication	= true;
		bWithServerCode					= false;
		bWithLiveCoding					= false;

		WindowsPlatform.bUseBundledDbgHelp = false;
		WindowsPlatform.bPixProfilingEnabled = false;
		WindowsPlatform.bMergeIdenticalCOMDATs = true;
		WindowsPlatform.bStripUnreferencedSymbols = true;
	}
}
