// Copyright Epic Games, Inc. All Rights Reserved.
// This software is provided "as-is," without any express or implied warranty. 
// In no event shall the author, nor Epic Games, Inc. be held liable for any damages arising from the use of this software.
// This software will not be supported.
// Use at your own risk.
using System;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using System.Diagnostics;
using System.Reflection;
using EpicGames.Core;
using EpicGames.LogMatchers;
using EpicGames.OpenTelemetry.Exporters;
using System.IO;
using System.Collections.Generic;
using System.Text.Json;
using UnrealBuildBase;
using UnrealBuildBase.PluginAssemblies;
using Microsoft.Extensions.Logging;
using AutomationTool;
using OpenTelemetry;
using OpenTelemetry.Resources;
using OpenTelemetry.Trace;

namespace AutomationToolDriver
{
	/// <summary>
	/// Main entry point
	/// </summary>
	public partial class Program
	{
		/// <summary>
		/// Parses command line parameter.
		/// </summary>
		/// <param name="CurrentParam">Parameter</param>
		/// <param name="CurrentCommand">Recently parsed command</param>
		/// <param name="Logger">Logger for output</param>
		/// <returns>True if the parameter has been successfully parsed.</returns>
		private static void ParseParam(string CurrentParam, CommandInfo CurrentCommand, ILogger Logger)
		{
			if (AutomationToolCommandLine.IsParameterIgnored(CurrentParam))
			{
				return;
			}

			bool bGlobalParam = AutomationToolCommandLine.TrySetGlobal(CurrentParam);

			// Global value parameters, handled explicitly
			string Option_ScriptsForProject = "-ScriptsForProject";	// restrict game search directories to the the specified uproject
			string Option_ScriptDir = "-ScriptDir";					// additional search directory for .csproj files
			string Option_AutomationProjects = "-AutomationProject";// filter the found .csproj projects to build and load, specified as name1+name2+...+nameN
			string Option_Telemetry = "-Telemetry";
			string Option_WaitForStdStreams = "-WaitForStdStreams";

			// The parameter was not found in the list of global parameters, continue looking...
			if (CurrentParam.StartsWith(Option_ScriptsForProject + "=", StringComparison.InvariantCultureIgnoreCase))
			{
				if (AutomationToolCommandLine.IsSetUnchecked(Option_ScriptsForProject))
				{
					throw new Exception("The -ScriptsForProject argument may only be specified once");
				}

				string ProjectFileName = CurrentParam.Substring(CurrentParam.IndexOf('=') + 1).Replace("\"", "");
				FileReference ProjectReference = NativeProjectsBase.FindProjectFile(ProjectFileName, Logger);

				if (ProjectReference != null)
				{
					AutomationToolCommandLine.SetUnchecked(Option_ScriptsForProject, ProjectReference.FullName);
					Logger.LogDebug("Found project file: {0}", ProjectReference.FullName);
				}
				else if (Path.IsPathFullyQualified(ProjectFileName))
				{
					throw new Exception($"Project '{ProjectFileName}' does not exist");
				}
				else
				{
					throw new Exception($"Project '{ProjectFileName}' does not exist relative to any entries in *.uprojectdirs");
				}
			}
			else if (CurrentParam.StartsWith(Option_ScriptDir + "=", StringComparison.InvariantCultureIgnoreCase))
			{
				string ScriptDir = CurrentParam.Substring(CurrentParam.IndexOf('=') + 1);
				if (Directory.Exists(ScriptDir))
				{
					List<string> OutAdditionalScriptDirectories = (List<string>)AutomationToolCommandLine.GetValueUnchecked(Option_ScriptDir) ?? new List<string>();
					OutAdditionalScriptDirectories.Add(Path.GetFullPath(ScriptDir));
					AutomationToolCommandLine.SetUnchecked(Option_ScriptDir, OutAdditionalScriptDirectories);
					Logger.LogDebug("Found additional script dir: {0}", Path.GetFullPath(ScriptDir));
				}
				else
				{
					DirectoryReference ScriptDirReference = NativeProjectsBase.FindRelativeDirectoryReference(ScriptDir, Logger);

					if (ScriptDirReference != null)
					{
						List<string> OutAdditionalScriptDirectories = (List<string>)AutomationToolCommandLine.GetValueUnchecked(Option_ScriptDir) ?? new List<string>();
						OutAdditionalScriptDirectories.Add(ScriptDirReference.FullName);
						AutomationToolCommandLine.SetUnchecked(Option_ScriptDir, OutAdditionalScriptDirectories);
						Logger.LogDebug("Found additional script dir: {0}", ScriptDirReference.FullName);
					}
					else if (Path.IsPathFullyQualified(ScriptDir))
					{
						throw new Exception($"Specified ScriptDir doesn't exist: {ScriptDir}");
					}
					else
					{
						throw new Exception($"Specified ScriptDir doesn't exist relative to any entries in *.uprojectdirs: {ScriptDir}");
					}
				}
			}
			else if (CurrentParam.StartsWith(Option_AutomationProjects + "=", StringComparison.InvariantCultureIgnoreCase))
			{
				string AutomationProjectString = CurrentParam.Substring(CurrentParam.IndexOf('=') + 1);
				List<string> AutomationProjects = AutomationProjectString.Split("+".ToCharArray()).ToList();
				if (AutomationProjects.Count > 0)
				{
					AutomationToolCommandLine.SetUnchecked(Option_AutomationProjects, AutomationProjects);
				}
			}
			else if (CurrentParam.StartsWith(Option_Telemetry + "=", StringComparison.InvariantCultureIgnoreCase))
			{
				string TelemetryPath = CurrentParam.Substring(CurrentParam.IndexOf('=') + 1);
				AutomationToolCommandLine.SetUnchecked(Option_Telemetry, TelemetryPath);
			}
			else if (CurrentParam.StartsWith(Option_WaitForStdStreams + "=", StringComparison.InvariantCultureIgnoreCase))
			{
				string WaitTime = CurrentParam.Substring(CurrentParam.IndexOf('=') + 1);
				AutomationToolCommandLine.SetUnchecked(Option_WaitForStdStreams, WaitTime);
			}
			else if (CurrentParam.StartsWith("-"))
			{
				if (CurrentCommand != null)
				{
					CurrentCommand.Arguments.Add(CurrentParam.Substring(1));
				}
				else if (!bGlobalParam)
				{
					throw new Exception($"Unknown parameter {CurrentParam} in the command line that does not belong to any command.");
				}
			}
			else if (CurrentParam.Contains("="))
			{
				// Environment variable
				int ValueStartIndex = CurrentParam.IndexOf('=') + 1;
				string EnvVarName = CurrentParam.Substring(0, ValueStartIndex - 1);
				if (String.IsNullOrEmpty(EnvVarName))
				{
					throw new Exception($"Unable to parse environment variable that has no name. Error when parsing command line param {CurrentParam}");
				}
				string EnvVarValue = CurrentParam.Substring(ValueStartIndex);

				Logger.LogDebug($"SetEnvVar {EnvVarName}={EnvVarValue}");
				Environment.SetEnvironmentVariable(EnvVarName, EnvVarValue);
			}
		}

