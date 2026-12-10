// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Globalization;
using System.Runtime.InteropServices;
using EpicGames.Core;
using EpicGames.Horde.Agents.Leases;
using EpicGames.Horde.Logs;
using EpicGames.Horde.Utilities;
using Google.Protobuf;
using HordeAgent.Services;
using HordeCommon.Rpc.Messages;
using HordeCommon.Rpc.Tasks;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using OpenTelemetry.Trace;
using HordeAgent.Utility;

namespace HordeAgent.Leases.Handlers
{
	class JobHandler : LeaseHandler<ExecuteJobTask>
	{
		private readonly IOptionsMonitor<AgentSettings> _settings;

		private ManagedProcess? _driverProcess;
		private ManagedProcessGroup? _driverProcessGroup;
		private readonly string? _driverCancelEventName;
		private readonly EventWaitHandle? _driverCancelEvent;
		const double BytesPerMegabyte = 1024.0 * 1024.0;
		private WindowsProcessMemoryTracker? _memoryTracker;

		/// <summary>
		/// The cancellation source to make sure the job driver is always terminated 
		/// </summary>
		private readonly CancellationTokenSource _cancellationSource = new();

		/// <summary>
		/// How long to give the job driver child process to handle the shutdown request before terminating the process ourselves
		/// </summary>
		private readonly TimeSpan _driverCancelGracePeriod = TimeSpan.FromSeconds(30);

		/// <summary>
		/// How long to wait for the job driver to exit after killing it, before carrying on without it
		/// </summary>
		private static readonly TimeSpan s_driverKillTimeout = TimeSpan.FromMinutes(1.0);

		public JobHandler(RpcLease lease, IOptionsMonitor<AgentSettings> settings)
			: base(lease)
		{
			_settings = settings;

			(_driverCancelEvent, _driverCancelEventName) = CreateDriverCancelEvent("Horde.JobDriver.Cancel");
		}

		private static (EventWaitHandle?, string?) CreateDriverCancelEvent(string name)
		{
			// Named events across processes are only supported on Windows
			if (!OperatingSystem.IsWindows())
			{
				return (null, null);
			}

			// Must have a unique name per job to avoid a previous shared signaled event being used and the job driver exiting immediately
			string uniqueName = $"{name}.{Guid.NewGuid()}";

			bool createdNew = false;
			EventWaitHandle? eventObj = null;
			try
			{
				eventObj = new EventWaitHandle(false, EventResetMode.ManualReset, uniqueName, out createdNew);
			}
			catch
			{
				// ignored
			}
			finally
			{
				if (!createdNew)
				{
					eventObj?.Dispose();
					eventObj = null;
				}
			}

			return createdNew ? (eventObj, uniqueName) : (null, null);
		}

		protected override void Dispose(bool disposing)
		{
			if (disposing)
			{
				_driverProcess?.Dispose();
				_driverProcessGroup?.Dispose();
				_driverCancelEvent?.Dispose();
				_cancellationSource.Dispose();
				
				// Normally disposed in ExecuteAsync, but handle edge cases
				if (OperatingSystem.IsWindows())
				{
					_memoryTracker?.Dispose();
				}
			}
			base.Dispose(disposing);
		}

