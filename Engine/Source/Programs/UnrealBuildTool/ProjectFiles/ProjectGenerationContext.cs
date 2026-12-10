// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool;

/// <summary>
/// Project generation values that a target and its rules read, fixed when the target rules are created
/// </summary>
/// <param name="GenerateProjectFiles">Whether the target is created to generate project files</param>
/// <param name="ShouldTargetRulesTogglePlugins">Whether the target rules should explicitly enable or disable plugins</param>
internal sealed record ProjectGenerationContext(bool GenerateProjectFiles, bool ShouldTargetRulesTogglePlugins)
{
	/// <summary>
	/// Creates a context from the values that <see cref="ProjectFileGenerator.GenerateProjectFiles"/> and <see cref="ProjectFileGenerator.Current"/> give now
	/// </summary>
	/// <returns>The context of a target created now without an explicit context</returns>
	public static ProjectGenerationContext FromStatics()
	{
		ProjectFileGenerator? generator = ProjectFileGenerator.Current;
		bool generateProjectFiles = ProjectFileGenerator.GenerateProjectFiles;
		return new(generateProjectFiles, generator != null ? generator.ShouldTargetRulesTogglePlugins() : !generateProjectFiles);
	}
}
