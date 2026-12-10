// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using System.IO;
using UnrealBuildTool;
public class SubmitTool : ModuleRules
{
	public SubmitTool(ReadOnlyTargetRules Target) : base(Target)
	{
		NumIncludedBytesPerUnityCPPOverride = 64 * 1024;
		bRequiresPlatformSDK = true;

		PublicIncludePathModuleNames.AddRange(
			new string[] {
				"Launch",
				"TargetPlatform"
			}
		);

		PrivateIncludePaths.Add(Path.Combine(EngineDirectory, "Source/Developer/OutputLog/Private"));

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"SubmitToolCore",
				"AppFramework",
				"Core",
				"MainLoop",
				"CoreUObject",
				"InputCore",
				"ApplicationCore",
				"Projects",
				//"RenderCore", // Stripping both of these for now, this was only used by ShaderValidator but it added 20 mb to the packaged size for a validator that's not in use
				//"ShaderCompilerCommon",
				"Slate",
				"SlateCore",
				"StandaloneRenderer",
				"StudioTelemetry",
				"ToolWidgets",
				"DesktopPlatform", // Open file dialog
				"Settings",
				"OutputLog",
				"HTTP",
				"HTTPServer",
				"Json",
				"JsonUtilities",
				"Analytics",
				"AnalyticsET",
				"PakFile",
				"Virtualization",
			}
		);

		// There is no Perforce-only build. Lore.Build.cs takes the header from the tree SDK, or from LORE_SDK_PATH on platforms it supports.
		string LoreHeader = Path.Combine(EngineDirectory, "Source", "ThirdParty", "Lore", "SDK", "Include", "lore.h");
		if (File.Exists(LoreHeader))
		{
			// The header going away makes UBT run these rules again instead of reusing its cached makefile.
			ExternalDependencies.Add(LoreHeader);
		}
		else if (System.Environment.GetEnvironmentVariable("LORE_SDK_PATH") == null)
		{
			throw new BuildException("SubmitTool needs the Lore SDK, but {0} is missing. Sync Engine/Source/ThirdParty/Lore, or set LORE_SDK_PATH.", LoreHeader);
		}
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"LoreCore",
				"Lore" // lore.h, included by the LoreCore public headers
			}
		);

		// Perforce sessions never load the Lore library; the Lore provider loads it explicitly first.
		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			PublicDelayLoadDLLs.Add("lore.dll");
		}


		if (Target.Configuration != UnrealTargetConfiguration.Shipping)
		{
			PrivateIncludePathModuleNames.AddRange(
				new string[] {
				"SlateReflector",
				}
			);

			DynamicallyLoadedModuleNames.AddRange(
				new string[] {
				"SlateReflector",
				}
			);

			// Test dependencies
			PublicDependencyModuleNames.Add("RPCBase");
		}

		// Include the restricted module if it exists
		string RestrictedModulePath = Path.Combine(EngineDirectory,
			"Restricted", "NotForLicensees", "Source", "Programs", "SubmitToolRestricted", "SubmitToolRestricted.Build.cs");
		if (File.Exists(RestrictedModulePath))
		{
			PrivateDependencyModuleNames.Add("SubmitToolRestricted");
		}

		AddEngineThirdPartyPrivateStaticDependencies(Target, "Perforce");

		if (Target.IsInPlatformGroup(UnrealPlatformGroup.Linux))
		{
			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"UnixCommonStartup"
				}
			);
		}
		
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Common/...*.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Docking/...*.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Icons/Cross_12x.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Icons/cursor_cardinal_cross.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Icons/cursor_grab.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Icons/denied_16x.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Icons/Edit/icon_Edit_Duplicate_16x.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Icons/EditorAppIcon.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Icons/ellipsis_12x.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Icons/Empty_14x.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Icons/eyedropper_16px.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Icons/Help/icon_Help_Documentation_16x.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Icons/Help/icon_Help_support_16x.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Icons/icon_Downloads_16x.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Icons/icon_error_16x.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Icons/icon_help_16x.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Icons/icon_info_16x.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Icons/icon_redo_16px.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Icons/icon_tab_toolbar_16px.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Icons/icon_undo_16px.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Icons/icon_warning_16x.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Icons/PlusSymbol_12x.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Icons/refresh_12x.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Icons/Star_16x.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Icons/toolbar_expand_16x.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Old/HyperlinkDotted.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Old/HyperlinkUnderline.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Old/White.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Old/Menu_Background.png", StagedFileType.UFS); 
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Old/DashedBorder.png", StagedFileType.UFS); 
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Old/ToolTip_Background.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Editor/Slate/Checkerboard.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Slate/Starship/Common/AutomationTools.svg", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Slate/Starship/SourceControl/SCC_CheckedOut.svg", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Slate/Starship/SourceControl/RC_MarkedForAdd.svg", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Slate/Starship/SourceControl/SCC_MarkedForDelete.svg", StagedFileType.UFS);
		RuntimeDependencies.Add("$(EngineDir)/Content/Slate/Starship/SourceControl/SCC_Branched.svg", StagedFileType.UFS);
	}

	public override void PrepareModuleForImplicitTests(TestModuleRules TestModule)
	{
		DirectoryReference Directory = DirectoryReference.FromString(ModuleDirectory);
		// Compiling and linking all of these files, otherwise running into linker errors from virtual methods, static functions etc.
		TestModule.ImplicitAdditionalDirectories.Add(DirectoryReference.Combine(Directory, "Private", "Models"));
		TestModule.ImplicitAdditionalDirectories.Add(DirectoryReference.Combine(Directory, "Private", "Logic"));
		TestModule.ImplicitAdditionalDirectories.Add(DirectoryReference.Combine(Directory, "Private", "Version"));
		TestModule.ImplicitAdditionalDirectories.Add(DirectoryReference.Combine(Directory, "Private", "Logging"));
		TestModule.ImplicitAdditionalDirectories.Add(DirectoryReference.Combine(Directory, "Private", "View"));
		TestModule.ImplicitAdditionalDirectories.Add(DirectoryReference.Combine(Directory, "Private", "Utils"));
		TestModule.ImplicitAdditionalDirectories.Add(DirectoryReference.Combine(Directory, "Private", "Lore")); // ModelInterface selects the Lore services
		TestModule.PrivateDependencyModuleNames.Add("Sockets"); // HttpServerListenerTest holds a port with a raw socket
	}
}
