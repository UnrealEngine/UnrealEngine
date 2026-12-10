// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox;

/// <summary>
/// Base for output-handling blocks attached to <see cref="CapturedLaunch.Output"/> or <see cref="ContainedLaunch.Output"/>.
/// The concrete block chooses the stream model: <see cref="MergedOutputBlock"/> = stdout+stderr combined into
/// one stream in arrival order (untagged); <see cref="SplitOutputBlock"/> = tagged stdout/stderr
/// (<see cref="OutputLine"/>), arrival-interleaved. The two models are mutually exclusive — a single combined
/// stream and the per-line source tag cannot both be delivered.
/// </summary>
public abstract class OutputBlock
{
	/// <summary>Receives stdout lines, and stderr lines when <see cref="StdErr"/> is null.</summary>
	public abstract Action<OutputLine> StdOut { get; }

	/// <summary>Receives stderr lines. Null when the block merges stderr into <see cref="StdOut"/>.</summary>
	public abstract Action<OutputLine>? StdErr { get; }

	/// <summary>Hands a line to the target for its source stream, merging into stdout when there is no stderr target.</summary>
	internal void Deliver(string line, OutputSource source)
		=> (source == OutputSource.StdErr ? StdErr ?? StdOut : StdOut)(new OutputLine(line, source));
}

/// <summary>
/// Pushes each output line — stdout and stderr combined, in arrival order, untagged — to the target as it
/// arrives. No buffering, multicast, or replay. The target may be invoked concurrently from the runner's stdout
/// and stderr read threads and must be thread-safe and non-blocking. Used by a producer feeding a downstream sink.
/// </summary>
public sealed class MergedOutputBlock : OutputBlock
{
	/// <inheritdoc/>
	public override Action<OutputLine> StdOut { get; }

	/// <inheritdoc/>
	public override Action<OutputLine>? StdErr => null;

	/// <summary>Creates an output block that merges both streams into one target.</summary>
	/// <param name="target">The target invoked for each output line.</param>
	public MergedOutputBlock(Action<string> target)
	{
		ArgumentNullException.ThrowIfNull(target);
		StdOut = line => target(line.Text);
	}
}

/// <summary>
/// Pushes each output line tagged with its source stream (<see cref="OutputLine"/>) to the target for that
/// stream as it arrives — stdout and stderr interleaved in arrival order. No buffering, multicast, or replay.
/// The targets are invoked on the runner's read threads and must be non-blocking.
/// </summary>
public sealed class SplitOutputBlock : OutputBlock
{
	/// <inheritdoc/>
	public override Action<OutputLine> StdOut { get; }

	/// <inheritdoc/>
	public override Action<OutputLine>? StdErr { get; }

	/// <summary>Creates an output block with separate targets for stdout and stderr.</summary>
	/// <param name="stdOut">The target invoked for each stdout line.</param>
	/// <param name="stdErr">The target invoked for each stderr line.</param>
	public SplitOutputBlock(Action<OutputLine> stdOut, Action<OutputLine> stdErr)
	{
		ArgumentNullException.ThrowIfNull(stdOut);
		ArgumentNullException.ThrowIfNull(stdErr);
		StdOut = stdOut;
		StdErr = stdErr;
	}
}

// A push pipe is the only output block today. A buffered/multicast capture block (retained lines, replay
// for a late-attaching subscriber) belongs alongside these for consumers that want that instead of a push
// target; deferred until a real consumer exists — no current caller needs multicast or replay.
