// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
		public bool ExecCodeGenActions = false;

		/// <summary>
		/// Execute this command
		/// </summary>
		/// <param name="arguments">Command line arguments</param>
		/// <returns>Exit code (always zero)</returns>
		/// <param name="logger"></param>
		public async Task<int> ExecuteAsync(CommandLineArguments arguments, ILogger logger)
		{
			arguments.ApplyTo(this);

			// Create the build configuration object, and read the settings
			BuildConfiguration buildConfiguration = new();
			XmlConfig.ApplyTo(buildConfiguration);
			arguments.ApplyTo(buildConfiguration);

			List<TargetDescriptor> targetDescriptors = TargetDescriptor.ParseCommandLine(arguments, buildConfiguration, logger);
			foreach (TargetDescriptor targetDescriptor in targetDescriptors)
			{
				// Create the target
				UEBuildTarget target = UEBuildTarget.Create(targetDescriptor, buildConfiguration, logger);

				// Get the output file
				FileReference? outputFile = targetDescriptor.AdditionalArguments.GetFileReferenceOrDefault("-OutputFile=", null);
				if (outputFile == null)
				{
					outputFile = target.ReceiptFileName.ChangeExtension(".json");
				}

				// Execute code generation actions
				if (ExecCodeGenActions)
				{
#pragma warning disable CA2000 // False positive, the using statement disposes it
					using (ISourceFileWorkingSet workingSet = new EmptySourceFileWorkingSet())
#pragma warning restore CA2000
					{
						// Create the makefile
						TargetMakefile makefile = await target.BuildAsync(buildConfiguration, workingSet, targetDescriptor, logger);
						List<LinkedAction> actions = makefile.Actions.ConvertAll(x => new LinkedAction(x, targetDescriptor));
						ActionGraph.Link(actions, logger);

						// Filter all the actions to execute
						HashSet<FileItem> prerequisiteItems = [.. makefile.Actions.SelectMany(x => x.ProducedItems).Where(x => x.HasExtension(".h") || x.HasExtension(".cpp"))];
						List<LinkedAction> prerequisiteActions = ActionGraph.GatherPrerequisiteActions(actions, prerequisiteItems);

						// Execute these actions
						if (prerequisiteActions.Count > 0)
						{
							logger.LogInformation("Executing actions that produce source files...");
							ActionGraph.CreateDirectoriesForProducedItems(prerequisiteActions);
							await ActionGraph.ExecuteActionsAsync(buildConfiguration, prerequisiteActions, [targetDescriptor], logger);
						}
					}
				}

				// Write the output file
				logger.LogInformation("Writing {OutputFile}...", outputFile);
				target.ExportJson(outputFile);
			}
			return 0;
		}
	}
}
