// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.Globalization;
using System.Text.RegularExpressions;
using EpicGames.Core;
using EpicGames.Horde.Common;
using HordeServer.Configuration;
using HordeServer.Utilities;

namespace HordeServer.Dashboard
{
	/// <summary>
	/// Configuration for dashboard features
	/// </summary>
	[JsonSchema("https://unrealengine.com/horde/dashboard")]
	[JsonSchemaCatalog("Horde Dashboard", "Horde dashboard configuration file", new[] { "*.dashboard.json", "Dashboard/*.json" })]
	[ConfigDoc("*.dashboard.json", "[Horde](../../../README.md) > [Configuration](../../Config.md)", "Config/Schema/Dashboard.md")]
	[ConfigIncludeRoot]
	[ConfigMacroScope]
	public class DashboardConfig
	{
		/// <summary>
		/// Navigate to the landing page by default
		/// </summary>
		public bool ShowLandingPage { get; set; } = false;

		/// <summary>
		/// Custom landing page route to direct users to
		/// </summary>
		public string LandingPageRoute { get; set; } = String.Empty;

		/// <summary>
		/// Enable CI functionality
		/// </summary>
		public bool ShowCI { get; set; } = true;

		/// <summary>
		/// Whether to show functionality related to agents, pools, and utilization on the dashboard.
		/// </summary>
		public bool ShowAgents { get; set; } = true;

		/// <summary>
		/// Whether to show the agent registration page. When using registration tokens from elsewhere this is not needed.
		/// </summary>
		public bool ShowAgentRegistration { get; set; } = true;

		/// <summary>
		/// Show the Perforce server option on the server menu
		/// </summary>
		public bool ShowPerforceServers { get; set; } = true;

		/// <summary>
		/// Show the device manager on the server menu
		/// </summary>
		public bool ShowDeviceManager { get; set; } = true;

		/// <summary>
		/// Show automated tests (legacy) on the server menu
		/// </summary>
		public bool ShowTests { get; set; } = false;

		/// <summary>
		/// Configuration for different agent pages
		/// </summary>
		public List<DashboardAgentCategoryConfig> AgentCategories { get; set; } = new List<DashboardAgentCategoryConfig>();

		/// <summary>
		/// Configuration for different pool pages
		/// </summary>
		public List<DashboardPoolCategoryConfig> PoolCategories { get; set; } = new List<DashboardPoolCategoryConfig>();

		/// <summary>
		/// Includes for other configuration files
		/// </summary>
		public List<ConfigInclude> Include { get; set; } = new List<ConfigInclude>();

		/// <summary>
		/// Macros within this configuration
		/// </summary>
		public List<ConfigMacro> Macros { get; set; } = new List<ConfigMacro>();

		/// <summary>
		/// Holiday events that swap the dashboard logo and show a header image while active. Each event's window is
		/// either a one-off (<c>yyyy-MM-dd</c> dates) or yearly recurring (<c>MM-dd</c> dates); both ends are inclusive
		/// and the dashboard evaluates them against the viewer's local date. When windows overlap the first matching
		/// event wins; entries from included files come before those of the including file. Each event needs at least
		/// one image.
		/// </summary>
		public List<DashboardHolidayConfig> Holidays { get; set; } = new List<DashboardHolidayConfig>();

		/// <summary>
		/// Validates the configuration after it has loaded
		/// </summary>
		internal void PostLoad()
		{
			HashSet<string> holidayIds = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			for (int idx = 0; idx < Holidays.Count; idx++)
			{
				DashboardHolidayConfig holiday = Holidays[idx];
				if (String.IsNullOrEmpty(holiday.Id))
				{
					throw new InvalidOperationException($"Dashboard holiday at index {idx} has no Id");
				}
				// Ids appear in URL path segments; a reserved character (such as '/') arrives encoded and never matches the route value.
				// Requiring a leading letter or digit rejects '.' and '..', which URL dot-segment normalisation removes from the path.
				if (!Regex.IsMatch(holiday.Id, @"^[A-Za-z0-9][A-Za-z0-9_.-]*\z"))
				{
					throw new InvalidOperationException($"Dashboard holiday at index {idx} has Id '{holiday.Id}', which must start with a letter or digit and contain only letters, digits, '_', '.' and '-'");
				}
				if (!holidayIds.Add(holiday.Id))
				{
					throw new InvalidOperationException($"Dashboard holiday Id '{holiday.Id}' is used more than once");
				}
				if (String.IsNullOrWhiteSpace(holiday.Name))
				{
					// Only a blank name is rejected; surrounding spaces in a real name are meaningful and kept
					throw new InvalidOperationException($"Dashboard holiday at index {idx} (Id '{holiday.Id}') has no Name");
				}
				if (holiday.Logo == null && holiday.HeaderImage == null)
				{
					throw new InvalidOperationException($"Dashboard holiday '{holiday.Id}' must set Logo or HeaderImage");
				}
				if (holiday.LogoDarkTheme != null && holiday.Logo == null)
				{
					throw new InvalidOperationException($"Dashboard holiday '{holiday.Id}' sets LogoDarkTheme without Logo");
				}
				ValidateImage(idx, holiday, nameof(DashboardHolidayConfig.Logo), holiday.Logo);
				ValidateImage(idx, holiday, nameof(DashboardHolidayConfig.LogoDarkTheme), holiday.LogoDarkTheme);
				ValidateImage(idx, holiday, nameof(DashboardHolidayConfig.HeaderImage), holiday.HeaderImage);
				ValidateWindow(holiday);
			}
		}

