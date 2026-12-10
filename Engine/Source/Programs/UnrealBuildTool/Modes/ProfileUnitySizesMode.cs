// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Profiles different unity sizes and prints out the different size and its timings
	/// </summary>
	internal sealed class ProfileUnitySizesMode : IToolMode<ProfileUnitySizesMode>
	{
		public static string Name => "ProfileUnitySizes";
		public static ToolModeOptions Options => ToolModeOptions.XmlConfig | ToolModeOptions.BuildPlatforms | ToolModeOptions.SingleInstance | ToolModeOptions.StartPrefetchingEngine | ToolModeOptions.ShowExecutionTime;

#pragma warning disable IDE0044 // Make field readonly - these private static fields are set by command-line parsing.
		/// <summary>
		/// Set of filters for files to include in the database. Relative to the root directory, or to the project file.
		/// </summary>
		[CommandLine("-Filter=")]
		List<string> _filterRules = [];
#pragma warning restore IDE0044

		class TimingData
		{
			public double ExecutorTiming = 0;
			public double CPUTiming = 0;
			public int UnitySize = 0;
			public int NumFiles = 0;

			public bool IsValid()
			{
				return ExecutorTiming != 0;
			}
		}

		class TimingLogger : ILogger
		{
			static readonly Regex s_executorTimingRegex = new(@"executor.*\s(\d+\.*\d*)\sseconds");
			static readonly Regex s_numFilesRegex = new(@"\[\d+/(\d+)\]");
			static readonly Regex s_cpuTimingRegex = new(@"CPU Time:\s(\d+\.*\d*)");
			private readonly ILogger _inner;

			public TimingData TimingData = new();

			public TimingLogger(ILogger inner)
			{
				_inner = inner;
				// TODO: Assigning to a global static inside this ctor seems dangerous, is this needed?
				EpicGames.Core.Log.EventParser.Logger = this;
			}

			/// <inheritdoc/>
			public IDisposable? BeginScope<TState>(TState state) where TState : notnull
			{
				return _inner.BeginScope(state);
			}

			/// <inheritdoc/>
			public bool IsEnabled(LogLevel logLevel)
			{
				return _inner.IsEnabled(logLevel);
			}

			/// <inheritdoc/>
			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				if (state != null)
				{
					string? logText = state.ToString();
					if (!String.IsNullOrEmpty(logText))
					{
						// Console.WriteLine(LogText);
						Match executorTimingMatch = s_executorTimingRegex.Match(logText);
						if (executorTimingMatch.Success)
						{
							if (!Double.TryParse(executorTimingMatch.Groups[1].Value, out TimingData.ExecutorTiming))
							{
								Console.WriteLine($"Failed to parse '{logText}'");
							}
						}

						Match cpuTimingMatch = s_cpuTimingRegex.Match(logText);
						if (cpuTimingMatch.Success)
						{
							if (!Double.TryParse(cpuTimingMatch.Groups[1].Value, out TimingData.CPUTiming))
							{
								Console.WriteLine($"Failed to parse '{logText}'");
							}
						}

						Match numFilesMatch = s_numFilesRegex.Match(logText);
						if (numFilesMatch.Success)
						{
							if (!Int32.TryParse(numFilesMatch.Groups[1].Value, out TimingData.NumFiles))
							{
								Console.WriteLine($"Failed to parse '{logText}'");
							}
						}
					}
				}
			}
		}

		/// <summary>
		/// Execute the command
		/// </summary>
		/// <param name="arguments">Command line arguments</param>
		/// <returns>Exit code</returns>
		/// <param name="logger"></param>
		public async Task<int> ExecuteAsync(CommandLineArguments arguments, ILogger logger)
		{
			arguments.ApplyTo(this);

			// Create the build configuration object, and read the settings
			BuildConfiguration buildConfiguration = new();
			XmlConfig.ApplyTo(buildConfiguration);
			arguments.ApplyTo(buildConfiguration);

			// Parse the filter argument
			FileFilter? fileFilter = null;
			if (_filterRules.Count > 0)
			{
				fileFilter = new FileFilter(FileFilterType.Exclude);
				foreach (string filterRule in _filterRules)
				{
					fileFilter.AddRules(filterRule.Split(';'));
				}
			}

			// Force C++ modules to always include their generated code directories
			UEBuildModuleCPP.ForceAddGeneratedCodeIncludePath = true;

			// Parse all the target descriptors
			List<TargetDescriptor> targetDescriptors = TargetDescriptor.ParseCommandLine(arguments, buildConfiguration, logger);

			foreach (TargetDescriptor targetDescriptor in targetDescriptors)
			{
				List<UEBuildModule> moduleList = [];

				targetDescriptor.AdditionalArguments = targetDescriptor.AdditionalArguments.Append(["-NoSNDBS", "-NoXGE"]);

				// Create a makefile for the target
				TimingLogger timingLogger = new(logger);
				UEBuildTarget target = UEBuildTarget.Create(targetDescriptor, buildConfiguration, timingLogger);
				UEToolChain targetToolChain = target.CreateToolchain(target.Platform, timingLogger);

				CppCompileEnvironment globalCompileEnvironment = target.CreateCompileEnvironmentForProjectFiles(timingLogger);
				foreach (UEBuildBinary binary in target.Binaries)
				{
					CppCompileEnvironment binaryCompileEnvironment = binary.CreateBinaryCompileEnvironment(globalCompileEnvironment);
					foreach (UEBuildModule module in binary.Modules)
					{
						if (fileFilter == null || fileFilter.Matches(module.RulesFile.MakeRelativeTo(Unreal.RootDirectory)))
						{
							if (module.Rules.Type != ModuleRules.ModuleType.External &&
								module.Rules.bUseUnity)
							{
								moduleList.Add(module);
							}
						}
					}
				}

				// build each Module
				moduleList.SortBy(module => module.Name);
				foreach (UEBuildModule module in moduleList)
				{
					await CompileModuleAsync(buildConfiguration, targetDescriptor, target, module, logger);
				}
			}

			return 0;
		}

		/// <summary>
		/// Compile the module multiple times looking for the best unity size 
		/// </summary>
		private static async Task CompileModuleAsync(BuildConfiguration buildConfiguration, TargetDescriptor targetDescriptor, UEBuildTarget target, UEBuildModule module, ILogger logger)
		{
			targetDescriptor.OnlyModuleNames.Clear();
			targetDescriptor.OnlyModuleNames.Add(module.Name);

			const int UnitySizeDivision = 8;
			const int TotalBuilds = UnitySizeDivision + 3;

			logger.LogInformation("{Module}:", module.Name);

			int currentModuleUnitySize = module.Rules.GetNumIncludedBytesPerUnityCPP();
			int targetUnitySize = target.Rules.NumIncludedBytesPerUnityCPP;

			int buildNum = 1;
			await CompileModuleAsync($"  [{buildNum++}/{TotalBuilds}] ", buildConfiguration, targetDescriptor, module, logger, currentModuleUnitySize, true, false);

			TimingData currentCompileTime = await GetBestCompileModuleTimeAsync($"  [{buildNum++}/{TotalBuilds}] ", buildConfiguration, targetDescriptor, module, logger, currentModuleUnitySize, false, false);
			if (!currentCompileTime.IsValid())
			{
				logger.LogInformation("Skipping module because it doesn't compile with current settings.");
				return;
			}

			TimingData disableUnityCompileTime = await GetBestCompileModuleTimeAsync($"  [{buildNum++}/{TotalBuilds}] ", buildConfiguration, targetDescriptor, module, logger, targetUnitySize, false, true);

			int maxUnitySize = targetUnitySize * 2;
			List<TimingData> timings = [];
			int unitySizeInc = maxUnitySize / UnitySizeDivision;
			int currentUnitySize = unitySizeInc;
			for (int unitySizeIndex = 0; unitySizeIndex < UnitySizeDivision; unitySizeIndex++)
			{
				TimingData newTiming = await GetBestCompileModuleTimeAsync($"  [{buildNum++}/{TotalBuilds}] ", buildConfiguration, targetDescriptor, module, logger, currentUnitySize, false, false);
				timings.Add(newTiming);
				currentUnitySize += unitySizeInc;

				if (newTiming.NumFiles == 1)
				{
					break;
				}
			}

			logger.LogInformation("{Module} Timings CPUTiming(secs) | ExecutorTiming(secs) | NumFiles:", module.Name);
			PrintUnityInfo($"Current({currentModuleUnitySize})", currentCompileTime, logger);
			PrintUnityInfo("Disabled", disableUnityCompileTime, logger);
			currentUnitySize = unitySizeInc;
			TimingData bestTiming = currentCompileTime;
			foreach (TimingData timing in timings)
			{
				PrintUnityInfo(currentUnitySize.ToString(), timing, logger);
				currentUnitySize += unitySizeInc;

				if (timing.IsValid() &&
					bestTiming.NumFiles != timing.NumFiles &&
					bestTiming.ExecutorTiming > timing.ExecutorTiming &&
					bestTiming.CPUTiming > timing.CPUTiming)
				{
					bestTiming = timing;
				}
			}

			if (bestTiming != currentCompileTime)
			{
				logger.LogInformation("Better unity size than current: {BestTimingUnitySize}", bestTiming.UnitySize);
			}
		}

		/// <summary>
		/// Print the timing data
		/// </summary>
		private static void PrintUnityInfo(string timingPrefix, TimingData timingData, ILogger logger)
		{
			const string FirstColWidth = "15";
			const string ColWidth = "10";
			if (timingData.IsValid())
			{
				const string Format = $"  {{TimingPrefix,-{FirstColWidth}}}: {{CPUTime,-{ColWidth}}} | {{ExecutorTime,-{ColWidth}}} | {{FileCount,-{ColWidth}}}";
				logger.LogInformation(Format, timingPrefix, timingData.CPUTiming, timingData.ExecutorTiming, timingData.NumFiles);
			}
			else
			{
				const string Format = $"  {{TimingPrefix,-{FirstColWidth}}}: Failed";
				logger.LogInformation(Format, timingPrefix);
			}
		}

		/// <summary>
		/// Returns best compile timings after building the module times
		/// </summary>
		private static async Task<TimingData> GetBestCompileModuleTimeAsync(string logPrefix, BuildConfiguration buildConfiguration, TargetDescriptor targetDescriptor, UEBuildModule module, ILogger logger, int unitySize, bool priming, bool disableUnity)
		{
			const int CompileCount = 3;
			List<TimingData> allTimingData = [];
			for (int compileIndex = 0; compileIndex < CompileCount; compileIndex++)
			{
				TimingData newTimingData = await CompileModuleAsync(logPrefix, buildConfiguration, targetDescriptor, module, logger, unitySize, priming, disableUnity);
				if (!newTimingData.IsValid())
				{
					return newTimingData;
				}
				allTimingData.Add(newTimingData);
			}

			TimingData? bestTimingData = allTimingData.MinBy(timingData => timingData.ExecutorTiming);
			bestTimingData ??= allTimingData[0];
			return bestTimingData;
		}

		/// <summary>
		/// Compiles the module and returns the timing information
		/// </summary>
		private static async Task<TimingData> CompileModuleAsync(string logPrefix, BuildConfiguration buildConfiguration, TargetDescriptor targetDescriptor, UEBuildModule module, ILogger logger, int unitySize, bool priming, bool disableUnity)
		{
			// Store the old arguments
			string[] oldArgs = targetDescriptor.AdditionalArguments.GetRawArray();
			TimingData newTimingData = new();

			try
			{
				if (!priming)
				{
					// Clear the output directory
					logger.LogInformation("{LogPrefix}Deleting intermediate directory...", logPrefix);
					try
					{
						DirectoryItem intermDir = DirectoryItem.GetItemByDirectoryReference(module.IntermediateDirectory);
						intermDir.CacheFiles();
						intermDir.ResetCachedInfo();
						DirectoryReference.Delete(module.IntermediateDirectory, true);
					}
					catch (Exception ex)
					{
						logger.LogError(ex, "{LogPrefix}Failed to delete {Module}'s intermediate directory.", logPrefix, module.Name);
					}

					// Add the module name to the cmdline
					targetDescriptor.AdditionalArguments = targetDescriptor.AdditionalArguments.Append([$"-BytesPerUnityCPP={unitySize}", "-DisableModuleNumIncludedBytesPerUnityCPPOverride"]);
					targetDescriptor.UseUnityBuild = !disableUnity;
				}

				using (ISourceFileWorkingSet workingSet = new EmptySourceFileWorkingSet())
				{
					if (priming)
					{
						logger.LogInformation("{LogPrefix}Priming module...", logPrefix);
					}
					else if (disableUnity)
					{
						logger.LogInformation("{LogPrefix}Compiling with no unity files...", logPrefix);
					}
					else
					{
						logger.LogInformation("{LogPrefix}Compiling with unity size '{UnitySize}'...", logPrefix, unitySize);
					}

					TimingLogger newTimingLogger = new(logger);
					await BuildMode.BuildAsync([targetDescriptor], buildConfiguration, workingSet, BuildOptions.None, null, new(), newTimingLogger);
					newTimingData = newTimingLogger.TimingData;
				}
			}
			catch
			{
				logger.LogInformation("{LogPrefix}Compile Failed", logPrefix);
			}

			newTimingData.UnitySize = unitySize;
			EpicGames.Core.Log.EventParser.Flush(); // we need flush here to get all the logging info for this build
			if (!priming)
			{
				if (newTimingData.IsValid())
				{
					logger.LogInformation(
						"{LogPrefix}Finished: CPUTime:{CPUTime}s | ExecutorTime:{ExecutorTime}s | NumFiles:{FileCount}",
						logPrefix,
						newTimingData.CPUTiming,
						newTimingData.ExecutorTiming,
						newTimingData.NumFiles);
				}
			}

			// Restore the old arguments
			targetDescriptor.AdditionalArguments = new CommandLineArguments(oldArgs);

			return newTimingData;
		}
	}
}
