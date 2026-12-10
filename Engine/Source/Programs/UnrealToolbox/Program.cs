// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using System.Diagnostics;
using System.IO.MemoryMappedFiles;
using System.Net.Sockets;
using System.Runtime.ExceptionServices;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using System.Security;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Text;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Threading;
using EpicGames.Core;
using FluentAvalonia.Styling;
using Microsoft.Extensions.Logging;
using Microsoft.Win32.SafeHandles;

namespace UnrealToolbox
{
	static partial class Program
	{
		const string MutexName = "UnrealToolbox-Mutex";
		internal const string PrimaryMutexName = "UnrealToolbox-PrimaryMutex";
		internal const string ProfileStateMutexName = "UnrealToolbox-SharedState";
		internal const string CloseWaitMutexNamePrefix = "UnrealToolbox-CloseWait-";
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
				Process[] runningInstances = GetOtherToolboxProcesses(out Process[] unverifiedInstances);
				List<EventWaitHandle> refusalCloseSignals = new List<EventWaitHandle>();
				HashSet<int> otherWindowsSessions = new HashSet<int>();
				try
				{
					if (OperatingSystem.IsWindows())
					{
						using Process currentProcess = Process.GetCurrentProcess();
						foreach (Process runningInstance in runningInstances)
						{
							// Retain the event if this process has not created its refusal window yet.
							refusalCloseSignals.Add(SignalRefusalClose(runningInstance.Id));
							try
							{
								int session = runningInstance.SessionId;
								if (session != currentProcess.SessionId)
								{
									otherWindowsSessions.Add(session);
								}
							}
							catch (Exception exception) when (exception is InvalidOperationException or Win32Exception)
							{
								// An exited process no longer needs a Close signal.
							}
						}
					}
					void SendClose()
					{
						closeEvent.Set();
						if (OperatingSystem.IsWindows())
						{
							foreach (int session in otherWindowsSessions)
							{
								SignalWindowsSessionEvent(CloseEventName, session);
							}
						}
						else
						{
							foreach (Process runningInstance in runningInstances)
							{
								SignalRefusalCloseSocket(runningInstance.Id);
							}
						}
					}
					SendClose();
					Action? resendClose = ShouldResendClose(OperatingSystem.IsWindows()) || otherWindowsSessions.Count > 0 ? SendClose : null;
					return WaitForCurrentInstanceToExit(MutexName, s_closeWaitTimeout, runningInstances, resendClose, unverifiedInstances) ? 0 : 1;
				}
				finally
				{
					foreach (EventWaitHandle refusalCloseSignal in refusalCloseSignals)
					{
						refusalCloseSignal.Dispose();
					}
					foreach (Process runningInstance in runningInstances)
					{
						runningInstance.Dispose();
					}
					foreach (Process unverifiedInstance in unverifiedInstances)
					{
						unverifiedInstance.Dispose();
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
			using InstanceSignal commandEvent = CreateInstanceSignal(CommandEventName);
			bool showTools = !options.Any(x => x.Equals("-Quiet", StringComparison.OrdinalIgnoreCase));
			List<string> launchUrls = new List<string>();
			if (launchUrl != null)
			{
				launchUrls.Add(launchUrl);
			}
			foreach (string arg in options)
			{
				const string UrlArgument = "-Url=";
				if (arg.StartsWith(UrlArgument, StringComparison.OrdinalIgnoreCase))
				{
					launchUrls.Add(arg.Substring(UrlArgument.Length));
				}

				const string LocalToolArgument = "-LocalTool=";
				if (arg.StartsWith(LocalToolArgument, StringComparison.OrdinalIgnoreCase))
				{
					LocalToolDirs.Add(new DirectoryReference(arg.Substring(LocalToolArgument.Length)));
				}
			}

			void SendStartupCommands()
			{
				if (showTools)
				{
					toolsEvent.Set();
				}
				foreach (string url in launchUrls)
				{
					CommandHelper.Enqueue(new Command { Type = CommandType.OpenUrl, Argument = url });
					commandEvent.Set();
				}
			}

			// Workbench also holds the legacy mutex. A distinct primary identifies accepted Toolbox launches.
			using SingleInstanceMutex commandsMutex = new SingleInstanceMutex(CommandHelper.MutexName);
			commandsMutex.Wait(Timeout.InfiniteTimeSpan);
			using SingleInstanceMutex primaryMutex = new SingleInstanceMutex(PrimaryMutexName);
			if (!primaryMutex.Wait(TimeSpan.Zero))
			{
				// Another instance is running, and may still be starting.
				SendStartupCommands();
				commandsMutex.Release();
				InstanceSignal.RetryUndelivered(SignalSocketFile, s_undeliveredSignalTimeout);
				return 1;
			}

			phase = "application lifetime";
			using ToolboxSentry.Operation? startup = diagnostics.StartOperation("app.startup");
			AppBuilder builder = AppBuilder.Configure(() => new App(deployConfig, diagnostics, startup))
				.UsePlatformDetect()
				.LogToTrace();
			using SingleInstanceMutex stateMutex = new SingleInstanceMutex(MutexName);
			using SingleInstanceMutex? profileMutex = TryOpenProfileStateMutex(ProfileStateMutexName);
			bool profileAccepted = false;
			bool StartApplication() => RunApplicationLifetime(stateMutex, commandsMutex, profileMutex, HasOtherSessionLegacyInstance, out profileAccepted,
				() =>
				{
					commandsMutex.Release();
					SendStartupCommands();
					OpenApplicationLogs(() => Log.AddFileWriter("Default", LogFile));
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
			bool started = StartApplication();
			if (!started && TryForwardLegacyStartup(stateMutex, profileAccepted, SignalSocketFile, IsLegacyToolboxProcess, SendStartupCommands))
			{
				commandsMutex.Release();
				InstanceSignal.RetryUndelivered(SignalSocketFile, s_undeliveredSignalTimeout);
				return 1;
			}
			if (!started && profileAccepted)
			{
				// The legacy owner may have exited while its identity was being checked.
				started = StartApplication();
			}

			if (!started)
			{
				primaryMutex.Release();
				profileMutex?.Release();
				commandsMutex.Release();
				string message = profileMutex == null
					? "Unreal Toolbox cannot open this account's shared state lock. Close other copies of Unreal Toolbox or Epic Workbench and retry. If this continues, contact IT support."
					: "Unreal Toolbox cannot confirm exclusive access to this account's shared state. If another copy of Unreal Toolbox or Epic Workbench is running for this account, exit it from its tray menu and retry. If this continues, contact IT support.";
				Log.Logger.LogWarning("{Message}", message);
				if (Environment.UserInteractive && (showTools || launchUrls.Count > 0))
				{
					ShowStartupRefusal(message);
				}
			}
			return started ? 0 : 1;
		}

		internal static bool TryForwardLegacyStartup(SingleInstanceMutex stateMutex, bool profileAccepted, FileReference socketFile, Func<int, bool> isToolboxProcess, Action forward)
		{
			if (!profileAccepted || stateMutex.Wait(TimeSpan.Zero))
			{
				return false;
			}
			Stopwatch stopwatch = Stopwatch.StartNew();
			for (; ; )
			{
				int? ownerId = stateMutex.GetOwnerProcessId() ?? (OperatingSystem.IsWindows() ? null : GetLegacySocketOwner(socketFile));
				if (ownerId != null)
				{
					if (!isToolboxProcess(ownerId.Value))
					{
						return false;
					}
					if (stateMutex.Wait(TimeSpan.Zero)
						|| (stateMutex.GetOwnerProcessId() ?? (OperatingSystem.IsWindows() ? null : GetLegacySocketOwner(socketFile))) != ownerId)
					{
						return false;
					}
					forward();
					return true;
				}
				if (OperatingSystem.IsWindows() || stopwatch.Elapsed >= s_undeliveredSignalTimeout || stateMutex.Wait(TimeSpan.Zero))
				{
					return false;
				}
				Thread.Sleep(TimeSpan.FromMilliseconds(250));
			}
		}

		static int? GetLegacySocketOwner(FileReference socketFile)
		{
			try
			{
				using Socket socket = new Socket(AddressFamily.Unix, SocketType.Stream, ProtocolType.Unspecified);
				using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(1));
				socket.ConnectAsync(new UnixDomainSocketEndPoint(socketFile.FullName), timeout.Token).AsTask().GetAwaiter().GetResult();
				byte[] credentials = new byte[OperatingSystem.IsMacOS() ? sizeof(int) : 3 * sizeof(int)];
				uint length = (uint)credentials.Length;
				int result = OperatingSystem.IsMacOS()
					? GetMacSocketOption(socket.SafeHandle, 0, 2, credentials, ref length) // SOL_LOCAL, LOCAL_PEERPID.
					: GetLinuxSocketOption(socket.SafeHandle, 1, 17, credentials, ref length); // SOL_SOCKET, SO_PEERCRED.
				return result == 0 && length == credentials.Length && BitConverter.ToInt32(credentials) > 0 ? BitConverter.ToInt32(credentials) : null;
			}
			catch (Exception exception) when (exception is SocketException or OperationCanceledException or ArgumentException)
			{
				return null;
			}
		}

		[DllImport("libc", EntryPoint = "getsockopt")]
		static extern int GetLinuxSocketOption(SafeSocketHandle socket, int level, int option, [Out] byte[] value, ref uint length);

		[DllImport("/usr/lib/libSystem.B.dylib", EntryPoint = "getsockopt")]
		static extern int GetMacSocketOption(SafeSocketHandle socket, int level, int option, [Out] byte[] value, ref uint length);

		static bool IsLegacyToolboxProcess(int processId)
		{
			try
			{
				using Process process = Process.GetProcessById(processId);
				return GetLegacyToolboxProcessIdentity(process, ownsLegacyMutex: true) == true;
			}
			catch (Exception exception) when (exception is ArgumentException or InvalidOperationException or Win32Exception or NotSupportedException or UnauthorizedAccessException or IOException)
			{
				Log.Logger.LogWarning(exception, "Unable to identify the legacy instance for URL forwarding.");
				return false;
			}
		}

		static bool? GetLegacyToolboxProcessIdentity(Process process, bool ownsLegacyMutex = false)
		{
			string? image = ToolProcessSnapshot.ReadExecutablePath(process);
			if (process.HasExited)
			{
				return false;
			}
			IReadOnlyList<string>? arguments;
			try
			{
				arguments = ReadProcessArguments(process.Id);
			}
			catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or Win32Exception)
			{
				Log.Logger.LogWarning(exception, "Unable to read Toolbox instance arguments for process {ProcessId}.", process.Id);
				arguments = null;
			}
			if (process.HasExited)
			{
				return false;
			}
			string name = image == null ? process.ProcessName : Path.GetFileNameWithoutExtension(image);
			if (IsSharedDotNetHost(name) && (image == null || arguments == null || arguments.Count == 0) && !ownsLegacyMutex)
			{
				if (OperatingSystem.IsWindows())
				{
					ownsLegacyMutex = SingleInstanceMutex.GetOwnerProcessIdInSession(MutexName, process.SessionId) == process.Id;
				}
				else
				{
					using SingleInstanceMutex mutex = new SingleInstanceMutex(MutexName);
					ownsLegacyMutex = mutex.GetOwnerProcessId() == process.Id;
				}
			}
			if (image == null)
			{
				return name.Equals("UnrealToolbox", StringComparison.OrdinalIgnoreCase) || ownsLegacyMutex ? null : false;
			}
			return GetLegacyToolboxImageIdentity(image, arguments, ownsLegacyMutex, process.Id);
		}

		internal static bool? GetLegacyToolboxImageIdentity(string image, IReadOnlyList<string>? arguments, bool ownsLegacyMutex, int processId)
		{
			if (arguments == null || arguments.Count == 0)
			{
				string name = Path.GetFileNameWithoutExtension(image);
				bool isNativeToolbox = name.Equals("UnrealToolbox", StringComparison.OrdinalIgnoreCase);
				if (isNativeToolbox || IsSharedDotNetHost(name))
				{
					bool? waiting = IsWaitingForInstanceExit(processId);
					if (waiting == true)
					{
						return false;
					}
					if (waiting == null && (isNativeToolbox || ownsLegacyMutex))
					{
						return null;
					}
				}
				if (isNativeToolbox)
				{
					return ownsLegacyMutex ? true : null;
				}
				return IsSharedDotNetHost(name) && ownsLegacyMutex ? null : false;
			}
			return IsLegacyToolboxImage(image, arguments);
		}

		internal static IReadOnlyList<string>? ReadProcessArguments(int processId)
		{
			if (OperatingSystem.IsWindows())
			{
				return ReadWindowsProcessCommandLine(processId) is string commandLine ? CommandLineArguments.Split(commandLine) : null;
			}
			if (OperatingSystem.IsMacOS())
			{
				return ToolProcessSnapshot.ReadMacProcessArguments(processId, out _);
			}
			return OperatingSystem.IsLinux() ? ParseLinuxProcessArguments(File.ReadAllBytes($"/proc/{processId}/cmdline")) : null;
		}

		[SupportedOSPlatform("windows")]
		static string? ReadWindowsProcessCommandLine(int processId)
		{
			using SafeProcessHandle process = OpenProcess(0x1000, false, processId); // PROCESS_QUERY_LIMITED_INFORMATION.
			if (!process.IsInvalid)
			{
				// ProcessCommandLineInformation does not require reading another process's memory.
				int status = NtQueryInformationProcess(process, 60, nint.Zero, 0, out int length);
				int headerSize = Marshal.SizeOf<SingleInstanceMutex.UnicodeString>();
				if ((status == unchecked((int)0xC0000004) || status == unchecked((int)0xC0000023)) && length >= headerSize && length <= 128 * 1024)
				{
					nint buffer = Marshal.AllocHGlobal(length);
					try
					{
						if (NtQueryInformationProcess(process, 60, buffer, length, out int returned) == 0 && returned >= headerSize && returned <= length)
						{
							SingleInstanceMutex.UnicodeString value = Marshal.PtrToStructure<SingleInstanceMutex.UnicodeString>(buffer);
							long offset = value._buffer.ToInt64() - buffer.ToInt64();
							if (value._length > 0 && value._length % sizeof(char) == 0 && offset >= headerSize && offset <= returned && value._length <= returned - offset)
							{
								return Marshal.PtrToStringUni(value._buffer, value._length / sizeof(char));
							}
						}
					}
					finally
					{
						Marshal.FreeHGlobal(buffer);
					}
				}
			}
			return ProcessUtils.GetProcessCommandLine(processId);
		}

		[DllImport("ntdll.dll")]
		static extern int NtQueryInformationProcess(SafeProcessHandle process, int informationClass, nint information, int informationLength, out int returnedLength);

		internal static string[] ParseLinuxProcessArguments(ReadOnlySpan<byte> data)
		{
			if (data.Length > 0 && data[^1] == 0)
			{
				data = data[..^1];
			}
			return Encoding.UTF8.GetString(data).Split('\0');
		}

		internal static bool IsLegacyToolboxImage(string image, IReadOnlyList<string>? arguments)
		{
			if (arguments == null || arguments.Count == 0)
			{
				return false;
			}
			string name = Path.GetFileNameWithoutExtension(image);
			int entry = 0;
			if (!name.Equals("UnrealToolbox", StringComparison.OrdinalIgnoreCase))
			{
				if (!IsSharedDotNetHost(name) || arguments.Count < 2)
				{
					return false;
				}
				entry = arguments[1].Equals("exec", StringComparison.Ordinal) ? 2 : 1;
				while (entry < arguments.Count && arguments[entry].StartsWith('-'))
				{
					string option = arguments[entry++];
					if (option is not ("--additional-deps" or "--additionalprobingpath" or "--depsfile" or "--fx-version" or "--roll-forward" or "--roll-forward-on-no-candidate-fx" or "--runtimeconfig") || entry >= arguments.Count)
					{
						return false;
					}
					entry++;
				}
				if (entry >= arguments.Count || !Path.GetExtension(arguments[entry]).Equals(".dll", StringComparison.OrdinalIgnoreCase)
					|| !Path.GetFileNameWithoutExtension(arguments[entry]).Equals("UnrealToolbox", StringComparison.OrdinalIgnoreCase))
				{
					return false;
				}
			}
			if (arguments.Count > entry + 1 && arguments[entry + 1].Equals("-Mcp", StringComparison.OrdinalIgnoreCase))
			{
				return false;
			}
			return !arguments.Skip(entry + 1).TakeWhile(argument => argument != "--").Any(argument =>
				argument.Equals("-Close", StringComparison.OrdinalIgnoreCase) || argument.Equals("-Refresh", StringComparison.OrdinalIgnoreCase));
		}

		internal static SingleInstanceMutex? TryOpenProfileStateMutex(string name)
		{
			try
			{
				return new SingleInstanceMutex(name, currentSessionOnly: false);
			}
			catch (Exception exception) when (exception is WaitHandleCannotBeOpenedException or UnauthorizedAccessException)
			{
				Log.Logger.LogWarning(exception, "Unable to open the shared profile state lock.");
				return null;
			}
		}

		internal static void ShowStartupRefusal(string message)
		{
			try
			{
				using EventWaitHandle? windowsRefusalClose = OperatingSystem.IsWindows()
					? OpenRefusalCloseSignal(Environment.ProcessId)
					: null;
				using InstanceSignalReceiver? unixRefusalClose = OperatingSystem.IsWindows() ? null
					: TryCreateRefusalCloseReceiver();
				using EventWaitHandle? localRefusalClose = windowsRefusalClose == null && unixRefusalClose == null ? new AutoResetEvent(false) : null;
				EventWaitHandle refusalClose = windowsRefusalClose ?? unixRefusalClose?[CloseEventName] ?? localRefusalClose
					?? throw new InvalidOperationException("No startup refusal close signal.");
				// A refusal must not construct App or open the shared profile.
				AppBuilder.Configure(() => new Application { Name = "Unreal Toolbox" })
					.UsePlatformDetect()
					.AfterSetup(builder =>
					{
						builder.Instance!.Styles.Add(new FluentAvaloniaTheme { PreferSystemTheme = true, PreferUserAccentColor = true });
						((IClassicDesktopStyleApplicationLifetime)builder.Instance.ApplicationLifetime!).MainWindow = CreateStartupRefusalWindow(message, refusalClose);
					})
					.StartWithClassicDesktopLifetime(Array.Empty<string>(), ShutdownMode.OnMainWindowClose);
			}
			catch (Exception exception)
			{
				Log.Logger.LogWarning(exception, "Unable to display startup refusal. {Message}", message);
			}
		}

		static InstanceSignalReceiver? TryCreateRefusalCloseReceiver()
		{
			try
			{
				return new InstanceSignalReceiver(new[] { CloseEventName }, isWindows: false,
					GetRefusalCloseSocketFile(Environment.ProcessId, createDirectory: true), Log.Logger);
			}
			catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or Win32Exception or NotSupportedException)
			{
				Log.Logger.LogWarning(exception, "Unable to initialize startup refusal IPC. The window's Close button remains available.");
				return null;
			}
		}