		private static string ParseString(string Key, string Value)
		{
			if (!String.IsNullOrEmpty(Key))
			{
				if (Value == "true" || Value == "false")
				{
					return "-" + Key;
				}
				else
				{
					string param = "-" + Key + "=";
					if (Value.Contains(" "))
					{
						param += "\"" + Value + "\"";
					}
					else
					{
						param += Value;
					}
					return param;
				}
			}
			else
			{
				return Value;
			}
		}

		private static string ParseList(string Key, JsonElement Value)
		{
			string param = "-" + Key + "=";
			bool bStart = true;
			foreach (JsonElement Val in Value.EnumerateArray())
			{
				if (!bStart)
				{
					param += "+";
				}
				// Elements that are not strings contribute nothing, which is what happened when this was
				// parsed into a List<object> and each element was cast with 'as string'
				if (Val.ValueKind == JsonValueKind.String)
				{
					param += Val.GetString();
				}
				bStart = false;
			}
			return param;
		}

		/// <param name="Value">Object whose properties become arguments</param>
		/// <param name="Arguments">Receives the arguments</param>
		/// <param name="ExcludeKey">Property to skip, if any</param>
		private static void ParseDictionary(JsonElement Value, List<string> Arguments, string ExcludeKey = null)
		{
			foreach (JsonProperty Pair in Value.EnumerateObject())
			{
				if (ExcludeKey != null && Pair.NameEquals(ExcludeKey))
				{
					continue;
				}

				// Numbers, nulls and false produce no argument. That is inherited behaviour rather than a
				// deliberate design: the previous implementation type-tested for string, bool, list and object
				// and silently ignored anything else.
				switch (Pair.Value.ValueKind)
				{
					case JsonValueKind.String:
						string StringValue = Pair.Value.GetString();
						if (!string.IsNullOrEmpty(StringValue))
						{
							Arguments.Add(ParseString(Pair.Name, StringValue));
						}
						break;

					case JsonValueKind.True:
						Arguments.Add("-" + Pair.Name);
						break;

					case JsonValueKind.Array:
						Arguments.Add(ParseList(Pair.Name, Pair.Value));
						break;

					case JsonValueKind.Object:
						string param = "-" + Pair.Name + "=\"";
						List<string> Args = new List<string>();
						ParseDictionary(Pair.Value, Args);
						bool bStart = true;
						foreach (string Arg in Args)
						{
							if (!bStart)
							{
								param += " ";
							}
							param += Arg.Replace("\"", "\'", StringComparison.Ordinal);
							bStart = false;
						}
						param += "\"";
						Arguments.Add(param);
						break;
				}
			}
		}

