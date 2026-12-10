// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Ugs;
using UnrealGameSync.Metadata;
using Xunit;

namespace UnrealGameSync.Tests
{
	/// <summary>
	/// UgsMetadataUtils reproduces the rules the WinForms client applies to badges and votes. These tests pin the
	/// behaviours the CLI and UI depend on: merging stream-wide and project items, the verdict tiers, required-badge
	/// checks, display order and the mapping back from Horde label states.
	/// </summary>
	public sealed class UgsMetadataUtilsTests
	{
		const string JobUrl = "https://horde.example.com/job/6abf0703f51803bfa0a1f82c?label=17";

		static GetUgsBadgeResponse Badge(string name, UgsBadgeState state, string? url = null)
		{
			return new GetUgsBadgeResponse { Name = name, State = state, Url = (url == null) ? null : new Uri(url) };
		}

		static GetUgsUserResponse Vote(string user, UgsUserVote vote)
		{
			return new GetUgsUserResponse { User = user, Vote = vote };
		}

		static UgsBadge MakeBadge(string fullName, UgsBadgeState state = UgsBadgeState.Success)
		{
			return new UgsBadge(fullName, state, null);
		}

		[Fact]
		public void BadgeSplitsNameAndLabelAtFirstColon()
		{
			UgsBadge labelled = MakeBadge("Editor:Win64");
			Assert.Equal("Editor", labelled.Name);
			Assert.Equal("Win64", labelled.Label);

			UgsBadge plain = MakeBadge("EdTest");
			Assert.Equal("EdTest", plain.Name);
			Assert.Equal("EdTest", plain.Label);
		}

		[Theory]
		[InlineData(UgsBadgeState.Success, true, false)]
		[InlineData(UgsBadgeState.Warning, true, false)]
		[InlineData(UgsBadgeState.Failure, false, false)]
		[InlineData(UgsBadgeState.Skipped, false, false)]
		[InlineData(UgsBadgeState.Starting, false, true)]
		public void BadgePassingAndPendingFollowTheWinFormsRules(UgsBadgeState state, bool passing, bool pending)
		{
			UgsBadge badge = MakeBadge("Any", state);
			Assert.Equal(passing, badge.IsPassing);
			Assert.Equal(pending, badge.IsPending);
		}

		[Fact]
		public void MergeByChangeAppliesSharedItemsFirstAndProjectItemsOverride()
		{
			List<GetUgsMetadataResponse> items = new List<GetUgsMetadataResponse>
			{
				// Project item listed first to prove ordering is by project, not by position
				new GetUgsMetadataResponse { Change = 10, Project = "fortnitegame", Badges = new List<GetUgsBadgeResponse> { Badge("EdTest", UgsBadgeState.Success) } },
				new GetUgsMetadataResponse { Change = 10, Project = "", Badges = new List<GetUgsBadgeResponse> { Badge("EdTest", UgsBadgeState.Starting), Badge("Editor:Win64", UgsBadgeState.Success), Badge("Editor:Mac", UgsBadgeState.Failure) } },
				new GetUgsMetadataResponse { Change = 12, Project = "", Badges = new List<GetUgsBadgeResponse> { Badge("cook", UgsBadgeState.Success), Badge("Cook", UgsBadgeState.Failure) } },
			};

			IReadOnlyList<UgsChangeBadges> merged = UgsMetadataUtils.MergeByChange(items, "fortnitegame");

			Assert.Equal(new[] { 12, 10 }, merged.Select(x => x.Change).ToArray());

			UgsChangeBadges change10 = merged[1];
			Assert.Equal(3, change10.Badges.Count);
			Assert.Equal(UgsBadgeState.Success, change10.Badges.Single(x => x.FullName == "EdTest").State);
			Assert.Contains(change10.Badges, x => x.FullName == "Editor:Win64");
			Assert.Contains(change10.Badges, x => x.FullName == "Editor:Mac");

			// Names are case-insensitive, so the later entry replaces the earlier one in place
			UgsChangeBadges change12 = merged[0];
			UgsBadge cook = Assert.Single(change12.Badges);
			Assert.Equal("Cook", cook.FullName);
			Assert.Equal(UgsBadgeState.Failure, cook.State);
		}

