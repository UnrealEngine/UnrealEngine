// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox
{
	/// <summary>
	/// Result from a Tool Extension install action.
	/// </summary>
	/// <param name="Success">Whether the install completed successfully</param>
	/// <param name="Message">User-facing result message</param>
	public record class ToolExtensionInstallResult(bool Success, string Message)
	{
		/// <summary>Process exit code when a host command reached a terminal result.</summary>
		public int? ExitCode { get; init; }

		/// <summary>The source to sign in to before resuming this operation, if required.</summary>
		public string? AuthenticationDisplayName { get; init; }

		internal ToolboxTelemetryErrorKind ErrorKind { get; init; } = Success ? ToolboxTelemetryErrorKind.None : ToolboxTelemetryErrorKind.ProcessFailed;
	}
}
