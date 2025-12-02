// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;

namespace UnrealBuildTool;

/// <summary>
/// The result of the execution of an action.
/// </summary>
/// <param name="ExitCode">The exit code the action returned after executing.</param>
/// <param name="Success">Whether the action succeeded - actions may still fail even if the exit code was 0.</param>
/// <param name="Output"></param>
/// <param name="Metrics"></param>
internal record class ActionResult(int ExitCode, bool Success, IReadOnlyList<string> Output, ActionMetrics Metrics)
{
	public static ActionResult From(ExecuteResults executeResults)
	{
		ActionMetrics metrics = new(executeResults.ExecutionTime, executeResults.ProcessorTime, (ulong)executeResults.PeakMemoryUsed);
		return new(executeResults.ExitCode, executeResults.ExitCode == 0, executeResults.LogLines, metrics);
	}
}
