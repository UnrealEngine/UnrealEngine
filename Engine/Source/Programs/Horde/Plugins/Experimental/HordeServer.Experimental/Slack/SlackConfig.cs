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
		public List<JobNotificationConfig> JobNotifications { get; set; } = new List<JobNotificationConfig>();
	
		private Lookup<string, JobNotificationConfig>? _notificationLookup = null;
	
		/// <inheritdoc/>
		public void PostLoad(PluginConfigOptions configOptions)
		{
			_notificationLookup = (Lookup<string, JobNotificationConfig>)JobNotifications.ToLookup(item => $"{item.Template.ToString()}");
		}
	
		public List<JobNotificationConfig>? GetNotificationConfigs(string jobName, TemplateId templateId, StreamId streamId)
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
	
	public class JobNotificationConfig
	{
		public bool Enabled { get; set; } = false;
		public TemplateId Template { get; set; }
		public string PlatformPattern { get; set; } = String.Empty;
		public List<NotificationFormatConfig> NotificationFormats { get; set; } = new List<NotificationFormatConfig>();
		public List<string> Channels { get; set; } = new List<string>();
		public List<StreamId> Streams { get; set; } = new List<StreamId>();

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

	public class NotificationFormatConfig
	{
		public string Group { get; set; } = String.Empty;
		public string StepPattern { get; set; } = String.Empty;
		public string? AlternativePlatformPattern { get; set; }
	}
}