		[Fact]
		public void MergeByChangeKeepsOneEntryPerUser()
		{
			List<GetUgsMetadataResponse> items = new List<GetUgsMetadataResponse>
			{
				new GetUgsMetadataResponse { Change = 1, Project = "", Users = new List<GetUgsUserResponse> { Vote("alice", UgsUserVote.Bad), Vote("bob", UgsUserVote.Good) } },
				new GetUgsMetadataResponse { Change = 1, Project = "proj", Users = new List<GetUgsUserResponse> { Vote("Alice", UgsUserVote.Good) } },
			};

			UgsChangeBadges change = Assert.Single(UgsMetadataUtils.MergeByChange(items, "proj"));
			Assert.Equal(2, change.Users.Count);
			Assert.Equal(UgsUserVote.Good, change.Users.Single(x => x.User.Equals("alice", StringComparison.OrdinalIgnoreCase)).Vote);
			Assert.Equal(UgsReviewVerdict.Good, change.Verdict);
		}

		[Fact]
		public void MergeByChangeMergesUserFieldsIndividually()
		{
			// The project item only records a sync; the vote from the stream-wide item must survive, as it does in
			// EventMonitor (one event per field) and the web UI's ChangeMonitor
			List<GetUgsMetadataResponse> items = new List<GetUgsMetadataResponse>
			{
				new GetUgsMetadataResponse { Change = 1, Project = "", Users = new List<GetUgsUserResponse> { new GetUgsUserResponse { User = "alice", Vote = UgsUserVote.Good, Starred = true } } },
				new GetUgsMetadataResponse { Change = 1, Project = "proj", Users = new List<GetUgsUserResponse> { new GetUgsUserResponse { User = "alice", SyncTime = 42, Investigating = true } } },
			};

			UgsChangeBadges change = Assert.Single(UgsMetadataUtils.MergeByChange(items, "proj"));
			GetUgsUserResponse alice = Assert.Single(change.Users);
			Assert.Equal(UgsUserVote.Good, alice.Vote);
			Assert.Equal(42, alice.SyncTime);
			Assert.True(alice.Starred);
			Assert.True(alice.Investigating);
			Assert.Equal(UgsReviewVerdict.Good, change.Verdict);
		}

		[Fact]
		public void MergeByChangeIgnoresOtherProjects()
		{
			List<GetUgsMetadataResponse> items = new List<GetUgsMetadataResponse>
			{
				new GetUgsMetadataResponse { Change = 1, Project = "", Badges = new List<GetUgsBadgeResponse> { Badge("Editor", UgsBadgeState.Success) } },
				new GetUgsMetadataResponse { Change = 1, Project = "fortnitegame", Badges = new List<GetUgsBadgeResponse> { Badge("EdTest", UgsBadgeState.Success) } },
				new GetUgsMetadataResponse { Change = 1, Project = "otherproj", Badges = new List<GetUgsBadgeResponse> { Badge("Editor", UgsBadgeState.Failure), Badge("Other", UgsBadgeState.Failure) } },
				new GetUgsMetadataResponse { Change = 2, Project = "otherproj", Badges = new List<GetUgsBadgeResponse> { Badge("Other", UgsBadgeState.Failure) } },
			};

			// Only the stream-wide and the named project's items take part; the other project neither adds nor overrides
			UgsChangeBadges forProject = Assert.Single(UgsMetadataUtils.MergeByChange(items, "FortniteGame"));
			Assert.Equal(1, forProject.Change);
			Assert.Equal(new[] { "Editor", "EdTest" }, forProject.Badges.Select(x => x.FullName).ToArray());
			Assert.Equal(UgsBadgeState.Success, forProject.Badges[0].State);

			// Without a project, only stream-wide items apply
			UgsChangeBadges streamWide = Assert.Single(UgsMetadataUtils.MergeByChange(items));
			Assert.Equal(new[] { "Editor" }, streamWide.Badges.Select(x => x.FullName).ToArray());
		}

