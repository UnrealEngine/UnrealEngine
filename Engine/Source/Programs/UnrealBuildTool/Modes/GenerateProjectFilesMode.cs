// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Reflection;
using System.Text;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;

namespace UnrealBuildTool
{
	/// <summary>
	/// Generates project files for one or more projects
	/// </summary>
	internal sealed partial class GenerateProjectFilesMode : IToolMode<GenerateProjectFilesMode>
	{
		public static string Name => "GenerateProjectFiles";
		public static ToolModeOptions Options => ToolModeOptions.XmlConfig | ToolModeOptions.BuildPlatforms | ToolModeOptions.SingleInstance | ToolModeOptions.UseStartupTraceListener | ToolModeOptions.StartPrefetchingEngine | ToolModeOptions.ShowExecutionTime;
		public static string? BaseLogName => "Log_GPF";

#pragma warning disable IDE0044 // Make field readonly - these private static fields are set by command-line parsing.
		/// <summary>
		/// Types of project files to generate
		/// </summary>
		[CommandLine("-ProjectFileFormat")]
		[CommandLine("-VisualStudio", Value = nameof(ProjectFileFormat.VisualStudio))]
		[CommandLine("-2022", Value = nameof(ProjectFileFormat.VisualStudio2022))] // + override compiler
		[CommandLine("-2026", Value = nameof(ProjectFileFormat.VisualStudio2026))] // + override compiler
		[CommandLine("-Makefile", Value = nameof(ProjectFileFormat.Make))]
		[CommandLine("-CMakefile", Value = nameof(ProjectFileFormat.CMake))]
		[CommandLine("-QMakefile", Value = nameof(ProjectFileFormat.QMake))]
		[CommandLine("-KDevelopfile", Value = nameof(ProjectFileFormat.KDevelop))]
		[CommandLine("-CodeLiteFiles", Value = nameof(ProjectFileFormat.CodeLite))]
		[CommandLine("-XCodeProjectFiles", Value = nameof(ProjectFileFormat.XCode))]
		[CommandLine("-EddieProjectFiles", Value = nameof(ProjectFileFormat.Eddie))]
		[CommandLine("-VSCode", Value = nameof(ProjectFileFormat.VisualStudioCode))]
		[CommandLine("-VSWorkspace", Value = nameof(ProjectFileFormat.VisualStudioWorkspace))]
		[CommandLine("-CLion", Value = nameof(ProjectFileFormat.CLion))]
		[CommandLine("-Rider", Value = nameof(ProjectFileFormat.Rider))]
		[CommandLine("-AndroidStudio", Value = nameof(ProjectFileFormat.AndroidStudio))]
		[CommandLine("-VProject", Value = nameof(ProjectFileFormat.VProject))]
		[CommandLine("-CodePeak", Value = nameof(ProjectFileFormat.CodePeak))]
		HashSet<ProjectFileFormat> _projectFileFormats = [];

		/// <summary>
		/// Disable native project file generators for platforms. Platforms with native project file generators typically require IDE extensions to be installed.
		/// </summary>
		[XmlConfigFile(Category = "ProjectFileGenerator", Name = "DisablePlatformProjectGenerators")]
		string[]? _disablePlatformProjectGenerators = null;

		/// <summary>
		/// Whether this command is being run in an automated mode
		/// </summary>
		[CommandLine("-Automated")]
		bool _automated = false;
#pragma warning restore IDE0044

