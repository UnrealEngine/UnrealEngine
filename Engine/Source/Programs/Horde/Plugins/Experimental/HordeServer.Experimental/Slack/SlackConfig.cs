// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text.RegularExpressions;
using EpicGames.Horde.Jobs.Templates;
using EpicGames.Horde.Streams;
using HordeServer.Plugins;

namespace HordeServer
{
	/// <summary>
	/// Configuration for the experimental Slack notifications
	/// </summary>
	public class SlackConfig : IPluginConfig
	{
		/// <summary>
		/// List of configurations for sending out job summary notifications
		/// </summary>
		public List<JobNotificationConfig> JobNotifications { get; set; } = new List<JobNotificationConfig>();
	
		private Lookup<string, JobNotificationConfig>? _notificationLookup = null;
	
		/// <inheritdoc/>
		public void PostLoad(PluginConfigOptions configOptions)
		{
			_notificationLookup = (Lookup<string, JobNotificationConfig>)JobNotifications.ToLookup(item => $"{item.Template.ToString()}");
		}
	
		/// <summary>
		/// Fetches available job summary configurations from the criteria specified
		/// </summary>
		/// <param name="templateId">Identifier of the template for the specified job</param>
		/// <param name="streamId">Identifier of the stream for the specified job</param>
		/// <returns>List of <see cref="JobNotificationConfig"/> or null if no configurations for the criteria have been found</returns>
		public List<JobNotificationConfig>? GetNotificationConfigs(TemplateId templateId, StreamId streamId)
		{
			if (_notificationLookup is null)
			{
				// Add error logging
				return null;
			}

			IEnumerable<JobNotificationConfig> foundGroups = _notificationLookup[templateId.ToString()];
			if (!foundGroups.Any())
			{
				// Add info logging
				return null;
			}

			List<JobNotificationConfig> configs = new List<JobNotificationConfig>();
			foreach (JobNotificationConfig group in foundGroups)
			{
				if (group.Enabled && group.Streams.Contains(streamId))
				{
					configs.Add(group);
				}
			}

			return configs;
		}
	}
	
	/// <summary>
	/// Configuration for the job notification
	/// </summary>
	public class JobNotificationConfig
	{
		/// <summary>
		/// Whether or not the current configuration is enabled
		/// </summary>
		public bool Enabled { get; set; } = false;

		/// <summary>
		/// Identifier of the template this notification applies to
		/// </summary>
		public TemplateId Template { get; set; }

		/// <summary>
		/// Regex pattern of the platforms this notification will include
		/// </summary>
		public string PlatformPattern { get; set; } = String.Empty;

		/// <summary>
		/// List of formats to be applied for this notification
		/// </summary>
		public List<NotificationFormatConfig> NotificationFormats { get; set; } = new List<NotificationFormatConfig>();

		/// <summary>
		/// List of Slack channel or user identifiers the notification will be sent to
		/// </summary>
		public List<string> Channels { get; set; } = new List<string>();

		/// <summary>
		/// List of streams this notification will be used for
		/// </summary>
		public List<StreamId> Streams { get; set; } = new List<StreamId>();

		/// <summary>
		/// Gets the group and platform information of the corresponding step within the list of notification formats
		/// </summary>
		/// <param name="stepName">Name of the job step to test against</param>
		/// <param name="group">Name of the notification group the job step belongs to or null if not found</param>
		/// <param name="platform">Name of the platform associated with the job step or null if not found</param>
		/// <returns>True if the job step is to be included in the notification or false otherwise</returns>
		public bool GetStepDetails(string stepName, out string? group, out string? platform)
		{
			group = null;
			platform = null;

			foreach (NotificationFormatConfig formatConfig in NotificationFormats)
			{
				Match monitoredPattern = Regex.Match(stepName, formatConfig.StepPattern);
				if (monitoredPattern.Success)
				{
					// Fetch our platform from the step name
					string platformPattern = !String.IsNullOrEmpty(formatConfig.AlternativePlatformPattern) ? formatConfig.AlternativePlatformPattern : PlatformPattern;
					Match targetPlatformPattern = Regex.Match(stepName, platformPattern);
					if (targetPlatformPattern.Success)
					{
						group = formatConfig.Group;
						platform = targetPlatformPattern.Groups[0].Value;

						return true;
					}
				}
			}

			return false;
		}
	}

	/// <summary>
	/// Configuration for the format of the notification group
	/// </summary>
	public class NotificationFormatConfig
	{
		/// <summary>
		/// Name of the group
		/// </summary>
		public string Group { get; set; } = String.Empty;

		/// <summary>
		/// Regex pattern to determine if a job step belongs within the group
		/// </summary>
		public string StepPattern { get; set; } = String.Empty;

		/// <summary>
		/// Optional regex pattern to override the <see cref="JobNotificationConfig.PlatformPattern"/>
		/// </summary>
		public string? AlternativePlatformPattern { get; set; }
	}
}
