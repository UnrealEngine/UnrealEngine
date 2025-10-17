// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using System.Linq;

namespace UnrealBuildTool.Rules
{
	public class USDExporter : ModuleRules
	{
		public USDExporter(ReadOnlyTargetRules Target) : base(Target)
        {
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"UnrealUSDWrapper",
					"Foliage"
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Analytics",
					"AnalyticsBlueprintLibrary",
					"CinematicCamera",
					"Constraints",
					"ControlRig", // For detecting rigged skeletal animations when exporting level sequences to USD
					"EditorStyle",
					"GeometryCache",
					"InputCore",
					"JsonUtilities",
					"Landscape",
					"LevelSequence",
					"LevelSequenceEditor", // For LevelSequenceEditorSpawnRegister, which we need to use when exporting level sequences with spawnables
					"MaterialBaking", // So that we can use some of the export option properties
					"MaterialUtilities",
					"MeshDescription",
					"MeshUtilities",
					"MessageLog",
					"MovieScene",
					"MovieSceneTracks",
					"PropertyEditor",
					"PythonScriptPlugin",
					"RawMesh",
					"RenderCore",
					"RHI",
					"Sequencer",
					"Slate",
					"SlateCore",
					"StaticMeshDescription",
					"UniversalObjectLocator",
					"UnrealEd",
					"USDClasses",
					"USDStage",
					"USDStageImporter", // For USDOptionsWindow
					"USDUtilities",
				}
			);

			bool bUseUsdMemoryOverloadsIfSupported = false;
			bool bEnableUsdMemoryOverloads = (EnableUsdSdk(Target) && bUseUsdMemoryOverloadsIfSupported) &&
				((Target.Platform == UnrealTargetPlatform.Win64 && Target.Architecture == UnrealArch.X64) //||
				//Target.Platform == UnrealTargetPlatform.Mac ||
				//Target.Platform == UnrealTargetPlatform.Linux
				);
			if (!bEnableUsdMemoryOverloads)
			{
				PrivateDefinitions.Add("SUPPRESS_PER_MODULE_INLINE_FILE"); // This module does not use core's standard operator new/delete overloads
			}
		}

		bool EnableUsdSdk(ReadOnlyTargetRules Target)
		{
			bool bEnableUsdSdk = (
				Target.WindowsPlatform.Compiler != WindowsCompiler.Intel &&
				Target.StaticAnalyzer == StaticAnalyzer.None
			);

			// Don't enable USD when running the include tool because it has issues parsing Boost headers
			if (Target.GlobalDefinitions.Contains("UE_INCLUDE_TOOL=1"))
			{
				bEnableUsdSdk = false;
			}

			if (!Target.bCompilePython)
			{
				bEnableUsdSdk = false;
			}

			bool bIsGameOrMonolithic = Target.LinkType == TargetLinkType.Monolithic || Target.Type == TargetType.Client || Target.Type == TargetType.Server || Target.Type == TargetType.Game;
			if (bEnableUsdSdk &&
				bIsGameOrMonolithic &&
				((Target.StaticAllocator != StaticAllocatorType.Ansi) || !Target.GlobalDefinitions.Contains("UE_USE_MALLOC_FILL_BYTES=0"))
			)
			{
				bEnableUsdSdk = false;
			}

			return bEnableUsdSdk;
		}
	}
}