		/// <summary>
		/// Execute the tool mode
		/// </summary>
		/// <param name="arguments">Command line arguments</param>
		/// <returns>Exit code</returns>
		/// <param name="logger"></param>
		public async Task<int> ExecuteAsync(CommandLineArguments arguments, ILogger logger)
		{
			// Apply any command line arguments to this class
			arguments.ApplyTo(this);

			// Apply the XML config to this class
			XmlConfig.ApplyTo(this);

			// Apply to architecture configs that need to read commandline arguments and didn't have the Arguments passed in during construction
			foreach (UnrealArchitectureConfig config in UnrealArchitectureConfig.AllConfigs())
			{
				arguments.ApplyTo(config);
			}

			// Parse rocket-specific arguments.
			FileReference? projectFile;
			Utils.TryParseProjectFileArgument(arguments, logger, out projectFile);

			// Apply the XML config again with a project specific BuildConfiguration.xml 
			XmlConfig.ReadConfigFiles(null, projectFile?.Directory, logger);
			XmlConfig.ApplyTo(this);

			// Warn if there are explicit project file formats specified
			if (_projectFileFormats.Count > 0 && !_automated)
			{
				StringBuilder configuration = new();
				configuration.Append("Project file formats specified via the command line will be ignored when generating\n");
				configuration.Append("project files from the editor and other engine tools.\n");
				configuration.Append('\n');
				configuration.Append("Consider setting your desired IDE from the editor preferences window, or modify your\n");
				configuration.Append("BuildConfiguration.xml file with:\n");
				configuration.Append('\n');
				configuration.Append("<?xml version=\"1.0\" encoding=\"utf-8\" ?>\n");
				configuration.Append("<Configuration xmlns=\"https://www.unrealengine.com/BuildConfiguration\">\n");
				configuration.Append("  <ProjectFileGenerator>\n");
				foreach (ProjectFileFormat projectFileFormat in _projectFileFormats)
				{
					configuration.AppendFormat("    <Format>{0}</Format>\n", projectFileFormat);
				}
				configuration.Append("  </ProjectFileGenerator>\n");
				configuration.Append("</Configuration>\n");
				logger.LogWarning("{Configuration}", configuration.ToString());
			}

			// If there aren't any formats set, read the default project file format from the config file
			if (_projectFileFormats.Count == 0)
			{
				// Read from the XML config
				if (!String.IsNullOrEmpty(ProjectFileGeneratorSettings.Format))
				{
					_projectFileFormats.UnionWith(ProjectFileGeneratorSettings.ParseFormatList(ProjectFileGeneratorSettings.Format, logger));
				}

				// Read from the editor config
				ProjectFileFormat preferredSourceCodeAccessor;
				if (ProjectFileGenerator.GetPreferredSourceCodeAccessor(projectFile, out preferredSourceCodeAccessor))
				{
					_projectFileFormats.Add(preferredSourceCodeAccessor);
				}

				// If there's still nothing set, get the default project file format for this platform
				if (_projectFileFormats.Count == 0)
				{
					_projectFileFormats.UnionWith(BuildHostPlatform.Current.GetDefaultProjectFileFormats());
				}
			}

			ValidateProjectFileFormats(logger);

			// Register all the platform project generators
			PlatformProjectGeneratorCollection platformProjectGenerators = new();
			foreach (Type checkType in Assembly.GetExecutingAssembly().GetTypes())
			{
				if (checkType.IsClass && !checkType.IsAbstract && checkType.IsSubclassOf(typeof(PlatformProjectGenerator)))
				{
					PlatformProjectGenerator generator = (PlatformProjectGenerator)Activator.CreateInstance(checkType, arguments, logger)!;
					foreach (UnrealTargetPlatform platform in generator.GetPlatforms())
					{
						if (_disablePlatformProjectGenerators == null || !_disablePlatformProjectGenerators.Any(x => x.Equals(platform.ToString(), StringComparison.OrdinalIgnoreCase)))
						{
							logger.LogDebug("Registering project generator {CheckType} for {Platform}", checkType, platform);
							platformProjectGenerators.RegisterPlatformProjectGenerator(platform, generator, logger);
						}
					}
				}
			}

			// print out any errors to the log
			List<string> badPlatformNames = [];
			logger.LogDebug("\n---   SDK INFO START   ---");
			foreach (string platformName in UnrealTargetPlatform.GetValidPlatformNames())
			{
				UEBuildPlatformSDK? sdk = UEBuildPlatformSDK.GetSDKForPlatform(platformName);
				if (sdk != null && sdk.IsSdkAllowedOnHost)
				{
					// print out the info to the log, and if it's invalid, remember it
					SDKStatus validity = sdk.PrintSDKInfoAndReturnValidity(LogEventType.Verbose, LogFormatOptions.NoConsoleOutput, LogEventType.Warning, LogFormatOptions.NoConsoleOutput);
					if (validity == SDKStatus.Invalid)
					{
						badPlatformNames.Add(platformName);
					}
				}
			}
			if (badPlatformNames.Count > 0)
			{
				Log.TraceInformationOnce("\nSome Platforms were skipped due to invalid SDK setup: {0}.\nSee the log file for detailed information\n\n", String.Join(", ", badPlatformNames));
				logger.LogInformation("");
			}
			logger.LogDebug("---   SDK INFO END   ---");
			logger.LogDebug("");

			// look for a single target name param
			string? singleTargetName = null;
			if (arguments.HasValue("-SingleTarget="))
			{
				singleTargetName = arguments.GetString("-SingleTarget=");
			}

			CSharpProjectCache csharpProjCache = new(logger);

			// Before the first method that writes an MSBuild file is compiled
			MSBuildRegistration.Register();

			// Create each project generator and run it
			Dictionary<ProjectFileFormat, ProjectFileGenerator> generators = [];
			foreach (ProjectFileFormat projectFileFormat in _projectFileFormats.Distinct())
			{
				ProjectFileGenerator generator;
				switch (projectFileFormat)
				{
					case ProjectFileFormat.Make:
						generator = new MakefileGenerator(projectFile, csharpProjCache);
						break;
					case ProjectFileFormat.CMake:
						generator = new CMakefileGenerator(projectFile, csharpProjCache);
						break;
					case ProjectFileFormat.QMake:
						generator = new QMakefileGenerator(projectFile, csharpProjCache);
						break;
					case ProjectFileFormat.KDevelop:
						generator = new KDevelopGenerator(projectFile, csharpProjCache);
						break;
					case ProjectFileFormat.CodeLite:
						generator = new CodeLiteGenerator(projectFile, csharpProjCache, arguments);
						break;
					case ProjectFileFormat.VisualStudio:
						generator = new VCProjectFileGenerator(projectFile, csharpProjCache, VCProjectFileFormat.Default, arguments);
						break;
					case ProjectFileFormat.VisualStudio2022:
						generator = new VCProjectFileGenerator(projectFile, csharpProjCache, VCProjectFileFormat.VisualStudio2022, arguments);
						break;
					case ProjectFileFormat.VisualStudio2026:
						generator = new VCProjectFileGenerator(projectFile, csharpProjCache, VCProjectFileFormat.VisualStudio2026, arguments);
						break;
					case ProjectFileFormat.XCode:
						generator = new XcodeProjectFileGenerator(projectFile, csharpProjCache, arguments);
						break;
					case ProjectFileFormat.Eddie:
						generator = new EddieProjectFileGenerator(projectFile, csharpProjCache);
						break;
					case ProjectFileFormat.VisualStudioCode:
						generator = new VSCodeProjectFileGenerator(projectFile, csharpProjCache);
						break;
					case ProjectFileFormat.VisualStudioWorkspace:
						generator = new VSWorkspaceProjectFileGenerator(projectFile, csharpProjCache, arguments);
						break;
					case ProjectFileFormat.CLion:
						generator = new CLionGenerator(projectFile, csharpProjCache);
						break;
					case ProjectFileFormat.Rider:
						generator = new RiderProjectFileGenerator(projectFile, csharpProjCache, arguments);
						break;
					case ProjectFileFormat.AndroidStudio:
						generator = new AndroidStudioFileGenerator(projectFile, csharpProjCache);
						break;
					case ProjectFileFormat.VProject:
						generator = new VProjectFileGenerator(projectFile, csharpProjCache);
						break;
					case ProjectFileFormat.CodePeak:
						{
							ProjectFileGenerator? codePeakGenerator = null;
							CreateCodePeakProjectFileGenerator(projectFile, csharpProjCache, ref codePeakGenerator);
							generator = codePeakGenerator ?? throw new BuildException("The CodePeak project file generator is not available in this branch");
						}
						break;
					default:
						throw new BuildException("Unhandled project file type '{0}'", projectFileFormat);
				}
				// remember if we only wanted a single target (similar to -game -project, except usable with progarms without uprojects)
				generator.SingleTargetName = singleTargetName;

				generators[projectFileFormat] = generator;
			}

			// Check there are no superfluous command line arguments
			// TODO (still pass raw arguments below)
			// Arguments.CheckAllArgumentsUsed();

			foreach (ProjectFileGenerator generator in generators.Values)
			{
				arguments.ApplyTo(generator);
			}

			HashSet<ProjectFileFormat> concurrentFormats = SelectConcurrentFormats([.. generators.Select(x => (x.Key, x.Value.CanRunConcurrently))]);
			ProjectFileFormat? concurrentLocationWriter = SelectConcurrentLocationWriter([.. generators.Select(x => (x.Key, x.Value.RunsSharedGenerationSteps))], concurrentFormats);

			// Now generate project files
			ProjectFileGenerator.GenerateProjectFiles = true;

			// A generator's clean can delete the files of another generator, so every generator cleans before any of them writes
			if (arguments.GetRawArray().Any(x => x.Equals("-CleanProjects", StringComparison.OrdinalIgnoreCase)))
			{
				List<ProjectFileGenerator> cleaningGenerators = [.. generators.Values.Where(x => x.RunsSharedGenerationSteps)];
				foreach (ProjectFileGenerator generator in cleaningGenerators)
				{
					ProjectFileGenerator.Current = generator;
					generator.ConfigurePrimaryProject(arguments.GetRawArray(), logger);
				}
				foreach (ProjectFileGenerator generator in cleaningGenerators)
				{
					ProjectFileGenerator.Current = generator;
					generator.CleanPrimaryProject(logger);
				}
				ProjectFileGenerator.Current = null;
				ProjectFileGenerator.ResetCachedFileInfoAfterClean();
			}

			// Creating a temporary target clears caches that concurrent generators read, so create them before any generator starts. The generator's own pass then finds them.
			ProjectFileGenerator? tempTargetGenerator = concurrentFormats.Count > 0 ? generators.Values.FirstOrDefault(x => x.CreatesTempTargets) : null;
			if (tempTargetGenerator != null)
			{
				foreach (FileReference gameProject in tempTargetGenerator.FindGameProjects(logger))
				{
					NativeProjects.ConditionalMakeTempTargetForHybridProject(gameProject, logger);
				}
			}

			bool generateSuccess = true;
			List<Task<bool>> concurrentGenerations = [];
			try
			{
				foreach (ProjectFileFormat format in concurrentFormats)
				{
					ProjectFileGenerator generator = generators[format];
					generator.WritePrimaryProjectLocation = format == concurrentLocationWriter;
					concurrentGenerations.Add(Task.Run(() => GenerateAsync(format, generator, platformProjectGenerators, arguments, logger)));
				}

				foreach (KeyValuePair<ProjectFileFormat, ProjectFileGenerator> pair in generators.Where(x => !concurrentFormats.Contains(x.Key)))
				{
					generateSuccess = await GenerateAsync(pair.Key, pair.Value, platformProjectGenerators, arguments, logger);
					if (!generateSuccess)
					{
						break;
					}
				}
			}
			finally
			{
				// Concurrent generators must finish before this method returns or throws
				await ((Task)Task.WhenAll(concurrentGenerations)).ConfigureAwait(ConfigureAwaitOptions.SuppressThrowing);
			}
			foreach (Task<bool> concurrentGeneration in concurrentGenerations)
			{
				generateSuccess &= await concurrentGeneration;
			}
			if (generateSuccess && generators.Count > 0)
			{
				generators.First().Value.GenerateQueryTargetsDataForEditor(arguments.GetRawArray(), logger);
			}
			return generateSuccess ? (int)CompilationResult.Succeeded : (int)CompilationResult.OtherCompilationError;
		}

