// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using EpicGames.Horde;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Ugs;

namespace UnrealGameSync.Metadata
{
	/// <summary>
	/// Pure helpers for working with UGS metadata (CI badges and user votes). These mirror the rules the WinForms
	/// client applies in EventMonitor and WorkspaceControl so that every front end agrees on what a change's
	/// badges mean.
	/// </summary>
	public static class UgsMetadataUtils
	{
		/// <summary>
		/// Badge name the WinForms client's verdict looks at when there are no user votes.
		/// </summary>
		const string EditorBadgeName = "Editor";

		/// <summary>
		/// Groups metadata items by change and merges them. Stream-wide items (empty project) are applied first,
		/// then the items for <paramref name="project"/>, so a project badge overrides a stream-wide badge with the
		/// same name; items for any other project are ignored. Badge names are matched case-insensitively, as the
		/// server does. A user who appears in both items is merged field by field, so a vote recorded on one item
		/// survives a sync or star recorded on the other, as the WinForms client's per-event handling does. The
		/// result is ordered newest change first.
		/// </summary>
		/// <param name="items">Items returned by the metadata service</param>
		/// <param name="project">Project whose items to include alongside the stream-wide ones, or null for stream-wide only</param>
		public static IReadOnlyList<UgsChangeBadges> MergeByChange(IEnumerable<GetUgsMetadataResponse> items, string? project = null)
		{
			List<UgsChangeBadges> result = new List<UgsChangeBadges>();
			foreach (IGrouping<int, GetUgsMetadataResponse> group in items.GroupBy(x => x.Change))
			{
				List<UgsBadge> badges = new List<UgsBadge>();
				Dictionary<string, int> badgeIndex = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);

				List<GetUgsUserResponse> users = new List<GetUgsUserResponse>();
				Dictionary<string, int> userIndex = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);

				// OrderBy is stable, so the server's order is kept within the shared and project items.
				foreach (GetUgsMetadataResponse item in group.Where(x => IsStreamWideOrProject(x, project)).OrderBy(x => String.IsNullOrEmpty(x.Project) ? 0 : 1))
				{
					foreach (GetUgsBadgeResponse badge in item.Badges ?? Enumerable.Empty<GetUgsBadgeResponse>())
					{
						UgsBadge merged = new UgsBadge(badge.Name, badge.State, badge.Url);
						if (badgeIndex.TryGetValue(badge.Name, out int idx))
						{
							badges[idx] = merged;
						}
						else
						{
							badgeIndex.Add(badge.Name, badges.Count);
							badges.Add(merged);
						}
					}
					foreach (GetUgsUserResponse user in item.Users ?? Enumerable.Empty<GetUgsUserResponse>())
					{
						if (String.IsNullOrEmpty(user.User))
						{
							continue;
						}
						if (userIndex.TryGetValue(user.User, out int idx))
						{
							GetUgsUserResponse previous = users[idx];
							users[idx] = new GetUgsUserResponse
							{
								User = user.User,
								SyncTime = user.SyncTime ?? previous.SyncTime,
								Vote = user.Vote ?? previous.Vote,
								Comment = user.Comment ?? previous.Comment,
								Investigating = user.Investigating ?? previous.Investigating,
								Starred = user.Starred ?? previous.Starred,
							};
						}
						else
						{
							userIndex.Add(user.User, users.Count);
							users.Add(user);
						}
					}
				}

