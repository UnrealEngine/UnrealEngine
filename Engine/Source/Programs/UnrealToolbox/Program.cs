// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics;
using System.Runtime.ExceptionServices;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using Avalonia;
using Avalonia.Controls;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	static partial class Program
	{
		const string MutexName = "UnrealToolbox-Mutex";
		// Allow bounded tool verification to finish and leave time for shutdown cleanup.
		static readonly TimeSpan s_closeWaitTimeout = TimeSpan.FromSeconds(90);
		static readonly TimeSpan s_closeResendInterval = TimeSpan.FromSeconds(1);
		static readonly TimeSpan s_undeliveredSignalTimeout = TimeSpan.FromSeconds(10);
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
		static bool s_updateStagedAtStart;

		public static DirectoryReference DataDir => s_dataDir ??= s_dataDirOverride ?? GetDataDir();

		/// <summary>
		/// The data directory passed with -DataDir, if any.
		/// </summary>
		public static DirectoryReference? DataDirOverride => s_dataDirOverride;

		public static FileReference LogFile => FileReference.Combine(DataDir, "Log.txt");

		public static FileReference SignalSocketFile => GetSignalSocketFile(DataDir,
			GetSignalRuntimeDirectory(OperatingSystem.IsMacOS(), Environment.GetEnvironmentVariable("XDG_RUNTIME_DIR"), s_darwinUserCacheDir.Value));

		static readonly Lazy<string?> s_darwinUserCacheDir = new Lazy<string?>(GetDarwinUserCacheDirectory);

		const int MaxSignalSocketPathLength = 100;

		// The per-user directory for a socket that does not fit in the data directory. macOS has no XDG_RUNTIME_DIR, so it uses the
		// user's private cache directory under /var/folders, which, unlike the temporary directory next to it, is not emptied after a few days.
		internal static string? GetSignalRuntimeDirectory(bool isMacOS, string? xdgRuntimeDir, string? darwinUserCacheDir)
			=> isMacOS ? darwinUserCacheDir : xdgRuntimeDir;

		const int DarwinUserCacheDirName = 65538; // _CS_DARWIN_USER_CACHE_DIR in <unistd.h>

		[DllImport("/usr/lib/libSystem.B.dylib", EntryPoint = "confstr")]
		static extern nuint ConfStr(int name, byte[] buffer, nuint length);

		// Returns the user's /var/folders/.../C/ directory, which macOS creates with mode 0700. It is set even when TMPDIR is not.
		internal static string? GetDarwinUserCacheDirectory()
		{
			if (!OperatingSystem.IsMacOS())
			{
				return null;
			}
			byte[] buffer = new byte[1024];
			nuint length;
			try
			{
				length = ConfStr(DarwinUserCacheDirName, buffer, (nuint)buffer.Length);
			}
			catch (Exception ex) when (ex is DllNotFoundException or EntryPointNotFoundException)
			{
				// Without it, a socket path that is too long stays in the data directory and fails to bind, which is logged.
				return null;
			}
			if (length == 0 || length > (nuint)buffer.Length)
			{
				return null;
			}
			return Encoding.UTF8.GetString(buffer, 0, (int)length - 1);
		}

		// A Unix domain socket path holds about 100 bytes. When the data directory is too deep for that, the socket goes in the user's
		// runtime directory instead, named for the data directory whose command queue it signals.
		internal static FileReference GetSignalSocketFile(DirectoryReference dataDir, string? runtimeDir)
		{
			FileReference socketFile = FileReference.Combine(dataDir, "Signals.sock");
			if (Encoding.UTF8.GetByteCount(socketFile.FullName) <= MaxSignalSocketPathLength || String.IsNullOrEmpty(runtimeDir) || !Path.IsPathFullyQualified(runtimeDir))
			{
				return socketFile;
			}
			string dataDirHash = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(dataDir.FullName)), 0, 8);
			return FileReference.Combine(new DirectoryReference(runtimeDir), $"UnrealToolbox-{dataDirHash}.sock");
		}

		static partial void RunMcpProxy(string[] args, ref int? exitCode);

		[STAThread]
		public static int Main(string[] args)
		{
			int? proxyExitCode = null;
			RunMcpProxy(args, ref proxyExitCode);
			if (proxyExitCode is int result)
			{
				return result;
			}
			string phase = "argument processing";
			ToolboxSentry diagnostics = ToolboxSentry.Disabled;
			try
			{
				JsonConfig<DeploySettings> deployConfig = ToolboxSentry.LoadDeploymentSettings();
				diagnostics = ToolboxSentry.Create(deployConfig.Current);
				(string[] options, string? launchUrl) = SplitLaunchArguments(args);
				foreach (string arg in options)
				{
					if (arg.StartsWith(DataDirArgument, StringComparison.OrdinalIgnoreCase))
					{
						s_dataDirOverride = new DirectoryReference(arg.Substring(DataDirArgument.Length));
					}
				}

				return RunWithUpdateTimeoutFallback(() =>
				{
					phase = "self-update initialization";
					bool isSelfUpdateSupported = deployConfig.Current.SelfUpdate.IsSupported(OperatingSystem.IsWindows(), OperatingSystem.IsLinux());
					if (ShouldCreateSelfUpdateState(options, isSelfUpdateSupported))
					{
						Update = SelfUpdateState.TryCreate("Unreal Toolbox", args);
					}
					if (Update == null && ShouldReadStagedUpdate(options, isSelfUpdateSupported))
					{
						s_updateStagedAtStart = SelfUpdateState.IsUpdateStaged("Unreal Toolbox");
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
			catch (Exception exception) when (exception is SelfUpdateMutexTimeoutException or SelfUpdatePromotionException)
			{
				using ToolboxLoggerProvider provider = new ToolboxLoggerProvider(Log.Logger);
				provider.CreateLogger(typeof(Program).ToString()).LogWarning(exception, "Self-update could not finish. Restarting Unreal Toolbox with updates disabled for this launch");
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

		const string DataDirArgument = "-DataDir=";

		// Self-update state is per user. A copy with its own data directory is a test or side-by-side install, so it leaves updating
		// to the main install rather than recording itself as the copy that starts updates.
		internal static bool ShouldCreateSelfUpdateState(string[] args, bool isSupported)
		{
			return isSupported && !args.Any(x => x.Equals("-NoUpdate", StringComparison.OrdinalIgnoreCase) || x.Equals("-Close", StringComparison.OrdinalIgnoreCase)
				|| x.StartsWith(DataDirArgument, StringComparison.OrdinalIgnoreCase));
		}

		// A copy started with -NoUpdate, also after an update mutex timeout, or a build with no version has no self-update state.
		// A Toolbox update can still be staged for this user, and automatic tool updates must wait for it.
		internal static bool ShouldReadStagedUpdate(string[] args, bool isSupported)
		{
			return ShouldCreateSelfUpdateState(args.Where(x => !x.Equals("-NoUpdate", StringComparison.OrdinalIgnoreCase)).ToArray(), isSupported);
		}

		internal static bool IsUpdatePending()
			=> Update?.IsUpdatePending() ?? s_updateStagedAtStart;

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
			using InstanceSignal closeEvent = CreateInstanceSignal(CloseEventName);
			if (options.Any(x => x.Equals("-Close", StringComparison.OrdinalIgnoreCase)))
			{
				Process[] runningInstances = GetOtherProcessesWithSameName();
				try
				{
					closeEvent.Set();
					Action? resendClose = ShouldResendClose(OperatingSystem.IsWindows()) ? closeEvent.Set : null;
					return WaitForCurrentInstanceToExit(MutexName, s_closeWaitTimeout, runningInstances, resendClose) ? 0 : 1;
				}
				finally
				{
					foreach (Process runningInstance in runningInstances)
					{
						runningInstance.Dispose();
					}
				}
			}

			using InstanceSignal refreshEvent = CreateInstanceSignal(RefreshEventName);
			if (options.Any(x => x.Equals("-Refresh", StringComparison.OrdinalIgnoreCase)))
			{
				refreshEvent.Set();
				RetryUndeliveredIfAnotherInstanceRuns(MutexName, SignalSocketFile, s_undeliveredSignalTimeout);
				return 0;
			}

			using InstanceSignal toolsEvent = CreateInstanceSignal(ToolsEventName);
			if (!options.Any(x => x.Equals("-Quiet", StringComparison.OrdinalIgnoreCase)))
			{
				toolsEvent.Set();
			}

			using InstanceSignal commandEvent = CreateInstanceSignal(CommandEventName);
			if (launchUrl != null)
			{
				CommandHelper.Enqueue(new Command { Type = CommandType.OpenUrl, Argument = launchUrl });
				commandEvent.Set();
			}
			foreach (string arg in options)
			{
				const string UrlArgument = "-Url=";
				if (arg.StartsWith(UrlArgument, StringComparison.OrdinalIgnoreCase))
				{
					CommandHelper.Enqueue(new Command { Type = CommandType.OpenUrl, Argument = arg.Substring(UrlArgument.Length) });
					commandEvent.Set();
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
				// Another instance is running, and may still be starting.
				InstanceSignal.RetryUndelivered(SignalSocketFile, s_undeliveredSignalTimeout);
				return 1;
			}

			phase = "opening application logs";
			OpenApplicationLogs(() => Log.AddFileWriter("Default", LogFile));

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

		internal static void OpenApplicationLogs(Action openLogs)
		{
			TextWriterTraceListener[] existingListeners = Trace.Listeners.OfType<TextWriterTraceListener>().ToArray();
			try
			{
				openLogs();
			}
			catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
			{
				// AddFileWriter registers its text listener before its initial write succeeds.
				foreach (TextWriterTraceListener listener in Trace.Listeners.OfType<TextWriterTraceListener>().Except(existingListeners).ToArray())
				{
					Trace.Listeners.Remove(listener);
					try
					{
						listener.Dispose();
					}
					catch (Exception closeException) when (closeException is IOException or UnauthorizedAccessException)
					{
						exception = new AggregateException(exception, closeException);
					}
				}
				using ToolboxLoggerProvider provider = new ToolboxLoggerProvider(Log.Logger);
				provider.CreateLogger(typeof(Program).FullName!).LogWarning(exception, "Unable to open application log files. Continuing with the available log sinks.");
			}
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

		static InstanceSignal CreateInstanceSignal(string name)
		{
			return InstanceSignal.Create(name, OperatingSystem.IsWindows(), SignalSocketFile);
		}

		// An instance that is still starting on Linux or macOS is not listening yet, so its signal is lost where a named event would wait.
		internal static bool ShouldResendClose(bool isWindows) => !isWindows;

		/// <summary>
		/// Keeps sending undelivered signals while another instance holds the single-instance mutex. On Linux and macOS that instance may
		/// still be starting and not listening yet, where a named event would wait for it. Returns whether another instance was running.
		/// </summary>
		internal static bool RetryUndeliveredIfAnotherInstanceRuns(string mutexName, FileReference socketFile, TimeSpan timeout)
		{
			using SingleInstanceMutex mutex = new SingleInstanceMutex(mutexName);
			if (mutex.Wait(TimeSpan.Zero))
			{
				return false;
			}
			InstanceSignal.RetryUndelivered(socketFile, timeout);
			return true;
		}

		// A build run as "dotnet UnrealToolbox.dll" shares its process name with every other .NET program, so only the mutex identifies it.
		internal static bool IsSharedDotNetHost(string processName) => processName.Equals("dotnet", StringComparison.OrdinalIgnoreCase);

		static Process[] GetOtherProcessesWithSameName()
		{
			using Process currentProcess = Process.GetCurrentProcess();
			List<Process> runningInstances = new List<Process>();
			if (IsSharedDotNetHost(currentProcess.ProcessName))
			{
				return runningInstances.ToArray();
			}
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

		internal static bool WaitForCurrentInstanceToExit(string mutexName, TimeSpan timeout, IReadOnlyList<Process>? runningInstances = null, Action? resendClose = null)
		{
			// Wait for the primary process to release its mutex and terminate before MSI checks installed files.
			Stopwatch stopwatch = Stopwatch.StartNew();
			using SingleInstanceMutex mutex = new SingleInstanceMutex(mutexName);
			TimeSpan waitInterval = resendClose == null ? timeout : s_closeResendInterval;
			for (; ; )
			{
				TimeSpan remainingTimeout = GetRemainingTimeout(timeout, stopwatch);
				if (mutex.Wait(waitInterval < remainingTimeout ? waitInterval : remainingTimeout))
				{
					break;
				}
				if (resendClose == null || stopwatch.Elapsed >= timeout)
				{
					return false;
				}
				resendClose();
			}

			foreach (Process runningInstance in runningInstances ?? Array.Empty<Process>())
			{
				if (!runningInstance.WaitForExit(GetRemainingTimeout(timeout, stopwatch)))
				{
					return false;
				}
			}
			return true;
		}

		static TimeSpan GetRemainingTimeout(TimeSpan timeout, Stopwatch stopwatch)
		{
			TimeSpan remainingTimeout = timeout - stopwatch.Elapsed;
			return remainingTimeout < TimeSpan.Zero ? TimeSpan.Zero : remainingTimeout;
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
			else if (OperatingSystem.IsMacOS())
			{
				// A menu bar app is not active when another process asks it to open a window, so ask macOS to activate it. macOS 14
				// decides whether to honour the request.
				MacApplication.Activate(Log.Logger);
			}
		}
	}

	class SingleInstanceMutex : IDisposable
	{
		readonly Mutex _mutex;
		bool _locked;

		public SingleInstanceMutex(string name)
		{
			_mutex = OpenUserMutex(name);
		}

		/// <summary>
		/// Opens a named mutex shared by every Toolbox process the current user runs. On Unix, .NET scopes a named mutex to the
		/// process's session by default, and a browser or desktop launcher starts the URL handler in a session of its own.
		/// </summary>
		internal static Mutex OpenUserMutex(string name)
		{
			if (OperatingSystem.IsWindows())
			{
				return new Mutex(false, name);
			}
			return new Mutex(name, new NamedWaitHandleOptions { CurrentUserOnly = true, CurrentSessionOnly = false });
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