		[Fact]
		public void WithBadgesKeepsTheVerdict()
		{
			List<GetUgsMetadataResponse> items = new List<GetUgsMetadataResponse>
			{
				new GetUgsMetadataResponse { Change = 1, Project = "", Badges = new List<GetUgsBadgeResponse> { Badge("Editor", UgsBadgeState.Success), Badge("Content", UgsBadgeState.Failure) } },
			};

			UgsChangeBadges change = Assert.Single(UgsMetadataUtils.MergeByChange(items));
			Assert.Equal(UgsReviewVerdict.Good, change.Verdict);

			// Filtering the Editor badge out for display, or changing states after verification, must not move the verdict
			UgsChangeBadges filtered = change.WithBadges(change.Badges.Where(x => x.Name == "Content").ToList());
			Assert.Equal(UgsReviewVerdict.Good, filtered.Verdict);
			Assert.Equal(UgsReviewVerdict.Good, change.WithBadges(Array.Empty<UgsBadge>()).Verdict);
		}

		[Fact]
		public void VerdictPrefersVotesOverCompileVotesOverEditorBadge()
		{
			UgsBadge[] failingEditor = { MakeBadge("Editor", UgsBadgeState.Failure) };

			// A good vote wins even though the Editor badge failed and a compile failed
			Assert.Equal(UgsReviewVerdict.Good, UgsMetadataUtils.GetVerdict(new[] { Vote("a", UgsUserVote.Good), Vote("b", UgsUserVote.CompileFailure) }, failingEditor));

			// No explicit votes: compile votes decide
			Assert.Equal(UgsReviewVerdict.Good, UgsMetadataUtils.GetVerdict(new[] { Vote("a", UgsUserVote.CompileSuccess) }, failingEditor));

			// No votes at all: the Editor badge decides
			Assert.Equal(UgsReviewVerdict.Bad, UgsMetadataUtils.GetVerdict(Array.Empty<GetUgsUserResponse>(), failingEditor));
			Assert.Equal(UgsReviewVerdict.Good, UgsMetadataUtils.GetVerdict(Array.Empty<GetUgsUserResponse>(), new[] { MakeBadge("Editor", UgsBadgeState.Warning) }));
		}

		[Fact]
		public void VerdictOnlyCountsTheBadgeNamedExactlyEditor()
		{
			// The WinForms client compares the full badge name, so platform-labelled editor badges don't take part
			UgsBadge[] badges = { MakeBadge("Editor:Win64", UgsBadgeState.Failure), MakeBadge("EdTest", UgsBadgeState.Failure) };
			Assert.Equal(UgsReviewVerdict.Unknown, UgsMetadataUtils.GetVerdict(Array.Empty<GetUgsUserResponse>(), badges));
		}

		[Theory]
		[InlineData(4, 2, UgsReviewVerdict.Good)]
		[InlineData(3, 2, UgsReviewVerdict.Mixed)]
		[InlineData(2, 2, UgsReviewVerdict.Mixed)]
		[InlineData(1, 2, UgsReviewVerdict.Bad)]
		[InlineData(1, 0, UgsReviewVerdict.Good)]
		[InlineData(0, 1, UgsReviewVerdict.Bad)]
		public void VerdictRatioMatchesTheWinFormsThresholds(int numGood, int numBad, UgsReviewVerdict expected)
		{
			List<GetUgsUserResponse> users = new List<GetUgsUserResponse>();
			for (int idx = 0; idx < numGood; idx++)
			{
				users.Add(Vote($"good{idx}", UgsUserVote.Good));
			}
			for (int idx = 0; idx < numBad; idx++)
			{
				users.Add(Vote($"bad{idx}", UgsUserVote.Bad));
			}
			Assert.Equal(expected, UgsMetadataUtils.GetVerdict(users, Array.Empty<UgsBadge>()));
		}

		[Fact]
		public void VerdictIsUnknownWithNoVotesOrEditorBadge()
		{
			Assert.Equal(UgsReviewVerdict.Unknown, UgsMetadataUtils.GetVerdict(Array.Empty<GetUgsUserResponse>(), Array.Empty<UgsBadge>()));
		}

		[Fact]
		public void ParseBadgeListAcceptsCommasAndNewlines()
		{
			Assert.Equal(new[] { "EdTest", "Cook", "Test" }, UgsMetadataUtils.ParseBadgeList(" EdTest, Cook,\nTest,, edtest\n"));
			Assert.Empty(UgsMetadataUtils.ParseBadgeList(null));
			Assert.Empty(UgsMetadataUtils.ParseBadgeList("  "));
		}