		private static void ParseProfile(ref string[] CommandLine)
		{
			// Find if there is a profile file to read
			string Profile = "";
			List<string> Arguments = new List<string>();
			for (int Index = 0; Index < CommandLine.Length; ++Index)
			{
				if (CommandLine[Index].StartsWith("-profile="))
				{
					Profile = CommandLine[Index].Substring(CommandLine[Index].IndexOf('=') + 1);
				}
				else
				{
					Arguments.Add(CommandLine[Index]);
				}
			}

			if (!string.IsNullOrEmpty(Profile))
			{
				if (File.Exists(Profile))
				{
					// Read as text to handle any BOM that's present
					using JsonDocument Document = JsonDocument.Parse(File.ReadAllText(Profile),
						new JsonDocumentOptions { AllowTrailingCommas = true, CommentHandling = JsonCommentHandling.Skip });

					if (!Document.RootElement.TryGetProperty("scripts", out JsonElement Scripts))
					{
						throw new Exception($"Profile '{Profile}' does not contain a 'scripts' array.");
					}

					foreach (JsonElement Script in Scripts.EnumerateArray())
					{
						// find if the command has been specified
						if (Script.TryGetProperty("script", out JsonElement ScriptNameValue)
							&& ScriptNameValue.ValueKind == JsonValueKind.String)
						{
							string ScriptName = ScriptNameValue.GetString();
							if (!string.IsNullOrEmpty(ScriptName) && !Arguments.Contains(ScriptName))
							{
								Arguments.Add(ScriptName);
							}
						}

						// 'script' names the command rather than one of its arguments, so it is not passed on
						ParseDictionary(Script, Arguments, "script");
					}
				}
			}

			CommandLine = Arguments.ToArray();
		}
		static partial void RegisterGlobalOptions(Dictionary<string, string> Options);

