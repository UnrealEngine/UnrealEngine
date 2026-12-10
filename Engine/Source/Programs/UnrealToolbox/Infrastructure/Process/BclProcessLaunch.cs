// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using System.Diagnostics;
using EpicGames.Core;

namespace UnrealToolbox;

/// <summary>
/// Base for launch blocks built on <see cref="System.Diagnostics.Process"/>. Owns the shared
/// build-start-info → start → wrap-handle algorithm; concrete blocks supply the start info via
/// <see cref="ConfigureStartInfo"/> and construct their own handle type through
/// <see cref="LaunchCore{THandle}"/>. Not used for contained (job-object) execution — see
/// <see cref="ContainedLaunch"/>.
/// </summary>
public abstract class BclProcessLaunch
{
	const int ErrorCancelled = 1223;

	/// <summary>
	/// Starts the process this block describes and wraps it in the handle <paramref name="createHandle"/>
	/// builds, so each block returns its own exact handle type with no downcast.
	/// </summary>
	private protected THandle LaunchCore<THandle>(Func<Process, THandle> createHandle)
	{
		ProcessStartInfo startInfo = CreateStartInfo();
		Process? process = StartProcess(startInfo);

		// A shell-execute start returns no process when the OS routes the request to an existing instance.
		if (process == null)
		{
			throw new ProcessStartException($"Started '{startInfo.FileName}' but the OS reused an existing process instance, so there is no process to hold.");
		}

		try
		{
			return createHandle(process);
		}
		catch
		{
			try
			{
				process.Kill(entireProcessTree: true);
				process.WaitForExit();
			}
			catch (Exception ex) when (ex is Win32Exception or InvalidOperationException or NotSupportedException)
			{
				// The process may have already exited or the OS may not support tree termination.
			}
			finally
			{
				process.Dispose();
			}
			throw;
		}
	}

	/// <summary>Starts a fire-and-forget launch that does not require a process handle.</summary>
	private protected void LaunchWithoutHandle()
	{
		using Process? process = StartProcess(CreateStartInfo());
	}

	internal ProcessStartInfo CreateStartInfo()
	{
		ProcessStartInfo startInfo = new ProcessStartInfo();
		ConfigureStartInfo(startInfo);
		return startInfo;
	}

	static Process? StartProcess(ProcessStartInfo startInfo)
	{
		try
		{
			return Process.Start(startInfo);
		}
		catch (Exception ex) when (ex is Win32Exception or InvalidOperationException or PlatformNotSupportedException)
		{
			throw CreateStartException(startInfo, ex);
		}
	}

	internal static Exception CreateStartException(ProcessStartInfo startInfo, Exception exception)
	{
		if (exception is Win32Exception win32Exception
			&& win32Exception.NativeErrorCode == ErrorCancelled
			&& startInfo.UseShellExecute
			&& String.Equals(startInfo.Verb, "runas", StringComparison.OrdinalIgnoreCase))
		{
			return new OperationCanceledException("The elevated process launch was cancelled by the user.", exception);
		}
		return new ProcessStartException($"Failed to start process '{startInfo.FileName}'.", exception);
	}

	/// <summary>Per-block configuration of the start info: file name, arguments, shell-execute, verb.</summary>
	protected abstract void ConfigureStartInfo(ProcessStartInfo startInfo);
}

/// <summary>Launches an executable detached — it outlives the host; not contained, not captured.</summary>
public sealed class DetachedLaunch : BclProcessLaunch, ILaunchBlock
{
	/// <summary>The executable path or name.</summary>
	public string Executable { get; }

	/// <summary>Arguments passed to the executable.</summary>
	public IReadOnlyList<string> Arguments { get; }

	/// <summary>The optional working directory.</summary>
	public DirectoryReference? WorkingDirectory { get; }

	/// <summary>Creates a detached launch.</summary>
	/// <param name="executable">The executable path or name.</param>
	/// <param name="arguments">Arguments passed to the executable.</param>
	/// <param name="workingDirectory">The optional working directory.</param>
	public DetachedLaunch(string executable, IReadOnlyList<string> arguments, DirectoryReference? workingDirectory = null)
	{
		Executable = executable;
		Arguments = arguments;
		WorkingDirectory = workingDirectory;
	}

	/// <inheritdoc/>
	protected override void ConfigureStartInfo(ProcessStartInfo startInfo)
	{
		startInfo.FileName = Executable;
		foreach (string arg in Arguments)
		{
			startInfo.ArgumentList.Add(arg);
		}
		if (WorkingDirectory != null)
		{
			startInfo.WorkingDirectory = WorkingDirectory.FullName;
		}
		startInfo.UseShellExecute = false;
	}

	/// <inheritdoc/>
	void ILaunchBlock.Launch()
	{
		using Process process = LaunchCore(process => process);
	}
}

