// Copyright Epic Games, Inc. All Rights Reserved.

using Jupiter.DataStore;

namespace Jupiter.Implementation;

public static class DataStoreChannelNames
{
	public const string DataStoreNewSegmentAvailableChannel = "jupiter.datastore.new_segment";
	public const string DataStoreNewSegmentIdChannel = "jupiter.datastore.new_segment_id";
}

[CloudEventMessageChannel(DataStoreChannelNames.DataStoreNewSegmentAvailableChannel)]
public record DataStoreNewSegmentMessage(KeyspaceId KeyspaceId, TableType Type, string Prefix, DataStoreSegmentId SegmentId);

[CloudEventMessageChannel(DataStoreChannelNames.DataStoreNewSegmentIdChannel)]
public record DataStoreNewSegmentIdMessage(KeyspaceId KeyspaceId, TableType Type, string Prefix, DataStoreSegmentId NewSegmentId);