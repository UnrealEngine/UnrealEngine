// Copyright Epic Games, Inc. All Rights Reserved.

using HordeServer.Plugins;

namespace HordeServer
{
	/// <summary>
	/// Configuration for the experimental plugin
	/// </summary>
	public class ExperimentalConfig : IPluginConfig
	{
		public SlackConfig Slack { get; set; } = new SlackConfig();

		/// <inheritdoc/>
		public void PostLoad(PluginConfigOptions configOptions)
		{
			Slack.PostLoad(configOptions);
		}
	}
}
