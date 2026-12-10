// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// The component that runs one <see cref="Journey"/>: executes its legs to a terminal <see cref="Journey.State"/>. One
/// instance per run, attached to the journey it runs through <see cref="Journey.AttachExecution"/>. A domain contract
/// like <see cref="ILeg"/> — the implementation lives in <c>Execution/</c> and carries the file IO and logging the
/// domain holds none of.
/// <para>
/// Output is not this contract's concern: a run publishes its lines into the journey's own
/// <see cref="Journey.Output"/>, which every reader of that journey subscribes to whether it is running or not.
/// </para>
/// </summary>
interface IJourneyExecution
{
	JourneyResult? Result => null;

	/// <summary>
	/// Runs the journey to a terminal state. Completion is this task returning; <paramref name="ct"/> cancels the run
	/// alongside <see cref="Cancel"/>.
	/// </summary>
	Task RunAsync(CancellationToken ct);

	/// <summary>
	/// Signals the run to stop, ending the journey <see cref="JourneyState.Cancelled"/> (D-A-10). The signal is the
	/// execution's own, so an orchestrator needs to know only that a journey is running, not how it stops.
	/// </summary>
	void Cancel();
}
