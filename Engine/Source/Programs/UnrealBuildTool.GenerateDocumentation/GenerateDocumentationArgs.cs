// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;

namespace UnrealBuildTool.GenerateDocumentation;

internal class GenerateDocumentationArgs
{
	/// <summary>
	/// Type of documentation to generate.
	/// </summary>
	[CommandLine(Required = true)]
	public DocumentationType Type { get; set; } = DocumentationType.BuildConfiguration;

	/// <summary>
	/// The HTML file to write to.
	/// </summary>
	[CommandLine(Required = true)]
	public FileReference OutputFile { get; set; } = null!;
}