		/// <summary>
		/// Selects the formats whose generators run alongside the others. If every generator could, the first format still runs on its own.
		/// </summary>
		/// <param name="formats">Requested formats in generation order, with whether the generator of each can run concurrently</param>
		/// <returns>The formats to generate concurrently</returns>
		internal static HashSet<ProjectFileFormat> SelectConcurrentFormats(IReadOnlyList<(ProjectFileFormat Format, bool CanRunConcurrently)> formats)
		{
			HashSet<ProjectFileFormat> concurrentFormats = [];
			if (formats.Count > 1)
			{
				concurrentFormats.UnionWith(formats.Where(x => x.CanRunConcurrently).Select(x => x.Format));
				if (concurrentFormats.Count == formats.Count)
				{
					concurrentFormats.Remove(formats[0].Format);
				}
			}
			return concurrentFormats;
		}

		/// <summary>
		/// Selects the concurrent format whose generator writes PrimaryProjectName.txt and PrimaryProjectPath.txt. Only generators that run the shared generation steps write them, and one that runs in order takes precedence.
		/// </summary>
		/// <param name="formats">Requested formats in generation order, with whether the generator of each runs the shared generation steps</param>
		/// <param name="concurrentFormats">The formats to generate concurrently</param>
		/// <returns>The first concurrent format that runs the shared generation steps, or null if a generator that runs in order writes the files or no generator can</returns>
		internal static ProjectFileFormat? SelectConcurrentLocationWriter(IReadOnlyList<(ProjectFileFormat Format, bool RunsSharedGenerationSteps)> formats, IReadOnlySet<ProjectFileFormat> concurrentFormats)
		{
			if (formats.Any(x => x.RunsSharedGenerationSteps && !concurrentFormats.Contains(x.Format)))
			{
				return null;
			}
			return formats.Where(x => x.RunsSharedGenerationSteps && concurrentFormats.Contains(x.Format)).Select(x => (ProjectFileFormat?)x.Format).FirstOrDefault();
		}