		[Fact]
		public void RequiredBadgesMustAllBePresentAndPassing()
		{
			UgsBadge[] badges = { MakeBadge("EdTest", UgsBadgeState.Success), MakeBadge("Editor:Win64", UgsBadgeState.Warning), MakeBadge("Editor:Mac", UgsBadgeState.Starting) };

			Assert.True(UgsMetadataUtils.AreRequiredBadgesPassing(new[] { "edtest" }, badges, out bool allPresent, out bool anyPending));
			Assert.True(allPresent);
			Assert.False(anyPending);

			// "Editor" covers both labelled editor badges; one of them is still running
			Assert.False(UgsMetadataUtils.AreRequiredBadgesPassing(new[] { "EdTest", "Editor" }, badges, out allPresent, out anyPending));
			Assert.True(allPresent);
			Assert.True(anyPending);

			Assert.False(UgsMetadataUtils.AreRequiredBadgesPassing(new[] { "EdTest", "Cook" }, badges, out allPresent, out anyPending));
			Assert.False(allPresent);
			Assert.False(anyPending);
		}

		[Fact]
		public void OrderBadgesFollowsBadgeGroupsThenNameWithUngroupedLast()
		{
			UgsBadge[] badges =
			{
				MakeBadge("Test"), MakeBadge("Zeta"), MakeBadge("Cook"), MakeBadge("Alpha"), MakeBadge("EdTest"), MakeBadge("Editor:Mac"), MakeBadge("Editor:Win64"), MakeBadge("RoboMerge"),
			};

			IReadOnlyList<UgsBadge> ordered = UgsMetadataUtils.OrderBadges(badges, "Editor, EdTest\nCook,Test", new[] { "RoboMerge" }, null);

			// Within a group names sort case-insensitively, so "Editor" lands before "EdTest" ('i' < 't')
			Assert.Equal(new[] { "Editor:Mac", "Editor:Win64", "EdTest", "Cook", "Test", "Alpha", "Zeta" }, ordered.Select(x => x.FullName).ToArray());
		}

		[Fact]
		public void OrderBadgesKeepsServiceBadgesWhenExplicitlySelected()
		{
			UgsBadge[] badges = { MakeBadge("RoboMerge"), MakeBadge("EdTest") };

			IReadOnlyList<UgsBadge> ordered = UgsMetadataUtils.OrderBadges(badges, null, new[] { "RoboMerge" }, new[] { "robomerge" });

			Assert.Equal(new[] { "EdTest", "RoboMerge" }, ordered.Select(x => x.FullName).ToArray());
		}

		[Theory]
		[InlineData(LabelState.Complete, LabelOutcome.Success, UgsBadgeState.Success)]
		[InlineData(LabelState.Complete, LabelOutcome.Warnings, UgsBadgeState.Warning)]
		[InlineData(LabelState.Complete, LabelOutcome.Failure, UgsBadgeState.Failure)]
		[InlineData(LabelState.Complete, LabelOutcome.Unspecified, UgsBadgeState.Skipped)]
		[InlineData(LabelState.Running, LabelOutcome.Success, UgsBadgeState.Starting)]
		[InlineData(LabelState.Unspecified, LabelOutcome.Unspecified, UgsBadgeState.Skipped)]
		[InlineData(null, null, UgsBadgeState.Skipped)]
		public void FromLabelStateMatchesTheServerMapping(LabelState? state, LabelOutcome? outcome, UgsBadgeState expected)
		{
			Assert.Equal(expected, UgsMetadataUtils.FromLabelState(state, outcome));
		}

		[Fact]
		public void TryParseHordeJobUrlReadsJobIdAndLabel()
		{
			Assert.True(UgsMetadataUtils.TryParseHordeJobUrl(new Uri(JobUrl), out string jobId, out int labelIdx));
			Assert.Equal("6abf0703f51803bfa0a1f82c", jobId);
			Assert.Equal(17, labelIdx);
		}

		[Theory]
		[InlineData(null)]
		[InlineData("https://horde.example.com/job/6abf0703f51803bfa0a1f82c")]
		[InlineData("https://horde.example.com/job/not-a-job-id?label=3")]
		[InlineData("https://horde.example.com/stream/fortnite-main?label=3")]
		[InlineData("https://horde.example.com/job/6abf0703f51803bfa0a1f82c?label=-1")]
		public void TryParseHordeJobUrlRejectsOtherLinks(string? url)
		{
			Assert.False(UgsMetadataUtils.TryParseHordeJobUrl((url == null) ? null : new Uri(url), out _, out _));
		}