		/// <summary>
		/// Parse the command line and create a list of commands to execute.
		/// </summary>
		/// <param name="Arguments">Command line</param>
		/// <param name="Logger">Logger for output</param>
		public static void ParseCommandLine(string[] Arguments, ILogger Logger)
		{
			var GlobalOptions = new Dictionary<string, string>(StringComparer.InvariantCultureIgnoreCase)
			{
				{"-Verbose", "Enables verbose logging"},
				{"-VeryVerbose", "Enables very verbose logging"},
				{"-TimeStamps", ""},
				{"-Submit", "Allows UAT command to submit changes"},
				{"-NoSubmit", "Prevents any submit attempts"},
				{"-NoP4", "Disables Perforce functionality {default if not run on a build machine}"},
				{"-P4", "Enables Perforce functionality {default if run on a build machine}"},
				{"-IgnoreDependencies", ""},
				{"-Help", "Displays help"},
				{"-List", "Lists all available commands"},
				{"-NoKill", "Does not kill any spawned processes on exit"},
				{"-UTF8Output", "Deprecated and ignored. UTF-8 output is always enabled"},
				{"-AllowStdOutLogVerbosity", ""},
				{"-NoAutoSDK", ""},
				{"-CompileOnly", "Run without a command to compile all out-of-date script modules."},
				{"-CleanScriptModules", "Delete the build output and intermediate files of every script module and of the projects they reference, so that they are rebuilt from scratch. Without a command, it only cleans."},
				{"-CheckScriptModuleConflicts", "Report which script module dependencies are shared and which each script module loads privately, then exit. Fails on a conflict with the host or the platform that is not allowed, a script module that would be loaded twice, or a dependency a script module cannot load itself."},
				{"-Compile", "Force all script modules to be compiled"},
				{"-NoCompile", "Do not attempt to compile any script modules - attempts to run with whatever is up to date" },
				{"-IgnoreBuildRecords", "Ignore build records (Intermediate/ScriptModule/ProjectName.json) files when determining if script modules are up to date" },
				{"-UseLocalBuildStorage", @"Allows you to use local storage for your root build storage dir {default of P:\Builds {on PC} is changed to Engine\Saved\LocalBuilds}. Used for local testing."},
				{"-WaitForDebugger", "Waits for a debugger to be attached, and breaks once debugger successfully attached."},
				{"-BuildMachine", "" },
				{"-WaitForUATMutex", "" },
				{"-WaitForStdStreams", "Time in milliseconds to wait for std streams to close in child processes." }
			};
			RegisterGlobalOptions(GlobalOptions);
			AutomationToolCommandLine = new ParsedCommandLine(
				GlobalOptions,
				new HashSet<string>(StringComparer.InvariantCultureIgnoreCase) { "-msbuild-verbose", "-NoCompileUAT" }
			);

			ParseProfile(ref Arguments);

			Logger.LogInformation("Parsing command line: {CommandLine}", CommandLine.FormatCommandLine(Arguments));

			CommandInfo CurrentCommand = null;
			for (int Index = 0; Index < Arguments.Length; ++Index)
			{
				// Guard against empty arguments passed as "" on the command line
				string Param = Arguments[Index];
				if(Param.Length > 0) 
				{
					if (Param.StartsWith("-") || Param.Contains("="))
					{
						ParseParam(Arguments[Index], CurrentCommand, Logger);
					}
					else
					{
						CurrentCommand = new CommandInfo(Arguments[Index]);
						AutomationToolCommandLine.CommandsToExecute.Add(CurrentCommand);
					}
				}
			}

			// Validate
			var Result =
				AutomationToolCommandLine.CommandsToExecute.Count > 0 ||
				AutomationToolCommandLine.IsSetGlobal("-Help") ||
				AutomationToolCommandLine.IsSetGlobal("-List") ||
				AutomationToolCommandLine.IsSetGlobal("-CompileOnly") ||
				AutomationToolCommandLine.IsSetGlobal("-CleanScriptModules") ||
				AutomationToolCommandLine.IsSetGlobal("-CheckScriptModuleConflicts");
			if (AutomationToolCommandLine.CommandsToExecute.Count > 0)
			{
				Logger.LogDebug("Found {NumScripts} scripts to execute:", AutomationToolCommandLine.CommandsToExecute.Count);
				foreach (CommandInfo Command in AutomationToolCommandLine.CommandsToExecute)
				{
					Logger.LogDebug("  {Command}", Command.ToString());
				}
			}
			else if (!Result)
			{
				throw new Exception("Failed to find scripts to execute in the command line params.");
			}
			if (AutomationToolCommandLine.IsSetGlobal("-NoP4") && AutomationToolCommandLine.IsSetGlobal("-P4"))
			{
				throw new Exception("'-NoP4' and '-P4' can't be set simultaneously.");
			}
			if (AutomationToolCommandLine.IsSetGlobal("-NoSubmit") && AutomationToolCommandLine.IsSetGlobal("-Submit"))
			{
				throw new Exception("'-NoSubmit' and '-Submit' can't be set simultaneously.");
			}
		}

		static ParsedCommandLine AutomationToolCommandLine;

