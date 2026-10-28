// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	/// <summary>Observed application process presence, independent of installation and readiness.</summary>
	public enum ToolRuntimeStatus
	{
		/// <summary>Process identity or access is insufficient to establish the running state.</summary>
		Unknown,
		/// <summary>No process matched the configured application executable.</summary>
		NotRunning,
		/// <summary>A process matched the configured application executable.</summary>
		Running,
	}
}
