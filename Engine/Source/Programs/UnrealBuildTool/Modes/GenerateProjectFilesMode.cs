// Copyright Epic Games, Inc. All Rights Reserved.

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
	internal sealed class GenerateProjectFilesMode : IToolMode<GenerateProjectFilesMode>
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
		/// <param name="Arguments">Command line arguments</param>
		/// <returns>Exit code</returns>
		/// <param name="Logger"></param>
		public async Task<int> ExecuteAsync(CommandLineArguments Arguments, ILogger Logger)
		{
			// Apply any command line arguments to this class
			Arguments.ApplyTo(this);

			// Apply the XML config to this class
			XmlConfig.ApplyTo(this);

			// Apply to architecture configs that need to read commandline arguments and didn't have the Arguments passed in during construction
			foreach (UnrealArchitectureConfig config in UnrealArchitectureConfig.AllConfigs())
			{
				Arguments.ApplyTo(config);
			}

			// Parse rocket-specific arguments.
			FileReference? projectFile;
			Utils.TryParseProjectFileArgument(Arguments, Logger, out projectFile);

			// Apply the XML config again with a project specific BuildConfiguration.xml 
			XmlConfig.ReadConfigFiles(null, projectFile?.Directory, Logger);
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
				Logger.LogWarning("{Configuration}", configuration.ToString());
			}

			// If there aren't any formats set, read the default project file format from the config file
			if (_projectFileFormats.Count == 0)
			{
				// Read from the XML config
				if (!String.IsNullOrEmpty(ProjectFileGeneratorSettings.Format))
				{
					_projectFileFormats.UnionWith(ProjectFileGeneratorSettings.ParseFormatList(ProjectFileGeneratorSettings.Format, Logger));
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

			ValidateProjectFileFormats(Logger);

			// Register all the platform project generators
			PlatformProjectGeneratorCollection platformProjectGenerators = new();
			foreach (Type checkType in Assembly.GetExecutingAssembly().GetTypes())
			{
				if (checkType.IsClass && !checkType.IsAbstract && checkType.IsSubclassOf(typeof(PlatformProjectGenerator)))
				{
					PlatformProjectGenerator generator = (PlatformProjectGenerator)Activator.CreateInstance(checkType, Arguments, Logger)!;
					foreach (UnrealTargetPlatform platform in generator.GetPlatforms())
					{
						if (_disablePlatformProjectGenerators == null || !_disablePlatformProjectGenerators.Any(x => x.Equals(platform.ToString(), StringComparison.OrdinalIgnoreCase)))
						{
							Logger.LogDebug("Registering project generator {CheckType} for {Platform}", checkType, platform);
							platformProjectGenerators.RegisterPlatformProjectGenerator(platform, generator, Logger);
						}
					}
				}
			}

			// print out any errors to the log
			List<string> badPlatformNames = [];
			Logger.LogDebug("\n---   SDK INFO START   ---");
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
				Logger.LogInformation("");
			}
			Logger.LogDebug("---   SDK INFO END   ---");
			Logger.LogDebug("");

			// look for a single target name param
			string? singleTargetName = null;
			if (Arguments.HasValue("-SingleTarget="))
			{
				singleTargetName = Arguments.GetString("-SingleTarget=");
			}

			CSharpProjectCache csharpProjCache = new(Logger);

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
						generator = new CodeLiteGenerator(projectFile, csharpProjCache, Arguments);
						break;
					case ProjectFileFormat.VisualStudio:
						generator = new VCProjectFileGenerator(projectFile, csharpProjCache, VCProjectFileFormat.Default, Arguments);
						break;
					case ProjectFileFormat.VisualStudio2022:
						generator = new VCProjectFileGenerator(projectFile, csharpProjCache, VCProjectFileFormat.VisualStudio2022, Arguments);
						break;
					case ProjectFileFormat.VisualStudio2026:
						generator = new VCProjectFileGenerator(projectFile, csharpProjCache, VCProjectFileFormat.VisualStudio2026, Arguments);
						break;
					case ProjectFileFormat.XCode:
						generator = new XcodeProjectFileGenerator(projectFile, csharpProjCache, Arguments);
						break;
					case ProjectFileFormat.Eddie:
						generator = new EddieProjectFileGenerator(projectFile, csharpProjCache);
						break;
					case ProjectFileFormat.VisualStudioCode:
						generator = new VSCodeProjectFileGenerator(projectFile, csharpProjCache);
						break;
					case ProjectFileFormat.VisualStudioWorkspace:
						generator = new VSWorkspaceProjectFileGenerator(projectFile, csharpProjCache, Arguments);
						break;
					case ProjectFileFormat.CLion:
						generator = new CLionGenerator(projectFile, csharpProjCache);
						break;
					case ProjectFileFormat.Rider:
						generator = new RiderProjectFileGenerator(projectFile, csharpProjCache, Arguments);
						break;
					case ProjectFileFormat.AndroidStudio:
						generator = new AndroidStudioFileGenerator(projectFile, csharpProjCache);
						break;
					case ProjectFileFormat.VProject:
						generator = new VProjectFileGenerator(projectFile, csharpProjCache);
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

			// Now generate project files
			ProjectFileGenerator.bGenerateProjectFiles = true;
			bool bGenerateSuccess = true;
			foreach (KeyValuePair<ProjectFileFormat, ProjectFileGenerator> pair in generators)
			{
				using TelemetrySpan executeScope = UbtTracer.StartActiveSpan($"Generating {pair.Key} project files");
				Logger.LogInformation("");
				Logger.LogInformation("Generating {ProjectFormat} project files:", pair.Key);

				ProjectFileGenerator.Current = pair.Value;
				Arguments.ApplyTo(pair.Value);
				bGenerateSuccess = await pair.Value.GenerateProjectFilesAsync(platformProjectGenerators, Arguments.GetRawArray(), Logger);
				ProjectFileGenerator.Current = null;

				if (!bGenerateSuccess)
				{
					break;
				}
			}
			if (bGenerateSuccess && generators.Count > 0)
			{
				generators.First().Value.GenerateQueryTargetsDataForEditor(Arguments.GetRawArray(), Logger);
			}
			return bGenerateSuccess ? (int)CompilationResult.Succeeded : (int)CompilationResult.OtherCompilationError;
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
	}
}
