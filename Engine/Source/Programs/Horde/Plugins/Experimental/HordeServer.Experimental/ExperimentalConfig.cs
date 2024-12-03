// Copyright Epic Games, Inc. All Rights Reserved.

using HordeServer.Plugins;

namespace HordeServer
{
	/// <summary>
	/// Configuration for the experimental plugin
	/// </summary>
	public class ExperimentalConfig : IPluginConfig
	{
		/// <summary>
		/// Configuration for sending experimental Job Summary Slack notifications
		/// </summary>
		public SlackConfig Slack { get; set; } = new SlackConfig();

		/// <inheritdoc/>
		public void PostLoad(PluginConfigOptions configOptions)
		{
			Slack.PostLoad(configOptions);
		}
	}
}
