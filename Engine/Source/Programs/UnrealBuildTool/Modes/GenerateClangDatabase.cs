// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text;
using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Generate a clang compile_commands file for a target
	/// </summary>
	internal sealed partial class GenerateClangDatabase : IToolMode<GenerateClangDatabase>
	{
		public static string Name => "GenerateClangDatabase";
		public static ToolModeOptions Options => ToolModeOptions.XmlConfig | ToolModeOptions.BuildPlatforms | ToolModeOptions.SingleInstance | ToolModeOptions.StartPrefetchingEngine | ToolModeOptions.ShowExecutionTime;

#pragma warning disable IDE0044 // Make field readonly - these private static fields are set by command-line parsing.
		/// <summary>
		/// Optional set of source files to include in the compile database. If this is empty, all files will be included by default and -Exclude can be used to exclude some.
		/// Relative to the root directory, or to the project file.
		/// </summary>
		[CommandLine("-Include=")]
		List<string> _includeRules = [];

		/// <summary>
		/// Optional set of source files to exclude from the compile database. 
		/// Relative to the root directory, or to the project file.
		/// </summary>
		[CommandLine("-Exclude=")]
		List<string> _excludeRules = [];
#pragma warning restore IDE0044

		/// <summary>
		/// Execute any actions which result in code generation (eg. ISPC compilation)
		/// </summary>
		[CommandLine("-ExecCodeGenActions")]
		[CommandLine("-NoExecCodeGenActions", Value = "false")]
		public bool ExecCodeGenActions = true;

		/// <summary>
		/// Optionally override the output filename for handling multiple targets
		/// </summary>
		[CommandLine("-OutputFilename=")]
		public string OutputFilename = "compile_commands.json";

		/// <summary>
		/// Optionally overrite the output directory for the compile_commands file.
		/// </summary>
		[CommandLine("-OutputDir=")]
		public string OutputDir = Unreal.RootDirectory.ToString();

		/// <summary>
		/// Write response file arguments as they are. When disabled, each response file argument is replaced with the contents of the response file, for tools that do not read response files.
		/// </summary>
		[CommandLine("-ResponseFiles")]
		[CommandLine("-NoResponseFiles", Value = "false")]
		public bool UseResponseFiles = true;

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

			// If we have specific rules on what to include, exclude anything not covered by such a rule.
			// Otherwise, include everything not covered by explicit Exclude rules
			FileFilter fileFilter = new(_includeRules.Count == 0 ? FileFilterType.Include : FileFilterType.Exclude);
			foreach (string include in _includeRules)
			{
				fileFilter.Include(include.Split(';'));
			}	
			foreach (string exclude in _excludeRules)
			{
				fileFilter.Exclude(exclude.Split(';'));
			}

			// Force C++ modules to always include their generated code directories
			UEBuildModuleCPP.ForceAddGeneratedCodeIncludePath = true;

			// Parse all the target descriptors
			List<TargetDescriptor> targetDescriptors = TargetDescriptor.ParseCommandLine(arguments, buildConfiguration, logger);

			// Generate the compile DB for each target
			using (ISourceFileWorkingSet workingSet = new EmptySourceFileWorkingSet())
			{
				// Find the compile commands for each file in the target
				Dictionary<Tuple<string, string>, string> fileToCommand = [];
				foreach (TargetDescriptor targetDescriptor in targetDescriptors)
				{
					// Disable PCHs and unity builds for the target
					targetDescriptor.UseUnityBuild = false;
					targetDescriptor.IntermediateEnvironment = UnrealIntermediateEnvironment.GenerateClangDatabase;
					targetDescriptor.AdditionalArguments = targetDescriptor.AdditionalArguments.Append(["-NoPCH", "-NoVFS", "-NoRadObj", "-AutoRTFMUndeclaredDefaultModeWarningLevel=Warning"]);
					// Default the compiler to clang
					if (!targetDescriptor.AdditionalArguments.Any(x => x.StartsWith("-Compiler=", StringComparison.OrdinalIgnoreCase)))
					{
						targetDescriptor.AdditionalArguments = targetDescriptor.AdditionalArguments.Append(["-Compiler=Clang"]);
					}

					// Create a makefile for the target
					logger.LogInformation("Creating target...");
					UEBuildTarget target = UEBuildTarget.Create(targetDescriptor, buildConfiguration, logger);
					UEToolChain targetToolChain = target.CreateToolchain(target.Platform, logger);

					// Create the makefile
					TargetMakefile makefile = await target.BuildAsync(buildConfiguration, workingSet, targetDescriptor, logger);
					List<LinkedAction> actions = makefile.Actions.ConvertAll(x => new LinkedAction(x, targetDescriptor));
					ActionGraph.Link(actions, logger);

					if (ExecCodeGenActions)
					{
						// Filter all the actions to execute
						HashSet<FileItem> prerequisiteItems = [.. makefile.Actions.SelectMany(x => x.ProducedItems).Where(x => x.HasExtension(".h") || x.HasExtension(".cpp") || x.HasExtension(".cc") || x.HasExtension(".cxx") || x.HasExtension(".c"))];
						List<LinkedAction> prerequisiteActions = ActionGraph.GatherPrerequisiteActions(actions, prerequisiteItems);

						Utils.ExecuteCustomBuildSteps(makefile.PreBuildScripts, logger);

						// Execute code generation actions
						if (prerequisiteActions.Count != 0)
						{
							logger.LogInformation("Executing actions that produce source files...");
							ActionGraph.CreateDirectoriesForProducedItems(prerequisiteActions);
							await ActionGraph.ExecuteActionsAsync(buildConfiguration, prerequisiteActions, [targetDescriptor], logger);
						}
					}

					logger.LogInformation("Filtering compile actions...");

					IEnumerable<IExternalAction> compileActions = actions
						.Where(x => x.ActionType == ActionType.Compile)
						.Where(x => x.PrerequisiteItems.Any());

					if (compileActions.Any())
					{
						foreach (IExternalAction action in compileActions)
						{
							FileItem? sourceFile = action.PrerequisiteItems.FirstOrDefault(x => x.HasExtension(".cpp") || x.HasExtension(".cc") || x.HasExtension(".cxx") || x.HasExtension(".c")) ?? action.PrerequisiteItems.FirstOrDefault(x => x.HasExtension(".h"));
							FileItem? outputFile = action.ProducedItems.FirstOrDefault(x => x.HasExtension(".obj") | x.HasExtension(".o"));
							if (sourceFile == null || outputFile == null)
							{
								continue;
							}

							if (!fileFilter.Matches(sourceFile.Location.FullName))
							{
								continue;
							}

							// Create the command
							StringBuilder commandBuilder = new();
							string commandPath = action.CommandPath.FullName.Contains(' ', StringComparison.Ordinal) ? Utils.MakePathSafeToUseWithCommandLine(action.CommandPath) : action.CommandPath.FullName;
							commandBuilder.AppendFormat("{0} {1}", commandPath, UseResponseFiles ? action.CommandArguments : ExpandResponseFiles(action.CommandArguments, action.WorkingDirectory));

							foreach (string extraArgument in GetExtraPlatformArguments(targetToolChain))
							{
								commandBuilder.AppendFormat(" {0}", extraArgument);
							}

							// Tools that only parse the command, such as clang-tidy, leave -c unused, and the commands can treat warnings as errors
							commandBuilder.Append(" -Wno-unused-command-line-argument");

							fileToCommand[Tuple.Create(sourceFile.FullName, outputFile.FullName)] = commandBuilder.ToString();
						}
					}
				}

				logger.LogInformation("Writing database...");

				// Write the compile database
				DirectoryReference databaseDirectory = new(OutputDir);
				FileReference databaseFile = FileReference.Combine(databaseDirectory, OutputFilename);
				using (JsonWriter writer = new(databaseFile))
				{
					writer.WriteArrayStart();
					foreach (KeyValuePair<Tuple<string, string>, string> fileCommandPair in fileToCommand.OrderBy(x => x.Key.Item1))
					{
						writer.WriteObjectStart();
						writer.WriteValue("file", fileCommandPair.Key.Item1.Replace('\\', '/'));
						writer.WriteValue("command", fileCommandPair.Value.Replace('\\', '/'));
						writer.WriteValue("directory", Unreal.EngineSourceDirectory.FullName.Replace('\\', '/'));
						writer.WriteValue("output", fileCommandPair.Key.Item2.Replace('\\', '/'));
						writer.WriteObjectEnd();
					}
					writer.WriteArrayEnd();
				}
				logger.LogInformation("ClangDatabase written to {DatabasePath}", databaseFile.FullName);

			}

			return 0;
		}

		/// <summary>
		/// Replaces each @response file argument with the contents of the response file, including response files referenced from within them.
		/// </summary>
		/// <param name="arguments">Command line arguments</param>
		/// <param name="workingDirectory">Directory that relative response file paths are relative to</param>
		/// <returns>The arguments without response files</returns>
		private static string ExpandResponseFiles(string arguments, DirectoryReference workingDirectory)
		{
			return ResponseFileArgumentRegex().Replace(arguments, match =>
			{
				// The match can also be an @ inside a quoted argument, such as a definition
				FileReference responseFile = FileReference.Combine(workingDirectory, match.Groups["path"].Value);
				if (!FileReference.Exists(responseFile))
				{
					return match.Value;
				}
				return String.Join(' ', FileReference.ReadAllLines(responseFile).Select(line => ExpandResponseFiles(line, workingDirectory)));
			});
		}

		[GeneratedRegex("(?<=^|\\s)@(?:\"(?<path>[^\"]+)\"|(?<path>[^\\s\"]+))")]
		private static partial Regex ResponseFileArgumentRegex();

		private static IEnumerable<string> GetExtraPlatformArguments(UEToolChain targetToolChain)
		{
			IList<string> extraPlatformArguments = [];

			ClangToolChain? clangToolChain = targetToolChain as ClangToolChain;
			clangToolChain?.AddExtraToolArguments(extraPlatformArguments);

			return extraPlatformArguments;
		}
	}
}
