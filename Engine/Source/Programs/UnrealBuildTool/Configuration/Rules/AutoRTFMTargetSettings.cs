// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;

namespace UnrealBuildTool;

/// <summary>
/// The AutoRTFM settings for one target, reached through TargetRules.AutoRTFM.
/// </summary>
[EpicGames.SourceGenerators.Annotations.ReadOnlyWrapper]
public partial class AutoRTFMTargetSettings
{
	/// <summary>
	/// When true, publishes each module's AutoRTFM.DefaultMode to the compiler through the generated .adm
	/// files and the -autortfm-module-defaults switch.
	///
	/// Temporary. It is only here so that targets can be moved over one at a time, and it goes away once
	/// every AutoRTFM target sets it.
	/// See Engine/Source/Runtime/AutoRTFM/Documentation/ModuleDefaults.md.
	/// </summary>
	[RequiresUniqueBuildEnvironment]
	[CommandLine("-AutoRTFMModuleDefaults", Value = "true")]
	[CommandLine("-NoAutoRTFMModuleDefaults", Value = "false")]
	public bool EnableModuleDefaults { get; set; } = false;
}
