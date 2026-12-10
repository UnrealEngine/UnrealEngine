// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox
{
	/// <summary>
	/// Severity for Toolbox tool manifest validation.
	/// </summary>
	public enum ToolManifestValidationSeverity
	{
		/// <summary>
		/// A manifest issue that should be fixed but does not make the manifest invalid.
		/// </summary>
		Warning,

		/// <summary>
		/// A manifest issue that prevents Toolbox from safely acting on the declaration.
		/// </summary>
		Error,
	}

	/// <summary>
	/// Validation issue for a Toolbox tool manifest.
	/// </summary>
	public record class ToolManifestValidationIssue(ToolManifestValidationSeverity Severity, string Path, string Message);

	/// <summary>
	/// Validation result for a Toolbox tool manifest.
	/// </summary>
	public class ToolManifestValidationResult
	{
		/// <summary>
		/// Validation issues.
		/// </summary>
		public List<ToolManifestValidationIssue> Issues { get; } = new List<ToolManifestValidationIssue>();

		/// <summary>
		/// Whether the manifest is valid.
		/// </summary>
		public bool IsValid => !Issues.Any(x => x.Severity == ToolManifestValidationSeverity.Error);

		/// <summary>
		/// Adds a warning.
		/// </summary>
		public void AddWarning(string path, string message)
			=> Issues.Add(new ToolManifestValidationIssue(ToolManifestValidationSeverity.Warning, path, message));

		/// <summary>
		/// Adds an error.
		/// </summary>
		public void AddError(string path, string message)
			=> Issues.Add(new ToolManifestValidationIssue(ToolManifestValidationSeverity.Error, path, message));
	}
}
