// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace EpicGames.Horde.Streams
{
	/// <summary>
	/// When a stream document was last recorded as present in the successfully loaded config.
	/// </summary>
	/// <param name="Id">The stream identifier</param>
	/// <param name="LastSeenInConfigUtc">Last time the stream was recorded as configured, refreshed at most hourly. Null if never recorded. For a stream that was already removed when recording started, it is the time it was first noticed missing and never changes. A consumer decides a stream has been removed for longer than a period when the stream is absent from its own current config and this value is older than the period.</param>
	public record StreamConfigPresence(StreamId Id, DateTime? LastSeenInConfigUtc);

	/// <summary>
	/// Collection of stream documents
	/// </summary>
	public interface IStreamCollection
	{
		/// <summary>
		/// Gets a stream by ID
		/// </summary>
		/// <param name="id">The stream identifier</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>The stream document</returns>
		Task<IStream?> GetAsync(StreamId id, CancellationToken cancellationToken = default);

		/// <summary>
		/// Gets a stream by ID
		/// </summary>
		/// <param name="ids">The stream identifiers</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>The stream document</returns>
		Task<IReadOnlyList<IStream>> FindAsync(IReadOnlyList<StreamId>? ids = null, CancellationToken cancellationToken = default);

		/// <summary>
		/// Records which streams are in the current config, which is always the last one that loaded successfully. Configured
		/// streams get their last seen time set or refreshed when it is missing or older than a refresh age. Streams that are
		/// not configured get it set once if they have none, as a first sighting, and it is never moved after that. A stream is
		/// removed for longer than a period when it is absent from the consumer's own current config and the value is older than
		/// that period. The update does not bump the document's update index, so it cannot make a concurrent update fail. A
		/// concurrent replace of an older copy can revert the value of a configured stream, which the next refresh repairs.
		/// </summary>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		Task RecordConfigPresenceAsync(CancellationToken cancellationToken = default);

		/// <summary>
		/// Gets the recorded last seen time of every stream document, including streams that are no longer configured.
		/// </summary>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		Task<IReadOnlyList<StreamConfigPresence>> FindConfigPresenceAsync(CancellationToken cancellationToken = default);
	}
}
