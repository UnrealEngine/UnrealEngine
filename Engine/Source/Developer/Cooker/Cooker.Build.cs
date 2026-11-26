// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class Cooker : ModuleRules
{
	public Cooker(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange([
			"AssetRegistry",
			"Core",
			"CoreUObject",
			"IoStoreUtilities",
			"NetworkFileSystem",
			"SandboxFile",
		]);

		PublicIncludePathModuleNames.Add("TargetPlatform");

		PrivateDependencyModuleNames.AddRange([
			"Analytics",
			"AnalyticsET",
			"ApplicationCore",
			"CollectionManager",
			"CookMetadata",
			"CookOnTheFly",
			"CookOnTheFlyNetServer",
			"DerivedDataBuildExecutor",
			"DerivedDataCache",
			"DesktopPlatform",
			"DeveloperToolSettings",
			"Json",
			"Localization",
			"Messaging",
			"MessagingCommon",
			"PakFileUtilities",
			"Projects",
			"RenderCore",
			"RHI",
			"ShaderCompiling",
			"Sockets",
			"TargetPlatform",
			"TextureFormat",
			"TraceLog",
			"UnrealEdMessages",
			"Zen",
		]);

		// FCookConfigAccessTracker registers a config read callback when the module
		// is loaded, and config reads inside a transaction call it from closed code.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;
	}

	// The tests cook in the process Tests/CookerTestSetup.cpp starts
	public override void PrepareModuleForImplicitTests(TestModuleRules TestModule)
	{
		TestModule.PrivateDependencyModuleNames.AddRange(["MainLoop", "TargetPlatform", "WindowsTargetPlatform"]);
	}
}
