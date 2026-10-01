// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics;
using System.Runtime.ExceptionServices;
using System.Runtime.InteropServices;
using Avalonia;
using Avalonia.Controls;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	static class Program
	{
		const string MutexName = "UnrealToolbox-Mutex";
		// Allow bounded tool verification to finish and leave time for shutdown cleanup.
		static readonly TimeSpan s_closeWaitTimeout = TimeSpan.FromSeconds(90);
		public const string CloseEventName = "UnrealToolbox-Close";
		public const string RefreshEventName = "UnrealToolbox-Refresh"; // Note: this event is set by InstallerCustomActions when agent is installed.
		public const string SettingsEventName = "UnrealToolbox-Settings";
		public const string CommandEventName = "UnrealToolbox-Command";
		public const string ToolsEventName = "UnrealToolbox-Tools";
		public const string ToolsUgsEventName = "UnrealToolbox-Tools-UGS";

		public static SelfUpdateState? Update { get; private set; }

		public static List<DirectoryReference> LocalToolDirs { get; } = new List<DirectoryReference>();

		static DirectoryReference? s_dataDir;
		static DirectoryReference? s_dataDirOverride;
		static int s_updateRestartRequested;

		public static DirectoryReference DataDir => s_dataDir ??= s_dataDirOverride ?? GetDataDir();

		public static FileReference LogFile => FileReference.Combine(DataDir, "Log.txt");

		[STAThread]
		public static int Main(string[] args)
		{
			string phase = "argument processing";
			ToolboxSentry diagnostics = ToolboxSentry.Disabled;
			try
			{
				JsonConfig<DeploySettings> deployConfig = ToolboxSentry.LoadDeploymentSettings();
				diagnostics = ToolboxSentry.Create(deployConfig.Current);
				(string[] options, string? launchUrl) = SplitLaunchArguments(args);
				foreach (string arg in options)
				{
					const string DataDirArgument = "-DataDir=";
					if (arg.StartsWith(DataDirArgument, StringComparison.OrdinalIgnoreCase))
					{
						s_dataDirOverride = new DirectoryReference(arg.Substring(DataDirArgument.Length));
					}
				}

				return RunWithUpdateTimeoutFallback(() =>
				{
					phase = "self-update initialization";
					if (ShouldCreateSelfUpdateState(options, OperatingSystem.IsWindows()))
					{
						Update = SelfUpdateState.TryCreate("Unreal Toolbox", args);
					}

					return RunWithSelfUpdate(
						() =>
						{
							phase = "self-update promotion and launch";
							return Update != null && TryLaunchLatest(Update, diagnostics);
						},
						() => RealMain(args, options, launchUrl, deployConfig, diagnostics, ref phase),
						() => ShouldRestartForUpdate(Update?.IsUpdatePending() ?? false, ConsumeUpdateRestartRequest()),
						() =>
						{
							phase = "relaunching current application";
							return Update?.LaunchCurrent() == true;
						});
				}, () => SelfUpdateState.TryLaunchWithoutUpdate("Unreal Toolbox", args));
			}
			catch (Exception exception)
			{
				diagnostics.CaptureException(exception, phase, terminating: true);
				ToolboxStartupDiagnostics.ReportFailure(exception, phase);
				throw;
			}
			finally
			{
				diagnostics.Dispose();
			}
		}

		internal static int RunWithUpdateTimeoutFallback(Func<int> run, Func<bool> launchWithoutUpdate)
		{
			try
			{
				return run();
			}
			catch (SelfUpdateMutexTimeoutException exception)
			{
				using ToolboxLoggerProvider provider = new ToolboxLoggerProvider(Log.Logger);
				provider.CreateLogger(typeof(Program).ToString()).LogWarning(exception, "Self-update is busy. Restarting Unreal Toolbox with updates disabled for this launch");
				if (!launchWithoutUpdate())
				{
					throw;
				}
				return 0;
			}
		}

		internal static int RunWithSelfUpdate(Func<bool> tryLaunchLatest, Func<int> runApplication, Func<bool> shouldRestart, Func<bool> launchCurrent)
		{
			int? completedResult = null;
			for (; ; )
			{
				if (tryLaunchLatest())
				{
					return 0;
				}
				if (completedResult.HasValue)
				{
					// Avalonia cannot be initialized again after the first application lifetime.
					if (!launchCurrent())
					{
						throw new InvalidOperationException("Unable to restart Unreal Toolbox after the pending update became unavailable.");
					}
					return 0;
				}

				completedResult = runApplication();
				if (!shouldRestart())
				{
					return completedResult.Value;
				}
			}
		}

		// Registered URL handlers launch "<exe> -quiet -- <url>". Nothing after the marker is read as an option,
		// and anything other than exactly one URL there means the URL was split, so it is ignored.
		internal static (string[] Options, string? LaunchUrl) SplitLaunchArguments(string[] args)
		{
			int marker = Array.IndexOf(args, EndOfOptions);
			if (marker < 0)
			{
				return (args, null);
			}
			string[] trailing = args[(marker + 1)..];
			return (args[..marker], trailing.Length == 1 ? trailing[0] : null);
		}

		internal const string EndOfOptions = "--";

		internal static bool ShouldCreateSelfUpdateState(string[] args, bool isWindows)
		{
			return isWindows && !args.Any(x => x.Equals("-NoUpdate", StringComparison.OrdinalIgnoreCase) || x.Equals("-Close", StringComparison.OrdinalIgnoreCase));
		}

		internal static bool ShouldRestartForUpdate(bool updatePending, bool restartRequested)
		{
			return updatePending && restartRequested;
		}

		internal static bool RequestUpdateRestart()
		{
			return Interlocked.Exchange(ref s_updateRestartRequested, 1) == 0;
		}

		internal static bool ConsumeUpdateRestartRequest()
		{
			return Interlocked.Exchange(ref s_updateRestartRequested, 0) != 0;
		}

		static bool TryLaunchLatest(SelfUpdateState update, ToolboxSentry diagnostics)
		{
			using ToolboxSentry.Operation? operation = diagnostics.StartOperation("self_update.promote_launch");
			bool launched = update.TryLaunchLatest();
			operation?.SetOutcome(launched ? "launched" : "not_launched");
			return launched;
		}

		static int RealMain(string[] args, string[] options, string? launchUrl, JsonConfig<DeploySettings> deployConfig, ToolboxSentry diagnostics, ref string phase)
		{
			phase = "single-instance command handling";
			using EventWaitHandle? closeEvent = CreateNamedEvent(CloseEventName);
			if (options.Any(x => x.Equals("-Close", StringComparison.OrdinalIgnoreCase)))
			{
				Process[] runningInstances = GetOtherProcessesWithSameName();
				try
				{
					closeEvent?.Set();
					return WaitForCurrentInstanceToExit(MutexName, s_closeWaitTimeout, runningInstances) ? 0 : 1;
				}
				finally
				{
					foreach (Process runningInstance in runningInstances)
					{
						runningInstance.Dispose();
					}
				}
			}

			using EventWaitHandle? refreshEvent = CreateNamedEvent(RefreshEventName);
			if (options.Any(x => x.Equals("-Refresh", StringComparison.OrdinalIgnoreCase)))
			{
				refreshEvent?.Set();
				return 0;
			}

			using EventWaitHandle? toolsEvent = CreateNamedEvent(ToolsEventName);
			if (!options.Any(x => x.Equals("-Quiet", StringComparison.OrdinalIgnoreCase)))
			{
				toolsEvent?.Set();
			}

			using EventWaitHandle? commandEvent = CreateNamedEvent(CommandEventName);
			if (launchUrl != null)
			{
				CommandHelper.Enqueue(new Command { Type = CommandType.OpenUrl, Argument = launchUrl });
				commandEvent?.Set();
			}
			foreach (string arg in options)
			{
				const string UrlArgument = "-Url=";
				if (arg.StartsWith(UrlArgument, StringComparison.OrdinalIgnoreCase))
				{
					CommandHelper.Enqueue(new Command { Type = CommandType.OpenUrl, Argument = arg.Substring(UrlArgument.Length) });
					commandEvent?.Set();
				}

				const string LocalToolArgument = "-LocalTool=";
				if (arg.StartsWith(LocalToolArgument, StringComparison.OrdinalIgnoreCase))
				{
					LocalToolDirs.Add(new DirectoryReference(arg.Substring(LocalToolArgument.Length)));
				}
			}

			using SingleInstanceMutex mutex = new SingleInstanceMutex(MutexName);
			if (!mutex.Wait(TimeSpan.Zero))
			{
				return 1;
			}

			phase = "opening application logs";
			Log.AddFileWriter("Default", LogFile);

			phase = "application lifetime";
			using ToolboxSentry.Operation? startup = diagnostics.StartOperation("app.startup");
			AppBuilder builder = AppBuilder.Configure(() => new App(deployConfig, diagnostics, startup))
				.UsePlatformDetect()
				.LogToTrace();
			RunApplicationLifetime(
				() =>
				{
					builder.StartWithClassicDesktopLifetime(args, ShutdownMode.OnExplicitShutdown);
					if (builder.Instance is App completedApp)
					{
						completedApp.MarkDesktopLifetimeCompleted();
					}
				},
				() =>
				{
					if (builder.Instance is App app)
					{
						Task.Run(async () => await app.DisposeAsync()).Wait();
					}
				},
				Log.FlushAsync);

			return 0;
		}

		internal static void RunApplicationLifetime(Action run, Action dispose, Func<Task> flushAsync)
		{
			// The UI loop has exited. Flush without capturing its synchronization context.
			Action flush = () => Task.Run(flushAsync).GetAwaiter().GetResult();
			// Always attempt shutdown, preserving failures in the order they occurred.
			List<Exception> failures = new List<Exception>();
			foreach (Action action in new[] { run, dispose, flush })
			{
				try
				{
					action();
				}
				catch (Exception exception)
				{
					failures.Add(exception);
				}
			}
			if (failures.Count == 1)
			{
				ExceptionDispatchInfo.Capture(failures[0]).Throw();
			}
			else if (failures.Count > 1)
			{
				throw new AggregateException("Application lifetime and shutdown failed.", failures);
			}
		}

		// Avalonia configuration, don't remove; also used by visual designer.
		public static AppBuilder BuildAvaloniaApp()
		{
			return AppBuilder.Configure<App>()
				.UsePlatformDetect()
				.LogToTrace();
		}

		static DirectoryReference GetDataDir()
		{
			DirectoryReference? appDataDir = DirectoryReference.GetSpecialFolder(Environment.SpecialFolder.LocalApplicationData);
			if (appDataDir == null)
			{
				return DirectoryReference.GetCurrentDirectory();
			}
			else
			{
				return DirectoryReference.Combine(appDataDir, "Epic Games", "Unreal Toolbox");
			}
		}

		static EventWaitHandle? CreateNamedEvent(string name)
		{
			return CreateNamedEvent(name, OperatingSystem.IsWindows());
		}

		internal static EventWaitHandle? CreateNamedEvent(string name, bool isWindows)
		{
			if (isWindows)
			{
				return new EventWaitHandle(false, EventResetMode.AutoReset, name);
			}
			else
			{
				return null; // Need to figure out a way of replicating this functionality on MacOS/Linux.
			}
		}

		static Process[] GetOtherProcessesWithSameName()
		{
			using Process currentProcess = Process.GetCurrentProcess();
			List<Process> runningInstances = new List<Process>();
			foreach (Process process in Process.GetProcessesByName(currentProcess.ProcessName))
			{
				if (process.Id == currentProcess.Id)
				{
					process.Dispose();
				}
				else
				{
					runningInstances.Add(process);
				}
			}
			return runningInstances.ToArray();
		}

		internal static bool WaitForCurrentInstanceToExit(string mutexName, TimeSpan timeout, IReadOnlyList<Process>? runningInstances = null)
		{
			// Wait for the primary process to release its mutex and terminate before MSI checks installed files.
			Stopwatch stopwatch = Stopwatch.StartNew();
			using SingleInstanceMutex mutex = new SingleInstanceMutex(mutexName);
			if (!mutex.Wait(timeout))
			{
				return false;
			}

			foreach (Process runningInstance in runningInstances ?? Array.Empty<Process>())
			{
				TimeSpan remainingTimeout = timeout - stopwatch.Elapsed;
				if (remainingTimeout < TimeSpan.Zero)
				{
					remainingTimeout = TimeSpan.Zero;
				}
				if (!runningInstance.WaitForExit(remainingTimeout))
				{
					return false;
				}
			}
			return true;
		}

		[DllImport("user32.dll")]
		static extern uint SetForegroundWindow(nint hWnd);

		public static void BringWindowToFront(Window window)
		{
			window.WindowState &= ~WindowState.Minimized;
			window.BringIntoView();

			window.Activate();
			window.Show();

			if (OperatingSystem.IsWindows())
			{
				// Avalonia doesn't seem to activate the window despite the call above, so fall back to pinvoke
				nint? handle = window.TryGetPlatformHandle()?.Handle;
				if (handle.HasValue)
				{
#pragma warning disable CA1806
					SetForegroundWindow(handle.Value);
#pragma warning restore CA1806
				}
			}
		}
	}

	class SingleInstanceMutex : IDisposable
	{
		readonly Mutex _mutex;
		bool _locked;

		public SingleInstanceMutex(string name)
		{
			_mutex = new Mutex(false, name);
		}

		public void Release()
		{
			if (_locked)
			{
				_mutex.ReleaseMutex();
				_locked = false;
			}
		}

		public bool Wait(TimeSpan timeout)
		{
			if (!_locked)
			{
				try
				{
					_locked = _mutex.WaitOne(timeout);
				}
				catch (AbandonedMutexException)
				{
					_locked = true;
				}
			}
			return _locked;
		}

		public void Dispose()
		{
			Release();
			_mutex.Dispose();
		}
	}
}