		internal static uint GetCurrentUnixUserId()
		{
			return OperatingSystem.IsMacOS() ? GetMacEffectiveUserId() : OperatingSystem.IsLinux() ? GetLinuxEffectiveUserId()
				: throw new PlatformNotSupportedException("Unix user identity is unavailable on this platform.");
		}

		internal static FileReference GetRefusalCloseSocketFile(int processId, bool createDirectory = false)
		{
			uint userId = GetCurrentUnixUserId();
			string? privateRoot = OperatingSystem.IsMacOS() ? s_darwinUserCacheDir.Value : $"/run/user/{userId}";
			string directory = $"/tmp/UnrealToolbox-Refusal-{userId}";
			bool privateRootAvailable = false;
			try
			{
				privateRootAvailable = privateRoot != null && IsPrivateUnixDirectory(privateRoot);
			}
			catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or Win32Exception)
			{
				Log.Logger.LogDebug(exception, "Unable to verify the OS private directory for startup refusal IPC.");
			}
			if (privateRootAvailable && privateRoot != null
				&& Encoding.UTF8.GetByteCount(Path.Combine(privateRoot, "UnrealToolbox-Refusal", $"{processId}.sock")) < 100)
			{
				directory = Path.Combine(privateRoot, "UnrealToolbox-Refusal");
			}
			return GetRefusalCloseSocketFile(processId, directory, createDirectory);
		}

