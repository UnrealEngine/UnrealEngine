// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers.Binary;
using System.IO;
using EpicGames.Serialization;

namespace Jupiter.DataStore;

/// <summary>Merge features supported by a table, independent of its writer rollout setting.</summary>
[Flags]
public enum DataStoreMergeCapabilities
{
	None = 0,
	/// <summary>Higher mutation IDs own the payload; equal IDs identify compatible payloads or fail to merge.
	/// Enables native replay through the record's Merge and bounded merge-header contract.
	/// Replay preserves encounter order whenever either record is legacy.</summary>
	/// <remarks>Merge may combine metadata, but must retain the payload selected by mutation ID.</remarks>
	Mutation = 1,
	Freshness = 2,
	/// <summary>Finalization is monotonic within a mutation; a different mutation retains its own flag.</summary>
	StickyFinalization = 4,
	/// <summary>Insert absent records and retain existing values without mutation metadata.</summary>
	InsertOnly = 8,
}

/// <summary>
/// Record-owned logical metadata. Freshness and finalization belong to the mutation, independently of local log-write age.
/// A zero mutation identifies legacy state, including legacy state forwarded in a versioned record.
/// </summary>
internal readonly record struct DataStoreMergeMetadata(CbObjectId MutationId, long FreshnessUtcTicks, bool IsDeleted, bool IsFinalized)
{
	public bool IsLegacy => MutationId == CbObjectId.Zero;

	/// <summary>Allocate once for a new mutation; retries and accepted use retain existing metadata.</summary>
	public static DataStoreMergeMetadata CreateMutation(DateTime utcNow, bool isDeleted = false, bool isFinalized = false)
	{
		ValidateUseTime(utcNow);
		if (isDeleted && isFinalized)
		{
			throw new ArgumentException("A deletion cannot be finalized.", nameof(isFinalized));
		}
		return new DataStoreMergeMetadata(CbObjectId.NewObjectId(), utcNow.Ticks, isDeleted, isFinalized);
	}

	/// <summary>Preserve the legacy decoder's flag, without claiming new dependency verification or use.</summary>
	public static DataStoreMergeMetadata FromLegacy(bool isDeleted, bool isFinalized)
		=> new DataStoreMergeMetadata(CbObjectId.Zero, 0, isDeleted, !isDeleted && isFinalized);

	/// <summary>Record eligible live use without changing the mutation. Import and replay do not call this.</summary>
	public DataStoreMergeMetadata Refresh(DateTime utcNow)
	{
		ValidateUseTime(utcNow);
		if (IsDeleted)
		{
			throw new InvalidOperationException("A tombstone cannot be refreshed by a read.");
		}
		return this with { FreshnessUtcTicks = Math.Max(FreshnessUtcTicks, utcNow.Ticks) };
	}

	public void Validate()
	{
		if (FreshnessUtcTicks < 0 || FreshnessUtcTicks > DateTime.MaxValue.Ticks
			|| (!IsLegacy && FreshnessUtcTicks == 0) || (IsDeleted && IsFinalized))
		{
			throw new InvalidDataException("Invalid DataStore merge metadata.");
		}
	}

	private static void ValidateUseTime(DateTime utcNow)
	{
		if (utcNow.Kind != DateTimeKind.Utc || utcNow.Ticks == 0)
		{
			throw new ArgumentException("Genuine use requires a nonzero UTC timestamp.", nameof(utcNow));
		}
	}

	public const int SerializedLength = 22;
	private const byte Version = 1;
	private const byte DeletedFlag = 1;
	private const byte FinalizedFlag = 2;

	public void Write(Span<byte> destination)
	{
		Validate();
		if (destination.Length < SerializedLength)
		{
			throw new ArgumentException("Destination is too small for merge metadata.", nameof(destination));
		}
		destination[0] = Version;
		destination[1] = (byte)((IsDeleted ? DeletedFlag : 0) | (IsFinalized ? FinalizedFlag : 0));
		MutationId.CopyTo(destination.Slice(2, 12));
		BinaryPrimitives.WriteInt64LittleEndian(destination.Slice(14, sizeof(long)), FreshnessUtcTicks);
	}

	public static DataStoreMergeMetadata Read(ReadOnlySpan<byte> header)
	{
		if (header.Length < SerializedLength || header[0] != Version || (header[1] & ~(DeletedFlag | FinalizedFlag)) != 0)
		{
			throw new InvalidDataException("Invalid DataStore merge metadata header.");
		}
		DataStoreMergeMetadata metadata = new DataStoreMergeMetadata(new CbObjectId(header.Slice(2, 12)),
			BinaryPrimitives.ReadInt64LittleEndian(header.Slice(14, sizeof(long))),
			(header[1] & DeletedFlag) != 0, (header[1] & FinalizedFlag) != 0);
		metadata.Validate();
		return metadata;
	}

	public DataStoreMergeMetadata Merge(DataStoreMergeMetadata incoming, bool samePayload)
	{
		int comparison = incoming.MutationId.CompareTo(MutationId);
		if (comparison == 0 && !samePayload)
		{
			if (!IsLegacy)
			{
				throw new InvalidDataException("Equal DataStore mutation IDs have conflicting payloads or deletion states.");
			}
			// Conflicting legacy records have no ordering evidence, including for finalization and freshness.
			return this;
		}

		DataStoreMergeMetadata selected = comparison > 0 ? incoming : this;
		if (comparison == 0)
		{
			selected = selected with { FreshnessUtcTicks = Math.Max(FreshnessUtcTicks, incoming.FreshnessUtcTicks) };
		}
		if (comparison == 0 && !IsDeleted && !incoming.IsDeleted)
		{
			selected = selected with { IsFinalized = IsFinalized || incoming.IsFinalized };
		}
		return selected;
	}
}
