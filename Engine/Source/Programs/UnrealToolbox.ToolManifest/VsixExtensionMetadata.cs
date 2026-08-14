// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	/// <summary>
	/// Metadata imported from a VS Code extension VSIX.
	/// </summary>
	public record class VsixExtensionMetadata(string Publisher, string Name, string Version, string DisplayName, string? Description, string? Icon)
	{
		/// <summary>
		/// VS Code extension id in publisher.name form.
		/// </summary>
		public string ExtensionId => $"{Publisher}.{Name}";
	}
}