		/// <summary>
		/// Main entry point
		/// </summary>
		/// <remarks>Do not add [STAThread] here. It will cause deadlocks in platform automation code.</remarks>
		public static async Task<int> Main(string[] Arguments)
		{
			ILogger Logger = Log.Logger;

			// Initialize the log system, buffering the output until we can create the log file
			Log.AddStartupTraceListener();
			Logger.LogInformation("Starting AutomationTool...");

			// Populate AutomationToolCommandLine and CommandsToExecute
			try
			{
				ParseCommandLine(Arguments, Logger);
			}
			catch (Exception Ex)
			{
				Logger.LogError(Ex, "ERROR: " + Ex.Message);
				return (int)ExitCode.Error_Arguments;
			}

			// Wait for a debugger to be attached
			if (AutomationToolCommandLine.IsSetGlobal("-WaitForDebugger"))
			{
				Console.WriteLine("Waiting for debugger to be attached...");
				while (Debugger.IsAttached == false)
				{
					Thread.Sleep(100);
				}
				Debugger.Break();
			}

			Stopwatch Timer = Stopwatch.StartNew();

			// Ensure UTF-8 output is respected, since we are initializing logging early in the program.
			try
			{
				Console.OutputEncoding = System.Text.Encoding.Default;
			}
			catch (Exception)
			{
			}

			// Parse the log level argument
			if (AutomationToolCommandLine.IsSetGlobal("-Verbose"))
			{
				Log.OutputLevel = LogEventType.Verbose;
			}
			if (AutomationToolCommandLine.IsSetGlobal("-VeryVerbose"))
			{
				Log.OutputLevel = LogEventType.VeryVerbose;
			}

			// Configure log timestamps
			Log.IncludeTimestamps = AutomationToolCommandLine.IsSetGlobal("-Timestamps");

			Log.EventParser.AddMatchers(LogMatcherCollections.UBTMatchers);

			// Warned about here rather than at the point of use because it no longer has one.
			if (AutomationToolCommandLine.IsSetGlobal("-UTF8Output"))
			{
				Logger.LogWarning("-UTF8Output is deprecated and can be removed. UTF-8 output is always enabled.");
			}

			// when running frmo RunUAT.sh (Mac/Linux) we need to install a Ctrl-C handler, or hitting Ctrl-C from a terminal
			// can leave dotnet process in a zombie state (some order of process destruction is failing)
			// by putting this in, the Ctrl-C may not be handled immediately, but it shouldn't leave a zombie process
			if (OperatingSystem.IsMacOS() || OperatingSystem.IsLinux())
			{
				Console.CancelKeyPress += delegate
				{
					Console.WriteLine("AutomationTool: Ctrl-C pressed. Exiting...");
				};
			}

			// Enter the main program section
			ExitCode ReturnCode = ExitCode.Error_Unknown;
			try
			{
				// Set the working directory to the Unreal root directory
				DirectoryReference.SetCurrentDirectory(Unreal.RootDirectory);

				// Override the temp directory
				Unreal.OverrideTempDirectory(logger: Logger);

				// Ensure we can resolve any external assemblies as necessary.
				DirectoryReference AutomationToolLocation = new DirectoryReference(Path.GetDirectoryName(Assembly.GetEntryAssembly().Location));
				AssemblyUtils.InstallRecursiveAssemblyResolver(AutomationToolLocation.FullName);

				// Log the operating environment. Since we usually compile to AnyCPU, we may be executed using different system paths under WOW64.
				Logger.LogDebug("Running on {Platform} as a {Bitness}-bit process.", RuntimePlatform.Current.ToString(), Environment.Is64BitProcess ? 64 : 32);
				Logger.LogDebug("CWD={Cwd}", Environment.CurrentDirectory);

				// Log the application version
				FileVersionInfo Version = AssemblyUtils.ExecutableVersion;
				Logger.LogDebug("{ProductName} ver. {ProductVersion}", Version.ProductName, Version.ProductVersion);

				bool bWaitForUATMutex = AutomationToolCommandLine.IsSetGlobal("-WaitForUATMutex");

				// Don't allow simultaneous execution of AT (in the same branch)
				ReturnCode = await ProcessSingleton.RunSingleInstanceAsync(MainProc, bWaitForUATMutex, Log.Logger);
			}
			catch (Exception Ex)
			{
				Logger.LogError(Ex, "Unhandled exception: {Message}", ExceptionUtils.FormatException(Ex));
			}
			finally
			{
				// If there was an error before a log writer was attached, do so now
				if (!Log.HasFileWriter() && ReturnCode != ExitCode.Success)
				{
					FileReference errorLogFile = FileReference.Combine(Unreal.WritableEngineDirectory, "Programs", "AutomationTool", "Saved", "Logs", "ErrorLog.txt");
					Log.AddFileWriterWithoutBackup("UnhandledFileLogListener", errorLogFile);
					Logger.LogInformation("AutomationTool encountered an error before a log file was set, see '{File}' for more details", errorLogFile.FullName);
				}

				// Write the exit code
				Logger.LogInformation("AutomationTool executed for {Time}", Timer.Elapsed.ToString("h'h 'm'm 's's'"));
				Logger.LogInformation("AutomationTool exiting with ExitCode={ExitCode} ({ExitReason})", (int)ReturnCode, ReturnCode);

				// Can't use NoThrow here because the code logs exceptions. We're shutting down logging!
				Trace.Close();
			}
			return (int)ReturnCode;
		}

