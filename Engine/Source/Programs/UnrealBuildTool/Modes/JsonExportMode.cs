// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Exports a target as a JSON file
	/// </summary>
	internal sealed class JsonExportMode : IToolMode<JsonExportMode>
	{
		public static string Name => "JsonExport";
		public static ToolModeOptions Options => ToolModeOptions.XmlConfig | ToolModeOptions.BuildPlatforms | ToolModeOptions.SingleInstance;

		/// <summary>
		/// Execute any actions which result in code generation (eg. ISPC compilation)
		/// </summary>
		[CommandLine("-ExecCodeGenActions")]
		public bool bExecCodeGenActions = false;

		/// <summary>
		/// Execute this command
		/// </summary>
		/// <param name="Arguments">Command line arguments</param>
		/// <returns>Exit code (always zero)</returns>
		/// <param name="Logger"></param>
		public async Task<int> ExecuteAsync(CommandLineArguments Arguments, ILogger Logger)
		{
			Arguments.ApplyTo(this);

			// Create the build configuration object, and read the settings
			BuildConfiguration buildConfiguration = new();
			XmlConfig.ApplyTo(buildConfiguration);
			Arguments.ApplyTo(buildConfiguration);

			List<TargetDescriptor> targetDescriptors = TargetDescriptor.ParseCommandLine(Arguments, buildConfiguration, Logger);
			foreach (TargetDescriptor targetDescriptor in targetDescriptors)
			{
				// Create the target
				UEBuildTarget target = UEBuildTarget.Create(targetDescriptor, buildConfiguration, Logger);

				// Get the output file
				FileReference? outputFile = targetDescriptor.AdditionalArguments.GetFileReferenceOrDefault("-OutputFile=", null);
				if (outputFile == null)
				{
					outputFile = target.ReceiptFileName.ChangeExtension(".json");
				}

				// Execute code generation actions
				if (bExecCodeGenActions)
				{
#pragma warning disable CA2000 // False positive, the using statement disposes it
					using (ISourceFileWorkingSet workingSet = new EmptySourceFileWorkingSet())
#pragma warning restore CA2000
					{
						// Create the makefile
						TargetMakefile makefile = await target.BuildAsync(buildConfiguration, workingSet, targetDescriptor, Logger);
						List<LinkedAction> actions = makefile.Actions.ConvertAll(x => new LinkedAction(x, targetDescriptor));
						ActionGraph.Link(actions, Logger);

						// Filter all the actions to execute
						HashSet<FileItem> prerequisiteItems = [.. makefile.Actions.SelectMany(x => x.ProducedItems).Where(x => x.HasExtension(".h") || x.HasExtension(".cpp"))];
						List<LinkedAction> prerequisiteActions = ActionGraph.GatherPrerequisiteActions(actions, prerequisiteItems);

						// Execute these actions
						if (prerequisiteActions.Count > 0)
						{
							Logger.LogInformation("Executing actions that produce source files...");
							ActionGraph.CreateDirectoriesForProducedItems(prerequisiteActions);
							await ActionGraph.ExecuteActionsAsync(buildConfiguration, prerequisiteActions, [targetDescriptor], Logger);
						}
					}
				}

				// Write the output file
				Logger.LogInformation("Writing {OutputFile}...", outputFile);
				target.ExportJson(outputFile);
			}
			return 0;
		}
	}
}
