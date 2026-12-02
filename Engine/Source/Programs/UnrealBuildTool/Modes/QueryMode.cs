// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Concurrent;
using System.Collections.Immutable;
using System.Text.Json;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	// TODO: Namespacing?
	enum QueryType
	{
		Capabilities,
		AvailableTargets,
		TargetDetails,
		TargetModuleReferences,
		CompileDetails,
		EnabledPlugins,
	}

	internal class TargetIntellisenseInfo
	{
		internal class CompileSettings
		{
			public List<string> IncludePaths { get; set; } = [];
			public List<string> Defines { get; set; } = [];
			public string? Standard { get; set; }
			public List<string> ForcedIncludes { get; set; } = [];
			public string? CompilerPath { get; set; }
			public List<string> CompilerArgs { get; set; } = [];
			public Dictionary<string, List<string>> CompilerAdditionalArgs { get; set; } = [];
			public string? WindowsSdkVersion { get; set; }
		}

		public ConcurrentDictionary<UEBuildModule, CompileSettings> ModuleToCompileSettings = [];
		public ConcurrentDictionary<DirectoryReference, UEBuildModule> DirToModule = [];

		public UEBuildModule? FindModuleForFile(FileReference file)
		{
			DirectoryReference? dir = file.Directory;
			while (dir != null)
			{
				if (DirToModule.TryGetValue(dir, out UEBuildModule? module))
				{
					return module;
				}
				dir = dir.ParentDirectory;
			}
			return null;
		}

		public UEBuildModule? FindModuleForDirectory(DirectoryReference directory)
		{
			DirectoryReference? dir = directory;
			while (dir != null)
			{
				if (DirToModule.TryGetValue(dir, out UEBuildModule? module))
				{
					return module;
				}
				dir = dir.ParentDirectory;
			}
			return null;
		}
	}

	internal class LaunchSettings
	{
		public string? Description { get; set; }
		public string? BinaryPath { get; set; }
		public List<string> Arguments { get; set; } = [];
	}

	internal class TargetConfigs
	{
		public string TargetPath { get; set; } = String.Empty;
		public string ProjectPath { get; set; } = String.Empty;
		public string TargetType { get; set; } = String.Empty;
		public List<string> Platforms { get; set; } = [];
		public List<string> Configurations { get; set; } = [];
	}

	internal sealed class QueryMode : IToolMode<QueryMode>
	{
		public static string Name => "Query";
		public static ToolModeOptions Options => ToolModeOptions.BuildPlatforms | ToolModeOptions.XmlConfig | ToolModeOptions.UseStartupTraceListener;

		public static string BaseLogName => "Log_Query";

		[CommandLine("-OutputPath=")]
		public FileReference? OutputPath = null;

		[CommandLine("-Query=")]
		public QueryType? Query = null;

		[CommandLine("-LoadTargets")]
		public bool LoadTargets = false;

		[CommandLine("-IncludeEngineSource=")]
		public bool IncludeEngineSource = true;

		[CommandLine("-Target=")]
		public string? TargetName;

		[CommandLine("-Configuration=")]
		public string? TargetConfiguration;

		[CommandLine("-Platform=")]
		public string? TargetPlatform;

		[CommandLine("-Indented")]
		public bool Indented;

		[CommandLine("-NoIntellisense")]
		public bool NoIntellisense = false;

		private readonly BuildConfiguration _buildConfiguration = new();

		private ProjectGenerationContext? _generationContext;

		public Task<int> ExecuteAsync(CommandLineArguments arguments, ILogger logger)
		{
			arguments.ApplyTo(this);

			XmlConfig.ApplyTo(_buildConfiguration);
			arguments.ApplyTo(_buildConfiguration);

			bool generateProjectFiles = UsesProjectFileGeneration(Query);
			ProjectFileGenerator.GenerateProjectFiles = generateProjectFiles;
			_generationContext = new(generateProjectFiles, !generateProjectFiles);

			if (Query == null)
			{
				return Task.FromResult(0);
			}

			JsonSerializerOptions responseOptions = new()
			{
				PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
				WriteIndented = Indented,
			};
			switch (Query)
			{
				case QueryType.Capabilities:
					logger.LogInformation("QueryCapabilities");
					return QueryCapabilitiesAsync(logger, responseOptions);
				case QueryType.AvailableTargets:
					logger.LogInformation("QueryAvailableTargets");
					return QueryAvailableTargetsAsync(arguments, logger, responseOptions);
				case QueryType.TargetDetails:
					logger.LogInformation("QueryTargetDetails");
					return QueryTargetDetailsAsync(arguments, logger, responseOptions);
				case QueryType.TargetModuleReferences:
					logger.LogInformation("QueryTargetModuleReferences");
					return QueryTargetModuleReferencesAsync(arguments, logger, responseOptions);
				case QueryType.EnabledPlugins:
					logger.LogInformation("QueryEnabledPlugins");
					return QueryEnabledPluginsAsync(arguments, logger, responseOptions);
				case QueryType.CompileDetails:
					logger.LogInformation("QueryCompileDetails");
					return QueryCompileDetailsAsync(arguments, logger, responseOptions);
			}

			return Task.FromResult(0);
		}

		/// <summary>
		/// Whether a query creates its targets in project-generation mode.
		/// </summary>
		/// <param name="query">The query to run</param>
		/// <returns>True if the query uses project-generation mode</returns>
		internal static bool UsesProjectFileGeneration(QueryType? query) => query switch
		{
			// Must honor the target rules' plugin overrides to report the plugins a normal build enables
			QueryType.EnabledPlugins => false,
			// Reports the module references of a normal build
			QueryType.TargetModuleReferences => false,
			_ => true,
		};

		private async Task WriteResultsAsync(object? value, JsonSerializerOptions jsonOptions, ILogger logger)
		{
			if (OutputPath == null)
			{
				Console.WriteLine(JsonSerializer.Serialize(value, jsonOptions));
				return;
			}
			DirectoryReference.CreateDirectory(OutputPath.Directory);
			using FileStream stream = new(OutputPath.FullName, FileMode.Create, FileAccess.Write);
			logger.LogInformation("Writing {File}...", OutputPath.FullName);
			await JsonSerializer.SerializeAsync(stream, value, jsonOptions);
		}

		private async Task<int> QueryCapabilitiesAsync(ILogger logger, JsonSerializerOptions jsonOptions)
		{
			var reply = new
			{
				Queries = new List<string>
				{
					QueryType.Capabilities.ToString(),
					QueryType.AvailableTargets.ToString(),
					QueryType.TargetDetails.ToString(),
					QueryType.TargetModuleReferences.ToString(),
					QueryType.CompileDetails.ToString(),
					QueryType.EnabledPlugins.ToString(),
				}
			};
			await WriteResultsAsync(reply, jsonOptions, logger);
			return 0;
		}

		/// <summary>
		/// Queries the resolved enabled plugins using the target's normal build rules.
		/// </summary>
		private async Task<int> QueryEnabledPluginsAsync(CommandLineArguments arguments, ILogger logger, JsonSerializerOptions jsonOptions)
		{
			if (TargetName == null || TargetConfiguration == null || TargetPlatform == null)
			{
				logger.LogError("EnabledPlugins requires Target, Configuration and Platform arguments");
				return 1;
			}

			Utils.TryParseProjectFileArgument(arguments, logger, out FileReference? projectFileArg);
			List<string> rawArgs = [TargetName, TargetConfiguration, TargetPlatform];
			if (projectFileArg != null)
			{
				rawArgs.Add(projectFileArg.ToString());
			}
			rawArgs.AddRange(arguments.GetUnusedArguments());
			List<TargetDescriptor> targetDescriptors = [];
			TargetDescriptor.ParseSingleCommandLine(new CommandLineArguments([.. rawArgs]), false, false, false, targetDescriptors, logger);
			if (targetDescriptors.Count != 1)
			{
				logger.LogError("EnabledPlugins requires exactly one target");
				return 1;
			}
			targetDescriptors[0].GenerationContext = _generationContext;

			try
			{
				UEBuildTarget target;
				string mutexName = GlobalSingleInstanceMutex.GetUniqueMutexForPath(UEBuildTargetCreateMutexName, Unreal.RootDirectory);
				using (await SingleInstanceMutex.AcquireAsync(mutexName))
				{
					target = UEBuildTarget.Create(targetDescriptors[0], _buildConfiguration, logger);
				}

				var result = new
				{
					EnabledPlugins = new SortedSet<string>(target.EnabledPlugins?.Select(plugin => plugin.Name) ?? [])
				};

				await WriteResultsAsync(result, jsonOptions, logger);
				return 0;
			}
			catch (Exception ex)
			{
				logger.LogError(ex, "Failed to query enabled plugins: {Error}", ex.Message);
				logger.LogDebug(ex, "Unhandled exception: {Ex}", ExceptionUtils.FormatExceptionDetails(ex));
				return 1;
			}
		}

		private async Task<int> QueryAvailableTargetsAsync(CommandLineArguments arguments, ILogger logger, JsonSerializerOptions jsonOptions)
		{
			try
			{
				Utils.TryParseProjectFileArgument(arguments, logger, out FileReference? projectFileArg);

				List<UnrealTargetPlatform> platforms = [];
				foreach (UnrealTargetPlatform platform in UnrealTargetPlatform.GetValidPlatforms())
				{
					// If there is a build platform present, add it to the SupportedPlatforms list
					UEBuildPlatform? buildPlatform;
					if (UEBuildPlatform.TryGetBuildPlatform(platform, out buildPlatform))
					{
						if (InstalledPlatformInfo.IsValidPlatform(platform, EProjectType.Code))
						{
							platforms.Add(platform);
						}
					}
				}

				List<UnrealTargetConfiguration> allowedTargetConfigurations = [];
				allowedTargetConfigurations = [.. Enum.GetValues(typeof(UnrealTargetConfiguration)).Cast<UnrealTargetConfiguration>()];

				List<UnrealTargetConfiguration> configurations = [];
				foreach (UnrealTargetConfiguration curConfiguration in allowedTargetConfigurations)
				{
					if (curConfiguration != UnrealTargetConfiguration.Unknown)
					{
						if (InstalledPlatformInfo.IsValidConfiguration(curConfiguration, EProjectType.Code))
						{
							configurations.Add(curConfiguration);
						}
					}
				}

				List<FileReference> projects = projectFileArg != null ? [projectFileArg] : [.. NativeProjectsBase.EnumerateProjectFiles(logger)];
				List<FileReference> allTargetFiles = ProjectFileGenerator.DiscoverTargets(projects, logger, null, platforms, includeEngineSource: IncludeEngineSource, includeTempTargets: false);

				Dictionary<string, TargetConfigs> targets = [];
				string? defaultTarget = null;
				foreach (FileReference targetFilePath in allTargetFiles)
				{
					try
					{
						FileReference? projectPath = projects.FirstOrDefault(p => targetFilePath.IsUnderDirectory(p.Directory));
						string targetType = String.Empty;
						List<UnrealTargetConfiguration> supportedConfigurations = [.. configurations];
						List<UnrealTargetPlatform> supportedPlatforms = [.. platforms];
						if (LoadTargets)
						{
							List<string> rawArgs = [targetFilePath.GetFileNameWithoutAnyExtensions(), UnrealTargetConfiguration.Development.ToString(), UnrealTargetPlatform.Win64.ToString()];
							if (projectPath != null)
							{
								rawArgs.Add($"-Project={projectPath.FullName}");
							}
							CommandLineArguments args = new([.. rawArgs]);

							List<TargetDescriptor> targetDescriptors = [];
							TargetDescriptor.ParseSingleCommandLine(args, false, false, false, targetDescriptors, NullLogger.Instance);

							// Ensure the intermediate environment does not conflict with normal builds
							targetDescriptors[0].IntermediateEnvironment = UnrealIntermediateEnvironment.Query;
							targetDescriptors[0].GenerationContext = _generationContext;

							UEBuildTarget currentTarget;
							using (UbtTracer.StartActiveSpan("UEBuildTarget.Create()"))
							{
								bool usePrecompiled = false;

								// Prevent multiple conflicting processes building TargetRules at the same time
								string mutexName = GlobalSingleInstanceMutex.GetUniqueMutexForPath(UEBuildTargetCreateMutexName, Unreal.RootDirectory);
								using (await SingleInstanceMutex.AcquireAsync(mutexName))
								{
									currentTarget = UEBuildTarget.Create(targetDescriptors[0], false, false, usePrecompiled, targetDescriptors[0].IntermediateEnvironment, NullLogger.Instance);
								}
							}
							targetType = currentTarget.Rules.Type.ToString();
							supportedConfigurations = [.. currentTarget.Rules.SupportedConfigurations];
							supportedPlatforms = [.. currentTarget.Rules.SupportedPlatforms];
						}

						string targetName = targetFilePath.GetFileNameWithoutAnyExtensions();
						targets.Add(targetName, new TargetConfigs()
						{
							TargetPath = targetFilePath.FullName,
							ProjectPath = projectPath?.ToString() ?? String.Empty,
							TargetType = targetType,
							Configurations = [.. supportedConfigurations.Select(x => x.ToString())],
							Platforms = [.. supportedPlatforms.Select(x => x.ToString())]
						});
						if (defaultTarget == null || targetName == "UnrealEditor")
						{
							defaultTarget = targetName;
						}
					}
					catch (Exception)
					{
						continue;
					}
				}

				var reply = new
				{
					Targets = targets,
					DefaultTarget = defaultTarget,
					DefaultPlatform = platforms[0].ToString(),
					DefaultConfiguration = UnrealTargetConfiguration.Development.ToString(),
				};

				await WriteResultsAsync(reply, jsonOptions, logger);
				return 0;
			}
			catch (Exception ex)
			{
				logger.LogError("Failed to query available targets: {Error}", ex.Message);
				logger.LogDebug(ex, "Unhandled exception: {Ex}", ExceptionUtils.FormatExceptionDetails(ex));
				return 1;
			}
		}

		/// <summary>
		/// Get compile details for a single file, intended for IDE support.
		/// </summary>
		/// <example>
		/// Invoke UBT with:
		/// <c>-Mode=Query -Query=CompileDetails -OutputPath=C:\path\to\query.json -Target=UnrealEditor -Configuration=Development -Platform=Win64 -SingleFile="C:\path\to\file.cpp" -SyntaxCheckOnly</c>
		/// </example>
		private async Task<int> QueryCompileDetailsAsync(CommandLineArguments arguments, ILogger logger, JsonSerializerOptions jsonOptions)
		{
			if (TargetName == null)
			{
				logger.LogError("Missing argument Target");
				return 1;
			}
			if (TargetConfiguration == null)
			{
				logger.LogError("Missing argument Configuration");
				return 1;
			}
			if (TargetPlatform == null)
			{
				logger.LogError("Missing argument Platform");
				return 1;
			}

			Utils.TryParseProjectFileArgument(arguments, logger, out FileReference? projectFileArg);
			List<string> rawArgs = [TargetName, TargetConfiguration, TargetPlatform];
			if (projectFileArg != null)
			{
				rawArgs.Add(projectFileArg.ToString());
			}
			rawArgs.AddRange(arguments.GetUnusedArguments());
			CommandLineArguments args = new([.. rawArgs]);
			List<TargetDescriptor> targetDescriptors = [];

			TargetDescriptor.ParseSingleCommandLine(args, false, false, false, targetDescriptors, logger);
			if (targetDescriptors.Count != 1)
			{
				logger.LogError("Could not parse a target descriptor from the command line.");
				return 1;
			}

			TargetDescriptor descriptor = targetDescriptors[0];

			// Ensure the intermediate environment does not conflict with normal builds
			descriptor.IntermediateEnvironment = UnrealIntermediateEnvironment.Query;
			descriptor.GenerationContext = _generationContext;

			try
			{
				UEBuildTarget currentTarget;
				using (UbtTracer.StartActiveSpan("UEBuildTarget.Create()"))
				{
					bool usePrecompiled = false;

					// Prevent multiple conflicting processes building TargetRules at the same time
					string mutexName = GlobalSingleInstanceMutex.GetUniqueMutexForPath(UEBuildTargetCreateMutexName, Unreal.RootDirectory);
					using (await SingleInstanceMutex.AcquireAsync(mutexName))
					{
						currentTarget = UEBuildTarget.Create(descriptor, false, false, usePrecompiled, descriptor.IntermediateEnvironment, logger);
					}
				}

				// Create the makefile for the target and export the module information
				using ISourceFileWorkingSet workingSet = new EmptySourceFileWorkingSet();
				TargetMakefile makefile;
				try
				{
					makefile = await BuildMode.CreateMakefileAsync(_buildConfiguration, descriptor, workingSet, logger);
					List<LinkedAction> linkedActions = makefile.Actions.ConvertAll(x => new LinkedAction(x, descriptor));
					(_, ImmutableArray<LinkedAction> producedActions) = BuildMode.HandleSpecificFileActions(_buildConfiguration, descriptor, makefile, linkedActions, logger);
					if (producedActions.Length != 1)
					{
						logger.LogError("Could not identify a specific file action. Please check the command-line.");
						return -1;
					}
					LinkedAction action = producedActions[0];

					var result = new
					{
						Executable = action.CommandPath,
						Arguments = action.CommandArguments,
					};
					await WriteResultsAsync(result, jsonOptions, logger);
					return 0;
				}
				finally
				{
					SourceFileMetadataCache.SaveAll();
				}
			}
			catch (Exception ex)
			{
				logger.LogError(ex, "Failed to query compile details: {Error}", ex.Message);
				logger.LogDebug(ex, "Unhandled exception: {Ex}", ExceptionUtils.FormatExceptionDetails(ex));
				return 1;
			}
		}

		private async Task<int> QueryTargetDetailsAsync(CommandLineArguments arguments, ILogger logger, JsonSerializerOptions jsonOptions)
		{
			if (TargetName == null)
			{
				logger.LogError("Missing argument Target");
				return 1;
			}
			else if (TargetConfiguration == null)
			{
				logger.LogError("Missing argument Configuration");
				return 1;
			}
			else if (TargetPlatform == null)
			{
				logger.LogError("Missing argument Platform");
				return 1;
			}

			Utils.TryParseProjectFileArgument(arguments, logger, out FileReference? projectFileArg);
			List<string> rawArgs = [TargetName, TargetConfiguration, TargetPlatform];
			if (projectFileArg != null)
			{
				rawArgs.Add(projectFileArg.ToString());
			}
			rawArgs.AddRange(arguments.GetUnusedArguments());
			rawArgs.Add("-NoPCHChain"); // Currently unsupported
			CommandLineArguments args = new([.. rawArgs]);
			List<TargetDescriptor> targetDescriptors = [];

			TargetDescriptor.ParseSingleCommandLine(args, false, false, false, targetDescriptors, logger);
			if (targetDescriptors.Count == 0)
			{
				// TOOD: Error 
				return 1;
			}

			// Ensure the intermediate environment does not conflict with normal builds
			targetDescriptors[0].IntermediateEnvironment = UnrealIntermediateEnvironment.Query;
			targetDescriptors[0].GenerationContext = _generationContext;

			try
			{
				UEBuildTarget currentTarget;
				using (UbtTracer.StartActiveSpan("UEBuildTarget.Create()"))
				{
					bool usePrecompiled = false;

					// Prevent multiple conflicting processes building TargetRules at the same time
					string mutexName = GlobalSingleInstanceMutex.GetUniqueMutexForPath(UEBuildTargetCreateMutexName, Unreal.RootDirectory);
					using (await SingleInstanceMutex.AcquireAsync(mutexName))
					{
						currentTarget = UEBuildTarget.Create(targetDescriptors[0], false, false, usePrecompiled, targetDescriptors[0].IntermediateEnvironment, logger);
					}
				}

				UEBuildBinary? launchBinary = currentTarget.Binaries.FirstOrDefault(binary => binary.Modules.Any(module => module.Name == currentTarget.Rules.LaunchModuleName));
				if (launchBinary == null)
				{
					throw new BuildException("Unable to find launch binary for target");
				}

				LaunchSettings currentLaunchSettings = new();
				currentLaunchSettings.Description = $"{currentTarget.TargetName} {currentTarget.Configuration} {currentTarget.Platform}";
				currentLaunchSettings.BinaryPath = launchBinary.OutputFilePath.FullName;
				if (currentTarget.ProjectFile != null && currentTarget.TargetType != TargetType.Program)
				{
					currentLaunchSettings.Arguments.Add(currentTarget.ProjectFile.FullName);
				}

				TargetIntellisenseInfo? currentTargetIntellisenseInfo = null;
				if (!NoIntellisense)
				{
					// Create the makefile for the target and export the module information
					{
						using ISourceFileWorkingSet workingSet = new EmptySourceFileWorkingSet();
						TargetMakefile makefile;
						try
						{
							makefile = await BuildMode.CreateMakefileAsync(_buildConfiguration, targetDescriptors[0], workingSet, logger);
						}
						finally
						{
							SourceFileMetadataCache.SaveAll();
						}
					}

					currentTargetIntellisenseInfo = new TargetIntellisenseInfo();
					// Partially duplicated from UEBuildTarget.Build because we just want to get C++ compile actions without running UHT
					// or generating link actions / full dependency graph 
					CppConfiguration cppConfiguration = UEBuildTarget.GetCppConfiguration(currentTarget.Configuration);
					SourceFileMetadataCache metadataCache = SourceFileMetadataCache.CreateHierarchy(null, logger);
					CppCompileEnvironment globalCompileEnvironment = new(currentTarget.Platform, cppConfiguration, currentTarget.Architectures, metadataCache);
					LinkEnvironment globalLinkEnvironment = new(globalCompileEnvironment.Platform, globalCompileEnvironment.Configuration, globalCompileEnvironment.Architectures);

					UEToolChain targetToolChain = currentTarget.CreateToolchain(currentTarget.Platform, logger);
					targetToolChain.SetEnvironmentVariables();
					currentTarget.SetupGlobalEnvironment(targetToolChain, globalCompileEnvironment, globalLinkEnvironment);

					if (currentTarget.Rules.bUseSharedPCHs)
					{
						// Find all the shared PCHs.
						currentTarget.FindSharedPCHs(currentTarget.Binaries, globalCompileEnvironment, logger);

						// Create all the shared PCH instances before processing the modules
						UEBuildTarget.CreateSharedPCHInstances(currentTarget.Rules, targetToolChain, currentTarget.Binaries, globalCompileEnvironment, new NullActionGraphBuilder(logger), logger);
					}

					await Parallel.ForEachAsync(currentTarget.Binaries, async (binary, cancellationToken) =>
					{
						CppCompileEnvironment binaryCompileEnvironment = binary.CreateBinaryCompileEnvironment(globalCompileEnvironment);

						IEnumerable<UEBuildModuleCPP> modules = binary.Modules.OfType<UEBuildModuleCPP>().Where(x => x.Binary == binary);

						await Parallel.ForEachAsync(modules, (module, cancellationToken) =>
						{
							if (currentTargetIntellisenseInfo.ModuleToCompileSettings.ContainsKey(module))
							{
								return ValueTask.CompletedTask;
							}

							foreach (DirectoryItem dir in module.ModuleDirectories)
							{
								currentTargetIntellisenseInfo.DirToModule.TryAdd(dir.Location, module);
							}
							if (module.GeneratedCodeDirectory != null)
							{
								currentTargetIntellisenseInfo.DirToModule.TryAdd(module.GeneratedCodeDirectory, module);
							}

							CppCompileEnvironment moduleCompileEnvironment = module.CreateCompileEnvironmentForIntellisense(currentTarget.Rules, binaryCompileEnvironment, logger);
							if (moduleCompileEnvironment.PrecompiledHeaderAction == PrecompiledHeaderAction.Include)
							{
								FileItem includeHeader = FileItem.GetItemByFileReference(moduleCompileEnvironment.PrecompiledHeaderIncludeFilename!);
								moduleCompileEnvironment.ForceIncludeFiles.Insert(0, includeHeader);
							}

							// Remove include paths and defintiions from an environment used to get the command line args
							CppCompileEnvironment moduleCompileEnvironmentForArgs = new(moduleCompileEnvironment);
							moduleCompileEnvironmentForArgs.SystemIncludePaths.Clear();
							moduleCompileEnvironmentForArgs.UserIncludePaths.Clear();
							moduleCompileEnvironmentForArgs.Definitions.Clear();

							TargetIntellisenseInfo.CompileSettings settings = new();
							settings.IncludePaths.AddRange(moduleCompileEnvironment.UserIncludePaths.Select(x => x.ToString()));
							settings.IncludePaths.AddRange(moduleCompileEnvironment.SystemIncludePaths.Select(x => x.ToString()));
							if (targetToolChain is VCToolChain targetVCToolChain)
							{
								settings.IncludePaths.AddRange(targetVCToolChain.GetVCIncludePaths().Select(x => x.ToString()));
							}
							settings.Defines = moduleCompileEnvironment.Definitions;
							settings.Standard = moduleCompileEnvironment.CppStandard.ToString();
							settings.ForcedIncludes = [.. moduleCompileEnvironment.ForceIncludeFiles.Select(x => x.ToString())];
							settings.CompilerPath = targetToolChain.GetCppCompilerPath()?.ToString();
							settings.CompilerArgs = [.. targetToolChain.GetGlobalCommandLineArgs(moduleCompileEnvironmentForArgs)];
							settings.CompilerAdditionalArgs.Add("c", [.. targetToolChain.GetCCommandLineArgs(moduleCompileEnvironmentForArgs)]);
							settings.CompilerAdditionalArgs.Add("cpp", [.. targetToolChain.GetCPPCommandLineArgs(moduleCompileEnvironmentForArgs)]);
							settings.WindowsSdkVersion = currentTarget.Rules.WindowsPlatform.WindowsSdkVersion;
							currentTargetIntellisenseInfo.ModuleToCompileSettings.TryAdd(module, settings);

							return ValueTask.CompletedTask;
						});
					});
				}

				var result = new
				{
					DirToModule = currentTargetIntellisenseInfo?.DirToModule.ToImmutableSortedDictionary(x => x.Key.ToString(), x => x.Value.Name),
					ModuleToCompileSettings = currentTargetIntellisenseInfo?.ModuleToCompileSettings.ToImmutableSortedDictionary(x => x.Key.Name, x => x.Value),
					LaunchSettings = currentLaunchSettings,
					currentTarget.Rules.IsTestTarget
				};

				await WriteResultsAsync(result, jsonOptions, logger);
				return 0;
			}
			catch (Exception ex)
			{
				logger.LogError("Failed to query available targets: {Error}", ex.Message);
				logger.LogDebug(ex, "Unhandled exception: {Ex}", ExceptionUtils.FormatExceptionDetails(ex));
				return 1;
			}
		}

		private async Task<int> QueryTargetModuleReferencesAsync(CommandLineArguments arguments, ILogger logger, JsonSerializerOptions jsonOptions)
		{
			if (TargetName == null)
			{
				logger.LogError("Missing argument Target");
				return 1;
			}
			else if (TargetConfiguration == null)
			{
				logger.LogError("Missing argument Configuration");
				return 1;
			}
			else if (TargetPlatform == null)
			{
				logger.LogError("Missing argument Platform");
				return 1;
			}

			Utils.TryParseProjectFileArgument(arguments, logger, out FileReference? projectFileArg);
			List<string> rawArgs = [TargetName, TargetConfiguration, TargetPlatform];
			if (projectFileArg != null)
			{
				rawArgs.Add(projectFileArg.ToString());
			}
			rawArgs.AddRange(arguments.GetUnusedArguments());
			rawArgs.Add("-NoPCHChain"); // Currently unsupported
			CommandLineArguments args = new([.. rawArgs]);
			List<TargetDescriptor> targetDescriptors = [];

			TargetDescriptor.ParseSingleCommandLine(args, false, false, false, targetDescriptors, logger);
			if (targetDescriptors.Count == 0)
			{
				// TOOD: Error 
				return 1;
			}

			// Ensure the intermediate environment does not conflict with normal builds
			targetDescriptors[0].IntermediateEnvironment = UnrealIntermediateEnvironment.Query;
			targetDescriptors[0].GenerationContext = _generationContext;

			try
			{
				UEBuildTarget currentTarget;
				using (UbtTracer.StartActiveSpan("UEBuildTarget.Create()"))
				{
					bool usePrecompiled = false;

					// Prevent multiple conflicting processes building TargetRules at the same time
					string mutexName = GlobalSingleInstanceMutex.GetUniqueMutexForPath(UEBuildTargetCreateMutexName, Unreal.RootDirectory);
					using (await SingleInstanceMutex.AcquireAsync(mutexName))
					{
						currentTarget = UEBuildTarget.Create(targetDescriptors[0], false, false, usePrecompiled, targetDescriptors[0].IntermediateEnvironment, logger);
					}
				}

				UEBuildBinary? launchBinary = currentTarget.Binaries.FirstOrDefault(binary => binary.Modules.Any(module => module.Name == currentTarget.Rules.LaunchModuleName));
				if (launchBinary == null)
				{
					throw new BuildException("Unable to find launch binary for target");
				}

				// Create the makefile for the target and export the module information
				{
					using ISourceFileWorkingSet workingSet = new EmptySourceFileWorkingSet();
					TargetMakefile makefile;
					try
					{
						makefile = await BuildMode.CreateMakefileAsync(_buildConfiguration, targetDescriptors[0], workingSet, logger);
					}
					finally
					{
						SourceFileMetadataCache.SaveAll();
					}
				}

				ConcurrentDictionary<UEBuildModuleCPP, object> moduleInfo = [];

				await Parallel.ForEachAsync(currentTarget.Binaries, async (binary, cancellationToken) =>
				{
					IEnumerable<UEBuildModuleCPP> modules = binary.Modules.OfType<UEBuildModuleCPP>().Where(x => x.Binary == binary);

					await Parallel.ForEachAsync(modules, (module, cancellationToken) =>
					{
						if (moduleInfo.ContainsKey(module))
						{
							return ValueTask.CompletedTask;
						}

						var info = new
						{
							ShortName = module.Rules.ShortName,
							ModuleDirectory = module.ModuleDirectory.FullName,
							// Strip the query suffix from the target name so we output the real path.
							IntermediateDirectory = module.IntermediateDirectory.FullName.Replace($"{currentTarget.TargetName}QRY", currentTarget.TargetName, StringComparison.Ordinal),
							Public = new SortedSet<string>(module.PublicDependencyModules?.Where(x => x is UEBuildModuleCPP).Select(x => x.Name) ?? []),
							Private = new SortedSet<string>(module.PrivateDependencyModules?.Where(x => x is UEBuildModuleCPP).Select(x => x.Name) ?? []),
							PublicInclude = new SortedSet<string>(module.PublicIncludePathModules?.Where(x => x is UEBuildModuleCPP).Select(x => x.Name) ?? []),
							PrivateInclude = new SortedSet<string>(module.PrivateIncludePathModules?.Where(x => x is UEBuildModuleCPP).Select(x => x.Name) ?? []),
							DynamicallyLoaded = new SortedSet<string>(module.DynamicallyLoadedModules?.Where(x => x is UEBuildModuleCPP).Select(x => x.Name) ?? []),
							Circular = new SortedSet<string>(module.Rules.CircularlyReferencedDependentModules),
						};

						moduleInfo.TryAdd(module, info);

						return ValueTask.CompletedTask;
					});
				});

				var result = new
				{
					Modules = moduleInfo.ToImmutableSortedDictionary(x => x.Key.Name, x => x.Value)
				};

				await WriteResultsAsync(result, jsonOptions, logger);
				return 0;
			}
			catch (Exception ex)
			{
				logger.LogError("Failed to query available targets: {Error}", ex.Message);
				logger.LogDebug(ex, "Unhandled exception: {Ex}", ExceptionUtils.FormatExceptionDetails(ex));
				return 1;
			}
		}

		private const string UEBuildTargetCreateMutexName = "UnrealBuildTool_QueryMode_UEBuildTarget-Create";
	}
}
