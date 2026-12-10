// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using EpicGames.Serialization;

namespace EpicGames.IoStore
{
	file static class CbHelpers
	{
		/// <summary>
		/// Deserialize a Dictionary of string pairs that were stored as a flat array. Each pair is stored one after
		/// each other, first the key and then the value.The array should always container an even number of entries as
		/// we cannot  have solo values.
		/// </summary>
		/// <param name="array">The CbArray to deserialize from</param>
		/// <returns>The dictionary of string pairs if successfully serialized. An empty dictionary if there were errors.</returns>
		public static Dictionary<string, string> DictionaryFromCbArray(CbArray array)
		{
			// Array must contain key/pairs with no odd elements.
			if (array.Count == 0 || array.Count % 2 != 0)
			{
				return [];
			}

			Dictionary<string, string> dictionary = [];
			string? tagKey = null;

			foreach (CbField tag in array)
			{
				if (tagKey == null)
				{
					tagKey = tag.AsString();
				}
				else
				{
					if(!dictionary.TryAdd(tagKey, tag.AsString()))
					{
						return [];
					}

					tagKey = null;
				}
			}

			return dictionary;
		}
	}

	/// <summary>
	/// Describes a single bulk data payload: where it lives within the I/O Store, how large it is, how it was
	/// cooked, and any associated metadata tags. Typically deserialized from the compact binary metadata that
	/// accompanies a cooked package.
	/// </summary>
	public sealed class BulkDataPayloadMetaData
	{
		/// <summary>
		/// Initializes an empty instance with an invalid <see cref="ChunkId"/> and no tags.
		/// </summary>
		public BulkDataPayloadMetaData()
		{
			ChunkId = new IoChunkId();
			Tags = [];
		}

		/// <summary>
		/// Initializes an instance by deserializing the fields from a compact binary metadata object.
		/// </summary>
		/// <param name="metaDataObject">The compact binary object describing the payload.</param>
		public BulkDataPayloadMetaData(CbObject metaDataObject)
		{
			ChunkId = new IoChunkId(metaDataObject["chunkid"]);
			Offset = metaDataObject["offset"].AsInt64();
			DuplicateOffset = metaDataObject["duplicateoffset"].AsInt64();
			Size = metaDataObject["size"].AsInt64();
			Flags = (BulkDataFlags)metaDataObject["flags"].AsUInt32();
			OwningClass = metaDataObject["owner"].AsString();

			// Source data is TArray<TPair<FString, FString>> but gets serialized as a flat array
			CbArray tagsArray = metaDataObject["tags"].AsArray();
			Tags = CbHelpers.DictionaryFromCbArray(tagsArray);
		}

		// Basic payload meta data

		/// <summary>
		/// Gets the I/O chunk ID that identifies this payload within the I/O store.
		/// </summary>
		public IoChunkId ChunkId { get; }

		/// <summary>
		/// Gets the byte offset of the payload within its I/O chunk.
		/// </summary>
		public long Offset { get; } = 0;

		/// <summary>
		/// Gets the byte offset of the duplicate (non-optional) copy of the payload, when one exists.
		/// </summary>
		public long DuplicateOffset { get; } = 0;

		/// <summary>
		/// Gets the size of the payload in bytes.
		/// </summary>
		public long Size { get; } = 0;

		/// <summary>
		/// Gets the flags describing how the payload was cooked and how it should be loaded.
		/// </summary>
		public BulkDataFlags Flags { get; } = BulkDataFlags.None;

		// Payload storage queries derived from the flags

		/// <summary>
		/// Gets whether the payload is stored inline in the package export data (.uexp) or not.
		/// </summary>
		public bool IsInline => (Flags & BulkDataFlags.PayloadAtEndOfFile) == 0;

		/// <summary>
		/// Gets whether the payload is optional at runtime and so stored in an .uptnl file.
		/// </summary>
		public bool IsOptional => (Flags & BulkDataFlags.OptionalPayload) != 0;

		/// <summary>
		/// Gets whether the payload supports memory mapping at runtime and so stored in a .m.ubulk file.
		/// </summary>
		public bool IsMemoryMapped => (Flags & BulkDataFlags.MemoryMappedPayload) != 0;

		/// <summary>
		/// Gets whether the payload is stored a second time in the .uptnl file alongside its own copy, which the
		/// runtime reads instead whenever that optional file turns out to be installed.
		/// </summary>
		public bool IsDuplicateNonOptional => (Flags & BulkDataFlags.DuplicateNonOptionalPayload) != 0;

		// Additional meta data

		/// <summary>
		/// Gets the name of the class that owns this payload.
		/// </summary>
		public string OwningClass { get; }  = "";

		/// <summary>
		/// Gets the additional key/value metadata tags associated with this payload.
		/// </summary>
		public Dictionary<string, string> Tags { get; }
	}
}
