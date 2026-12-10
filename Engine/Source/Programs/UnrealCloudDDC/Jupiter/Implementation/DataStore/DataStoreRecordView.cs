// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

namespace Jupiter.DataStore;

/// <summary>
/// A missing record (the default value), a complete serialized record, or a metadata projection.
/// Buffers are managed memory valid for the result's lifetime; no engine lease is retained.
/// Producers and consumers must treat the buffers as immutable because local reads may share them.
/// </summary>
public readonly struct DataStoreRecordView
{
	public bool Found { get; }
	public bool IsFinalized { get; }
	public byte[]? Payload { get; }
	public ReadOnlyMemory<byte> Header { get; }
	public int SerializedLength { get; }

	private DataStoreRecordView(byte[]? payload, ReadOnlyMemory<byte> header, int serializedLength, bool isFinalized)
	{
		Found = true;
		Payload = payload;
		Header = header;
		SerializedLength = serializedLength;
		IsFinalized = isFinalized;
	}

	/// <summary>Wraps a complete native record without copying its immutable payload.</summary>
	public static DataStoreRecordView FromPayload(byte[] payload, bool isFinalized)
	{
		ArgumentNullException.ThrowIfNull(payload);
		return new DataStoreRecordView(payload, default, payload.Length, isFinalized);
	}

	/// <summary>Wraps the native header projection and the length of the complete serialized record.</summary>
	public static DataStoreRecordView FromMetadata(ReadOnlyMemory<byte> header, int serializedLength, bool isFinalized)
	{
		ArgumentOutOfRangeException.ThrowIfLessThan(serializedLength, header.Length);
		return new DataStoreRecordView(null, header, serializedLength, isFinalized);
	}

	/// <summary>Decodes a complete record and applies physical storage finalization, including legacy records.</summary>
	public void AsObject<T>(out T record) where T : struct, IDataStoreTableObject<T>
	{
		if (Payload == null)
		{
			throw new InvalidOperationException("A missing record or metadata projection cannot be decoded as a complete record.");
		}
		T.Deserialize(Payload, out record);
		record = T.WithStorageState(record, IsFinalized);
	}
}
