// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	/// <summary>Invokes the optional GitHub CLI packaged with an internal Toolbox build.</summary>
	interface IManagedGhCli
	{
		/// <summary>Runs the bundled helper with isolated child process settings.</summary>
		Task<ToolExtensionProcessResult> RunAsync(IReadOnlyList<string> arguments, string workingDirectory, CancellationToken cancellationToken);
	}
}
