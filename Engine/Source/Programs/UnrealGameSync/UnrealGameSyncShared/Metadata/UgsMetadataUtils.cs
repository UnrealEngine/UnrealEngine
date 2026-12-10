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
	}
}