		[Fact]
		public void ResolveApiUrlFallsBackFromDeploymentApiUrlToHordeUrl()
		{
			Assert.Equal("https://api.example.com", UgsMetadataUtils.ResolveApiUrl(null, String.Empty, new DeploymentSettings { ApiUrl = "https://api.example.com/", HordeUrl = "https://horde.example.com" })?.OriginalString);
			Assert.Equal("https://horde.example.com/ugs", UgsMetadataUtils.ResolveApiUrl(null, String.Empty, new DeploymentSettings { HordeUrl = "https://horde.example.com/" })?.OriginalString);
			Assert.Null(UgsMetadataUtils.ResolveApiUrl(null, String.Empty, new DeploymentSettings()));
		}

		static GetLabelStateResponse Label(LabelState? state, LabelOutcome? outcome, params string[] stepIds)
		{
			GetLabelStateResponse label = new GetLabelStateResponse { UgsName = "Badge", State = state, Outcome = outcome };
			label.Steps.AddRange(stepIds.Select(JobStepId.Parse));
			return label;
		}

		static IReadOnlyDictionary<JobStepId, GetJobStepResponse> Steps(params (string Id, JobStepState State, JobStepOutcome Outcome)[] steps)
		{
			return steps.ToDictionary(x => JobStepId.Parse(x.Id), x => new GetJobStepResponse { Id = JobStepId.Parse(x.Id), State = x.State, Outcome = x.Outcome });
		}

		[Theory]
		[InlineData(JobStepState.Completed, JobStepOutcome.Success, JobStepState.Completed, JobStepOutcome.Success, UgsBadgeState.Success)]
		[InlineData(JobStepState.Completed, JobStepOutcome.Warnings, JobStepState.Completed, JobStepOutcome.Success, UgsBadgeState.Warning)]
		[InlineData(JobStepState.Completed, JobStepOutcome.Failure, JobStepState.Completed, JobStepOutcome.Warnings, UgsBadgeState.Failure)]
		[InlineData(JobStepState.Skipped, JobStepOutcome.Unspecified, JobStepState.Completed, JobStepOutcome.Success, UgsBadgeState.Skipped)]
		[InlineData(JobStepState.Skipped, JobStepOutcome.Unspecified, JobStepState.Completed, JobStepOutcome.Warnings, UgsBadgeState.Warning)]
		[InlineData(JobStepState.Aborted, JobStepOutcome.Unspecified, JobStepState.Completed, JobStepOutcome.Success, UgsBadgeState.Skipped)]
		[InlineData(JobStepState.Skipped, JobStepOutcome.Failure, JobStepState.Completed, JobStepOutcome.Success, UgsBadgeState.Failure)]
		[InlineData(JobStepState.Running, JobStepOutcome.Unspecified, JobStepState.Completed, JobStepOutcome.Failure, UgsBadgeState.Starting)]
		[InlineData(JobStepState.Ready, JobStepOutcome.Unspecified, JobStepState.Completed, JobStepOutcome.Success, UgsBadgeState.Starting)]
		public void GetBadgeStateFollowsTheServersStepRules(JobStepState firstState, JobStepOutcome firstOutcome, JobStepState secondState, JobStepOutcome secondOutcome, UgsBadgeState expected)
		{
			// The label's own outcome is what the job API would say - Failure for anything skipped - and must be ignored
			GetLabelStateResponse label = Label(LabelState.Complete, LabelOutcome.Failure, "0001", "0002");
			IReadOnlyDictionary<JobStepId, GetJobStepResponse> steps = Steps(("0001", firstState, firstOutcome), ("0002", secondState, secondOutcome));

			Assert.Equal(expected, UgsMetadataUtils.GetBadgeState(label, steps));
		}

		[Fact]
		public void GetBadgeStateTreatsAnUnbuiltLabelAsSkipped()
		{
			IReadOnlyDictionary<JobStepId, GetJobStepResponse> steps = Steps(("0001", JobStepState.Completed, JobStepOutcome.Success));
			Assert.Equal(UgsBadgeState.Skipped, UgsMetadataUtils.GetBadgeState(Label(LabelState.Unspecified, LabelOutcome.Success, "0001"), steps));
			Assert.Equal(UgsBadgeState.Skipped, UgsMetadataUtils.GetBadgeState(Label(null, null, "0001"), steps));
		}

