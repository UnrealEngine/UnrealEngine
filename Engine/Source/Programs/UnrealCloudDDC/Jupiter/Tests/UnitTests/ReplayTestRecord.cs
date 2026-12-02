// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using Jupiter.DataStore;

namespace Jupiter.Tests.Unit;

/// <summary>Opaque payloads with physical replay semantics for storage-engine tests.</summary>
internal readonly record struct ReplayTestRecord(byte[] Payload) : IDataStoreTableObject<ReplayTestRecord>
{
	public static byte[] Serialize(ReplayTestRecord record) => record.Payload;
	public static void Deserialize(byte[] payload, out ReplayTestRecord record) => record = new(payload);
	public static bool HasSortKey() => false;
	public static byte[] GetSortKey(ReplayTestRecord record) => Array.Empty<byte>();
}