		/// <inheritdoc/>
		protected override async Task<LeaseResult> ExecuteAsync(ISession session, LeaseId leaseId, ExecuteJobTask executeTask, Tracer tracer, ILogger localLogger, CancellationToken cancellationToken)
		{
			using IDisposable? logIdScope = BeginLogIdScope(localLogger, executeTask.LogId);

			using TelemetrySpan span = tracer.StartActiveSpan($"{nameof(JobHandler)}.{nameof(ExecuteAsync)}");
			span.SetAttribute("horde.job.id", executeTask.JobId);
			span.SetAttribute("horde.job.name", executeTask.JobName);
			span.SetAttribute("horde.job.batch.id", executeTask.BatchId);

			await using IServerLogger logger = session.HordeClient.CreateServerLogger(LogId.Parse(executeTask.LogId)).WithLocalLogger(localLogger);

			// Track Horde agent's own memory at job start (Windows only)
			long agentMemoryStart = 0;
			if (OperatingSystem.IsWindows())
			{
				agentMemoryStart = Process.GetCurrentProcess().PrivateMemorySize64;
			}

			int exitCode = 0;
			Exception? exception = null;

			executeTask.JobOptions ??= new RpcJobOptions();

			List<string> arguments = new List<string>();
			arguments.Add("execute");
			arguments.Add("job");
			arguments.Add($"-AgentId={session.AgentId}");
			arguments.Add($"-SessionId={session.SessionId}");
			arguments.Add($"-LeaseId={leaseId}");
			arguments.Add($"-WorkingDir={session.WorkingDir}");

			string driverName = String.IsNullOrEmpty(executeTask.JobOptions.Driver) ? "JobDriver" : executeTask.JobOptions.Driver;
			FileReference driverAssembly = FileReference.Combine(new DirectoryReference(AppContext.BaseDirectory), driverName, $"{driverName}.dll");			
			span.SetAttribute("horde.job.driver_name", driverName);

			Dictionary<string, string> environment = ManagedProcess.GetCurrentEnvVars();
			environment[HordeEnvKeys.JobDriverTaskArg] = $"-Task={Convert.ToBase64String(executeTask.ToByteArray())}";

			try
			{
				// JobDriver binds DriverSettings from the "Driver" configuration section in DriverApp.
				environment[$"Driver__{nameof(AgentSettings.EnableAwsEc2Support)}"] = Convert.ToString(_settings.CurrentValue.EnableAwsEc2Support, CultureInfo.InvariantCulture);
				environment[HordeEnvKeys.HordeUrl] = session.HordeClient.ServerUrl.ToString();
				environment[HordeEnvKeys.HordeToken] = executeTask.Token;
				environment["UE_LOG_JSON_TO_STDOUT"] = "1";
				environment[HordeEnvKeys.OtelSettings] = OpenTelemetrySettingsExtensions.Serialize(_settings.CurrentValue.OpenTelemetry, true);
				if (_settings.CurrentValue.TempStorageMaxBatchSize.HasValue)
				{
					environment[HordeEnvKeys.TempStorageMaxBatchSize] = Convert.ToString(_settings.CurrentValue.TempStorageMaxBatchSize.Value, CultureInfo.InvariantCulture);
				}
				environment[HordeEnvKeys.LogOptionalInputFailureAsWarning] = _settings.CurrentValue.LogOptionalInputFailureAsWarning ? "1" : "0";

				if (_driverCancelEventName != null)
				{
					environment[HordeEnvKeys.JobExecutorAbortEvent] = _driverCancelEventName;
				}

				// Need to know the driver process ID for cancellation, use an alternative to RunDotNetProcessAsync
				StartDriverProcess(driverAssembly, arguments, environment, AgentApp.IsSelfContained, logger);

				// Start memory tracking for child processes (Windows only)
				if (OperatingSystem.IsWindows() && _driverProcessGroup != null)
				{
					_memoryTracker = new WindowsProcessMemoryTracker(_driverProcessGroup, TimeSpan.FromSeconds(30), logger);
					_memoryTracker.Start();
				}

				// The lease's wall-clock cap (AgentSettings.MaxLeaseDuration) is enforced centrally by LeaseManager,
				// which calls Cancel(LeaseOutcomeReason.TimedOut) on the lease - the same path as a server-initiated
				// cancel. Both route through DriverCancelHandler here to trip the graceful-then-forced driver shutdown.
				await using (cancellationToken.Register(DriverCancelHandler))
				{
					exitCode = await WaitForDriverProcessExitAsync(logger, _cancellationSource.Token);
				}

				cancellationToken.ThrowIfCancellationRequested();
				logger.LogInformation("Driver finished with exit code {ExitCode}", exitCode);
			}
			catch (OperationCanceledException ex)
			{
				logger.LogError(ex, "Lease was cancelled ({Reason})", CancellationReason);
				exception = ex;
			}
			catch (Exception ex)
			{
				logger.LogError(ex, "Unhandled exception: {Message}", ex.Message);
				exception = ex;
			}
			finally
			{
				_driverCancelEvent?.Reset();
			}

			// Log memory metrics to server (Windows only)
			if (OperatingSystem.IsWindows())
			{
				LogAgentMemory(agentMemoryStart, logger);
				if (_driverProcessGroup != null && _memoryTracker != null)
				{
					LogChildProcessMemory(_driverProcessGroup, _memoryTracker, logger);
				}
				_memoryTracker?.Dispose();
				_memoryTracker = null;
			}

			if (exception != null || exitCode != 0)
			{
				try
				{
					logger.LogInformation("Unexpected exit of job driver. Initiating job batch cleanup... (exitCode={ExitCode} exception={Exception})", exitCode, exception?.Message);

					// Close the driver's process group first, killing anything still running in it (including the process groups the driver
					// created), so nothing it started keeps running alongside the cleanup, even if the driver itself is still exiting
					_driverProcessGroup?.Dispose();
					_driverProcessGroup = null;

					// Run job batch cleanup. This spawns a fresh driver process and runs on the failure path, so it
					// must be bounded independently of the lease cap (which has already fired by this point) - an
					// unbounded wait here could re-introduce the very hang the lease cap guards against. The cap is
					// generous because cleanup can legitimately involve a long-running Perforce workspace teardown.
					environment[HordeEnvKeys.JobBatchCleanup] = "1";
					TimeSpan maxCleanupDuration = _settings.CurrentValue.MaxJobCleanupDuration;
					using CancellationTokenSource cleanupCancelSource = new();
					if (maxCleanupDuration > TimeSpan.Zero)
					{
						cleanupCancelSource.CancelAfter(maxCleanupDuration);
					}
					int cleanupCode = await RunDotNetProcessAsync(driverAssembly, arguments, environment, AgentApp.IsSelfContained, logger, cleanupCancelSource.Token);
					if (cleanupCode != 0)
					{
						logger.LogInformation("Driver job batch cleanup finished with exit code {ExitCode}", cleanupCode);
					}
				}
				catch (OperationCanceledException ex)
				{
					logger.LogError(ex, "Driver job batch cleanup exceeded the maximum cleanup time of {MaxDuration} and was terminated", _settings.CurrentValue.MaxJobCleanupDuration);
				}
				catch (Exception ex)
				{
					logger.LogError(ex, "Driver job batch cleanup error ({Message})", ex.Message);
				}

				if (exception != null)
				{
					throw exception;
				}
			}

			return (exitCode == 0) ? LeaseResult.Success : new LeaseResult(LeaseOutcome.Failed, LeaseOutcomeReason.NonZeroExitCode);
		}