		[Fact]
		public void GetBadgeStateFallsBackToTheLabelWhenStepsAreMissing()
		{
			IReadOnlyDictionary<JobStepId, GetJobStepResponse> steps = Steps(("0001", JobStepState.Completed, JobStepOutcome.Success));

			// Step 0099 is not in the response, so the label's own state and outcome are used
			Assert.Equal(UgsBadgeState.Failure, UgsMetadataUtils.GetBadgeState(Label(LabelState.Complete, LabelOutcome.Failure, "0001", "0099"), steps));
			Assert.Equal(UgsBadgeState.Starting, UgsMetadataUtils.GetBadgeState(Label(LabelState.Running, LabelOutcome.Success, "0099"), steps));
			Assert.Equal(UgsBadgeState.Warning, UgsMetadataUtils.GetBadgeState(Label(LabelState.Complete, LabelOutcome.Warnings), Steps()));
		}

		[Fact]
		public void SplitStreamAndProjectMatchesEventMonitor()
		{
			Assert.Equal(("//fortnite/main", "fortnitegame"), UgsMetadataClient.SplitStreamAndProject("//Fortnite/Main/FortniteGame"));
			Assert.Equal(("//ue5/main", "samples/games/lyra"), UgsMetadataClient.SplitStreamAndProject("//UE5/Main/Samples/Games/Lyra"));
			Assert.Equal(("//ue5/main", ""), UgsMetadataClient.SplitStreamAndProject("//UE5/Main/"));
			Assert.Equal(("//ue5/main", ""), UgsMetadataClient.SplitStreamAndProject("//UE5/Main"));
			Assert.Equal(("fortnite/main", ""), UgsMetadataClient.SplitStreamAndProject("Fortnite/Main"));
		}

		[Theory]
		[InlineData("//Fortnite/Main/Default.uprojectdirs", null, "//Fortnite/Main")]
		[InlineData("//Fortnite/Main/Default.uprojectdirs", "", "//Fortnite/Main")]
		[InlineData("//Fortnite/Main/Default.uprojectdirs", "unreal-engine", "//Fortnite/Main")]
		[InlineData("//UEFNProjects/Main/_/_/FortniteGame/FortniteGame.uproject", "//Fortnite/Dev-Coronado-Stable/FortniteGame/FortniteGame.uproject", "//Fortnite/Dev-Coronado-Stable/FortniteGame")]
		[InlineData("//Fortnite/Main/FortniteGame/FortniteGame.uproject", null, "//Fortnite/Main/FortniteGame")]
		public void ResolveMetadataProjectDirectoryIgnoresNonDepotCloudOverrides(string selectedProjectIdentifier, string? cloudOverride, string expected)
		{
			Assert.Equal(expected, UgsMetadataUtils.ResolveMetadataProjectDirectory(selectedProjectIdentifier, cloudOverride));
		}

		[Fact]
		public void GetBadgeProjectActivitiesOrdersByBadgedChangeCountThenNewestChange()
		{
			(int Change, string? Project, int BadgeCount)[] items =
			{
				(100, "", 5), // stream-wide ignored
				(101, "qagame", 0), // votes/syncs only ignored
				(102, "Samples/Games/Lyra", 2),
				(102, "samples/games/lyra", 3), // duplicate change for same project counts once
				(105, "FortniteGame", 4),
				(110, "fortnitegame", 1),
				(112, "EngineTest", 2),
				(108, "QAGame", 2),
			};

			IReadOnlyList<UgsBadgeProjectActivity> activities = UgsMetadataUtils.GetBadgeProjectActivities(items);

			Assert.Equal(
				new[]
				{
					new UgsBadgeProjectActivity("fortnitegame", 2, 110),
					new UgsBadgeProjectActivity("enginetest", 1, 112),
					new UgsBadgeProjectActivity("qagame", 1, 108),
					new UgsBadgeProjectActivity("samples/games/lyra", 1, 102),
				},
				activities);
		}