		internal static FileReference GetRefusalCloseSocketFile(int processId, string directory, bool createDirectory)
		{
			if (OperatingSystem.IsWindows())
			{
				throw new PlatformNotSupportedException("Startup refusal sockets are used only on Unix.");
			}
			if (createDirectory && SingleInstanceMutex.ReadUnixPathMetadata(directory) == null)
			{
				Directory.CreateDirectory(directory, UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute);
			}
			if (!IsPrivateUnixDirectory(directory))
			{
				throw new IOException("The startup refusal directory is absent or is not a private directory owned by the current user.");
			}
			FileReference socket = FileReference.Combine(new DirectoryReference(directory), $"{processId}.sock");
			if (Encoding.UTF8.GetByteCount(socket.FullName) >= 100)
			{
				throw new IOException("The startup refusal socket path exceeds the supported Unix path length.");
			}
			return socket;
		}

		static bool IsPrivateUnixDirectory(string path)
		{
			SingleInstanceMutex.UnixFileMetadata? metadata = SingleInstanceMutex.ReadUnixPathMetadata(path);
			return metadata != null && (metadata.Value.Mode & 0xF000) == 0x4000
				&& metadata.Value.OwnerUid == GetCurrentUnixUserId() && (metadata.Value.Mode & 0xFFF) == 0x1C0;
		}