		static async Task<ExitCode> MainProc()
		{
			ILogger Logger = Log.Logger;

			using TracerProvider TracerProvider = Sdk.CreateTracerProviderBuilder()
				.AddSource("AutomationTool")
				.ConfigureResource(Resource =>
					Resource.AddService(
						serviceName: "AutomationTool",
						serviceVersion: "1.0.0"))
				.TryAddJsonExporter()
				.Build();
			Tracer Tracer = TracerProvider.GetTracer("AutomationTool");

			// Help without a command describes AutomationTool itself, so it needs neither the platforms nor the script modules
			if (AutomationToolCommandLine.CommandsToExecute.Count == 0 && AutomationToolCommandLine.IsSetGlobal("-Help"))
			{
				Automation.DisplayHelp(AutomationToolCommandLine.GlobalParameters);
				return ExitCode.Success;
			}

			GlobalCommandLine.Initialize(AutomationToolCommandLine);
			Automation.InitializeIsBuildMachine();

			// Before the script modules are built, so that one that references a platform SDK's assemblies is built against the
			// SDK this run uses: setting up AutoSDK, or a project's own SDK version, sets the variables that locate it
			if (!Automation.InitializePlatforms())
			{
				return ExitCode.Error_Unknown;
			}

			Logger.LogInformation("Initializing script modules...");
			Stopwatch Timer = Stopwatch.StartNew();
			string ScriptsForProject = (string)AutomationToolCommandLine.GetValueUnchecked("-ScriptsForProject");
			List<string> AdditionalScriptDirs = (List<string>) AutomationToolCommandLine.GetValueUnchecked("-ScriptDir");
			List<string> AutomationProjects = (List<string>) AutomationToolCommandLine.GetValueUnchecked("-AutomationProject");
			bool bForceCompile = AutomationToolCommandLine.IsSetGlobal("-Compile");
			bool bNoCompile = AutomationToolCommandLine.IsSetGlobal("-NoCompile");
			bool bUseBuildRecords = !AutomationToolCommandLine.IsSetGlobal("-IgnoreBuildRecords");
			List<CommandInfo> Commands = AutomationToolCommandLine.IsSetGlobal("-List")
				? null
				: AutomationToolCommandLine.CommandsToExecute;

			if (AutomationToolCommandLine.IsSetGlobal("-CleanScriptModules"))
			{
				// On its own this only cleans. Anything else asked for rebuilds as usual, since the outputs it would
				// have found up to date are gone, which rules out -NoCompile.
				bool bOnlyClean = AutomationToolCommandLine.CommandsToExecute.Count == 0 &&
					!AutomationToolCommandLine.IsSetGlobal("-CompileOnly") &&
					!AutomationToolCommandLine.IsSetGlobal("-List") &&
					!AutomationToolCommandLine.IsSetGlobal("-CheckScriptModuleConflicts");
				if (bNoCompile && !bOnlyClean)
				{
					Logger.LogError("-CleanScriptModules with -NoCompile can only be run on its own, since nothing would rebuild the script modules it deletes");
					return ExitCode.Error_Arguments;
				}

				// The running application's directory holds the host's own copies of the assemblies script modules
				// reference, so nothing may delete it.
				DirectoryReference HostDirectory = new FileReference(Assembly.GetEntryAssembly()!.Location).Directory;
				bool bCleaned = CompileScriptModule.CleanScriptModules(Rules.RulesFileType.AutomationModule, ScriptsForProject, AdditionalScriptDirs, AutomationProjects, [HostDirectory], Logger);
				if (bOnlyClean)
				{
					// This returns before Automation.ProcessAsync, which is where the log file is otherwise created, so
					// it creates the same one here.
					Automation.InitializeCommandEnvironmentAndLogFile();
					return bCleaned ? ExitCode.Success : ExitCode.Error_Unknown;
				}
				if (!bCleaned)
				{
					return ExitCode.Error_Unknown;
				}
			}

			bool bBuildSuccess;
			HashSet<FileReference> ScriptModuleAssemblyPaths;
			using (Tracer.StartActiveSpan("ScriptCompile"))
			{
				ScriptModuleAssemblyPaths = CompileScriptModule.InitializeScriptModules(
					Rules.RulesFileType.AutomationModule,
					ScriptsForProject,
					AdditionalScriptDirs,
					AutomationProjects,
					bForceCompile,
					bNoCompile,
					bUseBuildRecords,
					out bBuildSuccess,
					Logger);
			}

			if (!bBuildSuccess)
			{
				return ExitCode.Error_Unknown;
			}

			// when the engine is installed, or UAT is invoked with -NoCompile, we expect to find at least one script module
			if (ScriptModuleAssemblyPaths.Count == 0)
			{
				throw new Exception("Found no script module records.");
			}

			// Work out which assemblies the script modules disagree about, before any of them is loaded. Nothing
			// acts on the result yet, and the analysis reads every module's dependency file and a file per
			// dependency, so it only runs when asked for.
			if (AutomationToolCommandLine.IsSetGlobal("-CheckScriptModuleConflicts"))
			{
				// This returns before Automation.ProcessAsync, which is where the log file is otherwise created, so
				// it creates the same one here.
				Automation.InitializeCommandEnvironmentAndLogFile();

				using (Tracer.StartActiveSpan("PluginAssemblyGraph"))
				{
					// The trusted platform assemblies are the ones the default load context binds itself, such as
					// the shared frameworks', so they are compared against like the host's own.
					string[] PlatformAssemblies = ((string)AppContext.GetData("TRUSTED_PLATFORM_ASSEMBLIES") ?? String.Empty)
						.Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries);

					// Conflicts with the host that cannot be reconciled yet. Each pins only the version script modules
					// use, so that the host's copy can be updated without changing the entry, while any other version on
					// the script module side still fails the check.
					AllowedHostConflict[] AllowedHostConflicts =
					[
						// MySql.Data 6.10.9, used by Gauntlet and LowLevelTests, depends on this version, which the Windows
						// Desktop framework supersedes. Later versions of MySql.Data depend on the framework's version, but
						// need a newer Google.Protobuf than the host's.
						new AllowedHostConflict("System.Security.Permissions", new Version(4, 0, 0, 0), "4.4.1"),
					];

					PluginAssemblyGraph AssemblyGraph = PluginAssemblyGraph.Create(
						ScriptModuleAssemblyPaths,
						new FileReference(Assembly.GetEntryAssembly()!.Location),
						PlatformAssemblies.Select(x => new FileReference(x)),
						AllowedHostConflicts);
					bool bFoundConflicts = AssemblyGraph.LogFindings(Logger, asErrors: true);
					Logger.LogInformation("");
					Logger.LogInformation("Checked {NumModules} script modules: {NumShared} shared assemblies, {NumConflicts} conflicting, {NumPrivate} script modules loading assemblies privately.",
						ScriptModuleAssemblyPaths.Count, AssemblyGraph.SharedAssemblies.Count, AssemblyGraph.Conflicts.Count, AssemblyGraph.PrivateAssemblies.Count);
					return bFoundConflicts ? ExitCode.Error_Unknown : ExitCode.Success;
				}
			}

			Logger.LogInformation("Total script module initialization time: {InitTime:0.00} s.", Timer.Elapsed.TotalSeconds);
			return await Automation.ProcessAsync(AutomationToolCommandLine, ScriptModuleAssemblyPaths, Tracer);
		}
	}
}
