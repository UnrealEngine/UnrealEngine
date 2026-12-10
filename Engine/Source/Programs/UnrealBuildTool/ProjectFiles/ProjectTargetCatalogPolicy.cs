// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool;

/// <summary>
/// The choices of a project generator for the catalog of targets that its projects are built from
/// </summary>
internal sealed record ProjectTargetCatalogPolicy
{
	/// <summary>
	/// The intermediate environment of the catalog rules and of the rules delegates of each target
	/// </summary>
	public UnrealIntermediateEnvironment IntermediateEnvironment { get; init; }

	/// <summary>
	/// Whether the rules get the arguments of <see cref="ProjectFileGenerator.GetTargetArguments"/>, or null arguments
	/// </summary>
	public bool PassTargetArguments { get; init; }

	/// <summary>
	/// Whether a target that sets <see cref="TargetRules.bGenerateProgramProject"/> gets a program project
	/// </summary>
	public bool HonorGenerateProgramProject { get; init; }

	/// <summary>
	/// Whether the DefaultEditorTarget of a game's config picks the editor target of the game's main project, instead of the first editor target in order
	/// </summary>
	public bool UseDefaultEditorTarget { get; init; }

	/// <summary>
	/// Whether a modular target leaves out the platforms that require monolithic builds
	/// </summary>
	public bool ExcludeMonolithicPlatformsOfModularTargets { get; init; }

	/// <summary>
	/// Whether a program that matches the -project= program project takes its rules from that project when it is under no game folder
	/// </summary>
	public bool UseOnlyGameProjectForMatchingPrograms { get; init; }

	/// <summary>
	/// The catalog of the shared project generation steps
	/// </summary>
	public static ProjectTargetCatalogPolicy Default { get; } = new()
	{
		IntermediateEnvironment = UnrealIntermediateEnvironment.GenerateProjectFiles,
		PassTargetArguments = true,
		HonorGenerateProgramProject = true,
		UseDefaultEditorTarget = true,
		ExcludeMonolithicPlatformsOfModularTargets = true,
		UseOnlyGameProjectForMatchingPrograms = false,
	};

	/// <summary>
	/// The catalog of Rider
	/// </summary>
	public static ProjectTargetCatalogPolicy Rider { get; } = new()
	{
		IntermediateEnvironment = UnrealIntermediateEnvironment.Default,
		PassTargetArguments = false,
		HonorGenerateProgramProject = false,
		UseDefaultEditorTarget = false,
		ExcludeMonolithicPlatformsOfModularTargets = false,
		UseOnlyGameProjectForMatchingPrograms = true,
	};
}