/// <summary>
/// Launches an executable with its output captured and awaited for an exit code, but NOT contained: the
/// process is not placed in a job object, so it is not torn down with the host. For host-owned operations
/// that need the child's output and exit code without binding its lifetime to the host (e.g. running an
/// installer). For contained execution that kills the process tree on teardown, see
/// <see cref="ContainedLaunch"/>. With no <see cref="Output"/> attached, the process runs without
/// redirection and is awaited for its exit code only.
/// </summary>
public sealed class CapturedLaunch : BclProcessLaunch, IAwaitableLaunchBlock
{
	/// <summary>Optional child environment overrides. The parent environment is retained.</summary>
	public IReadOnlyDictionary<string, string?>? EnvironmentOverrides { get; init; }

	/// <summary>The executable path or name.</summary>
	public string Executable { get; }

	/// <summary>Arguments passed to the executable.</summary>
	public IReadOnlyList<string> Arguments { get; }

	/// <summary>The optional working directory.</summary>
	public DirectoryReference? WorkingDirectory { get; }

	/// <summary>Suppresses the child's console window. Defaults to true.</summary>
	public bool CreateNoWindow { get; init; } = true;

	/// <summary>Controls the child's initial window state. Defaults to normal.</summary>
	public ProcessWindowStyle WindowStyle { get; init; } = ProcessWindowStyle.Normal;

	/// <inheritdoc/>
	public OutputBlock? Output { get; init; }

	/// <summary>Creates an awaitable launch with optional output capture.</summary>
	/// <param name="executable">The executable path or name.</param>
	/// <param name="arguments">Arguments passed to the executable.</param>
	/// <param name="workingDirectory">The optional working directory.</param>
	public CapturedLaunch(string executable, IReadOnlyList<string> arguments, DirectoryReference? workingDirectory = null)
	{
		Executable = executable;
		Arguments = arguments;
		WorkingDirectory = workingDirectory;
	}

	/// <inheritdoc/>
	protected override void ConfigureStartInfo(ProcessStartInfo startInfo)
	{
		startInfo.FileName = Executable;
		foreach (string arg in Arguments)
		{
			startInfo.ArgumentList.Add(arg);
		}
		if (WorkingDirectory != null)
		{
			startInfo.WorkingDirectory = WorkingDirectory.FullName;
		}
		startInfo.UseShellExecute = false;
		startInfo.WindowStyle = WindowStyle;
		if (EnvironmentOverrides != null)
		{
			foreach ((string name, string? value) in EnvironmentOverrides)
			{
				startInfo.Environment[name] = value;
			}
		}
		// Only redirect when there is somewhere to drain to. Redirecting without draining fills the OS
		// pipe buffer and can deadlock the child; with no Output the launch is awaited for its exit code only.
		if (Output != null)
		{
			startInfo.RedirectStandardOutput = true;
			startInfo.RedirectStandardError = true;
		}
		startInfo.CreateNoWindow = CreateNoWindow;
	}

	/// <inheritdoc/>
	IAwaitableProcessHandle IAwaitableLaunchBlock.Launch() => LaunchCore(CreateHandle);

	// Captured launches are awaited for their exit code, with output delivered to Output — an awaitable handle.
	BclAwaitableProcessHandle CreateHandle(Process process)
	{
		OutputPump? pump = Output == null ? null : StartOutputPump(process, Output);
		Func<Task>? stopPump = pump == null ? null : pump.StopDeliveringAsync;
		return new BclAwaitableProcessHandle(process, pump?.Completion, stopPump);
	}

	// Begins line-reading both redirected streams into the output block.
	static OutputPump StartOutputPump(Process process, OutputBlock output)
	{
		OutputPump pump = new OutputPump(output);
		process.OutputDataReceived += (_, e) => pump.OnDataReceived(e, OutputSource.StdOut);
		process.ErrorDataReceived += (_, e) => pump.OnDataReceived(e, OutputSource.StdErr);

		process.BeginOutputReadLine();
		process.BeginErrorReadLine();
		return pump;
	}

	sealed class OutputPump
	{
		readonly OutputBlock _output;
		readonly TaskCompletionSource _completion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		readonly object _lockObject = new object();
		TaskCompletionSource? _deliveriesStopped;
		int _pendingEof = 2;
		int _activeDeliveries;
		bool _stopping;

		public Task Completion => _completion.Task;

		public OutputPump(OutputBlock output) => _output = output;

		public void OnDataReceived(DataReceivedEventArgs e, OutputSource source)
		{
			if (e.Data == null)
			{
				if (Interlocked.Decrement(ref _pendingEof) == 0)
				{
					_completion.TrySetResult();
				}
				return;
			}

			lock (_lockObject)
			{
				if (_stopping)
				{
					return;
				}
				_activeDeliveries++;
			}

			try
			{
				_output.Deliver(e.Data, source);
			}
			catch (Exception ex)
			{
				_completion.TrySetException(ex);
			}
			finally
			{
				lock (_lockObject)
				{
					if (--_activeDeliveries == 0)
					{
						_deliveriesStopped?.TrySetResult();
					}
				}
			}
		}