		/// <summary>
		/// Runs one project file generator, with <see cref="ProjectFileGenerator.Current"/> set to it for this async flow
		/// </summary>
		/// <param name="format">Format the generator writes</param>
		/// <param name="generator">The generator to run</param>
		/// <param name="platformProjectGenerators">The registered platform project generators</param>
		/// <param name="arguments">Command line arguments</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>True if generation succeeded</returns>
		static async Task<bool> GenerateAsync(ProjectFileFormat format, ProjectFileGenerator generator, PlatformProjectGeneratorCollection platformProjectGenerators, CommandLineArguments arguments, ILogger logger)
		{
			using TelemetrySpan executeScope = UbtTracer.StartActiveSpan($"Generating {format} project files");
			logger.LogInformation("");
			logger.LogInformation("Generating {ProjectFormat} project files:", format);

			ProjectFileGenerator.Current = generator;
			bool success = await generator.GenerateProjectFilesAsync(platformProjectGenerators, arguments.GetRawArray(), logger);
			ProjectFileGenerator.Current = null;
			return success;
		}

		private void ValidateProjectFileFormats(ILogger logger)
		{
			if (_projectFileFormats.Contains(ProjectFileFormat.VisualStudio2022) && _projectFileFormats.Contains(ProjectFileFormat.VisualStudio2026))
			{
				logger.LogWarning("Cannot generate projects for both Visual Studio 2022 and Visual Studio S2026 - please check your settings " +
					"(BuildConfiguration.xml and Editor Preferences). Generating for Visual Studio 2026.");
				_projectFileFormats.Remove(ProjectFileFormat.VisualStudio2022);
			}
		}

		/// <summary>
		/// Creates the CodePeak generator. Implemented next to the generator, which is not in every branch; without it the call is removed and the generator stays null.
		/// </summary>
		/// <param name="projectFile">The project to generate files for, or null for the engine</param>
		/// <param name="csharpProjCache">Cache of C# project files</param>
		/// <param name="generator">Receives the new generator; left unchanged when the generator is not available</param>
		static partial void CreateCodePeakProjectFileGenerator(FileReference? projectFile, CSharpProjectCache csharpProjCache, ref ProjectFileGenerator? generator);
	}
}
