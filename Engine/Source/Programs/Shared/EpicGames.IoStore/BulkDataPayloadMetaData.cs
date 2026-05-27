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
		private IoChunkId ChunkId;

		private long Offset = 0;

		private long DuplicateOffset = 0;

		private long Size = 0;

		private BulkDataFlags Flags = BulkDataFlags.None;

		// Additional meta data
		private string OwningClass;
	}
}
