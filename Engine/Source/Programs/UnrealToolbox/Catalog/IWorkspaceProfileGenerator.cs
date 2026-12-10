// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox
{
	record class WorkspaceToolProfile
	{
		public required ProjectContextId ContextId { get; init; }
		public required ToolCommand Command { get; init; }
	}

	/// <summary>
	/// Service for generating launch profiles from WorkspaceTool templates and project contexts.
	/// </summary>
	interface IWorkspaceProfileGenerator
	{
		/// <summary>
		/// Generates profiles from a WorkspaceTool template and available project contexts.
		/// </summary>
		/// <param name="template">The WorkspaceTool template. Property placeholders are supported in the name, arguments, and working directory. The executable must be literal.</param>
		/// <param name="contexts">Discovered project contexts.</param>
		/// <returns>List of generated profiles with supported property placeholders expanded.</returns>
		IReadOnlyList<WorkspaceToolProfile> GenerateProfiles(
			ToolCommand template,
			IReadOnlyList<ProjectContext> contexts);
	}
}