		// The image endpoints derive the response content type from the file extension, so only image types are allowed.
		// A resource without a Path is left to the endpoint, which answers 404 for it.
		static readonly HashSet<string> s_imageExtensions = new HashSet<string>(StringComparer.OrdinalIgnoreCase) { ".png", ".jpg", ".jpeg", ".gif", ".webp", ".svg" };

		static void ValidateImage(int idx, DashboardHolidayConfig holiday, string field, ConfigResource? resource)
		{
			if (resource?.Path != null && !s_imageExtensions.Contains(System.IO.Path.GetExtension(resource.Path)))
			{
				throw new InvalidOperationException($"Dashboard holiday at index {idx} ('{holiday.Id}') has {field} '{resource.Path}', which is not an image. Allowed extensions: {String.Join(", ", s_imageExtensions)}");
			}
		}

		static void ValidateWindow(DashboardHolidayConfig holiday)
		{
			if (DateOnly.TryParseExact(holiday.Start, "yyyy-MM-dd", CultureInfo.InvariantCulture, DateTimeStyles.None, out DateOnly start)
				&& DateOnly.TryParseExact(holiday.End, "yyyy-MM-dd", CultureInfo.InvariantCulture, DateTimeStyles.None, out DateOnly end))
			{
				if (end < start)
				{
					throw new InvalidOperationException($"Dashboard holiday '{holiday.Id}' ends ({holiday.End}) before it starts ({holiday.Start})");
				}
				return;
			}

			if (IsMonthDay(holiday.Start) && IsMonthDay(holiday.End))
			{
				return;
			}

			throw new InvalidOperationException($"Dashboard holiday '{holiday.Id}' has an invalid window '{holiday.Start}' to '{holiday.End}'. Use yyyy-MM-dd for both dates, or MM-dd for both.");
		}

		// An explicit JSON null leaves Start or End null despite the non-nullable declaration, so accept null here
		static bool IsMonthDay(string? value)
		{
			if (value == null || !Regex.IsMatch(value, @"^[0-9]{2}-[0-9]{2}\z"))
			{
				return false;
			}

			int month = Int32.Parse(value.AsSpan(0, 2), CultureInfo.InvariantCulture);
			int day = Int32.Parse(value.AsSpan(3, 2), CultureInfo.InvariantCulture);
			// A leap year, so 02-29 is accepted
			return month >= 1 && month <= 12 && day >= 1 && day <= DateTime.DaysInMonth(2000, month);
		}
	}

	/// <summary>
	/// Configuration for a holiday event shown on the dashboard
	/// </summary>
	public class DashboardHolidayConfig
	{
		/// <summary>
		/// Unique identifier for the event, used in image URLs and the <c>?holiday=</c> preview override
		/// </summary>
		public string Id { get; set; } = String.Empty;

		/// <summary>
		/// Display name of the event
		/// </summary>
		public string Name { get; set; } = String.Empty;

		/// <summary>
		/// First day of the event, inclusive. Use <c>yyyy-MM-dd</c> for a one-off event or <c>MM-dd</c> for one that
		/// recurs every year (<c>02-29</c> is allowed). Must be in the same form as <see cref="End"/>. Compared with
		/// the viewer's local date by the dashboard.
		/// </summary>
		public string Start { get; set; } = String.Empty;

		/// <summary>
		/// Last day of the event, inclusive. Use <c>yyyy-MM-dd</c> for a one-off event, which must not end before it
		/// starts, or <c>MM-dd</c> for one that recurs every year, which may wrap past New Year (for example
		/// <c>12-20</c> to <c>01-02</c>). Must be in the same form as <see cref="Start"/>.
		/// </summary>
		public string End { get; set; } = String.Empty;

		/// <summary>
		/// Logo shown in place of the default dashboard logo. An event needs at least one image.
		/// </summary>
		public ConfigResource? Logo { get; set; }

		/// <summary>
		/// Logo shown instead of <see cref="Logo"/> when the dashboard uses the dark theme. Requires <see cref="Logo"/>.
		/// </summary>
		public ConfigResource? LogoDarkTheme { get; set; }

		/// <summary>
		/// Image shown in a header below the navigation bar. An event needs at least one image.
		/// </summary>
		public ConfigResource? HeaderImage { get; set; }

		/// <summary>
		/// Whether a holiday image resource can be served: it has a path (for the content type) and non-empty data.
		/// Shared by the image endpoints and the holiday response flags so the two cannot disagree.
		/// </summary>
		internal static bool HasImageData([NotNullWhen(true)] ConfigResource? resource)
		{
			return resource != null && resource.Path != null && !resource.Data.IsEmpty;
		}
	}

	/// <summary>
	/// Configuration for a category of agents
	/// </summary>
	public class DashboardAgentCategoryConfig
	{
		/// <summary>
		/// Name of the category
		/// </summary>
		public string Name { get; set; } = "Unnamed";

		/// <summary>
		/// Condition string to be evaluated for this page
		/// </summary>
		public Condition? Condition { get; set; }
	}

	/// <summary>
	/// Configuration for a category of pools
	/// </summary>
	public class DashboardPoolCategoryConfig
	{
		/// <summary>
		/// Name of the category
		/// </summary>
		public string Name { get; set; } = "Unnamed";

		/// <summary>
		/// Condition string to be evaluated for this page
		/// </summary>
		public Condition? Condition { get; set; }
	}
}
