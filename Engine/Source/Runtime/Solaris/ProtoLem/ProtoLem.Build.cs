// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class ProtoLem : ModuleRules
{
	public ProtoLem( ReadOnlyTargetRules Target ) : base(Target)
	{
		IWYUSupport = IWYUSupport.None;

		BinariesSubFolder = "NotForLicensees";

		PrivateIncludePaths.AddRange(
			new string[] {
				System.IO.Path.Combine(GetModuleDirectory("VplTextBuffer"), "Private"),
			}
		);

		PrivateIncludePathModuleNames.AddRange(new string[]{
			"DesktopPlatform",
			"MainFrame",
			"Messaging",
		});

		PublicDependencyModuleNames.AddRange(new string[]{
			"SlateCore",
			"VerseCompiler",
			"uLangCore",
			"uLangIdeSupport",
			"VerseAssist",
			"VplTextBuffer",
		});

		PrivateDependencyModuleNames.AddRange(new string[]{
			"AppFramework",
			"ApplicationCore",
			"Core",
			"InputCore",
			"Slate",
			"uLangLSP",
			"uLangUE",
			"SolarisBridge",
		});

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"DirectoryWatcher",
					"SourceControl",
					"Engine"  // For `ULevel::GetExternalActorsPath`
				}
			);

			// TODO: SVerseTemplateDescriptor needs JSON, we can to sever this dependancy by using our own new file dialog. 
			PrivateDependencyModuleNames.Add("Json");
		}
		else
		{
			PrivateIncludePathModuleNames.AddRange(new string[]{
				"WorkspaceMenuStructure",
			});
		}

		if (Target.Type != TargetType.Program || Target.bCompileAgainstCoreUObject)
		{
			PrivateDependencyModuleNames.Add("CoreUObject");
		}

		AutoRTFM.DefaultMode = AutoRTFMMode.Uninstrumented;
	}
}
