// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Builds a target
	/// </summary>
	internal sealed class ExecuteMode : IToolMode<ExecuteMode>
	{
		public static string Name => "Execute";
		public static ToolModeOptions Options => ToolModeOptions.XmlConfig | ToolModeOptions.BuildPlatforms | ToolModeOptions.SingleInstance | ToolModeOptions.StartPrefetchingEngine | ToolModeOptions.ShowExecutionTime;

		/// <summary>
		/// Whether we should just export the outdated actions list
		/// </summary>
		[CommandLine("-Actions=", Required = true)]
		public FileReference? ActionsFile = null;

		/// <summary>
		/// Main entry point
		/// </summary>
		/// <param name="arguments">Command-line arguments</param>
		/// <returns>One of the values of ECompilationResult</returns>
		/// <param name="logger"></param>
		public async Task<int> ExecuteAsync(CommandLineArguments arguments, ILogger logger)
		{
			arguments.ApplyTo(this);

			// Read the XML configuration files
			XmlConfig.ApplyTo(this);

			// Create the build configuration object, and read the settings
			BuildConfiguration buildConfiguration = new();
			XmlConfig.ApplyTo(buildConfiguration);
			arguments.ApplyTo(buildConfiguration);

			// Read the actions file
			List<LinkedAction> actions;
			using (UbtTracer.StartActiveSpan("ActionGraph.ReadActions()"))
			{
				actions = ActionGraph.ImportJson(ActionsFile!).ConvertAll(x => new LinkedAction(x, null));
			}

			// Link the action graph
			using (UbtTracer.StartActiveSpan("ActionGraph.Link()"))
			{
				ActionGraph.Link(actions, logger);
			}

			// Execute the actions
			using (UbtTracer.StartActiveSpan("ActionGraph.ExecuteActions()", initialAttributes: UbaTraceProcessor.HideFromUba))
			{
				List<TargetDescriptor> targetDescriptors = TargetDescriptor.ParseCommandLine(arguments, buildConfiguration, logger);
				ActionGraph.CreateDirectoriesForProducedItems(actions);
				await ActionGraph.ExecuteActionsAsync(buildConfiguration, actions, targetDescriptors, logger);
			}

			return 0;
		}
	}
}