		public Task StopDeliveringAsync()
		{
			lock (_lockObject)
			{
				_stopping = true;
				_completion.TrySetCanceled();
				if (_activeDeliveries == 0)
				{
					return Task.CompletedTask;
				}
				_deliveriesStopped ??= new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				return _deliveriesStopped.Task;
			}
		}
	}
}

/// <summary>
/// Base for ShellExecute-backed launches (<see cref="System.Diagnostics.ProcessStartInfo.UseShellExecute"/>
/// is true): opening documents with the OS handler, or elevating via UAC. ShellExecute cannot redirect
/// output, so these launches never capture. Window visibility is controlled via <see cref="WindowStyle"/>,
/// the lever the OS honors in this mode.
/// </summary>
public abstract class ShellExecuteLaunch : BclProcessLaunch
{
	/// <summary>How the launched process's window is shown. Honored because these launches use ShellExecute.</summary>
	public ProcessWindowStyle WindowStyle { get; }

	/// <summary>Creates a shell-execute launch.</summary>
	/// <param name="windowStyle">How the launched process window is shown.</param>
	protected ShellExecuteLaunch(ProcessWindowStyle windowStyle) => WindowStyle = windowStyle;

	/// <inheritdoc/>
	protected sealed override void ConfigureStartInfo(ProcessStartInfo startInfo)
	{
		startInfo.UseShellExecute = true;
		startInfo.WindowStyle = WindowStyle;
		ConfigureShellTarget(startInfo);
	}

	/// <summary>Configures the target and verb specific to this shell-execute launch.</summary>
	protected abstract void ConfigureShellTarget(ProcessStartInfo startInfo);
}

/// <summary>Opens a URL or document with the OS default handler (ShellExecute). Fire-and-forget.</summary>
public sealed class ShellOpenLaunch : ShellExecuteLaunch, ILaunchBlock
{
	/// <summary>The URL or document to open.</summary>
	public string Target { get; }

	/// <summary>Creates a launch that opens a target with its default OS handler.</summary>
	/// <param name="target">The URL or document to open.</param>
	/// <param name="windowStyle">How the launched process window is shown.</param>
	public ShellOpenLaunch(string target, ProcessWindowStyle windowStyle = ProcessWindowStyle.Normal)
		: base(windowStyle) => Target = target;

	/// <inheritdoc/>
	protected override void ConfigureShellTarget(ProcessStartInfo startInfo)
	{
		startInfo.FileName = Target;
	}

	/// <inheritdoc/>
	void ILaunchBlock.Launch() => LaunchWithoutHandle();
}

/// <summary>Launches an executable elevated via the Windows UAC prompt. Windows-only; no output capture.</summary>
public sealed class ElevatedLaunch : ShellExecuteLaunch, IAwaitableLaunchBlock
{
	/// <summary>The executable path or name.</summary>
	public string Executable { get; }

	/// <summary>Arguments passed to the executable.</summary>
	public IReadOnlyList<string> Arguments { get; }

	/// <summary>The optional working directory.</summary>
	public DirectoryReference? WorkingDirectory { get; }

	/// <summary>Creates an elevated launch.</summary>
	/// <param name="executable">The executable path or name.</param>
	/// <param name="arguments">Arguments passed to the executable.</param>
	/// <param name="workingDirectory">The optional working directory.</param>
	/// <param name="windowStyle">How the launched process window is shown.</param>
	public ElevatedLaunch(string executable, IReadOnlyList<string> arguments, DirectoryReference? workingDirectory = null, ProcessWindowStyle windowStyle = ProcessWindowStyle.Normal)
		: base(windowStyle)
	{
		Executable = executable;
		Arguments = arguments;
		WorkingDirectory = workingDirectory;
	}

	/// <inheritdoc/>
	protected override void ConfigureShellTarget(ProcessStartInfo startInfo)
	{
		startInfo.FileName = Executable;
		foreach (string arg in Arguments)
		{
			startInfo.ArgumentList.Add(arg);
		}
		if (WorkingDirectory != null)
		{
			startInfo.WorkingDirectory = WorkingDirectory.FullName;
		}
		startInfo.Verb = "runas";
	}

	// Elevated launches are awaited for their exit code — an awaitable handle, not a detached one.
	// ShellExecute can't redirect output, so there is no pump to join.
	/// <inheritdoc/>
	IAwaitableProcessHandle IAwaitableLaunchBlock.Launch() => LaunchCore(process => new BclAwaitableProcessHandle(process, pump: null));

}
