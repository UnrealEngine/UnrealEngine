// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Commits;
using EpicGames.Horde.Streams;
using HordeServer.Streams;

namespace HordeServer.Commits
{
	/// <summary>
	/// Provides information about commits to a stream
	/// </summary>
	public interface ICommitService
	{
		/// <summary>
		/// Gets a commit collection for the given stream
		/// </summary>
		/// <param name="streamConfig">Stream to get commits for</param>
		/// <returns>Collection object</returns>
		ICommitCollection GetCollection(StreamConfig streamConfig);

		/// <summary>
		/// Gets a numbered commit id
		/// </summary>
		/// <param name="streamId">Stream containing the commit</param>
		/// <param name="commitId">The commit to query</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>Numbered commit id</returns>
		ValueTask<CommitIdWithOrder> GetOrderedAsync(StreamId streamId, CommitId commitId, CancellationToken cancellationToken = default);
	}

	/// <summary>
	/// Extension methods for <see cref="ICommitService"/>
	/// </summary>
	public static class CommitServiceExtensions
	{
		/// <summary>
		/// Gets a numbered commit id, or null if the commit has no order in the given stream
		/// </summary>
		/// <remarks>
		/// For comparing a commit that may come from another stream against this stream's commits. A
		/// Perforce changelist is ordered in every stream. A Lore revision is ordered only on its own
		/// branch, because Lore numbers revisions per branch, so the collection refuses one from
		/// another branch with <see cref="CommitNotInStreamException"/> rather than return a number that
		/// orders against unrelated commits. Any other failure, including a timeout, still throws.
		/// </remarks>
		/// <param name="commitService">The commit service</param>
		/// <param name="streamId">Stream to order the commit in</param>
		/// <param name="commitId">The commit to query</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>Numbered commit id, or null</returns>
		public static async ValueTask<CommitIdWithOrder?> TryGetOrderedAsync(this ICommitService commitService, StreamId streamId, CommitId commitId, CancellationToken cancellationToken = default)
		{
			try
			{
				return await commitService.GetOrderedAsync(streamId, commitId, cancellationToken);
			}
			catch (CommitNotInStreamException)
			{
				return null;
			}
		}

		/// <summary>
		/// Gets the order to compare against as the inclusive lower bound of a commit range
		/// </summary>
		/// <remarks>
		/// Change 0 names no commit. As a lower bound it means "from the first commit", and it is where a
		/// schedule that has never triggered searches from. It is answered here as order 0 rather than
		/// resolved through <see cref="ICommitService.GetOrderedAsync"/>, because version control
		/// services do not agree on what it resolves to: Perforce returns order 0, and Lore reads
		/// revision 0 as the branch tip, which as a lower bound leaves a range holding only the newest
		/// commit. Use this for every lower bound; any other commit id resolves as usual.
		///
		/// Nothing is looked up for change 0, so that bound reports neither a stream missing from the
		/// config nor a version control failure. Only the lower bound is read this way: an upper bound
		/// of change 0 still goes to the version control service, so where that service reads it as
		/// the newest commit, a range from 0 to 0 spans every commit rather than one.
		/// </remarks>
		/// <param name="commitService">The commit service</param>
		/// <param name="streamId">Stream to order the commit in</param>
		/// <param name="minCommitId">Lower bound of the range</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>Order to compare against as an inclusive lower bound</returns>
		public static async ValueTask<int> GetMinOrderAsync(this ICommitService commitService, StreamId streamId, CommitId minCommitId, CancellationToken cancellationToken = default)
		{
			if (minCommitId.TryGetOrder() == 0)
			{
				return 0;
			}

			CommitIdWithOrder minCommitIdWithOrder = await commitService.GetOrderedAsync(streamId, minCommitId, cancellationToken);
			return minCommitIdWithOrder.Order;
		}
	}

	/// <summary>
	/// Exception thrown when a stream can't be found
	/// </summary>
	public sealed class StreamNotFoundException : Exception
	{
		/// <summary>
		/// The stream identifier
		/// </summary>
		public StreamId StreamId { get; }

		/// <summary>
		/// Constructor
		/// </summary>
		public StreamNotFoundException(StreamId streamId) : base($"Stream {streamId} not found")
			=> StreamId = streamId;
	}
}
