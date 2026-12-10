// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class SolarisReferenceViewerExtension : ModuleRules
{
	public SolarisReferenceViewerExtension(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"AssetRegistry",
				"AssetManagerEditor",
				// AssetManagerEditorModule.h's public include chain leaks three modules that AssetManagerEditor
				// declares only privately, so their include paths aren't propagated and we must list them here:
				//   AssetManagerEditorModule.h -> CollectionManagerTypes.h -> ISourceControlState.h -> (SOURCE_CONTROL_WITH_SLATE) SlateIcon.h
				"CollectionManager",
				"SourceControl",
				"SlateCore",
				"Solaris",      // ISolarisModule::Get().GetRuntime()
				"VerseNative",  // ISolarisRuntime + FVersePathAssetPathMap
				"uLangCore",    // uLang::CUTF8String operations (allocator -> uLang::GSystemParams)
				"uLangUE",      // FULangConversionUtils::ULangStrToFString (scope-path CUTF8String -> FString)
				"VerseCompiler", // uLang::VersePathUtils
			}
		);
	}
}
