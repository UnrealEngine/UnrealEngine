// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Serialization;

namespace EpicGames.IoStore
{
	public sealed class BulkDataPayloadMetaData
	{
		public BulkDataPayloadMetaData()
		{
			ChunkId = new IoChunkId();
		}

		public BulkDataPayloadMetaData(CbObject metaDataObject)
		{
			ChunkId = new IoChunkId(metaDataObject["chunkid"]);
			Offset = metaDataObject["offset"].AsInt64();
			DuplicateOffset = metaDataObject["duplicateoffset"].AsInt64();
			Size = metaDataObject["size"].AsInt64();
			Flags = (BulkDataFlags)metaDataObject["flags"].AsUInt32();
			OwningClass = metaDataObject["owner"].AsString();
		}

		// Basic payload meta data
		public IoChunkId ChunkId { get; }

		public long Offset { get; } = 0;

		public long DuplicateOffset { get; } = 0;

		public long Size { get; } = 0;

		public BulkDataFlags Flags { get; } = BulkDataFlags.None;

		// Additional meta data
		public string OwningClass { get; }  = "";
	}
}