		[Fact]
		public void SelectBadgeProjectHonorsAutoStreamOnlyAndExplicitChoices()
		{
			UgsBadgeProjectActivity[] activities =
			{
				new UgsBadgeProjectActivity("fortnitegame", 12, 500),
				new UgsBadgeProjectActivity("qagame", 2, 490),
			};

			Assert.Equal("fortnitegame", UgsMetadataUtils.SelectBadgeProject(null, activities));
			Assert.Equal(String.Empty, UgsMetadataUtils.SelectBadgeProject(null, Array.Empty<UgsBadgeProjectActivity>()));
			Assert.Equal(String.Empty, UgsMetadataUtils.SelectBadgeProject(String.Empty, activities));
			Assert.Equal("samples/games/lyra", UgsMetadataUtils.SelectBadgeProject(" /Samples\\Games\\Lyra/ ", activities));
		}

		[Fact]
		public void CloneConfigFileCopiesSectionsIndependentlyAndResolvesWildcards()
		{
			ConfigFile baseConfig = new ConfigFile();
			baseConfig.Parse(new[]
			{
				"[Default]",
				"ColumnWidth_CIS=8",
				"+Columns=(Name=\"Editor\",Index=6)",
				"[//Fortnite/Main/Default.uprojectdirs]",
				"+ServiceBadges=RoboMerge",
				"[//Fortnite/Main/*/*.uproject]",
				"StatusPanelColor=#112233",
			}, "//Fortnite/Main/Default.uprojectdirs");

			string badgeIdentifier = ConfigUtils.ResolveBadgeProjectIdentifier("//Fortnite/Main", "fortnitegame", "FortniteGame/FortniteGame.uproject");
			Assert.Equal("//Fortnite/Main/FortniteGame/FortniteGame.uproject", badgeIdentifier);

			ConfigFile overlaid = ConfigUtils.CloneConfigFile(baseConfig, badgeIdentifier);
			overlaid.Parse(new[]
			{
				"[Default]",
				"ColumnWidth_CIS=780",
				"Columns=(Name=\"RoboMerge\",Index=6)",
				"+Columns=(Name=\"CIS\",Index=7)",
				"[//Fortnite/Main/FortniteGame/*.uproject]",
				"BadgeGroups=Editor, Mac",
			}, badgeIdentifier);

			Assert.True(ConfigUtils.TryGetProjectSetting(baseConfig, "//Fortnite/Main/Default.uprojectdirs", "ColumnWidth_CIS", out string? baseWidth));
			Assert.Equal("8", baseWidth);

			Assert.True(ConfigUtils.TryGetProjectSetting(overlaid, "//Fortnite/Main/Default.uprojectdirs", "ColumnWidth_CIS", out string? overlaidWidth));
			Assert.Equal("780", overlaidWidth);

			// Wildcards in both baseConfig and overlaid config match the .uproject identifier
			Assert.True(ConfigUtils.TryGetProjectSettingWithoutDefault(overlaid, badgeIdentifier, "//Fortnite/Main", "BadgeGroups", out string? groups));
			Assert.Equal("Editor, Mac", groups);
			Assert.True(ConfigUtils.TryGetProjectSettingWithoutDefault(overlaid, badgeIdentifier, "//Fortnite/Main", "StatusPanelColor", out string? color));
			Assert.Equal("#112233", color);

			// Settings defined on the .uprojectdirs section remain available via fallback when the badge project does not override them
			Assert.False(ConfigUtils.TryGetProjectSettingWithoutDefault(overlaid, badgeIdentifier, "//Fortnite/Main", "ServiceBadges", out _));
			Assert.True(ConfigUtils.TryGetProjectSetting(overlaid, "//Fortnite/Main/Default.uprojectdirs", "ServiceBadges", out string? serviceBadges));
			Assert.Equal("RoboMerge", serviceBadges);
		}

		[Fact]
		public void GetBranchIdentifierRootAndResolveBadgeProjectIdentifierHandleCustomAndNestedPaths()
		{
			EpicGames.Core.DirectoryReference rootDir = new EpicGames.Core.DirectoryReference(System.IO.Path.GetTempPath());
			string localFile = System.IO.Path.Combine(rootDir.FullName, "Sub", "Default.uprojectdirs");
			ProjectInfo nested = new ProjectInfo(rootDir, "ws", "", "/Sub/Default.uprojectdirs", localFile, "//Depot/Main", "//Depot/Main/Sub/Default.uprojectdirs", false);
			Assert.Equal("//Depot/Main", ConfigUtils.GetBranchIdentifierRoot(nested));
			Assert.Equal("//Depot/Main/Sandbox/Worldbuilding/PCG/PCGSample.uproject", ConfigUtils.ResolveBadgeProjectIdentifier(ConfigUtils.GetBranchIdentifierRoot(nested), "sandbox/worldbuilding/pcg", "Sandbox/Worldbuilding/PCG/PCGSample.uproject"));
		}