		private void DriverCancelHandler()
		{
			bool handled = false;
			if (_driverCancelEvent != null)
			{
				_driverCancelEvent.Set();
				handled = true;
			}
			else if (!OperatingSystem.IsWindows())
			{
				// Cannot use named events on non-Windows OSes, instead send SIGTERM to the job driver process
				if (_driverProcess != null)
				{
					handled = SendSigTerm(_driverProcess.Id);
				}
			}

			// Whether the job driver process was signaled to abort, the job driver must be terminated
			if (handled)
			{
				_cancellationSource.CancelAfter(_driverCancelGracePeriod);
			}
			else
			{
				_cancellationSource.Cancel();
			}
		}

		private void StartDriverProcess(FileReference entryAssembly, IEnumerable<string> arguments, IReadOnlyDictionary<string, string>? environment, bool useNativeHost, ILogger logger)
		{
			if (useNativeHost)
			{
				FileReference nativeHost = entryAssembly.ChangeExtension(OperatingSystem.IsWindows() ? ".exe" : null);
				StartDriverProcess(nativeHost.FullName, arguments, environment, logger);
			}
			else
			{
				IEnumerable<string> allArguments = arguments.Prepend(entryAssembly.FullName);
				StartDriverProcess("dotnet", allArguments, environment, logger);
			}
		}

		private void StartDriverProcess(string executable, IEnumerable<string> arguments, IReadOnlyDictionary<string, string>? environment, ILogger logger)
		{
			string commandLine = CommandLineArguments.Join(arguments);
			logger.LogInformation("Starting child process: {Executable} {CommandLine}", CommandLineArguments.Quote(executable), commandLine);
			try
			{
				_driverProcessGroup = new ManagedProcessGroup();
				_driverProcess = new ManagedProcess(_driverProcessGroup, executable, commandLine, null, environment, ProcessPriorityClass.Normal);
			}
			catch (Exception ex)
			{
				logger.LogError(ex, "Failed to start process: {Message}", ex.Message);
				throw;
			}
		}

		private Task<int> WaitForDriverProcessExitAsync(ILogger logger, CancellationToken cancellationToken)
		{
			if (_driverProcess == null)
			{
				throw new InvalidOperationException("Job Driver process not created");
			}
			return WaitForDriverProcessExitAsync(_driverProcess, logger, cancellationToken);
		}

