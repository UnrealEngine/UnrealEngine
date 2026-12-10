// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Reflection;
using System.Text;
using System.Text.RegularExpressions;
using System.Xml.Linq;
using EpicGames.Core;
using EpicGames.OpenTelemetry.Exporters;
using Microsoft.Extensions.Logging;
using OpenTelemetry;
using OpenTelemetry.Resources;
using OpenTelemetry.Trace;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	static class UnrealBuildTool
	{
		/// <summary>
		/// Save the application startup time. This can be used as the timestamp for build makefiles, to determine a base time after which any
		/// modifications should invalidate it.
		/// </summary>
		public static DateTime StartTimeUtc { get; } = Process.GetCurrentProcess().StartTime.ToUniversalTime();

		/// <summary>
		/// Whether this is a recursive run of of the application
		/// </summary>
		public static bool IsRecursive = false;

		/// <summary>
		/// Unique id to track this session
		/// </summary>
		public static string SessionIdentifier = Guid.NewGuid().ToString("B");

		/// <summary>
		/// The mode of this instance
		/// </summary>
		public static string CurrentMode = "<uninitialized>";

		/// <summary>
		/// The result of running the application
		/// </summary>
		private static CompilationResult s_applicationResult = CompilationResult.Unknown;

		/// <summary>
		/// The environment at boot time.
		/// </summary>
		public static System.Collections.IDictionary? InitialEnvironment;

		/// <summary>
		/// The Unreal remote tool ini directory.  This should be valid if compiling using a remote server
		/// </summary>
		/// <returns>The directory path</returns>
		public static string? GetRemoteIniPath() => s_remoteIniPath;

		/// <summary>
		/// Set the Unreal remote tool ini directory.
		/// </summary>
		/// <param name="path"> remote path</param>
		public static void SetRemoteIniPath(string path) => s_remoteIniPath = path;

		/// <summary>
		/// The Remote Ini directory.  This should always be valid when compiling using a remote server.
		/// </summary>
		private static string? s_remoteIniPath = null;

		/// <summary>
		/// Get all the valid Modes
		/// </summary>
		/// <returns></returns>
		private static Dictionary<string, ModeDescriptor> GetModes()
		{
			Dictionary<string, ModeDescriptor> modeNameToDescriptor = new(StringComparer.OrdinalIgnoreCase);
			foreach (Type type in Assembly.GetExecutingAssembly().GetTypes().Where(x => x.IsClass && !x.IsAbstract))
			{
				bool isToolMode = type.GetInterfaces().FirstOrDefault(x => x.IsGenericType && x.GetGenericTypeDefinition() == typeof(IToolMode<>)) is Type toolModeType;
				if (!isToolMode)
				{
					continue;
				}

				MethodInfo genericModeDescriptorMethod = typeof(UnrealBuildTool).GetMethod(nameof(GetModeDescriptor), BindingFlags.Static | BindingFlags.NonPublic)!;
				MethodInfo modeDescriptorMethod = genericModeDescriptorMethod.MakeGenericMethod(type);
				ModeDescriptor modeDescriptor = (ModeDescriptor)modeDescriptorMethod.Invoke(null, null)!;

				modeNameToDescriptor.Add(modeDescriptor.Name, modeDescriptor);
			}
			return modeNameToDescriptor;
		}

		/// <summary>
		/// Print (incomplete) usage information
		/// </summary>
		private static void PrintUsage()
		{
			IEnumerable<CommandLineAttribute> attributes = [
				.. typeof(GlobalOptions).GetProperties().SelectMany(x => x.GetCustomAttributes<CommandLineAttribute>()),
				.. typeof(GlobalOptions).GetFields().SelectMany(x => x.GetCustomAttributes<CommandLineAttribute>())
			];
			if (!attributes.Any())
			{
				throw new BuildLogEventException("Unable to load properties and fields from {Type}", typeof(GlobalOptions));
			}
			int longestPrefix = attributes.Select(x => x.Prefix?.Length ?? 0).Max();

			Console.WriteLine("Global Options:");
			foreach (CommandLineAttribute att in attributes)
			{
				if (att.Prefix != null && att.Description != null)
				{
					Console.WriteLine($" {att.Prefix.PadRight(longestPrefix)} :  {att.Description}");
				}
			}

			Dictionary<string, ModeDescriptor> modes = GetModes();
			if (modes.Count == 0)
			{
				throw new BuildLogEventException("No valid subclasses of {Type} found", typeof(IToolMode<>));
			}

			// Load tool mode summary from xml documentation if available
			XDocument? doc = null;
			try
			{
				FileReference xmlDocPath = new FileReference(Assembly.GetExecutingAssembly().Location).ChangeExtension(".xml");
				doc = FileReference.Exists(xmlDocPath) ? XDocument.Load(xmlDocPath.FullName) : null;
			}
			catch (Exception ex)
			{
				throw new BuildLogEventException(ex, "Documentation malformed for {Assembly}", Assembly.GetExecutingAssembly().Location);
			}

			longestPrefix = modes.Select(x => x.Key.Length).Max();
			Console.WriteLine();
			Console.WriteLine("Available Tool Modes:");
			foreach ((string name, ModeDescriptor descriptor) in modes)
			{
				string summary = doc?.Descendants("member")
					.FirstOrDefault(x => x.Attribute("name")?.Value == $"T:{descriptor.ModeType.FullName}")?
					.Element("summary")?.Value.Trim()
					?? "Summary unavailable";
				Console.WriteLine($" {name.PadRight(longestPrefix)} : {Regex.Replace(summary, @"\s+", " ")}");
			}
			Console.WriteLine();
		}

		/// <summary>
		/// Read extra command-line arguments from an environment variable
		/// Double-quote any argument containing whitespace, as they are split by just that.
		/// </summary>
		/// <returns>Extra arguments</returns>
		private static string[] GetExtraArgsFromEnvVar()
		{
			string? extraArgs = Environment.GetEnvironmentVariable("UBT_EXTRA_ARGS");
			return String.IsNullOrEmpty(extraArgs) ? [] : CommandLineArguments.Split(extraArgs);
		}

		private static readonly TimeSpan s_cancelKeyPressForceExitDelay = TimeSpan.FromSeconds(15);

		/// <summary>
		/// Event handler for the Console.CancelKeyPress event
		/// </summary>
		/// <param name="sender"></param>
		/// <param name="e"></param>
		private static async void CancelKeyPressAsync(object? sender, ConsoleCancelEventArgs e)
		{
			Console.CancelKeyPress -= CancelKeyPressAsync;
			Console.WriteLine($"UnrealBuildTool: Ctrl-{(e.SpecialKey == ConsoleSpecialKey.ControlC ? "C" : "Break")} pressed. Exiting...");

			// Allow the process to exit normally. Cancel is deliberately left unset, so a run with no executor
			// handler is still killed immediately by the runtime re-raising the signal.
			await Task.Delay(s_cancelKeyPressForceExitDelay);

			// Reaching here means an executor claimed the Ctrl-C but never finished cancelling.
			Console.WriteLine($"UnrealBuildTool: cancellation did not complete within {s_cancelKeyPressForceExitDelay.TotalSeconds:0} seconds. Forcing exit.");

			// While the Ctrl-C handler fixes most instances of a zombie process, we still need to
			// force an exit from the process to handle _all_ cases.  Ctrl-C should not be a regular event!
			// Note: this could be a dotnet (6.0.302) on macOS issue.  Recheck with next release if this is still required.
			Environment.Exit(-1);
		}

		/// <summary>
		/// Main entry point. Parses any global options and initializes the logging system, then invokes the appropriate command.
		/// </summary>
		/// <param name="argumentsArray">Command line arguments</param>
		/// <returns>Zero on success, non-zero on error</returns>
		private static int Main(string[] argumentsArray)
		{
			ToolModeOptions modeOptions = ToolModeOptions.None;
			FileReference? runFile = null;
			DirectoryReference? tempDirectory = null;
			IDisposable? mutex = null;

			ILogger logger = Log.Logger;

			// On Unix, hitting Ctrl-C from a terminal or cancelling a build within Xcode can leave a dotnet
			// process in a zombie state, and an executor that stalls while cancelling will hang the build.
			// The Ctrl-C may not be handled immediately, but it shouldn't leave a blocking zombie process.
			if (!OperatingSystem.IsWindows())
			{
				Console.CancelKeyPress += CancelKeyPressAsync;
			}

			// If command line contains -Session or -Recursive it is a recursive action and we don't want to report this trace to the default trace channel
			string? traceChannel = null;
			string? traceName = null;
			string? traceFile = null;
			if (argumentsArray.FirstOrDefault(s => s.Contains("-Session=", StringComparison.Ordinal) || s.Equals("-Recursive", StringComparison.OrdinalIgnoreCase)) == null)
			{
				FileReference traceFileRef;
				// Setup trace file and backup old one
				if (Unreal.IsBuildMachine())
				{
					traceFileRef = FileReference.Combine(Unreal.EngineProgramSavedDirectory, "AutomationTool", "Saved", "Logs", "Trace.uba");
				}
				else
				{
					traceFileRef = FileReference.Combine(Unreal.EngineProgramSavedDirectory, "UnrealBuildTool", "Trace.uba");
				}
				DirectoryReference.CreateDirectory(traceFileRef.Directory);

				// Claim the name first, so instances running at the same time never back up or overwrite each other's traces
				traceFileRef = Log.GetFreeLogFile(traceFileRef);
				Log.BackupLogFile(traceFileRef);

				traceChannel = "Default";
				traceName = "UnrealBuildTool";
				traceFile = traceFileRef.FullName;
			}

			using EpicGames.UBA.ILogger ubaLogger = EpicGames.UBA.ILogger.CreateLogger(logger, true);
#pragma warning disable CA2000 // Owned by the tracer provider's processors, which dispose them when the provider is disposed in the finally block below
			EpicGames.UBA.ITrace ubaTrace = EpicGames.UBA.ITrace.Create(traceName, traceFile, true, traceChannel);

			LoggerSummaryExporter loggerSummaryExporter = new(logger, 4);
#pragma warning restore CA2000
			OpenTelemetrySupportInternal.UbtTracerProvider = Sdk.CreateTracerProviderBuilder()
				.AddSource("UnrealBuildTool")
				.ConfigureResource(resource =>
					resource.AddService(
						serviceName: "UnrealBuildTool",
						serviceVersion: "1.0.0"))
				.AddProcessor(sp => new UbaTraceProcessor(ubaTrace))
				.TryAddJsonExporter()
				.AddProcessor(sp => new SimpleActivityExportProcessor(loggerSummaryExporter))
				.Build();

			// Start the UBT OTel scope as the outermost span, as early as possible.
			// We'll have to manually dispose this as it doesn't fit nicely into the try/catch block below.
			TelemetrySpan ubtScope = UbtTracer.StartActiveSpan("UnrealBuildTool", initialAttributes: UbaTraceProcessor.HideFromUba);

			bool showTimeline = false;

			try
			{
				using TelemetrySpan mainScope = UbtTracer.StartActiveSpan("Main");
				argumentsArray = [.. argumentsArray, .. GetExtraArgsFromEnvVar()];

				// Parse the command line arguments
				CommandLineArguments arguments = new(argumentsArray);

				// Parse the global options
				GlobalOptions options = new(arguments);

				if (
					// Print usage if there are zero arguments provided
					argumentsArray.Length == 0

					// Print usage if the user asks for help
					|| options.GetHelp
					)
				{
					PrintUsage();
					s_applicationResult = options.GetHelp ? CompilationResult.Succeeded : CompilationResult.Canceled;
					return (int)s_applicationResult;
				}

				try
				{
					Console.OutputEncoding = Encoding.Default;
				}
				catch (IOException)
				{
				}

				// Configure the log system
				Log.OutputLevel = options.LogOutputLevel;
				Log.IncludeTimestamps = options.LogTimestamps;
				Log.IncludeProgramNameWithSeverityPrefix = options.LogFromMsBuild;

				// Reducing SDK warning events in the log to LogEventType.Log
				if (options.ShouldSuppressSDKWarnings)
				{
					UEBuildPlatformSDK.SuppressSDKWarnings = true;
				}

				// Always start capturing logs as early as possible to later copy to a log file if the ToolMode desires it (we have to start capturing before we get the ToolModeOptions below)
				Log.AddStartupTraceListener();

				// Enable threading on logger since it can stall quite a lot when logging happens from multiple threads
				Log.EnableThreaded();

				if (options.TraceWrites != null)
				{
					logger.LogInformation("All attempts to write to \"{TraceWrites}\" via WriteFileIfChanged() will be logged", options.TraceWrites);
					Utils.s_writeFileIfChangedTrace = options.TraceWrites;
				}

				// Configure the progress writer
				ProgressWriter.s_writeMarkup = options.WriteProgressMarkup;

				// Add the application directory to PATH
				DirectoryReference.AddDirectoryToPath(Unreal.UnrealBuildToolDllPath.Directory);

				// Change the working directory to be the Engine/Source folder. We are likely running from Engine/Binaries/DotNET
				// This is critical to be done early so any code that relies on the current directory being Engine/Source will work.
				DirectoryReference.CreateDirectory(Unreal.EngineSourceDirectory);
				DirectoryReference.SetCurrentDirectory(Unreal.EngineSourceDirectory);

				// Register encodings from Net FW as this is required when using Ionic as we do in multiple toolchains
				Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);

				// Get the type of the mode to execute, using a fast-path for the build mode.
				ModeDescriptor? modeDescriptor = new(BuildMode.Name, typeof(BuildMode), BuildMode.Options, BuildMode.BaseLogName);
				if (options.Mode != null)
				{
					// Try to get the correct mode
					IReadOnlyDictionary<string, ModeDescriptor> modeNameToDesciptor = GetModes();
					if (!modeNameToDesciptor.TryGetValue(options.Mode, out modeDescriptor))
					{
						logger.LogError("No mode named '{Name}'. Available modes are:\n  {ModeList}", options.Mode, String.Join("\n  ", modeNameToDesciptor.Keys.Order()));
						return 1;
					}
				}
				CurrentMode = modeDescriptor.ModeType.Name;

				// Get the options for which systems have to be initialized for this mode
				modeOptions = modeDescriptor.Options;

				// if we don't care about the trace listener, toss it now
				if ((modeOptions & ToolModeOptions.UseStartupTraceListener) == 0)
				{
					Log.RemoveStartupTraceListener();
				}

				// Read the XML configuration files
				if ((modeOptions & ToolModeOptions.XmlConfig) != 0)
				{
					using (UbtTracer.StartActiveSpan("XmlConfig.ReadConfigFiles()"))
					{
						FileReference? xmlConfigCache = arguments.GetFileReferenceOrDefault("-XmlConfigCache=", null);
						Utils.TryParseProjectFileArgument(arguments, logger, out FileReference? projectFile, false);
						XmlConfig.ReadConfigFiles(xmlConfigCache, projectFile?.Directory, logger);
					}

					XmlConfig.ApplyTo(options);
				}

				if (!options.UseIpv6)
				{
					HttpMessageHandlers.UseIpv6DnsResolving = false;
				}

				// Start prefetching the contents of the engine folder
				if ((modeOptions & ToolModeOptions.StartPrefetchingEngine) != 0)
				{
					using (UbtTracer.StartActiveSpan("FileMetadataPrefetch.QueueEngineDirectory()"))
					{
						FileMetadataPrefetch.QueueEngineDirectory();
					}
				}

				showTimeline = options.ShowTimeline;
				ConfigureLogging(options, modeDescriptor.BaseLogName);

				// Initialize the telemetry service
				if (!String.IsNullOrEmpty(options.TelemetrySession))
				{
					IsRecursive = true;
					SessionIdentifier = options.TelemetrySession;
				}
				else if (options.Recursive)
				{
					IsRecursive = true;
					string? parentSession = Environment.GetEnvironmentVariable("UnrealBuildTool_SessionId");
					if (!String.IsNullOrEmpty(parentSession))
					{
						SessionIdentifier = parentSession;
					}
				}

				using (UbtTracer.StartActiveSpan("AddTelemetry"))
				{
					TelemetryService.Get().AddTelemetryConfigProviders(options.TelemetryProviders.Concat(options.CmdTelemetryProviders));
					TelemetryService.Get().AddEndpointsFromConfig(logger);
				}

				// Create a UbtRun file
				try
				{
					DirectoryReference runsDir = DirectoryReference.Combine(Unreal.EngineDirectory, "Intermediate", "UbtRuns");
					Directory.CreateDirectory(runsDir.FullName);
					string moduleFileName = Process.GetCurrentProcess().MainModule?.FileName ?? "";
					if (!String.IsNullOrEmpty(moduleFileName))
					{
						moduleFileName = Path.GetFullPath(moduleFileName);
					}
					FileReference runFileTemp = FileReference.Combine(runsDir, $"{Environment.ProcessId}_{IoHash.Compute(Encoding.UTF8.GetBytes(moduleFileName.ToUpperInvariant()))}");
					File.WriteAllLines(runFileTemp.FullName, [moduleFileName]);
					runFile = runFileTemp;
				}
				catch
				{
				}

				// Set an environment variable for the current SessionIdentifier so scripts and recursive UBT actions can access
				if (String.IsNullOrEmpty(Environment.GetEnvironmentVariable("UnrealBuildTool_SessionId")))
				{
					Environment.SetEnvironmentVariable("UnrealBuildTool_SessionId", $"{SessionIdentifier}");
				}

				// Override the temp directory
				DirectoryReference? overrideTempDirectory = Unreal.OverrideTempDirectory(DirectoryReference.FromString(options.TempDirectory), logger);

				// Acquire a lock for this branch
				if ((modeOptions & ToolModeOptions.SingleInstance) != 0 && !options.NoMutex)
				{
					using (UbtTracer.StartActiveSpan("SingleInstanceMutex.Acquire()"))
					{
						string mutexName = GlobalSingleInstanceMutex.GetUniqueMutexForPath("UnrealBuildTool_Mutex", FileReference.FromString(Assembly.GetExecutingAssembly().Location));
						mutex = options.WaitMutex ? SingleInstanceMutex.Acquire(mutexName) : GlobalSingleInstanceMutex.AcquireNowOrThrow(mutexName);
					}
				}

				// Every instance shares the directory, so deleting it is only safe once this instance holds the single instance mutex, and only if requested
				if (overrideTempDirectory is not null && mutex is not null && options.DeleteTempDirectory)
				{
					logger.LogDebug("Temp directory '{Path}' will be deleted on exit", overrideTempDirectory);
					tempDirectory = overrideTempDirectory;
				}

				using (UbtTracer.StartActiveSpan("RegisterPlatforms"))
				{
					// Register all the build platforms
					if ((modeOptions & ToolModeOptions.BuildPlatforms) != 0)
					{
						using (UbtTracer.StartActiveSpan("UEBuildPlatform.RegisterPlatforms()"))
						{
							UEBuildPlatform.RegisterPlatforms(false, false, modeDescriptor.ModeType, argumentsArray, logger);
						}
					}
					if ((modeOptions & ToolModeOptions.BuildPlatformsHostOnly) != 0)
					{
						using (UbtTracer.StartActiveSpan("UEBuildPlatform.RegisterPlatforms()"))
						{
							UEBuildPlatform.RegisterPlatforms(false, true, modeDescriptor.ModeType, argumentsArray, logger);
						}
					}
					if ((modeOptions & ToolModeOptions.BuildPlatformsForValidation) != 0)
					{
						using (UbtTracer.StartActiveSpan("UEBuildPlatform.RegisterPlatforms()"))
						{
							UEBuildPlatform.RegisterPlatforms(true, false, modeDescriptor.ModeType, argumentsArray, logger);
						}
					}
				}

				// Create the appropriate handler
				IToolMode mode = (IToolMode)Activator.CreateInstance(modeDescriptor.ModeType)!;

				// Execute the mode
				mainScope.End();

				// Write the command line
				logger.LogDebug("Command line: {EnvironmentCommandLine}", Environment.CommandLine);

				//using ITimelineEvent ExecuteScope = Timeline.ScopeEvent(ModeType.Name);
				int result = ExecuteModeAsync(mode, arguments, logger).GetAwaiter().GetResult();
				s_applicationResult = (CompilationResult)result;
				return result;
			}
			catch (Exception ex)
			{
				ex.LogException(logger);
				// CompilationResultException is used to return a propagate a specific exit code after an error has occurred.
				s_applicationResult = ex.GetCompilationResult();
				return (int)s_applicationResult;
			}
			finally
			{
				// Cancel the prefetcher
				using (UbtTracer.StartActiveSpan("FileMetadataPrefetch.Stop()"))
				{
					try
					{
						FileMetadataPrefetch.Stop();
					}
					catch
					{
					}
				}

				// Uncomment this to output a file that contains all files that UBT has scanned.
				// Useful when investigating why UBT takes time.
				//DirectoryItem.WriteDebugFileWithAllEnumeratedFiles(@"c:\temp\AllFiles.txt");

				using (UbtTracer.StartActiveSpan("TelemetryService.FlushEvents"))
				{
					if (!IsRecursive)
					{
						TelemetryService.Get().RecordEvent(new TelemetryCompletedEvent(argumentsArray, StartTimeUtc, s_applicationResult, DateTime.UtcNow));
					}
					// Flush any remaining telemetry events
					TelemetryService.Get().FlushEvents();
				}

				Utils.LogWriteFileIfChangedActivity(logger);

				// Print out all the performance info
				bool showExecutionTime = modeOptions.HasFlag(ToolModeOptions.ShowExecutionTime);
				LogLevel executionLogLevel = showExecutionTime ? LogLevel.Information : LogLevel.Debug;
				LogLevel timelineLogLevel = showExecutionTime && showTimeline && s_applicationResult == CompilationResult.Succeeded ? LogLevel.Information : LogLevel.Debug;
				loggerSummaryExporter.LogLevel = timelineLogLevel;

				logger.Log(executionLogLevel, "");
				if (s_applicationResult == CompilationResult.Succeeded)
				{
					logger.Log(executionLogLevel, "Result: {ApplicationResult}", s_applicationResult);
				}
				else
				{
					logger.Log(executionLogLevel, "Result: Failed ({ApplicationResult})", s_applicationResult);
				}

				TimeSpan processTime = DateTime.UtcNow - StartTimeUtc;
				logger.Log(executionLogLevel, "Total execution time: {Time:0.00} seconds", processTime.TotalSeconds);

				// Write any trace logs
				ubtScope.Dispose();
				OpenTelemetrySupportInternal.UbtTracerProvider.Dispose();

				Log.DisableThreaded();

				// Make sure we flush the logs however we exit
				Trace.Close();

				// Delete the ubt run file
				if (runFile != null)
				{
					try
					{
						File.Delete(runFile.FullName);
					}
					catch
					{
					}
				}

				// Remove the the temp subdirectory. TempDirectory will only be set if running in single instance mode when Options.DeleteTempDirectory is enabled
				if (tempDirectory != null)
				{
					try
					{
						DirectoryReference.Delete(tempDirectory, true);
					}
					catch
					{
					}
				}

				// Report the final result to the terminal
				ProgressWriter.ReportProgramStatus(s_applicationResult);

				// Dispose of the mutex. Must be done last to ensure that another process does not startup and start trying to write to the same log file.
				mutex?.Dispose();
			}
		}

		/// <summary>
		/// Executes a mode, then disposes the Horde clients that its UBA executors created.
		/// </summary>
		/// <param name="mode">The mode to execute.</param>
		/// <param name="arguments">Command line arguments for the mode.</param>
		/// <param name="logger">Logger for output.</param>
		/// <returns>The exit code from the mode.</returns>
		private static async Task<int> ExecuteModeAsync(IToolMode mode, CommandLineArguments arguments, ILogger logger)
		{
			try
			{
				return await mode.ExecuteAsync(arguments, logger);
			}
			finally
			{
				// A Horde login still waiting for the browser would keep the process alive until it times out
				using (UbtTracer.StartActiveSpan("UBAHordeClientCache.DisposeClientsAsync()"))
				{
					try
					{
						await UBAHordeClientCache.Instance.DisposeClientsAsync();
					}
					catch (Exception ex)
					{
						logger.LogDebug(ex, "Unable to dispose Horde clients: {Message}", ex.Message);
					}
				}
			}
		}

		private static void ConfigureLogging(GlobalOptions options, string? baseLogName)
		{
			Log.BackupLogFiles = options.BackupLogFiles;
			Log.LogFileBackupCount = options.LogFileBackupCount;

			FileReference? defaultLogFile = null;
			if (baseLogName is not null)
			{
				baseLogName += ".txt";
				defaultLogFile = FileReference.Combine(UnrealBuildToolLogging.LogDirectory, baseLogName);
			}

			FileReference? logFile = options.LogFileName ?? defaultLogFile;

			// Create the log file, and flush the startup listener to it.
			if (!options.NoLog && logFile is not null)
			{
				TrySetLogFile(logFile);
			}
			else
			{
				Log.RemoveStartupTraceListener();
			}
		}

		private static void TrySetLogFile(FileReference logFile)
		{
			if (Log.OutputFile is null)
			{
				DirectoryReference.CreateDirectory(logFile.Directory);
				Log.AddFileWriter("DefaultLogTraceListener", logFile, allowNumericalSuffix: true);
			}
		}

		private static ModeDescriptor GetModeDescriptor<T>() where T : IToolMode<T>, new()
		{
			return new ModeDescriptor(T.Name, typeof(T), T.Options, T.BaseLogName);
		}

		private record class ModeDescriptor(string Name, Type ModeType, ToolModeOptions Options, string? BaseLogName);
	}
}
