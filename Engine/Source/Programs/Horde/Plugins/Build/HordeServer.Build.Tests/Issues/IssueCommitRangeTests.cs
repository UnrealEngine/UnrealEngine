// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Commits;
using EpicGames.Horde.Jobs;
using HordeServer.Issues;
using Microsoft.Extensions.Logging;

namespace HordeServer.Tests.Issues
{
	/// <summary>
	/// Issue queries bounded below by change 0, on a stream whose version control resolves change 0 to its
	/// latest change. The bound means "from the first commit", so each query has to reach a span which closed
	/// behind the latest change.
	/// </summary>
	[TestClass]
	public class IssueCommitRangeTests : AbstractIssueServiceTests
	{
		CommitId Zero { get; } = CommitId.FromPerforceChange(0);

		/// <summary>
		/// Creates an issue whose only span closed before the latest change
		/// </summary>
		async Task<int> AddIssueWithClosedSpanAsync()
		{
			_perforce.StreamsResolvingZeroToLatest.Add(MainStreamId);

			// A warning at 105 opens an issue, and a success at 115 closes its span there
			{
				IJob job = CreateJob(MainStreamId, 105, "Test Build", Graph);
				await AddEventAsync(job, 0, 0, LogLevel.Warning);
				await UpdateCompleteStepAsync(job, 0, 0, JobStepOutcome.Warnings);
			}
			{
				IJob job = CreateJob(MainStreamId, 115, "Test Build", Graph);
				await UpdateCompleteStepAsync(job, 0, 0, JobStepOutcome.Success);
			}

			// The stand-in is in effect: resolved as a commit, change 0 is the latest change, past where the span closed
			CommitIdWithOrder resolvedZero = await CommitService.GetOrderedAsync(MainStreamId, Zero);
			Assert.IsTrue(resolvedZero.Order > 115);

			IReadOnlyList<IIssue> issues = await IssueCollection.FindIssuesAsync(resolved: true);
			Assert.AreEqual(1, issues.Count);
			return issues[0].Id;
		}

		[TestMethod]
		public async Task FindIssuesFromChangeZeroAsync()
		{
			int issueId = await AddIssueWithClosedSpanAsync();

			IReadOnlyList<IIssue> issues = await IssueCollection.FindIssuesAsync(streamId: MainStreamId, minCommitId: Zero, resolved: true);
			Assert.AreEqual(1, issues.Count);
			Assert.AreEqual(issueId, issues[0].Id);
		}

		[TestMethod]
		public async Task FindSpansFromChangeZeroAsync()
		{
			int issueId = await AddIssueWithClosedSpanAsync();

			IReadOnlyList<IIssueSpan> spans = await IssueCollection.FindSpansAsync(streamId: MainStreamId, minCommitId: Zero);
			Assert.AreEqual(1, spans.Count);
			Assert.AreEqual(issueId, spans[0].IssueId);
		}

		[TestMethod]
		public async Task FindSpanIssueIdsFromChangeZeroAsync()
		{
			int issueId = await AddIssueWithClosedSpanAsync();

			IReadOnlyList<int> issueIds = await IssueCollection.FindSpanIssueIdsAsync(MainStreamId, minCommitId: Zero);
			Assert.AreEqual(1, issueIds.Count);
			Assert.AreEqual(issueId, issueIds[0]);
		}
	}
}