		[DllImport("libc", EntryPoint = "geteuid")]
		static extern uint GetLinuxEffectiveUserId();

		[DllImport("/usr/lib/libSystem.B.dylib", EntryPoint = "geteuid")]
		static extern uint GetMacEffectiveUserId();

		internal static bool SignalRefusalCloseSocket(int processId)
		{
			try
			{
				return InstanceSignalReceiver.TrySend(GetRefusalCloseSocketFile(processId), CloseEventName);
			}
			catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or Win32Exception or NotSupportedException)
			{
				Log.Logger.LogDebug(exception, "Unable to reach startup refusal IPC for process {ProcessId}.", processId);
				return false;
			}
		}

		[SupportedOSPlatform("windows")]
		internal static string GetRefusalCloseEventName(int processId)
		{
			using WindowsIdentity identity = WindowsIdentity.GetCurrent();
			string userSid = identity.User?.Value ?? throw new SecurityException("No current Windows user identity.");
			return $"{CloseEventName}-Refusal-{processId}-{userSid}";
		}

		[SupportedOSPlatform("windows")]
		internal static EventWaitHandle OpenRefusalCloseSignal(int processId)
		{
			return new EventWaitHandle(false, EventResetMode.AutoReset, GetRefusalCloseEventName(processId),
				new NamedWaitHandleOptions { CurrentUserOnly = true, CurrentSessionOnly = false });
		}

		[SupportedOSPlatform("windows")]
		internal static EventWaitHandle SignalRefusalClose(int processId)
		{
			EventWaitHandle signal = OpenRefusalCloseSignal(processId);
			try
			{
				signal.Set();
				return signal;
			}
			catch
			{
				signal.Dispose();
				throw;
			}
		}

		internal static Window CreateStartupRefusalWindow(string message, EventWaitHandle refusalClose)
		{
			Button close = new Button { Content = "Close", IsDefault = true, IsCancel = true, HorizontalAlignment = HorizontalAlignment.Right };
			Window window = new Window { Title = "Unreal Toolbox", Width = 440, SizeToContent = SizeToContent.Height, CanResize = false, WindowStartupLocation = WindowStartupLocation.CenterScreen,
				Content = new StackPanel { Margin = new Thickness(24), Spacing = 16, Children = { new TextBlock { Text = message, TextWrapping = TextWrapping.Wrap }, close } } };
			close.Click += (_, _) => window.Close();
			RegisteredWaitHandle registration = ThreadPool.RegisterWaitForSingleObject(refusalClose,
				(_, _) => Dispatcher.UIThread.Post(window.Close), null, Timeout.Infinite, executeOnlyOnce: true);
			window.Closed += (_, _) => registration.Unregister(null);
			return window;
		}

		internal static bool RunApplicationLifetime(SingleInstanceMutex stateMutex, SingleInstanceMutex commandsMutex, Action run, Action dispose, Func<Task> flushAsync)
		{
			if (!stateMutex.Wait(TimeSpan.Zero))
			{
				return false;
			}
			RunApplicationLifetime(run, () =>
			{
				// Retain command exclusion through receiver disposal and the later instance-lock release.
				commandsMutex.Wait(Timeout.InfiniteTimeSpan);
				dispose();
			}, flushAsync);
			return true;
		}

		internal static bool RunApplicationLifetime(SingleInstanceMutex stateMutex, SingleInstanceMutex commandsMutex, SingleInstanceMutex? profileMutex,
			Func<bool> hasOtherSessionLegacyInstance, out bool profileAccepted, Action run, Action dispose, Func<Task> flushAsync)
		{
			profileAccepted = profileMutex?.Wait(TimeSpan.Zero) == true && !hasOtherSessionLegacyInstance();
			return profileAccepted && RunApplicationLifetime(stateMutex, commandsMutex, run, dispose, flushAsync);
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

		// A build run as "dotnet UnrealToolbox.dll" shares its process name, so its entry assembly must identify it.
		internal static bool IsSharedDotNetHost(string processName) => processName.Equals("dotnet", StringComparison.OrdinalIgnoreCase);

		[DllImport("advapi32.dll", SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool OpenProcessToken(SafeProcessHandle process, uint access, out SafeAccessTokenHandle token);

		[DllImport("kernel32.dll", SetLastError = true)]
		static extern SafeProcessHandle OpenProcess(uint access, [MarshalAs(UnmanagedType.Bool)] bool inheritHandle, int processId);

		[DllImport("ntdll.dll")]
		static extern int NtOpenEvent(out SafeWaitHandle eventHandle, uint access, ref SingleInstanceMutex.ObjectAttributes attributes);

		[DllImport("ntdll.dll")]
		static extern int NtSetEvent(SafeWaitHandle eventHandle, nint previousState);

		[SupportedOSPlatform("windows")]
		internal static bool SignalWindowsSessionEvent(string name, int sessionId)
		{
			string path = sessionId == 0 ? $"\\BaseNamedObjects\\{name}" : $"\\Sessions\\{sessionId}\\BaseNamedObjects\\{name}";
			nint text = Marshal.StringToHGlobalUni(path);
			nint unicode = Marshal.AllocHGlobal(Marshal.SizeOf<SingleInstanceMutex.UnicodeString>());
			try
			{
				Marshal.StructureToPtr(new SingleInstanceMutex.UnicodeString { _length = checked((ushort)(path.Length * sizeof(char))), _maximumLength = checked((ushort)((path.Length + 1) * sizeof(char))), _buffer = text }, unicode, false);
				SingleInstanceMutex.ObjectAttributes attributes = new SingleInstanceMutex.ObjectAttributes { _length = (uint)Marshal.SizeOf<SingleInstanceMutex.ObjectAttributes>(), _objectName = unicode, _attributes = 0x40 }; // OBJ_CASE_INSENSITIVE.
				int status = NtOpenEvent(out SafeWaitHandle eventHandle, 2, ref attributes); // EVENT_MODIFY_STATE.
				using (eventHandle)
				{
					return status == 0 && NtSetEvent(eventHandle, nint.Zero) == 0;
				}
			}
			finally
			{
				Marshal.FreeHGlobal(unicode);
				Marshal.FreeHGlobal(text);
			}
		}

		[SupportedOSPlatform("windows")]
		internal static bool IsCurrentWindowsAccount(int processId)
		{
			using SafeProcessHandle process = OpenProcess(0x1000, false, processId); // PROCESS_QUERY_LIMITED_INFORMATION.
			if (process.IsInvalid)
			{
				throw new Win32Exception(Marshal.GetLastPInvokeError());
			}
			if (!OpenProcessToken(process, 8, out SafeAccessTokenHandle token)) // TOKEN_QUERY.
			{
				int error = Marshal.GetLastPInvokeError();
				token.Dispose();
				throw new Win32Exception(error);
			}
			using (token)
			using (WindowsIdentity owner = new WindowsIdentity(token.DangerousGetHandle()))
			using (WindowsIdentity current = WindowsIdentity.GetCurrent())
			{
				SecurityIdentifier? ownerSid = owner.User;
				SecurityIdentifier? currentSid = current.User;
				if (ownerSid == null || currentSid == null)
				{
					throw new SecurityException("Unable to read the Windows account identity.");
				}
				return ownerSid.Equals(currentSid);
			}
		}

		internal static Process[] GetOtherToolboxProcesses(out Process[] unverifiedInstances, Func<int, bool>? isCurrentWindowsAccount = null)
		{
			List<Process> runningInstances = new List<Process>();
			List<Process> unverified = new List<Process>();
			foreach (Process process in Process.GetProcessesByName("UnrealToolbox").Concat(Process.GetProcessesByName("dotnet")))
			{
				bool? accepted = false;
				try
				{
					if (process.Id != Environment.ProcessId)
					{
						accepted = GetLegacyToolboxProcessIdentity(process);
					}
				}
				catch (Exception exception) when (exception is ArgumentException or InvalidOperationException or Win32Exception or SecurityException)
				{
					Log.Logger.LogWarning(exception, "Unable to verify a Close candidate for process {ProcessId}.", process.Id);
					accepted = null;
					if (OperatingSystem.IsWindows() && IsSharedDotNetHost(process.ProcessName))
					{
						try
						{
							accepted = SingleInstanceMutex.GetOwnerProcessIdInSession(MutexName, process.SessionId) == process.Id ? null : false;
						}
						catch (Exception ownershipException) when (ownershipException is ArgumentException or InvalidOperationException or Win32Exception or SecurityException)
						{
							Log.Logger.LogWarning(ownershipException, "Unable to verify legacy state lock ownership for Close candidate {ProcessId}.", process.Id);
						}
					}
				}
				if (accepted != false && OperatingSystem.IsWindows())
				{
					isCurrentWindowsAccount ??= IsCurrentWindowsAccount;
					try
					{
						if (!isCurrentWindowsAccount(process.Id))
						{
							accepted = false;
						}
					}
					catch (Exception exception) when (exception is ArgumentException or InvalidOperationException or Win32Exception or SecurityException)
					{
						Log.Logger.LogWarning(exception, "Unable to verify the Windows account for Close candidate {ProcessId}.", process.Id);
						accepted = null;
					}
				}
				if (accepted == true)
				{
					runningInstances.Add(process);
				}
				else if (accepted == null)
				{
					unverified.Add(process);
				}
				else
				{
					process.Dispose();
				}
			}
			unverifiedInstances = unverified.ToArray();
			return runningInstances.ToArray();
		}

		static bool HasOtherSessionLegacyInstance()
		{
			if (!OperatingSystem.IsWindows())
			{
				return false;
			}
			using Process currentProcess = Process.GetCurrentProcess();
			HashSet<int> sessions = new HashSet<int>();
			foreach (Process candidate in Process.GetProcesses())
			{
				using (candidate)
				{
					try
					{
						if (candidate.SessionId != currentProcess.SessionId)
						{
							sessions.Add(candidate.SessionId);
						}
					}
					catch (Exception exception) when (exception is InvalidOperationException or Win32Exception)
					{
						// An exited legacy process no longer owns the profile.
					}
				}
			}
			return HasOtherSessionLegacyInstance(sessions, MutexName, IsCurrentWindowsAccount);
		}

		[SupportedOSPlatform("windows")]
		internal static bool HasOtherSessionLegacyInstance(IEnumerable<int> sessions, string mutexName, Func<int, bool> isCurrentAccount)
		{
			foreach (int session in sessions)
			{
				try
				{
					int? owner = SingleInstanceMutex.GetOwnerProcessIdInSession(mutexName, session);
					if (owner == null)
					{
						continue;
					}
					if (isCurrentAccount(owner.Value))
					{
						return true;
					}
				}
				catch (Exception exception) when (exception is ArgumentException or InvalidOperationException or Win32Exception or SecurityException or UnauthorizedAccessException)
				{
					Log.Logger.LogWarning(exception, "Unable to verify legacy state lock ownership in session {SessionId}. Startup is refused.", session);
					return true;
				}
			}
			return false;
		}

		internal static bool? IsWaitingForInstanceExit(int processId)
		{
			using SingleInstanceMutex marker = new SingleInstanceMutex($"{CloseWaitMutexNamePrefix}{processId}", currentSessionOnly: false);
			int? owner = marker.GetOwnerProcessId();
			if (owner != null)
			{
				return owner.Value == processId;
			}
			return marker.Wait(TimeSpan.Zero) ? false : null;
		}

		internal static bool WaitForCurrentInstanceToExit(string mutexName, TimeSpan timeout, IReadOnlyList<Process>? runningInstances = null, Action? resendClose = null,
			IReadOnlyList<Process>? unverifiedInstances = null)
		{
			// Wait for the primary process to release its mutex and terminate before MSI checks installed files.
			Stopwatch stopwatch = Stopwatch.StartNew();
			using SingleInstanceMutex marker = new SingleInstanceMutex($"{CloseWaitMutexNamePrefix}{Environment.ProcessId}", currentSessionOnly: false);
			if (!marker.Wait(GetRemainingTimeout(timeout, stopwatch)))
			{
				return false;
			}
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
				for (; ; )
				{
					TimeSpan remainingTimeout = GetRemainingTimeout(timeout, stopwatch);
					if (runningInstance.WaitForExit(waitInterval < remainingTimeout ? waitInterval : remainingTimeout))
					{
						break;
					}
					if (resendClose == null || stopwatch.Elapsed >= timeout)
					{
						return false;
					}
					resendClose();
				}
			}
			foreach (Process unverifiedInstance in unverifiedInstances ?? Array.Empty<Process>())
			{
				try
				{
					if (!unverifiedInstance.HasExited)
					{
						Log.Logger.LogWarning("Close could not verify the identity or exit of process {ProcessId}.", unverifiedInstance.Id);
						return false;
					}
				}
				catch (Exception exception) when (exception is InvalidOperationException or Win32Exception)
				{
					Log.Logger.LogWarning(exception, "Close could not verify the exit of process {ProcessId}.", unverifiedInstance.Id);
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
		readonly string _name;
		bool _locked;
		bool _reportedUnixOwnerFailure;

		internal Exception? UnixOwnerReadFailure { get; private set; }

		internal readonly record struct UnixFileMetadata(ulong Device, ulong Inode, uint Mode, uint OwnerUid, long Size);

		[StructLayout(LayoutKind.Explicit, Size = 144)]
		struct LinuxFileStatus
		{
			[FieldOffset(0)] public ulong _device;
			[FieldOffset(8)] public ulong _inode;
			[FieldOffset(24)] public uint _mode;
			[FieldOffset(28)] public uint _ownerUid;
			[FieldOffset(48)] public long _size;
		}

		[StructLayout(LayoutKind.Explicit, Size = 144)]
		struct MacFileStatus
		{
			[FieldOffset(0)] public uint _device;
			[FieldOffset(4)] public ushort _mode;
			[FieldOffset(8)] public ulong _inode;
			[FieldOffset(16)] public uint _ownerUid;
			[FieldOffset(96)] public long _size;
		}

		[StructLayout(LayoutKind.Explicit, Size = 72)]
		struct MacAccountData
		{
			[FieldOffset(48)] public IntPtr _homeDirectory;
		}

		[DllImport("/usr/lib/libSystem.B.dylib", EntryPoint = "getuid")]
		static extern uint GetMacUserId();

		[DllImport("/usr/lib/libSystem.B.dylib", EntryPoint = "getpwuid_r")]
		static extern int ReadMacAccountData(uint userId, out MacAccountData account, IntPtr buffer, nuint length, out IntPtr result);

		[DllImport("libc", EntryPoint = "lstat", SetLastError = true)]
		static extern int ReadLinuxPathStatus([MarshalAs(UnmanagedType.LPUTF8Str)] string path, out LinuxFileStatus status);

		[DllImport("libc", EntryPoint = "fstat", SetLastError = true)]
		static extern int ReadLinuxFileStatus(SafeFileHandle file, out LinuxFileStatus status);

		[DllImport("/usr/lib/libSystem.B.dylib", EntryPoint = "lstat", SetLastError = true)]
		static extern int ReadMacPathStatus([MarshalAs(UnmanagedType.LPUTF8Str)] string path, out MacFileStatus status);

		[DllImport("/usr/lib/libSystem.B.dylib", EntryPoint = "lstat$INODE64", SetLastError = true)]
		static extern int ReadMacPathStatusX64([MarshalAs(UnmanagedType.LPUTF8Str)] string path, out MacFileStatus status);

		[DllImport("/usr/lib/libSystem.B.dylib", EntryPoint = "fstat", SetLastError = true)]
		static extern int ReadMacFileStatus(SafeFileHandle file, out MacFileStatus status);

		[DllImport("/usr/lib/libSystem.B.dylib", EntryPoint = "fstat$INODE64", SetLastError = true)]
		static extern int ReadMacFileStatusX64(SafeFileHandle file, out MacFileStatus status);

		[StructLayout(LayoutKind.Sequential)]
		struct MutexOwnerInformation
		{
			public nint _processId;
			public nint _threadId;
		}

		[StructLayout(LayoutKind.Sequential)]
		internal struct UnicodeString
		{
			public ushort _length;
			public ushort _maximumLength;
			public nint _buffer;
		}

		[StructLayout(LayoutKind.Sequential)]
		internal struct ObjectAttributes
		{
			public uint _length;
			public nint _rootDirectory;
			public nint _objectName;
			public uint _attributes;
			public nint _securityDescriptor;
			public nint _securityQualityOfService;
		}

		[DllImport("ntdll.dll")]
		static extern int NtQueryMutant(SafeWaitHandle mutex, int informationClass, out MutexOwnerInformation information, int informationLength, out int returnedLength);

		[DllImport("ntdll.dll")]
		static extern int NtOpenMutant(out SafeWaitHandle mutex, uint access, ref ObjectAttributes attributes);

		[DllImport("ntdll.dll")]
		static extern int RtlNtStatusToDosError(int status);

		public SingleInstanceMutex(string name, bool currentSessionOnly = true)
		{
			_name = name;
			_mutex = OpenUserMutex(name, currentSessionOnly);
		}

		internal int? GetOwnerProcessId()
		{
			if (!OperatingSystem.IsWindows())
			{
				return GetUnixOwnerProcessId();
			}
			int length = Marshal.SizeOf<MutexOwnerInformation>();
			return NtQueryMutant(_mutex.SafeWaitHandle, 1, out MutexOwnerInformation owner, length, out int returned) == 0 && returned == length && owner._processId > 0
				? checked((int)owner._processId) : null;
		}

		internal static UnixFileMetadata? ReadUnixPathMetadata(string path)
		{
			path = Path.TrimEndingDirectorySeparator(path);
			int result;
			UnixFileMetadata metadata;
			if (OperatingSystem.IsLinux() && RuntimeInformation.ProcessArchitecture == Architecture.X64)
			{
				result = ReadLinuxPathStatus(path, out LinuxFileStatus status);
				metadata = new UnixFileMetadata(status._device, status._inode, status._mode, status._ownerUid, status._size);
			}
			else if (OperatingSystem.IsMacOS())
			{
				MacFileStatus status;
				result = RuntimeInformation.ProcessArchitecture == Architecture.X64
					? ReadMacPathStatusX64(path, out status) : ReadMacPathStatus(path, out status);
				metadata = new UnixFileMetadata(status._device, status._inode, status._mode, status._ownerUid, status._size);
			}
			else
			{
				throw new PlatformNotSupportedException("Unix file metadata is unavailable on this platform.");
			}
			if (result == 0)
			{
				return metadata;
			}
			int error = Marshal.GetLastPInvokeError();
			if (error == 2) // ENOENT.
			{
				return null;
			}
			throw new Win32Exception(error);
		}

		static UnixFileMetadata ReadUnixFileMetadata(SafeFileHandle file)
		{
			if (OperatingSystem.IsMacOS())
			{
				MacFileStatus status;
				int result = RuntimeInformation.ProcessArchitecture == Architecture.X64
					? ReadMacFileStatusX64(file, out status) : ReadMacFileStatus(file, out status);
				if (result != 0)
				{
					throw new Win32Exception(Marshal.GetLastPInvokeError());
				}
				return new UnixFileMetadata(status._device, status._inode, status._mode, status._ownerUid, status._size);
			}
			if (ReadLinuxFileStatus(file, out LinuxFileStatus linux) != 0)
			{
				throw new Win32Exception(Marshal.GetLastPInvokeError());
			}
			return new UnixFileMetadata(linux._device, linux._inode, linux._mode, linux._ownerUid, linux._size);
		}

		internal static string GetUnixMutexDirectory()
		{
			string sharedFilesDirectory = "/tmp";
			if (OperatingSystem.IsMacOS() && Environment.GetEnvironmentVariable("DOTNET_SANDBOX_APPLICATION_GROUP_ID") is string applicationGroupId)
			{
				// CoreCLR uses the account database's home directory rather than the HOME environment variable.
				sharedFilesDirectory = Path.Combine(GetMacAccountHomeDirectory(), "Library", "Group Containers") + "/" + applicationGroupId;
			}
			return Path.Combine(sharedFilesDirectory, $".dotnet-uid{Program.GetCurrentUnixUserId()}");
		}

		static string GetMacAccountHomeDirectory()
		{
			for (int length = 1024; length <= 65536; length *= 2)
			{
				IntPtr buffer = Marshal.AllocHGlobal(length);
				try
				{
					int error = ReadMacAccountData(GetMacUserId(), out MacAccountData account, buffer, (nuint)length, out IntPtr result);
					if (error == 34) // ERANGE.
					{
						continue;
					}
					if (error != 0)
					{
						throw new Win32Exception(error);
					}
					string? homeDirectory = result == IntPtr.Zero ? null : Marshal.PtrToStringUTF8(account._homeDirectory);
					if (String.IsNullOrEmpty(homeDirectory) || !Path.IsPathFullyQualified(homeDirectory))
					{
						throw new IOException("The current macOS account home directory cannot be verified.");
					}
					return homeDirectory;
				}
				finally
				{
					Marshal.FreeHGlobal(buffer);
				}
			}
			throw new IOException("The current macOS account lookup exceeds the supported buffer size.");
		}

		int? GetUnixOwnerProcessId()
		{
			try
			{
				uint userId = Program.GetCurrentUnixUserId();
				string root = GetUnixMutexDirectory();
				SingleInstanceMutex.UnixFileMetadata? directory = ReadUnixPathMetadata(root);
				if (directory == null || (directory.Value.Mode & 0xF000) != 0x4000
					|| directory.Value.OwnerUid != userId || (directory.Value.Mode & 0x1FF) != 0x1C0
					|| Path.GetFileName(_name) != _name)
				{
					throw new IOException("The runtime mutex directory cannot be verified.");
				}
				string path = Path.Combine(root, "shm", "global", _name);
				UnixFileMetadata? entry = ReadUnixPathMetadata(path);
				if (entry == null || (entry.Value.Mode & 0xF000) != 0x8000
					|| entry.Value.OwnerUid != userId || (entry.Value.Mode & 0x1FF) != 0x180)
				{
					throw new IOException("The runtime mutex owner record cannot be verified.");
				}
				using SafeFileHandle file = File.OpenHandle(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
				UnixFileMetadata opened = ReadUnixFileMetadata(file);
				if (opened != entry.Value || opened.Size < 64)
				{
					throw new IOException($"The runtime mutex owner record changed while opening it. Path metadata: {entry.Value}. Handle metadata: {opened}.");
				}
				byte[] first = new byte[64];
				byte[] second = new byte[64];
				// The runtime changes ownership through shared memory without flushing the file.
				using MemoryMappedFile mapping = MemoryMappedFile.CreateFromFile(file, null, 0, MemoryMappedFileAccess.Read, HandleInheritability.None, leaveOpen: true);
				using MemoryMappedViewAccessor view = mapping.CreateViewAccessor(0, first.Length, MemoryMappedFileAccess.Read);
				if (view.ReadArray(0, first, 0, first.Length) != first.Length || view.ReadArray(0, second, 0, second.Length) != second.Length
					|| first[0] != 0 || first[1] != 1 || second[0] != 0 || second[1] != 1)
				{
					throw new IOException("The runtime mutex owner record has an unsupported type or version.");
				}
				// CoreCLR sync version 1 uses pthread mutexes on glibc x64 and the file-lock layout on Darwin.
				// Header and alignment padding are undefined. Compare only the actual owner fields.
				int processOffset = OperatingSystem.IsMacOS() ? 12 : 48;
				int threadOffset = OperatingSystem.IsMacOS() ? 16 : 56;
				uint processId = BitConverter.ToUInt32(first, processOffset);
				ulong threadId = BitConverter.ToUInt64(first, threadOffset);
				if (processId != BitConverter.ToUInt32(second, processOffset) || threadId != BitConverter.ToUInt64(second, threadOffset)
					|| ReadUnixFileMetadata(file) != opened)
				{
					return null;
				}
				return processId > 0 && processId <= Int32.MaxValue && threadId > 0 && threadId != UInt64.MaxValue ? (int)processId : null;
			}
			catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or Win32Exception or NotSupportedException)
			{
				UnixOwnerReadFailure = exception;
				if (!_reportedUnixOwnerFailure)
				{
					_reportedUnixOwnerFailure = true;
					Log.Logger.LogWarning(exception, "Unable to read the runtime mutex owner. URL forwarding will use socket peer identity.");
				}
				return null;
			}
		}

		[SupportedOSPlatform("windows")]
		internal static int? GetOwnerProcessIdInSession(string name, int sessionId)
		{
			string path = sessionId == 0 ? $"\\BaseNamedObjects\\{name}" : $"\\Sessions\\{sessionId}\\BaseNamedObjects\\{name}";
			nint text = Marshal.StringToHGlobalUni(path);
			nint unicode = Marshal.AllocHGlobal(Marshal.SizeOf<UnicodeString>());
			try
			{
				Marshal.StructureToPtr(new UnicodeString { _length = checked((ushort)(path.Length * sizeof(char))), _maximumLength = checked((ushort)((path.Length + 1) * sizeof(char))), _buffer = text }, unicode, false);
				ObjectAttributes attributes = new ObjectAttributes { _length = (uint)Marshal.SizeOf<ObjectAttributes>(), _objectName = unicode, _attributes = 0x40 }; // OBJ_CASE_INSENSITIVE.
				int status = NtOpenMutant(out SafeWaitHandle mutex, 1, ref attributes); // MUTANT_QUERY_STATE.
				using (mutex)
				{
					if (status == unchecked((int)0xC0000034) || status == unchecked((int)0xC000003A)) // Missing object or session path.
					{
						return null;
					}
					if (status != 0)
					{
						throw new Win32Exception(RtlNtStatusToDosError(status));
					}
					int length = Marshal.SizeOf<MutexOwnerInformation>();
					status = NtQueryMutant(mutex, 1, out MutexOwnerInformation owner, length, out int returned);
					if (status != 0)
					{
						throw new Win32Exception(RtlNtStatusToDosError(status));
					}
					if (returned != length || owner._processId < 0 || owner._processId > Int32.MaxValue)
					{
						throw new Win32Exception(13); // ERROR_INVALID_DATA.
					}
					return owner._processId > 0 ? (int)owner._processId : null;
				}
			}
			finally
			{
				Marshal.FreeHGlobal(unicode);
				Marshal.FreeHGlobal(text);
			}
		}

		/// <summary>
		/// Opens a named mutex shared by every Toolbox process the current user runs. On Unix, .NET scopes a named mutex to the
		/// process's session by default, and a browser or desktop launcher starts the URL handler in a session of its own.
		/// </summary>
		internal static Mutex OpenUserMutex(string name, bool currentSessionOnly = true)
		{
			if (OperatingSystem.IsWindows())
			{
				if (currentSessionOnly)
				{
					return new Mutex(false, name);
				}
				using WindowsIdentity identity = WindowsIdentity.GetCurrent();
				string userSid = identity.User?.Value ?? throw new SecurityException("No current Windows user identity.");
				return new Mutex($"{name}-{userSid}", new NamedWaitHandleOptions { CurrentUserOnly = true, CurrentSessionOnly = false });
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
