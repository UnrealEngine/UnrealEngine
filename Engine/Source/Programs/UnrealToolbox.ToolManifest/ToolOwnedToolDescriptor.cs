// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox
{
	/// <summary>
	/// Versioned integration metadata for an application maintained by its owner.
	/// </summary>
	public sealed class ToolOwnedToolDescriptor : ToolConfig
	{
		/// <summary>Supported descriptor contract version.</summary>
		public const int CurrentContractVersion = 2;

		/// <summary>Descriptor contract version. This is not an application version.</summary>
		public int ContractVersion { get; set; }

		/// <summary>Stable catalog ToolId.</summary>
		public string Id { get; set; } = String.Empty;

		/// <summary>Opaque integration revision. This is not an installed application version.</summary>
		public string Revision { get; set; } = String.Empty;

		/// <summary>Catalog display name.</summary>
		public string Name { get; set; } = String.Empty;

		/// <summary>Catalog description.</summary>
		public string Description { get; set; } = String.Empty;

		/// <summary>Application platform. Version 1 supports Windows. Version 2 supports Windows and macOS.</summary>
		public string Platform { get; set; } = String.Empty;
	}

	/// <summary>
	/// Non-executing installation identity and explicit application-owner destinations.
	/// </summary>
	public sealed class ToolExternalInstallationConfig
	{
		internal const string ExecutablePathPattern = @"^(?:[A-Za-z]:[\\/]|\\\\[^\\/:<>""|?*\x00-\x1f]+[\\/][^\\/:<>""|?*\x00-\x1f]+[\\/]|%[^%\x00-\x1f]+%[\\/])[^<>""|?*:\x00-\x1f]*\.[eE][xX][eE](?![\s\S])";

		/// <summary>Application owner name used in handoff and management labels.</summary>
		public string OwnerName { get; set; } = String.Empty;

		/// <summary>Where the owner distributes the application, such as a store or artifact service. Shown as the catalog source label.</summary>
		public string? SourceName { get; set; }

		/// <summary>Fully qualified Windows executable path. Environment references are supported.</summary>
		public string ExecutablePath { get; set; } = String.Empty;

		/// <summary>Version 2 fixed adapter identity. Reviewed application code owns package observation and installation arguments.</summary>
		public string? AdapterId { get; set; }

		/// <summary>HTTPS setup handoff used when no installCommand is declared.</summary>
		public string? SetupUrl { get; set; }

		/// <summary>HTTPS owner guidance for maintenance, recovery, and removal.</summary>
		public string? ManagementUrl { get; set; }
	}
}