		[Fact]
		public void CreateBadgeProjectFilterAppliesDeploymentAndIniGlobsWithStreamReInclude()
		{
			DeploymentSettings deployment = new DeploymentSettings
			{
				BadgeExcludeProjects = new List<string>
				{
					"/Engine/...",
					"/Templates/...",
					".../Plugins/...",
				},
			};

			ConfigFile config = new ConfigFile();
			config.Parse(new[]
			{
				"[Badges]",
				"+ExcludeProjects=/Samples/...",
				"+ExcludeProjects=/Sandbox/...",
				"[//UE5/Main]",
				"+BadgeExcludeProjects=/ExtraSamples/...",
				"[//UE5/Main/Default.uprojectdirs]",
				"+BadgeExcludeProjects=/SameSectionExcluded/...",
				"+BadgeExcludeProjects=+/SameSectionExcluded/AllowedGame/...",
				"+BadgeExcludeProjects=+/ExtraSamples/StreamAllowed/...",
				"+BadgeExcludeProjects=+/Samples/Games/Lyra/...",
				"+BadgeExcludeProjects=/Collaboration/Worldbuilding/PCG/PCGSample.uproject",
			});

			FileFilter fnFilter = UgsMetadataUtils.CreateBadgeProjectFilter(config, "//Fortnite/Main/Default.uprojectdirs", deployment);
			Assert.True(UgsMetadataUtils.IsBadgeProjectIncluded(fnFilter, "fortnitegame"));
			Assert.True(UgsMetadataUtils.IsBadgeProjectIncluded(fnFilter, "qagame"));
			Assert.False(UgsMetadataUtils.IsBadgeProjectIncluded(fnFilter, "engine/programs/submittool"));
			Assert.False(UgsMetadataUtils.IsBadgeProjectIncluded(fnFilter, "templates/tp_blank"));
			Assert.False(UgsMetadataUtils.IsBadgeProjectIncluded(fnFilter, "samples/games/lyra"));
			Assert.False(UgsMetadataUtils.IsBadgeProjectIncluded(fnFilter, "sandbox/anim/animsandbox"));
			Assert.False(UgsMetadataUtils.IsBadgeProjectIncluded(fnFilter, "fortnitegame/plugins/online/verserpc/tests/verserpctests"));

			// Stream-specific +BadgeExcludeProjects=+/Samples/Games/Lyra/... re-includes Lyra on //UE5/Main while keeping other samples excluded,
			// and repeated rules inside the same section preserve forward order.
			FileFilter ueFilter = UgsMetadataUtils.CreateBadgeProjectFilter(config, "//UE5/Main/Default.uprojectdirs", deployment);
			Assert.True(UgsMetadataUtils.IsBadgeProjectIncluded(ueFilter, "samples/games/lyra"));
			Assert.True(UgsMetadataUtils.IsBadgeProjectIncluded(ueFilter, "samesectionexcluded/allowedgame"));
			Assert.False(UgsMetadataUtils.IsBadgeProjectIncluded(ueFilter, "samesectionexcluded/othergame"));
			Assert.True(UgsMetadataUtils.IsBadgeProjectIncluded(ueFilter, "extrasamples/streamallowed"));
			Assert.False(UgsMetadataUtils.IsBadgeProjectIncluded(ueFilter, "extrasamples/othergame"));
			Assert.False(UgsMetadataUtils.IsBadgeProjectIncluded(ueFilter, "collaboration/worldbuilding/pcg", "Collaboration/Worldbuilding/PCG/PCGSample.uproject"));
			Assert.True(UgsMetadataUtils.IsBadgeProjectIncluded(ueFilter, "collaboration/worldbuilding/pcg", "Collaboration/Worldbuilding/PCG/Other.uproject"));
			Assert.False(UgsMetadataUtils.IsBadgeProjectIncluded(ueFilter, "samples/showcases/citysample"));
			Assert.False(UgsMetadataUtils.IsBadgeProjectIncluded(ueFilter, "sandbox/anim/animsandbox"));
		}
	}
}
