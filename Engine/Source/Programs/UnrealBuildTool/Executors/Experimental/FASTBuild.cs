// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// This is an experimental integration and requires custom FASTBuild binaries available in Engine/Extras/ThirdPartyNotUE/FASTBuild
// Currently only Windows, Mac, iOS and tvOS targets are supported.

///////////////////////////////////////////////////////////////////////////
// Copyright 2018 Yassine Riahi and Liam Flookes. Provided under a MIT License, see license file on github.
// Used to generate a fastbuild .bff file from UnrealBuildTool to allow caching and distributed builds.
///////////////////////////////////////////////////////////////////////////
// Modified by Nick Edwards @ Sumo Digital to implement support for building on
// MacOS for MacOS, iOS and tvOS targets. Includes RiceKab's alterations for
// providing 4.21 support (https://gist.github.com/RiceKab/60d7dd434afaab295d1c21d2fe1981b0)
///////////////////////////////////////////////////////////////////////////

using System.Collections;
using System.Diagnostics;
using System.Runtime.Versioning;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{

	///////////////////////////////////////////////////////////////////////

	internal static class VCEnvironmentFastbuildExtensions
	{
		/// <summary>
		/// This replaces the VCToolPath64 readonly property that was available in 4.19 . Note that GetVCToolPath64
		/// is still used internally, but the property for it is no longer exposed.
		/// </summary>
		/// <param name="vcEnv"></param>
		/// <returns></returns>
		public static DirectoryReference GetToolPath(this VCEnvironment vcEnv)
		{
			return vcEnv.CompilerPath.Directory;
		}

		/// <summary>
		/// This replaces the InstallDir readonly property that was available in 4.19.
		///
		///
		/// </summary>
		/// <param name="vcEnv"></param>
		/// <returns></returns>
		public static DirectoryReference GetVCInstallDirectory(this VCEnvironment vcEnv)
		{
			// TODO: Check registry values before moving up ParentDirectories (as in 4.19)
			return vcEnv.ToolChainDir.ParentDirectory!.ParentDirectory!.ParentDirectory!;
		}
	}

	///////////////////////////////////////////////////////////////////////

	internal enum FASTBuildCacheMode
	{
		ReadWrite, // This machine will both read and write to the cache
		ReadOnly,  // This machine will only read from the cache, use for developer machines when you have centralized build machines
		WriteOnly, // This machine will only write from the cache, use for build machines when you have centralized build machines
	}

	///////////////////////////////////////////////////////////////////////

	sealed class FASTBuild : ActionExecutor
	{
		/// <summary>
		/// Executor to use for local actions
		/// </summary>
		readonly UBAExecutor _localExecutor;

		public static readonly string DefaultExecutableBasePath = Path.Combine(Unreal.EngineDirectory.FullName, "Extras", "ThirdPartyNotUE", "FASTBuild");

		//////////////////////////////////////////
		// Tweakables

		/////////////////
		// Executable

		/// <summary>
		/// Used to specify the location of fbuild.exe if the distributed binary isn't being used
		/// </summary>
		[XmlConfigFile]
		public static string? FBuildExecutablePath = null;

		/////////////////
		// Distribution

		/// <summary>
		/// Controls network build distribution
		/// </summary>
		[XmlConfigFile(Name = "bEnableDistribution")]
		public static bool EnableDistribution = true;

		/// <summary>
		/// Used to specify the location of the brokerage. If null, FASTBuild will fall back to checking FASTBUILD_BROKERAGE_PATH
		/// </summary>
		[XmlConfigFile]
		public static string? FBuildBrokeragePath = null;

		/// <summary>
		/// Used to specify the FASTBuild coordinator IP or network name. If null, FASTBuild will fall back to checking FASTBUILD_COORDINATOR
		/// </summary>
		[XmlConfigFile]
		public static string? FBuildCoordinator = null;

		/////////////////
		// Caching

		/// <summary>
		/// Controls whether to use caching at all. CachePath and FASTCacheMode are only relevant if this is enabled.
		/// </summary>
		[XmlConfigFile(Name = "bEnableCaching")]
		public static bool EnableCaching = true;

		/// <summary>
		/// Cache access mode - only relevant if <see cref="EnableCaching"/> is true;
		/// </summary>
		[XmlConfigFile]
		public static FASTBuildCacheMode CacheMode = FASTBuildCacheMode.ReadOnly;

		/// <summary>
		/// Used to specify the location of the cache. If null, FASTBuild will fall back to checking FASTBUILD_CACHE_PATH
		/// </summary>
		[XmlConfigFile]
		public static string? FBuildCachePath = null;

		/////////////////
		// Misc Options

		/// <summary>
		/// Whether to force remote
		/// </summary>
		[XmlConfigFile(Name = "bForceRemote")]
		public static bool ForceRemote = false;

		/// <summary>
		/// Whether to stop on error
		/// </summary>
		[XmlConfigFile(Name = "bStopOnError")]
		public static bool StopOnError = false;

		/// <summary>
		/// Which MSVC CRT Redist version to use
		/// </summary>
		[XmlConfigFile]
		public static string MsvcCRTRedistVersion = "";

		/// <summary>
		/// Which MSVC Compiler version to use
		/// </summary>
		[XmlConfigFile]
		public static string CompilerVersion = "";
		//////////////////////////////////////////

		/// <summary>
		/// Constructor
		/// </summary>
		public FASTBuild(BuildConfiguration buildConfiguration, ILogger logger, IEnumerable<TargetDescriptor> targetDescriptors)
			: base(logger)
		{
			XmlConfig.ApplyTo(this);

			UnrealBuildAcceleratorConfig config = UBAExecutor.GetAppliedConfig(targetDescriptors);

			// Disable remote, as this is intended as a local executor.
			config.DisableRemote = true;

			// We always use the UBA executor, but we disable detouring to mirror legacy behaviour if the config disables it.
			if (!buildConfiguration.AllowUBA)
			{
				config.AllowDetour = false;
			}
			_localExecutor = new UBAExecutor(
				config,
				buildConfiguration.MaxParallelActions,
				buildConfiguration.AllCores,
				buildConfiguration.CompactOutput,
				logger,
				targetDescriptors);
		}

		internal const string ExecutorName = "FASTBuild";

		public override string Name => ExecutorName;

		public static string GetExecutableName()
		{
			return Path.GetFileName(GetExecutablePath())!;
		}

		public static string? GetExecutablePath()
		{
			if (String.IsNullOrEmpty(FBuildExecutablePath))
			{
				string? envPath = Environment.GetEnvironmentVariable("FASTBUILD_EXECUTABLE_PATH");
				if (!String.IsNullOrEmpty(envPath))
				{
					FBuildExecutablePath = envPath;
				}
			}

			return FBuildExecutablePath;
		}

		public static string? GetCachePath()
		{
			if (String.IsNullOrEmpty(FBuildCachePath))
			{
				string? envPath = Environment.GetEnvironmentVariable("FASTBUILD_CACHE_PATH");
				if (!String.IsNullOrEmpty(envPath))
				{
					FBuildCachePath = envPath;
				}
			}

			return FBuildCachePath;
		}

		public static string? GetBrokeragePath()
		{
			if (String.IsNullOrEmpty(FBuildBrokeragePath))
			{
				string? envPath = Environment.GetEnvironmentVariable("FASTBUILD_BROKERAGE_PATH");
				if (!String.IsNullOrEmpty(envPath))
				{
					FBuildBrokeragePath = envPath;
				}
			}

			return FBuildBrokeragePath;
		}

		public static string? GetCoordinator()
		{
			if (String.IsNullOrEmpty(FBuildCoordinator))
			{
				string? envPath = Environment.GetEnvironmentVariable("FASTBUILD_COORDINATOR");
				if (!String.IsNullOrEmpty(envPath))
				{
					FBuildCoordinator = envPath;
				}
			}

			return FBuildCoordinator;
		}

		public static bool IsAvailable(ILogger logger)
		{
			string? executablePath = GetExecutablePath();
			if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Mac)
			{
				if (String.IsNullOrEmpty(executablePath))
				{
					FBuildExecutablePath = Path.Combine(DefaultExecutableBasePath, BuildHostPlatform.Current.Platform.ToString(), "FBuild");
				}
			}
			else if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64)
			{
				if (String.IsNullOrEmpty(executablePath))
				{
					FBuildExecutablePath = Path.Combine(DefaultExecutableBasePath, BuildHostPlatform.Current.Platform.ToString(), "FBuild.exe");
				}
			}
			else
			{
				// Linux is not supported yet. Win32 likely never.
				return false;
			}

			// UBT is faster than FASTBuild for local only builds, so only allow FASTBuild if the environment is fully set up to use FASTBuild.
			// That's when the FASTBuild coordinator or brokerage folder is available.
			// On Mac the latter needs the brokerage folder to be mounted, on Windows the brokerage env variable has to be set or the path specified in UBT's config
			string? coordinator = GetCoordinator();
			if (String.IsNullOrEmpty(coordinator))
			{
				string? brokeragePath = GetBrokeragePath();
				if (String.IsNullOrEmpty(brokeragePath) || !Directory.Exists(brokeragePath))
				{
					return false;
				}
			}

			if (!String.IsNullOrEmpty(FBuildExecutablePath))
			{
				if (File.Exists(FBuildExecutablePath))
				{
					return true;
				}

				logger.LogWarning("FBuildExecutablePath '{FBuildExecutablePath}' doesn't exist! Attempting to find executable in PATH.", FBuildExecutablePath);
			}

			// Get the name of the FASTBuild executable.
			string fbuildExecutableName = GetExecutableName();

			// Search the path for it
			string? pathVariable = Environment.GetEnvironmentVariable("PATH");
			if (pathVariable != null)
			{
				foreach (string searchPath in pathVariable.Split(Path.PathSeparator))
				{
					try
					{
						string potentialPath = Path.Combine(searchPath, fbuildExecutableName);
						if (File.Exists(potentialPath))
						{
							FBuildExecutablePath = potentialPath;
							return true;
						}
					}
					catch (ArgumentException)
					{
						// PATH variable may contain illegal characters; just ignore them.
					}
				}
			}

			logger.LogError("FASTBuild disabled. Unable to find any executable to use.");
			return false;
		}

		private TelemetryExecutorEvent? _telemetryEvent;

		/// <inheritdoc/>
		public override TelemetryExecutorEvent? GetTelemetryEvent() => _telemetryEvent ?? _localExecutor.GetTelemetryEvent();

		//////////////////////////////////////////
		// Action Helpers

		private readonly Dictionary<LinkedAction, long>  _actionToId = [];
		private long _actionIdIndex = 0;

		private long GetActionID(LinkedAction action)
		{
			if (!_actionToId.TryGetValue(action, out long value))
			{
				value = ++_actionIdIndex;
				_actionToId.Add(action, value);
			}
			return value;
		}

		private string ActionToActionString(LinkedAction action)
		{
			return ActionToActionString(GetActionID(action));
		}

		private static string ActionToActionString(long uniqueId)
		{
			return $"Action_{uniqueId}";
		}

		private static string ActionToDependencyString(long uniqueId, string statusDescription, string? commandDescription = null, ActionType? actionType = null)
		{
			string? extraInfoString = null;
			if ((commandDescription != null) && String.IsNullOrEmpty(commandDescription))
			{
				extraInfoString = commandDescription;
			}
			else if (actionType != null)
			{
				extraInfoString = actionType.Value.ToString();
			}

			if ((extraInfoString != null) && !String.IsNullOrEmpty(extraInfoString))
			{
				extraInfoString = $" ({extraInfoString})";
			}

			return $"\t\t'{ActionToActionString(uniqueId)}', ;{statusDescription}{extraInfoString}";
		}

		private string ActionToDependencyString(LinkedAction action)
		{
			return ActionToDependencyString(GetActionID(action), action.StatusDescription, action.CommandDescription, action.ActionType);
		}

		private readonly HashSet<string> _forceLocalCompileModules = ["Module.ProxyLODMeshReduction"];

		private readonly HashSet<string> _forceOverwriteCompilerOptionModules =
		[
			"Module.USDStageImporter",
			"Module.USDUtilities",
			"Module.UnrealUSDWrapper",
			"Module.USDStage",
			"Module.USDSchemas",
			"Module.GeometryCacheUSD",
			"Module.USDStageEditorViewModels",
			"Module.USDTests",
			"Module.USDStageEditor",
			"Module.USDExporter"
		];

		private enum FBBuildType
		{
			Windows,
			Apple
		}

		private FBBuildType _buildType = FBBuildType.Windows;

		private static readonly Tuple<string, Func<LinkedAction, string>, FBBuildType>[] s_buildTypeSearchParams =
		[
			Tuple.Create<string, Func<LinkedAction, string>, FBBuildType>
			(
				"Xcode",
				action => action.CommandArguments,
				FBBuildType.Apple
			),
			Tuple.Create<string, Func<LinkedAction, string>, FBBuildType>
			(
				"apple",
#pragma warning disable CA1308 // Normalize strings to uppercase - external command may be case-sensitive
				action => action.CommandArguments.ToLowerInvariant(),
#pragma warning restore CA1308
				FBBuildType.Apple
			),
			Tuple.Create<string, Func<LinkedAction, string>, FBBuildType>
			(
				"/bin/sh",
#pragma warning disable CA1308 // Normalize strings to uppercase - external command may be case-sensitive
				action => action.CommandPath.FullName.ToLowerInvariant(),
#pragma warning restore CA1308
				FBBuildType.Apple
			),
			Tuple.Create<string, Func<LinkedAction, string>, FBBuildType>
			(
				"Windows",		// Not a great test
				action => action.CommandPath.FullName,
				FBBuildType.Windows
			),
			Tuple.Create<string, Func<LinkedAction, string>, FBBuildType>
			(
				"Microsoft",	// Not a great test
				action => action.CommandPath.FullName,
				FBBuildType.Windows
			),
			Tuple.Create<string, Func<LinkedAction, string>, FBBuildType>
			(
				"Win64",
				action => action.CommandPath.FullName,
				FBBuildType.Windows
			),
		];

		private bool DetectBuildType(IEnumerable<LinkedAction> actions, ILogger logger)
		{
			foreach (LinkedAction action in actions)
			{
				foreach (Tuple<string, Func<LinkedAction, string>, FBBuildType> buildTypeSearchParam in s_buildTypeSearchParams)
				{
					if (buildTypeSearchParam.Item3.Equals(FBBuildType.Apple) &&
						(buildTypeSearchParam.Item2(action).Contains("Win64", StringComparison.OrdinalIgnoreCase) ||
						buildTypeSearchParam.Item2(action).Contains("X64", StringComparison.OrdinalIgnoreCase)))
					{
						continue;
					}
					if (buildTypeSearchParam.Item2(action).Contains(buildTypeSearchParam.Item1, StringComparison.Ordinal))
					{
						_buildType = buildTypeSearchParam.Item3;
						logger.LogInformation("Detected build type as {Type} from '{From}' using search term '{Term}'", buildTypeSearchParam.Item3.ToString(), buildTypeSearchParam.Item2(action), buildTypeSearchParam.Item1);
						return true;
					}
				}
			}

			logger.LogError("Couldn't detect build type from actions! Unsupported platform?");
			foreach (LinkedAction action in actions)
			{
				PrintActionDetails(action, logger);
			}
			return false;
		}

		private bool IsMSVC() { return _buildType == FBBuildType.Windows; }
		private bool IsApple() { return _buildType == FBBuildType.Apple; }

		private string GetCompilerName()
		{
			switch (_buildType)
			{
				default:
				case FBBuildType.Windows: return "UECompiler";
				case FBBuildType.Apple: return "UEAppleCompiler";
			}
		}

		/// <inheritdoc/>
		[SupportedOSPlatform("windows")]
		public override async Task<bool> ExecuteActionsAsync(IEnumerable<LinkedAction> actions, ILogger logger)
		{
			if (!actions.Any())
			{
				return true;
			}

			IEnumerable<LinkedAction> compileActions = actions.Where(action => action.ActionType == ActionType.Compile && action.CanExecuteRemotely && action.CanExecuteRemotelyWithSNDBS);
			if (compileActions.Any() && DetectBuildType(compileActions, logger))
			{
				DateTime startTimeUTC = DateTime.UtcNow;
				string fastBuildFilePath = Path.Combine(Unreal.EngineDirectory.FullName, "Intermediate", "Build", "fbuild.bff");
				if (!CreateBffFile(actions, fastBuildFilePath, logger))
				{
					return false;
				}

				bool result = ExecuteBffFile(fastBuildFilePath, logger);
				_telemetryEvent = new TelemetryExecutorEvent(Name, startTimeUTC, result, actions.Count(), -1, -1, 0, 0, DateTime.UtcNow, 0, 0);
				return result;
			}

			return await _localExecutor.ExecuteActionsAsync(actions, logger);
		}

		private void AddText(string stringToWrite)
		{
			byte[] info = System.Text.Encoding.Default.GetBytes(stringToWrite);
			_bffOutputMemoryStream!.Write(info, 0, info.Length);
		}

		private void AddPreBuildDependenciesText(IEnumerable<LinkedAction>? preBuildDependencies)
		{
			if (preBuildDependencies == null || !preBuildDependencies.Any())
			{
				return;
			}

			AddText($"\t.PreBuildDependencies = {{\n");
			AddText($"{String.Join("\n", preBuildDependencies.Select(ActionToDependencyString))}\n");
			AddText($"\t}} \n");
		}

		private static string SubstituteEnvironmentVariables(string commandLineString)
		{
			return commandLineString
				.Replace("$(DXSDK_DIR)", "$DXSDK_DIR$", StringComparison.Ordinal)
				.Replace("$(CommonProgramFiles)", "$CommonProgramFiles$", StringComparison.Ordinal);
		}

		private static Dictionary<string, string> ParseCommandLineOptions(string localToolName, string compilerCommandLine, string[] specialOptions, ILogger logger, bool saveResponseFile = false)
		{
			Dictionary<string, string> parsedCompilerOptions = [];

			// Make sure we substituted the known environment variables with corresponding BFF friendly imported vars
			compilerCommandLine = SubstituteEnvironmentVariables(compilerCommandLine);

			// Some tricky defines /DTROUBLE=\"\\\" abc  123\\\"\" aren't handled properly by either Unreal or FASTBuild, but we do our best.
			char[] spaceChar = [' '];
			string[] rawTokens = compilerCommandLine.Trim().Split(' ');
			List<string> processedTokens = [];
			bool quotesOpened = false;
			string partialToken = "";
			string responseFilePath = "";
			List<string> allTokens = [];

			int responseFileTokenIndex = Array.FindIndex(rawTokens, rawToken => rawToken.StartsWith("@\"", StringComparison.Ordinal));
			if (responseFileTokenIndex == -1)
			{
				responseFileTokenIndex = Array.FindIndex(rawTokens, rawToken => rawToken.StartsWith('@'));
			}
			if (responseFileTokenIndex > -1) //Response files are in 4.13 by default. Changing VCToolChain to not do this is probably better.
			{
				string responseCommandline = rawTokens[responseFileTokenIndex];

				for (int i = 0; i < responseFileTokenIndex; ++i)
				{
					allTokens.Add(rawTokens[i]);
				}

				// If we had spaces inside the response file path, we need to reconstruct the path.
				for (int i = responseFileTokenIndex + 1; i < rawTokens.Length; ++i)
				{
					if (rawTokens[i - 1].Contains(".response", StringComparison.Ordinal) || rawTokens[i - 1].Contains(".rsp", StringComparison.Ordinal))
					{
						break;
					}

					responseCommandline += " " + rawTokens[i];
				}

				responseFilePath = responseCommandline.TrimStart('"', '@').TrimEnd('"');
				try
				{
					if (!File.Exists(responseFilePath))
					{
						throw new Exception($"ResponseFilePath '{responseFilePath}' does not exist!");
					}

					string responseFileText = File.ReadAllText(responseFilePath);

					// Make sure we substituted the known environment variables with corresponding BFF friendly imported vars
					responseFileText = SubstituteEnvironmentVariables(responseFileText);

					string[] separators = ["\n", " ", "\r"];
					if (File.Exists(responseFilePath))
					{
						rawTokens = responseFileText.Split(separators, StringSplitOptions.RemoveEmptyEntries); //Certainly not ideal
					}
				}
				catch (Exception e)
				{
					if (!String.IsNullOrEmpty(e.Message))
					{
						logger.LogInformation("{Message}", e.Message);
					}

					logger.LogError("Looks like a response file in: {CompilerCommandLine}, but we could not load it! {Ex}", compilerCommandLine, e.Message);
					responseFilePath = "";
				}
			}

			for (int i = 0; i < rawTokens.Length; ++i)
			{
				allTokens.Add(rawTokens[i]);
			}

			// Raw tokens being split with spaces may have split up some two argument options and
			// paths with multiple spaces in them also need some love
			for (int i = 0; i < allTokens.Count; ++i)
			{
				string token = allTokens[i];
				if (String.IsNullOrEmpty(token))
				{
					if (processedTokens.Count > 0 && quotesOpened)
					{
						string currentToken = processedTokens.Last();
						currentToken += " ";
					}

					continue;
				}

				int numQuotes = 0;
				// Look for unescaped " symbols, we want to stick those strings into one token.
				for (int j = 0; j < token.Length; ++j)
				{
					if (token[j] == '\\') //Ignore escaped quotes
					{
						++j;
					}
					else if (token[j] == '"')
					{
						numQuotes++;
					}
				}

				// Handle nested response files
				if (token.StartsWith('@'))
				{
					foreach (KeyValuePair<string, string> pair in ParseCommandLineOptions(localToolName, token, specialOptions, logger))
					{
						parsedCompilerOptions.Add(pair.Key, pair.Value);
					}
					continue;
				}

				// Defines can have escaped quotes and other strings inside them
				// so we consume tokens until we've closed any open unescaped parentheses.
				if ((token.StartsWith("/D", StringComparison.Ordinal) || token.StartsWith("-D", StringComparison.Ordinal)) && !quotesOpened)
				{
					if (numQuotes == 0 || numQuotes == 2)
					{
						processedTokens.Add(token);
					}
					else
					{
						partialToken = token;
						++i;
						bool addedToken = false;
						for (; i < allTokens.Count; ++i)
						{
							string nextToken = allTokens[i];
							if (String.IsNullOrEmpty(nextToken))
							{
								partialToken += " ";
							}
							else if (!nextToken.EndsWith("\\\"", System.StringComparison.Ordinal) && nextToken.EndsWith('"')) //Looking for a token that ends with a non-escaped "
							{
								processedTokens.Add(partialToken + " " + nextToken);
								addedToken = true;
								break;
							}
							else
							{
								partialToken += " " + nextToken;
							}
						}
						if (!addedToken)
						{
							logger.LogWarning("Warning! Looks like an unterminated string in tokens. Adding PartialToken and hoping for the best. Command line: {CompilerCommandLine}", compilerCommandLine);
							processedTokens.Add(partialToken);
						}
					}
					continue;
				}

				if (!quotesOpened)
				{
					if (numQuotes % 2 != 0) //Odd number of quotes in this token
					{
						partialToken = token + " ";
						quotesOpened = true;
					}
					else
					{
						processedTokens.Add(token);
					}
				}
				else
				{
					if (numQuotes % 2 != 0) //Odd number of quotes in this token
					{
						processedTokens.Add(partialToken + token);
						quotesOpened = false;
					}
					else
					{
						partialToken += token + " ";
					}
				}
			}

			//Processed tokens should now have 'whole' tokens, so now we look for any specified special options
			foreach (string specialOption in specialOptions)
			{
				for (int i = 0; i < processedTokens.Count; ++i)
				{
					if (processedTokens[i] == specialOption && i + 1 < processedTokens.Count)
					{
						parsedCompilerOptions[specialOption] = processedTokens[i + 1];
						processedTokens.RemoveRange(i, 2);
						break;
					}
					else if (processedTokens[i].StartsWith(specialOption, StringComparison.Ordinal))
					{
						parsedCompilerOptions[specialOption] = processedTokens[i].Replace(specialOption, null, StringComparison.Ordinal);
						processedTokens.RemoveAt(i);
						break;
					}
				}
			}

			//The search for the input file... we take the first non-argument we can find
			for (int i = 0; i < processedTokens.Count; ++i)
			{
				string token = processedTokens[i];
				if (token.Length == 0)
				{
					continue;
				}

				// Skip the following tokens:
				if ((token == "/I") ||
					(token == "/external:I") ||
					(token == "/l") ||
					(token == "/D") ||
					(token == "-D") ||
					(token == "-x") ||
					(token == "-F") ||
					(token == "-arch") ||
					(token == "-isysroot") ||
					(token == "-include") ||
					(token == "-current_version") ||
					(token == "-compatibility_version") ||
					(token == "-rpath") ||
					(token == "-weak_library") ||
					(token == "-weak_framework") ||
					(token == "-framework") ||
					(token == "/sourceDependencies") ||
					(token == "/sourceDependencies:directives") ||
					(token.Contains("/experimental", StringComparison.Ordinal)))
				{
					++i;
				}
				else if (token == "/we4668")
				{
					// Replace this to make Windows builds compile happily
					processedTokens[i] = "/wd4668";
				}
				else if (token.Contains("clang++", StringComparison.Ordinal))
				{
					processedTokens.RemoveAt(i);
					i--;
				}
				else if (token == "--")
				{
					processedTokens.RemoveAt(i);
					parsedCompilerOptions["CLFilterChildCommand"] = processedTokens[i];
					processedTokens.RemoveAt(i);
					i--;
				}
				else if (!token.StartsWith('/') && !token.StartsWith('-') && !token.Contains(".framework", StringComparison.Ordinal))
				{
					parsedCompilerOptions["InputFile"] = token;
					processedTokens.RemoveAt(i);
					i--;
				}
			}

			if (parsedCompilerOptions.TryGetValue("OtherOptions", out string? otherOptions))
			{
				processedTokens.Insert(0, otherOptions);
			}

			parsedCompilerOptions["OtherOptions"] = String.Join(" ", processedTokens) + " ";

			if (saveResponseFile && !String.IsNullOrEmpty(responseFilePath))
			{
				parsedCompilerOptions["@"] = responseFilePath;
			}

			return parsedCompilerOptions;
		}

		private static string GetOptionValue(Dictionary<string, string> optionsDictionary, string key, LinkedAction action, ILogger logger, bool problemIfNotFound = false)
		{
			if (optionsDictionary.TryGetValue(key, out string? value))
			{
				return value.Trim(['\"']);
			}

			if (problemIfNotFound)
			{
				logger.LogWarning("We failed to find {Key}, which may be a problem.", key);
				logger.LogWarning("Action.CommandArguments: {CommandArguments}", action.CommandArguments);
			}

			return String.Empty;
		}

		[SupportedOSPlatform("windows")]
		public static string GetRegistryValue(string keyName, string valueName, object defaultValue)
		{
			object? returnValue = Microsoft.Win32.Registry.GetValue("HKEY_LOCAL_MACHINE\\SOFTWARE\\" + keyName, valueName, defaultValue);
			if (returnValue != null)
			{
				return returnValue.ToString()!;
			}

			returnValue = Microsoft.Win32.Registry.GetValue("HKEY_CURRENT_USER\\SOFTWARE\\" + keyName, valueName, defaultValue);
			if (returnValue != null)
			{
				return returnValue.ToString()!;
			}

			returnValue = Microsoft.Win32.Registry.GetValue("HKEY_LOCAL_MACHINE\\SOFTWARE\\Wow6432Node\\" + keyName, valueName, defaultValue);
			if (returnValue != null)
			{
				return returnValue.ToString()!;
			}

			returnValue = Microsoft.Win32.Registry.GetValue("HKEY_CURRENT_USER\\SOFTWARE\\Wow6432Node\\" + keyName, valueName, defaultValue);
			if (returnValue != null)
			{
				return returnValue.ToString()!;
			}

			return defaultValue.ToString()!;
		}

		[SupportedOSPlatform("windows")]
		private void WriteEnvironmentSetup(ILogger logger)
		{
			VCEnvironment? vcEnv = null;

			try
			{
				// This may fail if the caller emptied PATH; we try to ignore the problem since
				// it probably means we are building for another platform.
				if (_buildType == FBBuildType.Windows)
				{
					vcEnv = VCEnvironment.Create(
						compiler: WindowsPlatform.GetDefaultCompiler(null, UnrealArch.X64, logger, true),
						toolChain: WindowsCompiler.Default,
						platform: UnrealTargetPlatform.Win64,
						architecture: UnrealArch.X64,
						compilerVersion: String.IsNullOrEmpty(CompilerVersion) ? null : CompilerVersion,
						toolchainVersion: null,
						windowsSdkVersion: null,
						suppliedSdkDirectoryForVersion: null,
						useCPPWinRT: false,
						allowRadLinker: false,
						allowRadObj: false,
						logger);
				}
			}
			catch (Exception)
			{
				logger.LogWarning("Failed to get Visual Studio environment.");
			}

			// Copy environment into a case-insensitive dictionary for easier key lookups
			Dictionary<string, string> envVars = new(StringComparer.OrdinalIgnoreCase);
			foreach (Nullable<DictionaryEntry> entry in Environment.GetEnvironmentVariables())
			{
				if (entry.HasValue)
				{
					envVars[(string)entry.Value.Key] = (string)entry.Value.Value!;
				}
			}

			if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64)
			{
				if (envVars.ContainsKey("CommonProgramFiles"))
				{
					AddText("#import CommonProgramFiles\n");
				}

				if (envVars.ContainsKey("DXSDK_DIR"))
				{
					AddText("#import DXSDK_DIR\n");
				}

				if (envVars.ContainsKey("DurangoXDK"))
				{
					AddText("#import DurangoXDK\n");
				}
			}

			if (vcEnv != null)
			{
				string platformVersionNumber = "VSVersionUnknown";
				AddText($".WindowsSDKBasePath = '{vcEnv.WindowsSdkDir}'\n");
				AddText($"Compiler('UEResourceCompiler') \n{{\n");

				switch (vcEnv.Compiler)
				{
					case WindowsCompiler.VisualStudio2022:
					case WindowsCompiler.VisualStudio2026:
						// For now we are working with the 140 version, might need to change to 141 or 150 depending on the version of the Toolchain you chose
						// to install
						platformVersionNumber = "140";
						AddText($"\t.Executable = '$WindowsSDKBasePath$/bin/{vcEnv.WindowsSdkVersion}/x64/rc.exe'\n");
						break;

					default:
						string exceptionString = "Error: Unsupported Visual Studio Version.";
						logger.LogError("{Ex}", exceptionString);
						throw new BuildException(exceptionString);
				}

				AddText($"\t.CompilerFamily  = 'custom'\n");
				AddText($"}}\n\n");

				AddText("Compiler('UECompiler') \n{\n");

				AddText($"\t.Root = '{vcEnv.GetToolPath()}'\n");

				AddText($"\t.Executable = '$Root$\\{vcEnv.CompilerPath.GetFileName()}'\n");
				AddText($"\t.ExtraFiles =\n\t{{\n");
				AddText($"\t\t'$Root$/c1.dll'\n");
				AddText($"\t\t'$Root$/c1xx.dll'\n");
				AddText($"\t\t'$Root$/c2.dll'\n");

				FileReference? cluiDllPath = null;
				string cluiSubDirName = "1033";
				if (File.Exists(vcEnv.GetToolPath() + "{cluiSubDirName}/clui.dll")) //Check English first...
				{
					AddText("\t\t'$Root$/{cluiSubDirName}/clui.dll'\n");
					cluiDllPath = new FileReference(vcEnv.GetToolPath() + "{cluiSubDirName}/clui.dll");
				}
				else
				{
					IEnumerable<string> numericDirectories = Directory.GetDirectories(vcEnv.GetToolPath().ToString()).Where(d => Path.GetFileName(d).All(Char.IsDigit));
					IEnumerable<string> cluiDirectories = numericDirectories.Where(d => Directory.GetFiles(d, "clui.dll").Length != 0);
					if (cluiDirectories.Any())
					{
						cluiSubDirName = Path.GetFileName(cluiDirectories.First());
						AddText(String.Format("\t\t'$Root$/{0}/clui.dll'\n", cluiSubDirName));
						cluiDllPath = new FileReference(cluiDirectories.First() + "/clui.dll");
					}
				}

				AddText("\t\t'$Root$/mspdbsrv.exe'\n");
				AddText("\t\t'$Root$/mspdbcore.dll'\n");

				AddText($"\t\t'$Root$/mspft{platformVersionNumber}.dll'\n");
				AddText($"\t\t'$Root$/msobj{platformVersionNumber}.dll'\n");
				AddText($"\t\t'$Root$/mspdb{platformVersionNumber}.dll'\n");

				string redistInstallDirectory = String.Format("{0}/Redist/MSVC", vcEnv.GetVCInstallDirectory());
				List<string> potentialMSVCRedistPaths = [.. Directory.EnumerateDirectories(redistInstallDirectory)];
				string? prefferedMSVCRedistPath = null;
				string? finalMSVCRedistPath = "";

				if (potentialMSVCRedistPaths.Count == 0)
				{
					// We cannot possibly derive a FinalMSVCRedistPath, as all paths are predicated on there being at least 1 install directory within PotentialMSVCRedistPaths
					throw new Exception($"Couldn't find any installations under the VC Redist install directory: {redistInstallDirectory}");
				}

				if (MsvcCRTRedistVersion.Length > 0)
				{
					prefferedMSVCRedistPath = potentialMSVCRedistPaths.Find(
						delegate (string str)
						{
							return str.Contains(MsvcCRTRedistVersion, StringComparison.Ordinal);
						});
				}

				if (prefferedMSVCRedistPath == null)
				{
					// If upon Visual Studio installation the user selects "latest", two folders are created. If however the user only specifies one, only the selected folder is created.
					prefferedMSVCRedistPath = potentialMSVCRedistPaths.Count == 1 ? potentialMSVCRedistPaths[0] : potentialMSVCRedistPaths[^2];

					if (MsvcCRTRedistVersion.Length > 0)
					{
						logger.LogInformation("Couldn't find redist path for given MsvcCRTRedistVersion {MsvcCRTRedistVersion}"
						+ " (in BuildConfiguration.xml). \n\t...Using this path instead: {PrefferedMSVCRedistPath}", MsvcCRTRedistVersion, prefferedMSVCRedistPath);
					}
					else
					{
						logger.LogInformation("Using path : {PrefferedMSVCRedistPath} for vccorlib_.dll (MSVC redist)..." +
							"\n\t...Add an entry for MsvcCRTRedistVersion in BuildConfiguration.xml to specify a version number", prefferedMSVCRedistPath.ToString());
					}
				}

				potentialMSVCRedistPaths = [.. Directory.EnumerateDirectories(String.Format("{0}/{1}", prefferedMSVCRedistPath, vcEnv.Architecture))];

				finalMSVCRedistPath = potentialMSVCRedistPaths.Find(x => x.Contains(".CRT", StringComparison.Ordinal));

				if (String.IsNullOrEmpty(finalMSVCRedistPath))
				{
					finalMSVCRedistPath = prefferedMSVCRedistPath;
				}

				{
					AddText($"\t\t'$Root$/msvcp{platformVersionNumber}.dll'\n");
					AddText(String.Format("\t\t'{0}/vccorlib{1}.dll'\n", finalMSVCRedistPath, platformVersionNumber));
					AddText($"\t\t'$Root$/tbbmalloc.dll'\n");

					//AddText(string.Format("\t\t'{0}/Redist/MSVC/{1}/x64/Microsoft.VC141.CRT/vccorlib{2}.dll'\n", VCEnv.GetVCInstallDirectory(), VCEnv.ToolChainVersion, platformVersionNumber));
				}

				AddText("\t}\n"); //End extra files

				AddText($"\t.CompilerFamily = 'msvc'\n");
				AddText("}\n\n"); //End compiler
			}

			if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Mac)
			{
				AddText($".MacBaseSDKDir = '{ApplePlatformSDK.GetPlatformSDKDirectory("MacOSX")}'\n");
				AddText($".MacToolchainDir = '{ApplePlatformSDK.GetToolchainDirectory()}'\n");
				AddText($"Compiler('UEAppleCompiler') \n{{\n");
				AddText($"\t.Executable = '$MacToolchainDir$/clang++'\n");
				AddText($"\t.ClangRewriteIncludes = false\n"); // This is to fix an issue with iOS clang builds, __has_include, and Objective-C #imports
				AddText($"}}\n\n");
			}

			AddText("Settings \n{\n");

			if (EnableCaching)
			{
				string? cachePath = GetCachePath();
				if (!String.IsNullOrEmpty(cachePath))
				{
					AddText($"\t.CachePath = '{cachePath}'\n");
				}
			}

			if (EnableDistribution)
			{
				string? brokeragePath = GetBrokeragePath();
				if (!String.IsNullOrEmpty(brokeragePath))
				{
					AddText($"\t.BrokeragePath = '{brokeragePath}'\n");
				}
			}

			//Start Environment
			AddText("\t.Environment = \n\t{\n");
			if (vcEnv != null)
			{
				AddText(String.Format("\t\t\"PATH={0}\\Common7\\IDE\\;{1};{2}\\bin\\{3}\\x64\",\n", vcEnv.GetVCInstallDirectory(), vcEnv.GetToolPath(), vcEnv.WindowsSdkDir, vcEnv.WindowsSdkVersion));
			}

			if (!IsApple())
			{
				if (envVars.TryGetValue("TMP", out string? tmp))
				{
					AddText($"\t\t\"TMP={tmp}\",\n");
				}

				if (envVars.TryGetValue("SystemRoot", out string? systemRoot))
				{
					AddText($"\t\t\"SystemRoot={systemRoot}\",\n");
				}

				if (envVars.TryGetValue("INCLUDE", out string? include))
				{
					AddText($"\t\t\"INCLUDE={include}\",\n");
				}

				if (envVars.TryGetValue("LIB", out string? lib))
				{
					AddText($"\t\t\"LIB={lib}\",\n");
				}
			}

			AddText("\t}\n"); //End environment
			AddText("}\n\n"); //End Settings
		}

		private void AddCompileAction(LinkedAction action, IEnumerable<LinkedAction> dependencyActions, ILogger logger)
		{
			string compilerName = GetCompilerName();
			if (action.CommandPath.FullName.Contains("rc.exe", StringComparison.Ordinal))
			{
				compilerName = "UEResourceCompiler";
			}

			string[] specialCompilerOptions = ["/Fo", "/fo", "/Yc", "/Yu", "/Fp", "-o", "-dependencies=", "-compiler="];
			Dictionary<string, string> parsedCompilerOptions = ParseCommandLineOptions(action.CommandPath.GetFileName(), action.CommandArguments, specialCompilerOptions, logger);

			string outputObjectFileName = GetOptionValue(parsedCompilerOptions, IsMSVC() ? "/Fo" : "-o", action, logger, problemIfNotFound: !IsMSVC());

			if (IsMSVC() && String.IsNullOrEmpty(outputObjectFileName)) // Didn't find /Fo, try /fo
			{
				outputObjectFileName = GetOptionValue(parsedCompilerOptions, "/fo", action, logger, problemIfNotFound: true);
			}

			if (String.IsNullOrEmpty(outputObjectFileName)) //No /Fo or /fo, we're probably in trouble.
			{
				throw new Exception("We have no OutputObjectFileName. Bailing. Our Action.CommandArguments were: " + action.CommandArguments);
			}

			string intermediatePath = Path.GetDirectoryName(outputObjectFileName)!;
			if (String.IsNullOrEmpty(intermediatePath))
			{
				throw new Exception("We have no IntermediatePath. Bailing. Our Action.CommandArguments were: " + action.CommandArguments);
			}

			intermediatePath = IsApple() ? intermediatePath.Replace("\\", "/", StringComparison.Ordinal) : intermediatePath;

			string inputFile = GetOptionValue(parsedCompilerOptions, "InputFile", action, logger, problemIfNotFound: true);
			if (String.IsNullOrEmpty(inputFile))
			{
				throw new Exception("We have no InputFile. Bailing. Our Action.CommandArguments were: " + action.CommandArguments);
			}

			AddText($"ObjectList('{ActionToActionString(action)}')\n{{\n");
			AddText($"\t.Compiler = '{compilerName}'\n");
			AddText($"\t.CompilerInputFiles = \"{inputFile}\"\n");
			AddText($"\t.CompilerOutputPath = \"{intermediatePath}\"\n");

			if (!action.CanExecuteRemotely || !action.CanExecuteRemotelyWithSNDBS || _forceLocalCompileModules.Contains(Path.GetFileNameWithoutExtension(inputFile)))
			{
				AddText("\t.AllowDistribution = false\n");
			}

			string otherCompilerOptions = GetOptionValue(parsedCompilerOptions, "OtherOptions", action, logger);

			if (_forceOverwriteCompilerOptionModules.Any(x => action.CommandArguments.Contains(x, StringComparison.OrdinalIgnoreCase)))
			{
				otherCompilerOptions = otherCompilerOptions.Replace("/WX", "", StringComparison.Ordinal);
			}

			string compilerOutputExtension = ".unset";
			string clFilterParams = "";
			string showIncludesParam = "";
			if (parsedCompilerOptions.ContainsKey("CLFilterChildCommand"))
			{
				clFilterParams = "-dependencies=\"%CLFilterDependenciesOutput\" -compiler=\"%5\" -stderronly -- \"%5\" ";
				showIncludesParam = "/showIncludes";
			}

			if (parsedCompilerOptions.ContainsKey("/Yc")) //Create PCH
			{
				string pchIncludeHeader = GetOptionValue(parsedCompilerOptions, "/Yc", action, logger, problemIfNotFound: true);
				string pchOutputFile = GetOptionValue(parsedCompilerOptions, "/Fp", action, logger, problemIfNotFound: true);

				AddText($"\t.CompilerOptions = '{clFilterParams}\"%1\" /Fo\"%2\" /Fp\"{pchOutputFile}\" /Yu\"{pchIncludeHeader}\" {otherCompilerOptions} '\n");

				AddText($"\t.PCHOptions = '{clFilterParams}\"%1\" /Fp\"%2\" /Yc\"{pchIncludeHeader}\" {otherCompilerOptions} /Fo\"{outputObjectFileName}\"'\n");
				AddText($"\t.PCHInputFile = \"{inputFile}\"\n");
				AddText($"\t.PCHOutputFile = \"{pchOutputFile}\"\n");
				compilerOutputExtension = ".obj";
			}
			else if (parsedCompilerOptions.ContainsKey("/Yu")) //Use PCH
			{
				string pchIncludeHeader = GetOptionValue(parsedCompilerOptions, "/Yu", action, logger, problemIfNotFound: true);
				string pchOutputFile = GetOptionValue(parsedCompilerOptions, "/Fp", action, logger, problemIfNotFound: true);
				string pchToForceInclude = pchOutputFile.Replace(".pch", "", StringComparison.Ordinal);
				AddText($"\t.CompilerOptions = '{clFilterParams}\"%1\" /Fo\"%2\" /Fp\"{pchOutputFile}\" /Yu\"{pchIncludeHeader}\" /FI\"{pchToForceInclude}\" {otherCompilerOptions} {showIncludesParam} '\n");
				string inputFileExt = Path.GetExtension(inputFile);
				compilerOutputExtension = inputFileExt + ".obj";
			}
			else if (Path.GetExtension(outputObjectFileName) == ".gch") //Create PCH
			{
				AddText($"\t.CompilerOptions = '{otherCompilerOptions} -D __BUILDING_WITH_FASTBUILD__ -fno-diagnostics-color -o \"%2\" \"%1\" '\n");
				AddText($"\t.PCHOptions = '{otherCompilerOptions} -o \"%2\" \"%1\" '\n");
				AddText($"\t.PCHInputFile = \"{inputFile}\"\n");
				AddText($"\t.PCHOutputFile = \"{outputObjectFileName}\"\n");
				compilerOutputExtension = ".h.gch";
			}
			else
			{
				if (compilerName == "UEResourceCompiler")
				{
					AddText($"\t.CompilerOptions = '{otherCompilerOptions} /fo\"%2\" \"%1\" '\n");
					compilerOutputExtension = Path.GetExtension(inputFile) + ".res";
				}
				else
				{
					if (IsMSVC())
					{
						AddText($"\t.CompilerOptions = '{clFilterParams}{otherCompilerOptions} /Fo\"%2\" \"%1\" {showIncludesParam} '\n");
						string inputFileExt = Path.GetExtension(inputFile);
						compilerOutputExtension = inputFileExt + ".obj";
					}
					else
					{
						AddText($"\t.CompilerOptions = '{otherCompilerOptions} -D __BUILDING_WITH_FASTBUILD__ -fno-diagnostics-color -o \"%2\" \"%1\" '\n");
						string inputFileExt = Path.GetExtension(inputFile);
						compilerOutputExtension = inputFileExt + ".o";
					}
				}
			}

			AddText($"\t.CompilerOutputExtension = '{compilerOutputExtension}' \n");
			AddPreBuildDependenciesText(dependencyActions);
			AddText("}\n\n");
		}

		private void AddExecAction(LinkedAction action, IEnumerable<LinkedAction> dependencyActions)
		{
			AddText($"Exec('{ActionToActionString(action)}')\n{{\n");
			AddText($"\t.ExecExecutable = '{action.CommandPath.FullName}' \n");
			AddText($"\t.ExecArguments = '{action.CommandArguments}' \n");
			AddText($"\t.ExecWorkingDir = '{action.WorkingDirectory.FullName}' \n");
			AddText($"\t.ExecOutput = '{action.ProducedItems.First().FullName}' \n");
			AddText($"\t.ExecAlways = true \n");
			AddPreBuildDependenciesText(dependencyActions);
			AddText($"}}\n\n");
		}

		private void PrintActionDetails(LinkedAction actionToPrint, ILogger logger)
		{
			logger.LogInformation("{Action}", ActionToActionString(actionToPrint));
			logger.LogInformation("Action Type: {Type}", actionToPrint.ActionType.ToString());
			logger.LogInformation("Action CommandPath: {Path}", actionToPrint.CommandPath.FullName);
			logger.LogInformation("Action CommandArgs: {Args}", actionToPrint.CommandArguments);
		}

		private MemoryStream? _bffOutputMemoryStream = null;

		[SupportedOSPlatform("windows")]
		private bool CreateBffFile(IEnumerable<LinkedAction> actions, string bffFilePath, ILogger logger)
		{
			try
			{
				_bffOutputMemoryStream = new MemoryStream();

				AddText(";*************************************************************************\n");
				AddText(";* Autogenerated bff - see FASTBuild.cs for how this file was generated. *\n");
				AddText(";*************************************************************************\n\n");

				WriteEnvironmentSetup(logger); //Compiler, environment variables and base paths

				foreach (LinkedAction action in actions)
				{
					// Resolve the list of prerequisite items for this action to
					// a list of actions which produce these prerequisites
					IEnumerable<LinkedAction> dependencyActions = action.PrerequisiteActions.Distinct();

					AddText($";** Function for Action {GetActionID(action)} **\n");
					AddText($";** CommandPath: {action.CommandPath.FullName}\n");
					AddText($";** CommandArguments: {action.CommandArguments}\n");
					AddText("\n");

					if (action.ActionType == ActionType.Compile && action.CanExecuteRemotely && action.CanExecuteRemotelyWithSNDBS)
					{
						AddCompileAction(action, dependencyActions, logger);
					}
					else
					{
						AddExecAction(action, dependencyActions);
					}
				}

				string joinedActions = actions
					.Select(action => ActionToDependencyString(action))
					.DefaultIfEmpty(String.Empty)
					.Aggregate((str, obj) => str + "\n" + obj);

				AddText("Alias( 'all' ) \n{\n");
				AddText("\t.Targets = { \n");
				AddText(joinedActions);
				AddText("\n\t}\n");
				AddText("}\n");

				using (FileStream bffOutputFileStream = new(bffFilePath, FileMode.Create, FileAccess.Write))
				{
					_bffOutputMemoryStream.Position = 0;
					_bffOutputMemoryStream.CopyTo(bffOutputFileStream);
				}

				_bffOutputMemoryStream.Close();
			}
			catch (Exception e)
			{
				logger.LogError("Exception while creating bff file: {Ex}", e.ToString());
				return false;
			}

			return true;
		}

		private bool ExecuteBffFile(string bffFilePath, ILogger logger)
		{
			string cacheArgument = "";

			if (EnableCaching)
			{
				switch (CacheMode)
				{
					case FASTBuildCacheMode.ReadOnly:
						cacheArgument = "-cacheread";
						break;
					case FASTBuildCacheMode.WriteOnly:
						cacheArgument = "-cachewrite";
						break;
					case FASTBuildCacheMode.ReadWrite:
						cacheArgument = "-cache";
						break;
				}
			}

			string distArgument = EnableDistribution ? "-dist" : "";
			string forceRemoteArgument = ForceRemote ? "-forceremote" : "";
			string noStopOnErrorArgument = StopOnError ? "" : "-nostoponerror";
			string ideArgument = IsApple() ? "" : "-ide";
			string maxProcesses = "-j" + _localExecutor.NumParallelProcesses;

			// Interesting flags for FASTBuild:
			// -nostoponerror, -verbose, -monitor (if FASTBuild Monitor Visual Studio Extension is installed!)
			// Yassine: The -clean is to bypass the FASTBuild internal
			// dependencies checks (cached in the fdb) as it could create some conflicts with UBT.
			// Basically we want FB to stupidly compile what UBT tells it to.
			string fastBuildCommandLine = $"-monitor -summary {distArgument} {cacheArgument} {ideArgument} {maxProcesses} -clean -config \"{bffFilePath}\" {noStopOnErrorArgument} {forceRemoteArgument}";

			logger.LogInformation("FBuild Command Line Arguments: '{FBCommandLine}", fastBuildCommandLine);

			string fastBuildExecutable = GetExecutablePath()!;
			string workingDirectory = Path.GetFullPath(Path.Combine(Unreal.EngineDirectory.MakeRelativeTo(DirectoryReference.GetCurrentDirectory()), "Source"));

			ProcessStartInfo fastBuildStartInfo = new(fastBuildExecutable, fastBuildCommandLine);
			fastBuildStartInfo.UseShellExecute = false;
			fastBuildStartInfo.WorkingDirectory = workingDirectory;
			fastBuildStartInfo.RedirectStandardError = true;
			fastBuildStartInfo.RedirectStandardOutput = true;

			string? coordinator = GetCoordinator();
			if (!String.IsNullOrEmpty(coordinator) && !fastBuildStartInfo.EnvironmentVariables.ContainsKey("FASTBUILD_COORDINATOR"))
			{
				fastBuildStartInfo.EnvironmentVariables.Add("FASTBUILD_COORDINATOR", coordinator);
			}
			fastBuildStartInfo.EnvironmentVariables.Remove("FASTBUILD_BROKERAGE_PATH"); // remove stale serialized value and defer to GetBrokeragePath
			string? brokeragePath = GetBrokeragePath();
			if (!String.IsNullOrEmpty(brokeragePath) && !fastBuildStartInfo.EnvironmentVariables.ContainsKey("FASTBUILD_BROKERAGE_PATH"))
			{
				fastBuildStartInfo.EnvironmentVariables.Add("FASTBUILD_BROKERAGE_PATH", brokeragePath);
			}
			string? cachePath = GetCachePath();
			if (!String.IsNullOrEmpty(cachePath) && !fastBuildStartInfo.EnvironmentVariables.ContainsKey("FASTBUILD_CACHE_PATH"))
			{
				fastBuildStartInfo.EnvironmentVariables.Add("FASTBUILD_CACHE_PATH", cachePath);
			}

			try
			{
				using Process fastBuildProcess = new();
				fastBuildProcess.StartInfo = fastBuildStartInfo;
				fastBuildProcess.EnableRaisingEvents = true;

				DataReceivedEventHandler outputEventHandler = (sender, args) =>
				{
					if (args.Data != null)
					{
						logger.LogInformation("{Output}", args.Data);
					}
				};

				fastBuildProcess.OutputDataReceived += outputEventHandler;
				fastBuildProcess.ErrorDataReceived += outputEventHandler;

				fastBuildProcess.Start();

				fastBuildProcess.BeginOutputReadLine();
				fastBuildProcess.BeginErrorReadLine();

				fastBuildProcess.WaitForExit();
				return fastBuildProcess.ExitCode == 0;
			}
			catch (Exception e)
			{
				logger.LogError("Exception launching fbuild process. Is it in your path? {Ex}", e.ToString());
				return false;
			}
		}

		private bool _disposedValue;

		/// <inheritdoc/>
		protected override async ValueTask DisposeAsyncCore()
		{
			if (!_disposedValue)
			{
				await _localExecutor.DisposeAsync();
				await base.DisposeAsyncCore();
				_disposedValue = true;
			}
		}
	}
}
