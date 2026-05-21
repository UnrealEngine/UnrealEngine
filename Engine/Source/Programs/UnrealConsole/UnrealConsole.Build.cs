// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using EpicGames.Core;
using UnrealBuildBase;

public class UnrealConsole: ModuleRules
{
	public UnrealConsole(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddAll(
			"Core",
			"CoreUObject",
			"Engine",

			"AssetTools",
			"UnrealEd",
			"InterchangeImport",
			"AnimationDataController",  // statically linked: UAnimSequenceBase::PostLoad calls into it
			"PropertyAccessEditor",     // statically linked: AnimBlueprintExtension_PropertyAccess uses it at compile time

			"Sockets",      // -daemon mode TCP listener
			"Networking",   // FTcpSocketBuilder, IPv4 helpers

			"SourceControl",          // opt-in -p4 perforce integration
			"PerforceSourceControl",  // statically linked in monolithic build — required for StartupModule to register the provider

			"RenderCore", //!
			"RHI", //!
			"SlateCore" //!
		);

	}
}