		internal static async Task<int> WaitForDriverProcessExitAsync(ManagedProcess driverProcess, ILogger logger, CancellationToken cancellationToken)
		{
			try
			{
				for (; ; )
				{
					string? line = await driverProcess.ReadLineAsync(cancellationToken);
					if (line == null)
					{
						break;
					}

					JsonLogEvent jsonLogEvent;
					if (JsonLogEvent.TryParse(line, out jsonLogEvent))
					{
						logger.LogJsonLogEvent(jsonLogEvent);
					}
					else
					{
						logger.LogInformation("{Line}", line);
					}
				}

				await driverProcess.WaitForExitAsync(cancellationToken);
				return driverProcess.ExitCode;
			}
			catch (Exception ex)
			{
				// The token is cancelled when the driver's grace period expires, or straight away if it couldn't be signalled. Kill the driver
				// if that or anything else ends the wait while reading its output or waiting for it to exit (it may close stdout but never fully
				// exit), so it cannot keep running alongside the job batch cleanup that follows.
				await KillDriverAsync(driverProcess, logger);
				logger.LogError(ex, "Failed to run process: {Message}", ex.Message);
				throw;
			}
		}

		// Kill() waits for the process to exit, which can take minutes for a process stuck exiting. Stop waiting after the timeout so the
		// lease can still complete.
		private static async Task KillDriverAsync(ManagedProcess driverProcess, ILogger logger)
		{
			// Start the kill before logging, so a failure to log can't leave the driver running
			Task killTask = Task.Run(() => driverProcess.Kill());
			logger.LogInformation("Killing job driver (pid {DriverPid})", driverProcess.Id);
			try
			{
				await killTask.WaitAsync(s_driverKillTimeout);
			}
			catch (TimeoutException)
			{
				logger.LogWarning("Job driver has not exited {Timeout}s after being killed; continuing", s_driverKillTimeout.TotalSeconds);
			}
		}

		[DllImport("libc", SetLastError = true)]
		private static extern int kill(int pid, int sig);

		private static bool SendSigTerm(int processId)
		{
			if (!(OperatingSystem.IsLinux() || OperatingSystem.IsMacOS()))
			{
				throw new PlatformNotSupportedException($"{nameof(SendSigTerm)} not supported");
			}

			const int SigTerm = 15;
			int result = kill(processId, SigTerm);
			return result == 0;
		}

		private static void LogAgentMemory(long memoryStart, ILogger logger)
		{
			using Process currentProcess = Process.GetCurrentProcess();
			long memoryEnd = currentProcess.PrivateMemorySize64;
			long peakMemory = currentProcess.PeakWorkingSet64;

			logger.LogInformation(
				"HordeAgent Memory: Start={StartMb:F1} MB End={EndMb:F1} MB Delta={DeltaMb:+0.0;-0.0;0.0} MB Peak={PeakMb:F1} MB",
				memoryStart / BytesPerMegabyte,
				memoryEnd / BytesPerMegabyte,
				(memoryEnd - memoryStart) / BytesPerMegabyte,
				peakMemory / BytesPerMegabyte);
		}

		[System.Runtime.Versioning.SupportedOSPlatform("windows")]
		private static void LogChildProcessMemory(
			ManagedProcessGroup processGroup,
			WindowsProcessMemoryTracker tracker,
			ILogger logger)
		{
			IReadOnlyList<ProcessMemoryInfo> topProcesses = tracker.GetTopMemoryProcesses(5);

			long totalPeakBytes = processGroup.PeakJobMemoryUsed;
			long largestProcessPeakBytes = processGroup.PeakProcessMemoryUsed;

			logger.LogInformation(
				"Child Process Memory Summary: TotalPeak={TotalPeakMb:F1} MB, LargestSingleProcess={LargestMb:F1} MB",
				totalPeakBytes / BytesPerMegabyte,
				largestProcessPeakBytes / BytesPerMegabyte);

			if (topProcesses.Count > 0)
			{
				logger.LogInformation("Top {Count} memory-consuming processes:", topProcesses.Count);
				foreach (ProcessMemoryInfo proc in topProcesses)
				{
					logger.LogInformation(
						"  PID={Pid} {Name}.exe PeakPrivate={PrivateMb:F1} MB PeakWorkingSet={WorkingSetMb:F1} MB Args=\"{Args}\"",
						proc.ProcessId,
						proc.ProcessName,
						proc.PeakPrivateBytes / BytesPerMegabyte,
						proc.PeakWorkingSetBytes / BytesPerMegabyte,
						proc.CommandLine);
				}
			}
		}
	}

	class JobHandlerFactory : LeaseHandlerFactory<ExecuteJobTask>
	{
		private readonly IOptionsMonitor<AgentSettings> _settings;
		
		public JobHandlerFactory(IOptionsMonitor<AgentSettings> settings)
		{
			_settings = settings;
		}
		
		public override LeaseHandler<ExecuteJobTask> CreateHandler(RpcLease lease)
			=> new JobHandler(lease, _settings);
	}
}
