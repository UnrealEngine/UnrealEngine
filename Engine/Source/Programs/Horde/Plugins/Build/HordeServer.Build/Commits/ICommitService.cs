// Copyright Epic Games, Inc. All Rights Reserved.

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
