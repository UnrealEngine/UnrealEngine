// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using System.Collections;
using System.Diagnostics;
using System.Runtime.ExceptionServices;
using EpicGames.Core;

namespace UnrealToolbox;

/// <summary>
/// Launches an executable via <see cref="EpicGames.Core.ManagedProcess"/>: stream-capable and contained in
/// a job object, so disposing the handle kills the whole process tree. For host-spawned tools whose lifetime
/// the host owns and must be able to tear down (e.g. a long-running deploy tool). For captured output
/// without containment — output and exit code but no teardown of the child — see <see cref="CapturedLaunch"/>.
/// Child output is always drained. Attaching an <see cref="Output"/> block opts into delivery.
/// Disposing the returned <see cref="IAwaitableProcessHandle"/> tears the tree down; that teardown is offloaded off
/// the caller's thread so the synchronous <c>ManagedProcess</c> terminate-and-wait never blocks a UI continuation.
/// </summary>
public sealed class ContainedLaunch : IAwaitableLaunchBlock
{
	const int FileNotFoundErrorCode = 2;
	const int WindowsPathNotFoundErrorCode = 3;

	/// <summary>The executable path or name.</summary>
	public string Executable { get; }

	/// <summary>Arguments passed to the executable.</summary>
	public IReadOnlyList<string> Arguments { get; }

	/// <summary>The optional working directory.</summary>
	public DirectoryReference? WorkingDirectory { get; }

	/// <summary>Optional output handling — a <see cref="MergedOutputBlock"/> or <see cref="SplitOutputBlock"/>.</summary>
	public OutputBlock? Output { get; init; }

	/// <summary>Closes standard input immediately so an unattended child receives EOF.</summary>
	public bool CloseStandardInput { get; init; }

	/// <summary>Overrides or removes environment variables in this child only.</summary>
	public IReadOnlyDictionary<string, string?>? EnvironmentOverrides { get; init; }

	/// <summary>Creates a contained, awaitable launch.</summary>
	/// <param name="executable">The executable path or name.</param>
	/// <param name="arguments">Arguments passed to the executable.</param>
	/// <param name="workingDirectory">The optional working directory.</param>
	public ContainedLaunch(string executable, IReadOnlyList<string> arguments, DirectoryReference? workingDirectory = null)
	{
		Executable = executable;
		Arguments = arguments;
		WorkingDirectory = workingDirectory;
	}

	/// <inheritdoc/>
	IAwaitableProcessHandle IAwaitableLaunchBlock.Launch()
	{
		ManagedProcessGroup group = new ManagedProcessGroup(killOnJobClose: true);

		ManagedProcess? process = null;
		try
		{
			string commandLine = CommandLineArguments.Join(Arguments);
			// No stderr target → ManagedProcess merges stderr into StdOutText; a stderr target → separate pipes.
			ManagedProcessFlags flags = Output?.StdErr == null ? ManagedProcessFlags.MergeOutputPipes : ManagedProcessFlags.None;
			Dictionary<string, string>? environment = null;
			if (EnvironmentOverrides != null)
			{
				environment = new Dictionary<string, string>(OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal);
				foreach (DictionaryEntry entry in Environment.GetEnvironmentVariables())
				{
					environment[(string)entry.Key] = (string)entry.Value!;
				}
				foreach ((string name, string? value) in EnvironmentOverrides)
				{
					if (value == null)
					{
						environment.Remove(name);
					}
					else
					{
						environment[name] = value;
					}
				}
			}
			process = new ManagedProcess(group, Executable, commandLine, WorkingDirectory?.FullName, environment, ProcessPriorityClass.Normal, flags: flags);
			if (CloseStandardInput)
			{
				process.StdIn.Close();
			}
		}
		catch (Exception ex)
		{
			try
			{
				process?.Dispose();
			}
			catch (Exception cleanupFailure)
			{
				ex = new AggregateException(ex, cleanupFailure);
			}
			finally
			{
				group.Dispose();
			}
			throw ex is Win32Exception win32
				&& (win32.NativeErrorCode == FileNotFoundErrorCode
					|| (OperatingSystem.IsWindows() && win32.NativeErrorCode == WindowsPathNotFoundErrorCode))
				? new ProcessNotFoundException(Executable, ex)
				: new ProcessStartException($"Failed to start process '{Executable}'.", ex);
		}

		CancellationTokenSource cts = new CancellationTokenSource();
		Task pump = Task.Run(() => PumpAsync(process, Output, cts.Token));
		return new ContainedProcessHandle(group, process, pump, cts);
	}

	// Drains the process's output until EOF or cancellation, optionally delivering each line to an attached block.
	static Task PumpAsync(ManagedProcess process, OutputBlock? output, CancellationToken ct)
	{
		if (output == null)
		{
			return PumpReaderAsync(process.StdOutText, static _ => { }, ct);
		}

		Task stdOut = PumpReaderAsync(process.StdOutText, line => output.Deliver(line, OutputSource.StdOut), ct);
		// Under MergeOutputPipes, StdErrText is the same reader as StdOutText — a second reader would steal its lines.
		return output.StdErr == null
			? stdOut
			: Task.WhenAll(stdOut, PumpReaderAsync(process.StdErrText, line => output.Deliver(line, OutputSource.StdErr), ct));
	}

	static async Task PumpReaderAsync(StreamReader reader, Action<string> target, CancellationToken ct)
	{
		ExceptionDispatchInfo? targetFailure = null;
		for (string? line; (line = await reader.ReadLineAsync(ct).ConfigureAwait(false)) != null;)
		{
			if (targetFailure == null)
			{
				try
				{
					target(line);
				}
				catch (Exception ex)
				{
					targetFailure = ExceptionDispatchInfo.Capture(ex);
				}
			}
		}
		targetFailure?.Throw();
	}
}