				if (badges.Count > 0 || users.Count > 0)
				{
					result.Add(new UgsChangeBadges(group.Key, badges, users));
				}
			}
			result.Sort((a, b) => b.Change.CompareTo(a.Change));
			return result;
		}

		static bool IsStreamWideOrProject(GetUgsMetadataResponse item, string? project)
		{
			return String.IsNullOrEmpty(item.Project) || (project != null && String.Equals(item.Project, project, StringComparison.OrdinalIgnoreCase));
		}

		/// <summary>
		/// Verdict for a change, as EventMonitor.GetVerdict computes it: explicit good/bad votes win, then compile
		/// votes, then the badge named exactly "Editor". Nothing in any tier gives Unknown.
		/// </summary>
		public static UgsReviewVerdict GetVerdict(IEnumerable<GetUgsUserResponse> users, IEnumerable<UgsBadge> badges)
		{
			int numGood = 0;
			int numBad = 0;
			int numCompiles = 0;
			int numFailedCompiles = 0;
			foreach (GetUgsUserResponse user in users)
			{
				switch (user.Vote)
				{
					case UgsUserVote.Good:
						numGood++;
						break;
					case UgsUserVote.Bad:
						numBad++;
						break;
					case UgsUserVote.CompileSuccess:
						numCompiles++;
						break;
					case UgsUserVote.CompileFailure:
						numFailedCompiles++;
						break;
				}
			}
			if (numGood > 0 || numBad > 0)
			{
				return GetVerdict(numGood, numBad);
			}
			if (numCompiles > 0 || numFailedCompiles > 0)
			{
				return GetVerdict(numCompiles, numFailedCompiles);
			}

			// The WinForms client compares the full badge name here, so "Editor:Win64" does not take part.
			int numBadges = 0;
			int numFailedBadges = 0;
			foreach (UgsBadge badge in badges)
			{
				if (String.Equals(badge.FullName, EditorBadgeName, StringComparison.Ordinal))
				{
					if (badge.IsPassing)
					{
						numBadges++;
					}
					else if (badge.State == UgsBadgeState.Failure)
					{
						numFailedBadges++;
					}
				}
			}
			if (numBadges > 0 || numFailedBadges > 0)
			{
				return GetVerdict(numBadges, numFailedBadges);
			}

			return UgsReviewVerdict.Unknown;
		}

		static UgsReviewVerdict GetVerdict(int numPositive, int numNegative)
		{
			if (numPositive > (int)(numNegative * 1.5))
			{
				return UgsReviewVerdict.Good;
			}
			else if (numPositive >= numNegative)
			{
				return UgsReviewVerdict.Mixed;
			}
			else
			{
				return UgsReviewVerdict.Bad;
			}
		}

		/// <summary>
		/// Parses a badge list such as the RequiredBadges or ServiceBadges setting. Entries may be separated by commas
		/// or, for settings written as repeated "+Key=" lines, by newlines.
		/// </summary>
		public static IReadOnlyList<string> ParseBadgeList(string? text)
		{
			if (String.IsNullOrWhiteSpace(text))
			{
				return Array.Empty<string>();
			}
			return text.Split(new[] { ',', '\n' }, StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries).Distinct(StringComparer.OrdinalIgnoreCase).ToList();
		}

		/// <summary>
		/// Checks a set of required badge names against a change's badges the way WorkspaceControl.DoRequiredBadgesExist
		/// does: every required badge must be present on the change and passing. Names match on <see cref="UgsBadge.Name"/>,
		/// so requiring "Editor" covers "Editor:Win64" and "Editor:Mac" together.
		/// </summary>
		/// <param name="requiredBadges">Badge names that must pass</param>
		/// <param name="badges">Badges on the change</param>
		/// <param name="allPresent">Set to false if any required badge has no result on this change</param>
		/// <param name="anyPending">Set to true if any required badge is still Starting</param>
		/// <returns>True if every required badge is present and passing</returns>
		public static bool AreRequiredBadgesPassing(IEnumerable<string> requiredBadges, IEnumerable<UgsBadge> badges, out bool allPresent, out bool anyPending)
		{
			List<UgsBadge> badgeList = badges.ToList();

			allPresent = true;
			anyPending = false;

			bool passing = true;
			foreach (string requiredBadge in requiredBadges)
			{
				bool found = false;
				foreach (UgsBadge badge in badgeList)
				{
					if (String.Equals(badge.Name, requiredBadge, StringComparison.OrdinalIgnoreCase))
					{
						found = true;
						if (badge.IsPending)
						{
							anyPending = true;
						}
						if (!badge.IsPassing)
						{
							passing = false;
						}
					}
				}
				if (!found)
				{
					allPresent = false;
					passing = false;
				}
			}
			return passing && allPresent;
		}

		/// <summary>
		/// Orders badges for display the way the WinForms build list does: each line of the BadgeGroups setting is a
		/// group, badges not in any group come last, and badges are sorted by group and then by name. Service badges
		/// are shown in the status panel rather than the build list, so they are dropped unless explicitly requested.
		/// </summary>
		/// <param name="badges">Badges to order</param>
		/// <param name="badgeGroups">Value of the BadgeGroups project setting; one group per line, comma-separated names</param>
		/// <param name="serviceBadges">Names from the ServiceBadges project setting</param>
		/// <param name="explicitlySelected">Badge names the caller asked for; these are kept even if they are service badges</param>
		public static IReadOnlyList<UgsBadge> OrderBadges(IEnumerable<UgsBadge> badges, string? badgeGroups, IEnumerable<string>? serviceBadges, IEnumerable<string>? explicitlySelected)
		{
			Dictionary<string, string> badgeNameToGroup = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
			if (badgeGroups != null)
			{
				string[] groupDefinitions = badgeGroups.Split('\n');
				for (int idx = 0; idx < groupDefinitions.Length; idx++)
				{
					string groupName = String.Format("{0:0000}", idx);
					foreach (string badgeName in groupDefinitions[idx].Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
					{
						badgeNameToGroup[badgeName] = groupName;
					}
				}
			}

			HashSet<string> hiddenBadges = new HashSet<string>(serviceBadges ?? Enumerable.Empty<string>(), StringComparer.OrdinalIgnoreCase);
			if (explicitlySelected != null)
			{
				hiddenBadges.ExceptWith(explicitlySelected);
			}

			const string UngroupedName = "XXXX";
			return badges
				.Where(x => !hiddenBadges.Contains(x.Name))
				.OrderBy(x => badgeNameToGroup.TryGetValue(x.Name, out string? group) ? group : UngroupedName, StringComparer.Ordinal)
				.ThenBy(x => x.Name, StringComparer.OrdinalIgnoreCase)
				.ThenBy(x => x.Label, StringComparer.OrdinalIgnoreCase)
				.ToList();
		}

		/// <summary>
		/// Badge state for a label of a Horde job, computed from the label's steps the way the server computes the
		/// badges it publishes (IJob.GetLabelStates followed by GetUgsBadgeStates): any step still to run makes the
		/// badge Starting; otherwise a failed step makes it Failure, a step with warnings makes it Warning, a skipped
		/// or aborted step makes it Skipped, and a clean run makes it Success. The label's own Outcome in the job
		/// response cannot be used for this, because the job API reports skipped and aborted steps as Failure.
		/// </summary>
		/// <param name="label">Label from the job response</param>
		/// <param name="stepsById">Steps from the job response's batches, by id</param>
		public static UgsBadgeState GetBadgeState(GetLabelStateResponse label, IReadOnlyDictionary<JobStepId, GetJobStepResponse> stepsById)
		{
			// The server leaves the state unset when none of the label's required nodes were built
			if (label.State == null || label.State == LabelState.Unspecified)
			{
				return UgsBadgeState.Skipped;
			}

			bool anyPending = false;
			bool anySkipped = false;
			bool anyFailed = false;
			bool anyWarnings = false;
			int numFound = 0;
			foreach (JobStepId stepId in label.Steps)
			{
				if (stepsById.TryGetValue(stepId, out GetJobStepResponse? step))
				{
					numFound++;
					anyPending |= step.State != JobStepState.Completed && step.State != JobStepState.Skipped && step.State != JobStepState.Aborted;
					anySkipped |= step.State == JobStepState.Skipped || step.State == JobStepState.Aborted;
					anyFailed |= step.Outcome == JobStepOutcome.Failure;
					anyWarnings |= step.Outcome == JobStepOutcome.Warnings;
				}
			}

			// Without every step the label refers to (the response did not include its batches, or the label lists
			// no steps at all), fall back to the label's own state and outcome.
			if (label.Steps.Count == 0 || numFound < label.Steps.Count)
			{
				return FromLabelState(label.State, label.Outcome);
			}

			if (anyPending)
			{
				return UgsBadgeState.Starting;
			}
			if (anyFailed)
			{
				return UgsBadgeState.Failure;
			}
			if (anyWarnings)
			{
				return UgsBadgeState.Warning;
			}
			if (anySkipped)
			{
				return UgsBadgeState.Skipped;
			}
			return UgsBadgeState.Success;
		}

		/// <summary>
		/// Maps a label's state and outcome to a badge state, with the table IJob.GetUgsBadgeStates uses when the
		/// server publishes a badge. Note that the Outcome in a job API response is computed differently from the
		/// one the server feeds into that table (skipped and aborted steps count as Failure there), so this is only
		/// an approximation for job responses; <see cref="GetBadgeState"/> recomputes it from the steps when it can.
		/// </summary>
		public static UgsBadgeState FromLabelState(LabelState? state, LabelOutcome? outcome)
		{
			switch (state)
			{
				case LabelState.Complete:
					switch (outcome)
					{
						case LabelOutcome.Success:
							return UgsBadgeState.Success;
						case LabelOutcome.Warnings:
							return UgsBadgeState.Warning;
						case LabelOutcome.Failure:
							return UgsBadgeState.Failure;
						default:
							return UgsBadgeState.Skipped;
					}
				case LabelState.Running:
					return UgsBadgeState.Starting;
				default:
					return UgsBadgeState.Skipped;
			}
		}

		/// <summary>
		/// Extracts the job id and label index from a badge URL of the form https://host/job/{jobId}?label={index}.
		/// </summary>
		public static bool TryParseHordeJobUrl(Uri? url, out string jobId, out int labelIdx)
		{
			jobId = String.Empty;
			labelIdx = -1;

			if (url == null || !url.IsAbsoluteUri)
			{
				return false;
			}

			string[] segments = url.AbsolutePath.Split('/', StringSplitOptions.RemoveEmptyEntries);
			int jobSegmentIdx = Array.FindIndex(segments, x => String.Equals(x, "job", StringComparison.OrdinalIgnoreCase));
			if (jobSegmentIdx < 0 || jobSegmentIdx + 1 >= segments.Length || !BinaryId.TryParse(segments[jobSegmentIdx + 1], out _))
			{
				return false;
			}

			foreach (string parameter in url.Query.TrimStart('?').Split('&', StringSplitOptions.RemoveEmptyEntries))
			{
				int equalsIdx = parameter.IndexOf('=', StringComparison.Ordinal);
				if (equalsIdx > 0 && String.Equals(parameter.Substring(0, equalsIdx), "label", StringComparison.OrdinalIgnoreCase) && Int32.TryParse(parameter.Substring(equalsIdx + 1), out labelIdx) && labelIdx >= 0)
				{
					jobId = segments[jobSegmentIdx + 1];
					return true;
				}
			}

			labelIdx = -1;
			return false;
		}

		/// <summary>
		/// Finds the metadata service URL for a project, with the same precedence as the WinForms client: the project's
		/// ApiUrl setting, then the deployment's ApiUrl, then the UGS endpoint on the deployment's Horde server.
		/// </summary>
		/// <param name="projectConfig">Project config file, or null if not loaded</param>
		/// <param name="projectIdentifier">Stream path of the project (eg. //UE5/Main/Samples/Games/Lyra/Lyra.uproject); may be empty</param>
		/// <param name="deployment">Deployment settings</param>
		/// <returns>Base URL (its original string has no trailing slash), or null if nothing is configured</returns>
		public static Uri? ResolveApiUrl(ConfigFile? projectConfig, string projectIdentifier, DeploymentSettings deployment)
		{
			if (projectConfig != null && ConfigUtils.TryGetProjectSetting(projectConfig, projectIdentifier, "ApiUrl", out string? apiUrl) && !String.IsNullOrWhiteSpace(apiUrl))
			{
				return new Uri(apiUrl.Trim().TrimEnd('/'));
			}
			if (!String.IsNullOrWhiteSpace(deployment.ApiUrl))
			{
				return new Uri(deployment.ApiUrl.Trim().TrimEnd('/'));
			}
			if (!String.IsNullOrWhiteSpace(deployment.HordeUrl))
			{
				return new Uri(deployment.HordeUrl.Trim().TrimEnd('/') + "/ugs");
			}
			return null;
		}

		/// <summary>
		/// Resolves the depot directory path to pass to the metadata service for a project. When
		/// <paramref name="cloudArchivesProjectOverride"/> is a depot path (eg. "//Fortnite/Dev-Stream/FortniteGame/FortniteGame.uproject"
		/// on a virtual stream), its directory is used; bare cloud artifact identifiers (eg. "unreal-engine") are ignored so they
		/// do not strip the stream name and produce an empty stream query.
		/// </summary>
		/// <param name="selectedProjectIdentifier">Stream path of the selected project or .uprojectdirs file</param>
		/// <param name="cloudArchivesProjectOverride">Value of CloudArchivesProjectOverride for the project, if any</param>
		public static string ResolveMetadataProjectDirectory(string selectedProjectIdentifier, string? cloudArchivesProjectOverride)
		{
			if (!String.IsNullOrWhiteSpace(cloudArchivesProjectOverride))
			{
				string trimmed = cloudArchivesProjectOverride.Trim();
				if (trimmed.StartsWith("//", StringComparison.Ordinal))
				{
					string overrideDir = EpicGames.Perforce.PerforceUtils.GetClientOrDepotDirectoryName(trimmed);
					if (overrideDir.StartsWith("//", StringComparison.Ordinal) && overrideDir.IndexOf('/', 2) > 2)
					{
						return overrideDir;
					}
				}
			}
			return EpicGames.Perforce.PerforceUtils.GetClientOrDepotDirectoryName(selectedProjectIdentifier);
		}

		/// <summary>
		/// Summarizes non-empty projects that have published badges in <paramref name="items"/>, ordered by most badged changes
		/// first, then newest badged change descending, then project name case-insensitively. Stream-wide items (empty project)
		/// and items with only user votes/syncs (no badges) are excluded.
		/// </summary>
		public static IReadOnlyList<UgsBadgeProjectActivity> GetBadgeProjectActivities(IEnumerable<(int Change, string? Project, int BadgeCount)> items)
		{
			Dictionary<string, (string Name, HashSet<int> Changes, int Newest)> byProject = new Dictionary<string, (string, HashSet<int>, int)>(StringComparer.OrdinalIgnoreCase);
			foreach ((int change, string? rawProject, int badgeCount) in items)
			{
				if (badgeCount <= 0 || String.IsNullOrWhiteSpace(rawProject))
				{
					continue;
				}

				string normalized = rawProject.Trim().Replace('\\', '/').Trim('/').ToLowerInvariant();
				if (normalized.Length == 0)
				{
					continue;
				}

				if (!byProject.TryGetValue(normalized, out (string Name, HashSet<int> Changes, int Newest) entry))
				{
					entry = (normalized, new HashSet<int>(), change);
				}
				entry.Changes.Add(change);
				if (change > entry.Newest)
				{
					entry.Newest = change;
				}
				byProject[normalized] = entry;
			}

			return byProject.Values
				.Select(x => new UgsBadgeProjectActivity(x.Name, x.Changes.Count, x.Newest))
				.OrderByDescending(x => x.BadgedChangeCount)
				.ThenByDescending(x => x.NewestBadgedChange)
				.ThenBy(x => x.Project, StringComparer.OrdinalIgnoreCase)
				.ToList();
		}

		/// <summary>
		/// Picks the authoritative badge project for a .uprojectdirs workspace. A null <paramref name="configuredBadgeProject"/>
		/// means automatic selection (the project with the highest <see cref="UgsBadgeProjectActivity.BadgedChangeCount"/>, or
		/// empty string for stream-wide only when no project publishes badges); an empty string means stream-wide badges only;
		/// any non-empty value is normalized and used verbatim.
		/// </summary>
		public static string SelectBadgeProject(string? configuredBadgeProject, IReadOnlyList<UgsBadgeProjectActivity> activities)
		{
			if (configuredBadgeProject != null)
			{
				return configuredBadgeProject.Trim().Replace('\\', '/').Trim('/').ToLowerInvariant();
			}
			return (activities.Count > 0) ? activities[0].Project : String.Empty;
		}

		/// <summary>
		/// Builds a <see cref="FileFilter"/> controlling which relative project directories are eligible for automatic badge
		/// project discovery on .uprojectdirs workspaces. Rules are gathered in order from <see cref="DeploymentSettings.BadgeExcludeProjects"/>,
		/// <c>[Badges] +ExcludeProjects=...</c>, and per-section <c>+BadgeExcludeProjects=...</c> (most general to most specific,
		/// so later rules can re-include a specific path with <c>+/Samples/Games/Lyra/...</c>). Plain patterns exclude; patterns
		/// starting with <c>+</c> re-include.
		/// </summary>
		public static FileFilter CreateBadgeProjectFilter(ConfigFile? projectConfig, string selectedProjectIdentifier, DeploymentSettings? deployment)
		{
			FileFilter filter = new FileFilter(FileFilterType.Include);
			List<string> rules = new List<string>();

			if (deployment?.BadgeExcludeProjects != null)
			{
				rules.AddRange(deployment.BadgeExcludeProjects);
			}

			if (projectConfig != null)
			{
				rules.AddRange(projectConfig.GetValues("Badges.ExcludeProjects", Array.Empty<string>()));
				ConfigUtils.GetProjectSettingsLeastToMostSpecific(projectConfig, selectedProjectIdentifier, "BadgeExcludeProjects", rules);
			}

			foreach (string rawRule in rules)
			{
				foreach (string entry in rawRule.Split(new[] { '\n', ';' }, StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
				{
					if (entry.StartsWith("+", StringComparison.Ordinal))
					{
						string pattern = entry.Substring(1).Trim();
						if (pattern.Length > 0)
						{
							filter.Include(NormalizeGlobPattern(pattern));
						}
					}
					else
					{
						string pattern = entry.StartsWith("-", StringComparison.Ordinal) ? entry.Substring(1).Trim() : entry;
						if (pattern.Length > 0)
						{
							filter.Exclude(NormalizeGlobPattern(pattern));
						}
					}
				}
			}

			return filter;
		}

		static string NormalizeGlobPattern(string pattern)
		{
			string normalized = pattern.Replace('\\', '/').Trim();
			if (!normalized.StartsWith("/", StringComparison.Ordinal) && !normalized.StartsWith("...", StringComparison.Ordinal))
			{
				normalized = "/" + normalized;
			}
			return normalized;
		}

		/// <summary>
		/// Returns true if a relative project directory (eg. "fortnitegame" or "samples/games/lyra") is allowed by a filter
		/// returned from <see cref="CreateBadgeProjectFilter"/>.
		/// </summary>
		public static bool IsBadgeProjectIncluded(FileFilter filter, string relativeProjectDir, string? knownRelativeUProjectFile = null)
		{
			string normalized = relativeProjectDir.Trim().Replace('\\', '/').Trim('/');
			if (normalized.Length == 0)
			{
				return false;
			}
			string trimmedFile = (knownRelativeUProjectFile ?? String.Empty).Trim().Replace('\\', '/').Trim('/');
			if (trimmedFile.EndsWith(".uproject", StringComparison.OrdinalIgnoreCase))
			{
				return filter.Matches($"/{trimmedFile}");
			}
			int lastSlash = normalized.LastIndexOf('/');
			string leaf = (lastSlash >= 0) ? normalized.Substring(lastSlash + 1) : normalized;
			return filter.Matches($"/{normalized}/{leaf}.uproject");
		}
	}

	/// <summary>
	/// Summary of a project's badge activity in a metadata window, used by .uprojectdirs tabs to auto-select and list
	/// authoritative badge projects.
	/// </summary>
	/// <param name="Project">Normalized project identifier relative to the stream root (eg. "fortnitegame" or "samples/games/lyra")</param>
	/// <param name="BadgedChangeCount">Number of distinct changes in the window with at least one badge for this project</param>
	/// <param name="NewestBadgedChange">Highest changelist number with at least one badge for this project</param>
	public readonly record struct UgsBadgeProjectActivity(string Project, int BadgedChangeCount, int NewestBadgedChange);
}
