// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Commits;
using EpicGames.Horde.Streams;
using HordeServer.Commits;
using HordeServer.Streams;

namespace HordeServer.Tests.Commits
{
	[TestClass]
	public class CommitServiceExtensionsTests
	{
		const string Signature = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
		const int TipOrder = 141;

		/// <summary>
		/// Resolves every commit id to the same commit, the way Lore resolves revision 0 to the branch tip,
		/// and records what it was asked
		/// </summary>
		sealed class TipResolvingCommitService : ICommitService
		{
			public List<(StreamId StreamId, CommitId CommitId, CancellationToken CancellationToken)> Lookups { get; } = [];

			public Exception? Failure { get; set; }

			public ICommitCollection GetCollection(StreamConfig streamConfig)
				=> throw new NotImplementedException();

			public ValueTask<CommitIdWithOrder> GetOrderedAsync(StreamId streamId, CommitId commitId, CancellationToken cancellationToken = default)
			{
				Lookups.Add((streamId, commitId, cancellationToken));
				if (Failure != null)
				{
					throw Failure;
				}
				return ValueTask.FromResult(new CommitIdWithOrder(Signature, TipOrder));
			}
		}

		StreamId StreamId { get; } = new StreamId("ue5-main");

		[TestMethod]
		public async Task GetMinOrderAsync_ChangeZero_IsOrderZeroWithoutALookupAsync()
		{
			TipResolvingCommitService commitService = new TipResolvingCommitService();

			Assert.AreEqual(0, await commitService.GetMinOrderAsync(StreamId, CommitIdWithOrder.FromPerforceChange(0)));
			Assert.AreEqual(0, await commitService.GetMinOrderAsync(StreamId, new CommitId("0")));
			Assert.AreEqual(0, commitService.Lookups.Count);
		}

		[TestMethod]
		public async Task GetMinOrderAsync_OtherIds_AreResolvedAsGivenAsync()
		{
			CommitId[] commitIds =
			[
				new CommitId("140"),
				new CommitId("-1"),
				new CommitId(Signature),
				// A signature read back without its order: the order is 0 but the id is not change 0
				new CommitIdWithOrder(Signature, 0),
				// A resolved id has to arrive with its order, which lets a version control service answer without a lookup
				new CommitIdWithOrder(Signature, 140),
			];

			using CancellationTokenSource cancellationSource = new CancellationTokenSource();
			foreach (CommitId commitId in commitIds)
			{
				TipResolvingCommitService commitService = new TipResolvingCommitService();

				Assert.AreEqual(TipOrder, await commitService.GetMinOrderAsync(StreamId, commitId, cancellationSource.Token), $"Commit '{commitId}'");

				Assert.AreEqual(1, commitService.Lookups.Count, $"Commit '{commitId}'");
				Assert.AreEqual(StreamId, commitService.Lookups[0].StreamId);
				Assert.AreSame(commitId, commitService.Lookups[0].CommitId);
				Assert.AreEqual(cancellationSource.Token, commitService.Lookups[0].CancellationToken);
			}
		}

		[TestMethod]
		public async Task GetMinOrderAsync_LookupFailure_IsNotSwallowedAsync()
		{
			TipResolvingCommitService commitService = new TipResolvingCommitService { Failure = new CommitNotInStreamException("Not on the stream's branch") };

			await Assert.ThrowsExactlyAsync<CommitNotInStreamException>(async () => await commitService.GetMinOrderAsync(StreamId, new CommitId(Signature)));
		}
	}
}
