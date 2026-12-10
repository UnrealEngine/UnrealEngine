// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Describes all of the information needed to initialize a UEBuildTarget object
	/// </summary>
	internal sealed record class TargetDescriptor
	{
		public const string TEST_TARGETS_SUFFIX = "Tests";

		public FileReference? ProjectFile { get; set; }
		public required string Name { get; set; }
		public UnrealTargetPlatform Platform { get; set; }
		public UnrealTargetConfiguration Configuration { get; set; }
		public required UnrealArchitectures Architectures { get; set; }
		public required CommandLineArguments AdditionalArguments { get; set; }
		public bool IsTestsTarget { get; set; }

		public static string GetTestedName(string name)
		{
			if (name.EndsWith(TEST_TARGETS_SUFFIX, StringComparison.Ordinal))
			{
				return name.Substring(0, name.Length - TEST_TARGETS_SUFFIX.Length);
			}
			return name;
		}

		/// <summary>
		/// Foreign plugin to compile against this target
		/// </summary>
		[CommandLine("-Plugin=")]
		public FileReference? ForeignPlugin { get; set; }

		/// <summary>
		/// Whether we should treat the ForeignPlugin argument as a local plugin for building purposes
		/// </summary>
		[CommandLine("-BuildPluginAsLocal")]
		public bool BuildPluginAsLocal { get; set; }

		/// <summary>
		/// When building a foreign plugin, whether to build plugins it depends on as well.
		/// </summary>
		[CommandLine("-BuildDependantPlugins")]
		public bool BuildDependantPlugins { get; set; }

		/// <summary>
		/// Set of module names to compile.
		/// </summary>
		[CommandLine("-Module=", ListSeparator = '+')]
		public HashSet<string> OnlyModuleNames { get; } = new(StringComparer.OrdinalIgnoreCase);

		/// <summary>
		/// Lists of files to compile
		/// </summary>
		[CommandLine("-FileList=")]
		public List<FileReference> FileLists { get; } = [];

		/// <summary>
		/// Individual file(s) to compile
		/// </summary>
		[CommandLine("-File=")]
		[CommandLine("-SingleFile=")]
		public List<FileReference> SpecificFilesToCompile { get; } = [];

		/// <summary>
		/// Relative path to file(s) to compile
		/// </summary>
		[CommandLine("-Files=", ListSeparator = ';')]
		public List<string> RelativePathsToSpecificFilesToCompile { get; } = [];

		/// <summary>
		/// Working directory when compiling with RelativePathsToSpecificFilesToCompile
		/// </summary>
		[CommandLine("-WorkingDir=")]
		public string? WorkingDir { get; set; }

		/// <summary>
		/// Will build all files that directly include any of the files provided in -SingleFile, not including generated code
		/// </summary>
		[CommandLine("-SingleFileBuildDependents")]
		public bool SingleFileBuildDependents { get; set; }

		/// <summary>
		/// Whether to perform hot reload for this target
		/// </summary>
		[CommandLine("-NoHotReload", Value = nameof(HotReloadMode.Disabled))]
		[CommandLine("-ForceHotReload", Value = nameof(HotReloadMode.FromIDE))]
		[CommandLine("-LiveCoding", Value = nameof(HotReloadMode.LiveCoding))]
		public HotReloadMode HotReloadMode { get; set; }

		/// <summary>
		/// Map of module name to suffix for hot reloading from the editor
		/// </summary>
		public Dictionary<string, int> HotReloadModuleNameToSuffix { get; } = new(StringComparer.OrdinalIgnoreCase);

		/// <summary>
		/// Path to a file containing a list of modules that may be modified for live coding.
		/// </summary>
		[CommandLine("-LiveCodingModules=")]
		public FileReference? LiveCodingModules { get; set; }

		/// <summary>
		/// Path to the manifest for passing info about the output to live coding
		/// </summary>
		[CommandLine("-LiveCodingManifest=")]
		public FileReference? LiveCodingManifest { get; set; }

		/// <summary>
		/// If a non-zero value, a live coding request will be terminated if more than the given number of actions are required.
		/// </summary>
		[CommandLine("-LiveCodingLimit=")]
		public uint LiveCodingLimit { get; set; }

		/// <summary>
		/// Suppress messages about building this target
		/// </summary>
		[CommandLine("-Quiet")]
		public bool Quiet { get; set; }

		/// <summary>
		/// Clean the target before trying to build it
		/// </summary>
		[CommandLine("-Rebuild")]
		public bool Rebuild { get; set; }

		/// <summary>
		/// Whether to unify C++ code into larger files for faster compilation.
		/// </summary>
		[CommandLine("-DisableUnity", Value = "false")]
		public bool UseUnityBuild { get; set; } = true;

		/// <summary>
		/// Whether to force C++ source files to be combined into larger files for faster compilation.
		/// </summary>
		[CommandLine("-ForceUnity")]
		public bool ForceUnityBuild { get; set; }

		/// <summary>
		/// Enables "include what you use" mode.
		/// </summary>
		[CommandLine("-IWYU")]
		public bool EnableIWYU { get; set; }

		/// <summary>
		/// Set when trying to profile a compile to make sure the environment is setup correctly.
		/// </summary>
		[CommandLine("-ProfilingCompile")]
		public bool ProfilingCompile { get; set; }

		/// <summary>
		/// Intermediate environment. Determines if the intermediates end up in a different folder than normal.
		/// </summary>
		public UnrealIntermediateEnvironment IntermediateEnvironment
		{
			get
			{
				if (_intermediateEnvironmentOverride.HasValue)
				{
					return _intermediateEnvironmentOverride.Value;
				}
				if (EnableIWYU)
				{
					return UnrealIntermediateEnvironment.IWYU;
				}
				if (!UseUnityBuild && !ForceUnityBuild)
				{
					return UnrealIntermediateEnvironment.NonUnity;
				}
				if (ProfilingCompile)
				{
					return UnrealIntermediateEnvironment.ProfilingCompile;
				}
				return UnrealIntermediateEnvironment.Default;
			}
			set => _intermediateEnvironmentOverride = value;
		}
		private UnrealIntermediateEnvironment? _intermediateEnvironmentOverride;

		/// <summary>
		/// Project generation context of the target, or null for the values that the project generation statics give when the target is created
		/// </summary>
		public ProjectGenerationContext? GenerationContext { get; set; }

		public OriginalTargetDescriptor Original { get; private set; }

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="projectFile">Path to the project file</param>
		/// <param name="targetName">Name of the target to build</param>
		/// <param name="platform">Platform to build for</param>
		/// <param name="configuration">Configuration to build</param>
		/// <param name="architectures">Architectures to build for</param>
		/// <param name="arguments">Other command-line arguments for the target</param>
		[SetsRequiredMembers]
		public TargetDescriptor(FileReference? projectFile, string targetName, UnrealTargetPlatform platform, UnrealTargetConfiguration configuration, UnrealArchitectures architectures, CommandLineArguments? arguments)
		{
			ProjectFile = projectFile;
			Name = targetName;
			Platform = platform;
			Configuration = configuration;
			if (architectures == null)
			{
				Architectures = UnrealArchitectureConfig.ForPlatform(platform).ActiveArchitectures(projectFile, targetName);
			}
			else
			{
				Architectures = architectures;
			}

			// If there are any additional command line arguments
			List<string> additionalArguments = [];
			if (arguments != null)
			{
				// Apply the arguments to this object
				arguments.ApplyTo(this);

				// Read the file lists
				foreach (FileReference fileList in FileLists)
				{
					string[] files = FileReference.ReadAllLines(fileList);
					foreach (string file in files.Where(x => !String.IsNullOrWhiteSpace(x)))
					{
						SpecificFilesToCompile.Add(FileReference.Combine(Unreal.RootDirectory, file));
					}
				}

				// Create the full path for the files specified in RelativePathsToSpecificFilesToCompile
				DirectoryReference currentWorkingDir = Unreal.RootDirectory;
				if (WorkingDir != null)
				{
					currentWorkingDir = new DirectoryReference(WorkingDir);
				}

				foreach (string relativeFilePath in RelativePathsToSpecificFilesToCompile)
				{
					SpecificFilesToCompile.Add(FileReference.Combine(currentWorkingDir, relativeFilePath));
				}

				// Parse all the hot-reload module names
				foreach (string moduleWithSuffix in arguments.GetValues("-ModuleWithSuffix="))
				{
					int suffixIdx = moduleWithSuffix.LastIndexOf(',');
					if (suffixIdx == -1)
					{
						throw new BuildException("Missing suffix argument from -ModuleWithSuffix=Name,Suffix");
					}

					string moduleName = moduleWithSuffix.Substring(0, suffixIdx);

					int suffix;
					if (!Int32.TryParse(moduleWithSuffix.AsSpan(suffixIdx + 1), out suffix))
					{
						throw new BuildException("Suffix for modules must be an integer");
					}

					HotReloadModuleNameToSuffix[moduleName] = suffix;
				}

				// Pull out all the arguments that haven't been used so far. Switches turned off with "=false" are kept as well: the target rules
				// can hold the same setting, which a config file may have turned on (-ForceUnity=false for bForceUnityBuild).
				for (int idx = 0; idx < arguments.Count; idx++)
				{
					if (!arguments.HasBeenUsed(idx) || arguments[idx].EndsWith("=false", StringComparison.OrdinalIgnoreCase))
					{
						additionalArguments.Add(arguments[idx]);
					}
				}
			}
			AdditionalArguments = new CommandLineArguments([.. additionalArguments]);

			Original = OriginalTargetDescriptor.From(this);
		}

		public static TargetDescriptor FromTargetInfo(TargetInfo info)
		{
			return new TargetDescriptor(info.ProjectFile, info.Name, info.Platform, info.Configuration, info.Architectures, info.Arguments);
		}

		/// <summary>
		/// Parse a list of target descriptors from the command line
		/// </summary>
		/// <param name="arguments">Command-line arguments</param>
		/// <param name="buildConfiguration">Build configuration to get common flags from</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>List of target descriptors</returns>
		public static List<TargetDescriptor> ParseCommandLine(CommandLineArguments arguments, BuildConfiguration buildConfiguration, ILogger logger)
		{
			List<TargetDescriptor> targetDescriptors = [];
			ParseCommandLine(arguments, buildConfiguration.UsePrecompiled, buildConfiguration.SkipRulesCompile, buildConfiguration.ForceRulesCompile, targetDescriptors, logger);

			// apply the intermediate environment from the build configuration
			if (buildConfiguration.IntermediateEnvironment.HasValue)
			{
				foreach (TargetDescriptor targetDescriptor in targetDescriptors)
				{
					targetDescriptor.IntermediateEnvironment = buildConfiguration.IntermediateEnvironment.Value;
					// We have to remake the original to include the corrected IntermediateEnvironment.
					// This should be included in the original as it's still before it's been handed over to the user.
					targetDescriptor.Original = OriginalTargetDescriptor.From(targetDescriptor);
				}
			}

			return targetDescriptors;
		}

		/// <summary>
		/// Parse a list of target descriptors from the command line
		/// </summary>
		/// <param name="arguments">Command-line arguments</param>
		/// <param name="usePrecompiled">Whether to use a precompiled engine distribution</param>
		/// <param name="skipRulesCompile">Whether to skip compiling rules assemblies</param>
		/// <param name="forceRulesCompile">Whether to always compile all rules assemblies</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>List of target descriptors</returns>
		public static List<TargetDescriptor> ParseCommandLine(CommandLineArguments arguments, bool usePrecompiled, bool skipRulesCompile, bool forceRulesCompile, ILogger logger)
		{
			List<TargetDescriptor> targetDescriptors = [];
			ParseCommandLine(arguments, usePrecompiled, skipRulesCompile, forceRulesCompile, targetDescriptors, logger);
			return targetDescriptors;
		}

		public static IEnumerable<FileReference?> ParseCommandLineForProjects(CommandLineArguments arguments, ILogger logger)
		{
			List<TargetDescriptor> simplifiedTargetDescriptors = [];
			ParseCommandLine(arguments, false, true, false, createSimplifiedDescriptors: true, simplifiedTargetDescriptors, logger);
			return simplifiedTargetDescriptors.Select(x => x.ProjectFile);
		}

		/// <summary>
		/// Parse a list of target descriptors from the command line
		/// </summary>
		/// <param name="arguments">Command-line arguments</param>
		/// <param name="usePrecompiled">Whether to use a precompiled engine distribution</param>
		/// <param name="skipRulesCompile">Whether to skip compiling rules assemblies</param>
		/// <param name="forceRulesCompile">Whether to always compile rules assemblies</param>
		/// <param name="targetDescriptors">Receives the list of parsed target descriptors</param>
		/// <param name="logger">Logger for output</param>
		public static void ParseCommandLine(CommandLineArguments arguments, bool usePrecompiled, bool skipRulesCompile, bool forceRulesCompile, List<TargetDescriptor> targetDescriptors, ILogger logger)
		{
			// call the internal one
			ParseCommandLine(arguments, usePrecompiled, skipRulesCompile, forceRulesCompile, createSimplifiedDescriptors: false, targetDescriptors, logger);
		}

		private static void ParseCommandLine(CommandLineArguments arguments, bool usePrecompiled, bool skipRulesCompile, bool forceRulesCompile, bool createSimplifiedDescriptors, List<TargetDescriptor> targetDescriptors, ILogger logger)
		{
			List<string> targetLists;
			arguments = arguments.Remove("-TargetList=", out targetLists);

			List<string> targets;
			arguments = arguments.Remove("-Target=", out targets);

			// We don't have defined equality semantics to compare target descriptors, so catch any textual duplicates passed to us.
			// This is a safeguard, as duplicate targets are not handled 100% correctly by the rest of UBT.
			targetLists = [.. targetLists.Distinct(StringComparer.OrdinalIgnoreCase)];
			targets = [.. targets.Distinct(StringComparer.OrdinalIgnoreCase)];

			if (targetLists.Count > 0 || targets.Count > 0)
			{
				// Try to parse multiple arguments from a single command line
				foreach (string targetList in targetLists)
				{
					string[] lines = File.ReadAllLines(targetList);
					foreach (string line in lines)
					{
						string trimLine = line.Trim();
						if (trimLine.Length > 0 && trimLine[0] != ';')
						{
							CommandLineArguments newArguments = arguments.Append(CommandLineArguments.Split(trimLine));
							ParseCommandLine(newArguments, usePrecompiled, skipRulesCompile, forceRulesCompile, createSimplifiedDescriptors, targetDescriptors, logger);
						}
					}
				}

				foreach (string target in targets)
				{
					CommandLineArguments newArguments = arguments.Append(CommandLineArguments.Split(target));
					ParseCommandLine(newArguments, usePrecompiled, skipRulesCompile, forceRulesCompile, createSimplifiedDescriptors, targetDescriptors, logger);
				}
			}
			else
			{
				// Otherwise just process the whole command line together
				ParseSingleCommandLine(arguments, usePrecompiled, skipRulesCompile, forceRulesCompile, createSimplifiedDescriptors, targetDescriptors, logger);
			}
		}

		/// <summary>
		/// Parse a list of target descriptors from the command line
		/// </summary>
		/// <param name="arguments">Command-line arguments</param>
		/// <param name="usePrecompiled">Whether to use a precompiled engine distribution</param>
		/// <param name="skipRulesCompile">Whether to skip compiling rules assemblies</param>
		/// <param name="forceRulesCompile">Whether to always compile all rules assemblies</param>
		/// <param name="targetDescriptors">List of target descriptors</param>
		/// <param name="logger">Logger for output</param>
		public static void ParseSingleCommandLine(CommandLineArguments arguments, bool usePrecompiled, bool skipRulesCompile, bool forceRulesCompile, List<TargetDescriptor> targetDescriptors, ILogger logger)
		{
			// call the internal one
			ParseSingleCommandLine(arguments, usePrecompiled, skipRulesCompile, forceRulesCompile, createSimplifiedDescriptors: false, targetDescriptors, logger);
		}

		private static void ParseSingleCommandLine(CommandLineArguments arguments, bool usePrecompiled, bool skipRulesCompile, bool forceRulesCompile, bool createSimplifiedDescriptors, List<TargetDescriptor> targetDescriptors, ILogger logger)
		{
			List<UnrealTargetPlatform> platforms = [];
			List<UnrealTargetConfiguration> configurations = [];
			List<string> targetNames = [];
			FileReference? projectFile = arguments.GetFileReferenceOrDefault("-Project=", null);

			// Settings for creating/using static libraries for the engine
			for (int argumentIndex = 0; argumentIndex < arguments.Count; argumentIndex++)
			{
				string argument = arguments[argumentIndex];
				if (argument.Length > 0 && argument[0] != '-')
				{
					// Mark this argument as used. We'll interpret it as one thing or another.
					arguments.MarkAsUsed(argumentIndex);

					// Check if it's a project file argument
					if (argument.EndsWith(".uproject", StringComparison.OrdinalIgnoreCase))
					{
						FileReference newProjectFile = new(argument);
						if (projectFile != null && projectFile != newProjectFile)
						{
							throw new BuildException("Multiple project files specified on command line (first {0}, then {1})", projectFile, newProjectFile);
						}
						projectFile = new FileReference(argument);
						continue;
					}

					// Split it into separate arguments
					string[] inlineArguments = argument.Split('+');

					// Try to parse them as platforms
					UnrealTargetPlatform parsedPlatform;
					if (UnrealTargetPlatform.TryParse(inlineArguments[0], out parsedPlatform))
					{
						platforms.Add(parsedPlatform);
						for (int inlineArgumentIdx = 1; inlineArgumentIdx < inlineArguments.Length; inlineArgumentIdx++)
						{
							platforms.Add(UnrealTargetPlatform.Parse(inlineArguments[inlineArgumentIdx]));
						}
						continue;
					}

					// Try to parse them as configurations
					UnrealTargetConfiguration parsedConfiguration;
					if (Enum.TryParse(inlineArguments[0], true, out parsedConfiguration))
					{
						configurations.Add(parsedConfiguration);
						for (int inlineArgumentIdx = 1; inlineArgumentIdx < inlineArguments.Length; inlineArgumentIdx++)
						{
							string inlineArgument = inlineArguments[inlineArgumentIdx];
							if (!Enum.TryParse(inlineArgument, true, out parsedConfiguration))
							{
								throw new BuildException("Invalid configuration '{0}'", inlineArgument);
							}
							configurations.Add(parsedConfiguration);
						}
						continue;
					}

					// Otherwise assume they are target names
					targetNames.AddRange(inlineArguments);
				}
			}

			if (platforms.Count == 0)
			{
				throw new BuildException("No platforms specified for target");
			}
			if (configurations.Count == 0)
			{
				throw new BuildException("No configurations specified for target");
			}

			// make a single simple descriptor with out a lot of processing or rules assembly creation
			if (createSimplifiedDescriptors)
			{
				// we expect either a targetname from the above loop, or -targetype combined with -project, so we should have -project or a TargetName already
				string? targetName = targetNames.FirstOrDefault();
				if (targetName == null)
				{
					if (projectFile == null)
					{
						logger.LogInformation("When looking for per-project SDK overrides, we got a commandline that could not be used to find a target project ({CmdLine})", arguments.ToString());
						return;
					}
					// just assume Game target type, it doesn't matter
					targetName = projectFile.GetFileNameWithoutAnyExtensions() + "Game";
				}
				if (projectFile == null)
				{
					NativeProjects.TryGetProjectForTarget(targetName, logger, out projectFile);
				}

				targetDescriptors.Add(new TargetDescriptor(projectFile, targetName, platforms.First(), configurations.First(), new UnrealArchitectures(UnrealArch.X64), arguments));

				// we are done now with simple descriptors
				return;
			}

			// Make sure the project file exists, and make sure we're using the correct case.
			if (projectFile != null)
			{
				FileInfo projectFileInfo = FileUtils.FindCorrectCase(projectFile.ToFileInfo());
				if (!projectFileInfo.Exists)
				{
					throw new BuildException("Unable to find project '{0}'.", projectFile);
				}
				projectFile = new FileReference(projectFileInfo);
			}

			// Expand all the platforms, architectures and configurations
			foreach (UnrealTargetPlatform platform in platforms.Distinct())
			{
				// Make sure the platform is valid
				if (!InstalledPlatformInfo.IsValid(null, platform, null, EProjectType.Code, InstalledPlatformState.Downloaded))
				{
					if (!InstalledPlatformInfo.IsValid(null, platform, null, EProjectType.Code, InstalledPlatformState.Supported))
					{
						throw new BuildException("The {0} platform is not supported from this engine distribution.", platform);
					}
					else
					{
						throw new BuildException("Missing files required to build {0} targets. Enable {0} as an optional download component in the Epic Games Launcher.", platform);
					}
				}

				UEBuildPlatform buildPlatform = UEBuildPlatform.GetBuildPlatform(platform);

				// Parse the architecture parameter, or use null to look up platform defaults later
				string paramArchitectureList = arguments.GetStringOrDefault("-Architecture=", "") + arguments.GetStringOrDefault("-Architectures=", "");
				UnrealArchitectures? paramArchitectures = UnrealArchitectures.FromString(paramArchitectureList, platform);

				foreach (UnrealTargetConfiguration configuration in configurations.Distinct())
				{
					// Create all the target descriptors for targets specified by type
					foreach (string targetTypeString in arguments.GetValues("-TargetType="))
					{
						TargetType targetType;
						if (!Enum.TryParse(targetTypeString, out targetType))
						{
							throw new BuildException("Invalid target type '{0}'", targetTypeString);
						}

						if (projectFile == null)
						{
							targetNames.Add(RulesCompiler.CreateEngineRulesAssembly(usePrecompiled, skipRulesCompile, forceRulesCompile, logger).GetTargetNameByType(targetType, platform, configuration, null, logger));
						}
						else
						{
							targetNames.Add(RulesCompiler.CreateProjectRulesAssembly(projectFile, usePrecompiled, skipRulesCompile, forceRulesCompile, logger).GetTargetNameByType(targetType, platform, configuration, projectFile, logger));
						}
					}

					// Make sure we could parse something
					if (targetNames.Count == 0)
					{
						throw new BuildException("No target name was specified on the command-line.");
					}

					// Create all the target descriptors
					foreach (string targetName in targetNames)
					{
						FileReference? targetProjectFile = projectFile;
						UnrealArchitectures architectures;

						// If a project file was not specified see if we can find one
						if (targetProjectFile == null && NativeProjects.TryGetProjectForTarget(targetName, logger, out targetProjectFile))
						{
							logger.LogDebug("Found project file for {TargetName} - {ProjectFile}", targetName, targetProjectFile);
						}
						// Programs can have a .uproject without finding a matching .Target (since the source and metadata directories are split up)
						if (targetProjectFile == null)
						{
							// find one with a matching name
							targetProjectFile = NativeProjectsBase.EnumerateProjectFiles(logger)
								.Where(x => x.GetFileNameWithoutAnyExtensions().Equals(targetName, StringComparison.OrdinalIgnoreCase))
								.FirstOrDefault();
						}
						// An engine target that no native project claims can still have its own project. Its target file is in the project's
						// Source folder, so the .uproject is in the folder above.
						if (targetProjectFile == null)
						{
							FileReference? targetFile = RulesCompiler.CreateEngineRulesAssembly(usePrecompiled, skipRulesCompile, forceRulesCompile, logger).GetTargetFileName(targetName);
							DirectoryReference? projectDirectory = targetFile?.Directory.ParentDirectory;
							if (projectDirectory != null)
							{
								List<FileReference> projectFiles = [.. DirectoryLookupCache.EnumerateFiles(projectDirectory).Where(x => x.HasExtension(".uproject"))];
								if (projectFiles.Count == 1)
								{
									targetProjectFile = projectFiles[0];
									logger.LogDebug("Found project file for {TargetName} above its target file - {ProjectFile}", targetName, targetProjectFile);
								}
							}
						}

						// make a temp target for hybrid content-as-code projects
						if (targetProjectFile != null)
						{
							NativeProjects.ConditionalMakeTempTargetForHybridProject(targetProjectFile, logger);
						}

						if (paramArchitectures != null)
						{
							architectures = paramArchitectures;
						}
						else
						{
							// ask the platform what achitectures it wants for this project
							architectures = buildPlatform.ArchitectureConfig.ActiveArchitectures(targetProjectFile, targetName);
						}

						// If the platform wants a target for each architecture, make a target descriptor for each architecture, otherwise one target for all architectures
						if (buildPlatform.ArchitectureConfig.Mode == UnrealArchitectureMode.OneTargetPerArchitecture)
						{
							foreach (UnrealArch architecture in architectures.Architectures)
							{
								targetDescriptors.Add(new TargetDescriptor(targetProjectFile, targetName, platform, configuration, new UnrealArchitectures(architecture), arguments));
							}
						}
						else
						{
							targetDescriptors.Add(new TargetDescriptor(targetProjectFile, targetName, platform, configuration, architectures, arguments));
						}
					}
				}
			}

			// Register any found descriptors for telemetry, using the first as the primary target
			TelemetryService.Get().SetPrimaryTargetDetails(targetDescriptors.FirstOrDefault());
			targetDescriptors.ForEach(x => TelemetryService.Get().AddEndpointsFromConfig(x.ProjectFile?.Directory, logger));
		}
	}
}
