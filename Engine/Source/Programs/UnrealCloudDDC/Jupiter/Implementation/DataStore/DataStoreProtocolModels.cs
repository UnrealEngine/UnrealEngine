// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.ComponentModel.DataAnnotations;
using System.Text.Json.Serialization;
using EpicGames.Serialization;

namespace Jupiter.DataStore;

// Shared API models use the existing JSON and Compact Binary serializers.
// Native payload/header buffers must be treated as immutable.
public sealed class DataStorePutRequest
{
	[CbField("payload"), JsonPropertyName("payload"), JsonRequired]
	public ReadOnlyMemory<byte> Payload { get; init; }

	[CbField("isFinalized"), CbConverter(typeof(BooleanConverter)), JsonPropertyName("isFinalized"), JsonRequired, Required]
	public bool? IsFinalized { get; init; }

	// Invalid CB booleans remain unset so model validation rejects them just like missing fields.
	private sealed class BooleanConverter : CbConverter<bool?>
	{
		public override bool? Read(CbField field) => field.IsBool() ? field.AsBool() : null;
		public override void Write(CbWriter writer, bool? value) => WriteNamed(writer, default, value);
		public override void WriteNamed(CbWriter writer, CbFieldName name, bool? value)
		{
			if (value.HasValue)
			{
				writer.WriteBool(name, value.Value);
			}
			else
			{
				writer.WriteNull(name);
			}
		}
	}
}

public sealed class DataStoreMergeEntry
{
	[CbField("key"), JsonPropertyName("key"), JsonRequired]
	public string Key { get; init; } = "";

	[CbField("payload"), JsonPropertyName("payload"), JsonRequired]
	public ReadOnlyMemory<byte> Payload { get; init; }
}

public sealed class DataStoreMergeRequest
{
	[CbField("records"), JsonPropertyName("records"), JsonRequired]
	public DataStoreMergeEntry[] Records { get; init; } = [];
}

public sealed class DataStoreMergeResponse
{
	[CbField("changed"), JsonPropertyName("changed"), JsonRequired]
	public bool[] Changed { get; init; } = [];

	/// <summary>Per-record insertion flags; absent on older APIs which only report whether a write occurred.</summary>
	[CbField("inserted"), JsonPropertyName("inserted")]
	public bool[]? Inserted { get; init; }
}

/// <summary>A complete native record or a header projection, with its storage finalization and full length.</summary>
public sealed class DataStoreRecordResponse
{
	[CbField("isFinalized"), JsonPropertyName("isFinalized"), JsonRequired]
	public bool IsFinalized { get; init; }

	[CbField("serializedLength"), JsonPropertyName("serializedLength"), JsonRequired]
	public int SerializedLength { get; init; }

	[CbField("payload"), JsonPropertyName("payload")]
	public ReadOnlyMemory<byte>? Payload { get; init; }

	[CbField("header"), JsonPropertyName("header")]
	public ReadOnlyMemory<byte>? Header { get; init; }
}

public sealed class DataStoreReadOptions
{
	public bool ConsistentRead { get; init; }
	public bool ThrowOnIncompleteState { get; init; }
	public bool IncludePayload { get; init; } = true;
	public bool Refresh { get; init; } = true;
}
