// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationPathfindingTrace.h"

#include "Algo/AllOf.h"
#include "Containers/UnrealString.h"
#include "HAL/UnrealMemory.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace UE::Navigation
{
	namespace PathfindingPack
	{
		constexpr uint8 PresenceAreas = 1 << 0;
		constexpr uint8 PresenceFlags = 1 << 1;
		constexpr uint8 PresenceCosts = 1 << 2;

		static void WriteVarUInt64(TArray<uint8>& Out, uint64 Value)
		{
			while (Value >= 0x80)
			{
				Out.Add(static_cast<uint8>((Value & 0x7F) | 0x80));
				Value >>= 7;
			}
			Out.Add(static_cast<uint8>(Value));
		}

		static bool ReadVarUInt64(const uint8*& Ptr, const uint8* End, uint64& OutValue)
		{
			OutValue = 0;
			int32 Shift = 0;
			while (Ptr < End)
			{
				const uint8 Byte = *Ptr++;
				OutValue |= static_cast<uint64>(Byte & 0x7F) << Shift;
				if ((Byte & 0x80) == 0)
				{
					return true;
				}
				Shift += 7;
				if (Shift >= 64)
				{
					return false;
				}
			}
			return false;
		}

		static uint64 ZigZagEncode(int64 Delta)
		{
			return (static_cast<uint64>(Delta) << 1) ^ static_cast<uint64>(Delta >> 63);
		}

		static int64 ZigZagDecode(uint64 Encoded)
		{
			return static_cast<int64>((Encoded >> 1) ^ (~(Encoded & 1) + 1));
		}

		static void WriteVarInt64(TArray<uint8>& Out, int64 Delta)
		{
			WriteVarUInt64(Out, ZigZagEncode(Delta));
		}

		static bool ReadVarInt64(const uint8*& Ptr, const uint8* End, int64& OutDelta)
		{
			uint64 Encoded = 0;
			if (!ReadVarUInt64(Ptr, End, Encoded))
			{
				return false;
			}
			OutDelta = ZigZagDecode(Encoded);
			return true;
		}

		static void WriteDouble(TArray<uint8>& Out, double Value)
		{
			const int32 Offset = Out.AddUninitialized(sizeof(double));
			FMemory::Memcpy(Out.GetData() + Offset, &Value, sizeof(double));
		}

		static bool ReadDouble(const uint8*& Ptr, const uint8* End, double& OutValue)
		{
			if (End - Ptr < static_cast<PTRINT>(sizeof(double)))
			{
				return false;
			}
			FMemory::Memcpy(&OutValue, Ptr, sizeof(double));
			Ptr += sizeof(double);
			return true;
		}

		static void WriteFloat(TArray<uint8>& Out, float Value)
		{
			const int32 Offset = Out.AddUninitialized(sizeof(float));
			FMemory::Memcpy(Out.GetData() + Offset, &Value, sizeof(float));
		}

		static bool ReadFloat(const uint8*& Ptr, const uint8* End, float& OutValue)
		{
			if (End - Ptr < static_cast<PTRINT>(sizeof(float)))
			{
				return false;
			}
			FMemory::Memcpy(&OutValue, Ptr, sizeof(float));
			Ptr += sizeof(float);
			return true;
		}

		static bool IsDoubleNegativeZero(double Value)
		{
			uint64 Bits = 0;
			FMemory::Memcpy(&Bits, &Value, sizeof(double));
			return Bits == 0x8000000000000000ULL;
		}

		static bool FitsExactlyInFloat(double Value)
		{
			const float Narrow = static_cast<float>(Value);
			return static_cast<double>(Narrow) == Value && !IsDoubleNegativeZero(Value);
		}

		static void PackCorridor(FPathfindingRecordedDiagnostics& Diagnostics)
		{
			const int32 Count = Diagnostics.Corridor.Num();
			if (Count == 0)
			{
				return;
			}

			TArray<uint8> Stream;
			Stream.Reserve(Count * 6);
			uint8 PresenceMask = 0;
			const bool bHasAreas = Diagnostics.CorridorAreas.Num() == Count;
			const bool bHasFlags = Diagnostics.bHasCorridorFlags && Diagnostics.CorridorFlags.Num() == Count;
			const bool bHasCosts = Diagnostics.CorridorCosts.Num() == Count;
			if (bHasAreas)
			{
				PresenceMask |= PresenceAreas;
			}
			if (bHasFlags)
			{
				PresenceMask |= PresenceFlags;
			}
			if (bHasCosts)
			{
				PresenceMask |= PresenceCosts;
			}

			// 1. Delta+zigzag+varint polygon refs.
			uint64 PrevPoly = 0;
			for (int32 Index = 0; Index < Count; ++Index)
			{
				const uint64 Poly = Diagnostics.Corridor[Index];
				WriteVarInt64(Stream, static_cast<int64>(Poly - PrevPoly));
				PrevPoly = Poly;
			}

			// 2. RLE bit-packed (area, flags) pairs when present:
			//    entry: varuint(RunLength) + area (if bHasAreas) + varuint(flags) (if bHasFlags).
			if (bHasAreas || bHasFlags)
			{
				int32 Index = 0;
				while (Index < Count)
				{
					const uint8 Area = bHasAreas ? Diagnostics.CorridorAreas[Index] : 0;
					const uint16 Flags = bHasFlags ? Diagnostics.CorridorFlags[Index] : 0;
					int32 Run = 1;
					while (Index + Run < Count
						&& (!bHasAreas || Diagnostics.CorridorAreas[Index + Run] == Area)
						&& (!bHasFlags || Diagnostics.CorridorFlags[Index + Run] == Flags))
					{
						++Run;
					}
					WriteVarUInt64(Stream, static_cast<uint64>(Run));
					if (bHasAreas)
					{
						Stream.Add(Area);
					}
					if (bHasFlags)
					{
						WriteVarUInt64(Stream, Flags);
					}
					Index += Run;
				}
			}

			// 3. CorridorCosts: mode 0 = all zero, mode 1 = exact float32, mode 2 = raw float64.
			if (bHasCosts)
			{
				bool bAllZero = true;
				bool bAllExactFloat = true;
				for (int32 Index = 0; Index < Count; ++Index)
				{
					const double Cost = Diagnostics.CorridorCosts[Index];
					if (Cost != 0. || IsDoubleNegativeZero(Cost))
					{
						bAllZero = false;
					}
					if (!FitsExactlyInFloat(Cost))
					{
						bAllExactFloat = false;
					}
				}
				if (bAllZero)
				{
					Stream.Add(0);
				}
				else if (bAllExactFloat)
				{
					Stream.Add(1);
					for (int32 Index = 0; Index < Count; ++Index)
					{
						WriteFloat(Stream, static_cast<float>(Diagnostics.CorridorCosts[Index]));
					}
				}
				else
				{
					Stream.Add(2);
					for (int32 Index = 0; Index < Count; ++Index)
					{
						WriteDouble(Stream, Diagnostics.CorridorCosts[Index]);
					}
				}
			}

			Stream.Shrink();
			Diagnostics.PackedCorridor = MoveTemp(Stream);
			Diagnostics.PackedCorridorCount = Count;
			Diagnostics.PackedCorridorPresenceMask = PresenceMask;
			Diagnostics.Corridor.Empty();
			Diagnostics.CorridorAreas.Empty();
			Diagnostics.CorridorFlags.Empty();
			Diagnostics.CorridorCosts.Empty();
		}

		static void PackPoints(FPathfindingRecord& Record)
		{
			const int32 Count = Record.Points.Num();
			if (Count == 0)
			{
				return;
			}

			Record.PackedLastPointLocation = Record.Points.Last().Location;

			bool bAnyLink = false;
			bool bAnyFlags = false;
			for (const FPathfindingPoint& Point : Record.Points)
			{
				bAnyLink |= Point.Link != 0;
				bAnyFlags |= Point.Flags != 0;
			}

			TArray<uint8> Stream;
			Stream.Reserve(Count * 28);
			const uint8 HeaderFlags = (bAnyLink ? 1 : 0) | (bAnyFlags ? 2 : 0);
			Stream.Add(HeaderFlags);

			// Full-precision FVector locations (no precision loss).
			for (const FPathfindingPoint& Point : Record.Points)
			{
				WriteDouble(Stream, Point.Location.X);
				WriteDouble(Stream, Point.Location.Y);
				WriteDouble(Stream, Point.Location.Z);
			}

			// Delta+zigzag+varint polygon refs.
			uint64 PrevPoly = 0;
			for (const FPathfindingPoint& Point : Record.Points)
			{
				WriteVarInt64(Stream, static_cast<int64>(Point.Polygon - PrevPoly));
				PrevPoly = Point.Polygon;
			}

			if (bAnyLink)
			{
				for (const FPathfindingPoint& Point : Record.Points)
				{
					WriteVarUInt64(Stream, Point.Link);
				}
			}

			if (bAnyFlags)
			{
				for (const FPathfindingPoint& Point : Record.Points)
				{
					WriteVarUInt64(Stream, Point.Flags);
				}
			}

			Stream.Shrink();
			Record.PackedPoints = MoveTemp(Stream);
			Record.PackedPointCount = Count;
			Record.Points.Empty();
		}
	}

	void PackPathfindingRecord(FPathfindingRecord& Record)
	{
		if (!Record.IsPointsPacked())
		{
			PathfindingPack::PackPoints(Record);
		}
		if (!Record.Diagnostics.IsCorridorPacked())
		{
			PathfindingPack::PackCorridor(Record.Diagnostics);
		}
	}

	void UnpackPathfindingPoints(const FPathfindingRecord& Record, TArray<FPathfindingPoint>& OutPoints)
	{
		if (!Record.IsPointsPacked())
		{
			OutPoints = Record.Points;
			return;
		}

		const int32 Count = Record.PackedPointCount;
		OutPoints.Reset(Count);
		if (Count <= 0)
		{
			return;
		}

		const uint8* Ptr = Record.PackedPoints.GetData();
		const uint8* const End = Ptr + Record.PackedPoints.Num();
		if (Ptr >= End)
		{
			return;
		}

		const uint8 HeaderFlags = *Ptr++;
		const bool bAnyLink = (HeaderFlags & 1) != 0;
		const bool bAnyFlags = (HeaderFlags & 2) != 0;

		OutPoints.SetNumZeroed(Count);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			if (!PathfindingPack::ReadDouble(Ptr, End, OutPoints[Index].Location.X)
				|| !PathfindingPack::ReadDouble(Ptr, End, OutPoints[Index].Location.Y)
				|| !PathfindingPack::ReadDouble(Ptr, End, OutPoints[Index].Location.Z))
			{
				OutPoints.Reset();
				return;
			}
		}

		uint64 PrevPoly = 0;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			int64 Delta = 0;
			if (!PathfindingPack::ReadVarInt64(Ptr, End, Delta))
			{
				OutPoints.Reset();
				return;
			}
			PrevPoly += static_cast<uint64>(Delta);
			OutPoints[Index].Polygon = PrevPoly;
		}

		if (bAnyLink)
		{
			for (int32 Index = 0; Index < Count; ++Index)
			{
				uint64 Link = 0;
				if (!PathfindingPack::ReadVarUInt64(Ptr, End, Link))
				{
					OutPoints.Reset();
					return;
				}
				OutPoints[Index].Link = Link;
			}
		}

		if (bAnyFlags)
		{
			for (int32 Index = 0; Index < Count; ++Index)
			{
				uint64 Flags = 0;
				if (!PathfindingPack::ReadVarUInt64(Ptr, End, Flags))
				{
					OutPoints.Reset();
					return;
				}
				OutPoints[Index].Flags = static_cast<uint32>(Flags);
			}
		}
	}

	bool ReadPathfindingPoint(const FPathfindingRecord& Record, int32 Index, FPathfindingPoint& OutPoint)
	{
		if (Index < 0)
		{
			return false;
		}

		if (!Record.IsPointsPacked())
		{
			if (Index >= Record.Points.Num())
			{
				return false;
			}
			OutPoint = Record.Points[Index];
			return true;
		}

		if (Index >= Record.PackedPointCount)
		{
			return false;
		}

		const int32 Count = Record.PackedPointCount;
		const uint8* Ptr = Record.PackedPoints.GetData();
		const uint8* const End = Ptr + Record.PackedPoints.Num();
		if (Ptr >= End)
		{
			return false;
		}

		const uint8 HeaderFlags = *Ptr++;
		const bool bAnyLink = (HeaderFlags & 1) != 0;
		const bool bAnyFlags = (HeaderFlags & 2) != 0;

		const PTRINT LocationBytes = static_cast<PTRINT>(Count) * 3 * static_cast<PTRINT>(sizeof(double));
		if (End - Ptr < LocationBytes)
		{
			return false;
		}

		FPathfindingPoint Point;
		const uint8* LocPtr = Ptr + static_cast<PTRINT>(Index) * 3 * static_cast<PTRINT>(sizeof(double));
		if (!PathfindingPack::ReadDouble(LocPtr, End, Point.Location.X)
			|| !PathfindingPack::ReadDouble(LocPtr, End, Point.Location.Y)
			|| !PathfindingPack::ReadDouble(LocPtr, End, Point.Location.Z))
		{
			return false;
		}
		Ptr += LocationBytes;

		uint64 PrevPoly = 0;
		for (int32 PointIndex = 0; PointIndex < Count; ++PointIndex)
		{
			int64 Delta = 0;
			if (!PathfindingPack::ReadVarInt64(Ptr, End, Delta))
			{
				return false;
			}
			PrevPoly += static_cast<uint64>(Delta);
			if (PointIndex == Index)
			{
				Point.Polygon = PrevPoly;
				if (!bAnyLink && !bAnyFlags)
				{
					OutPoint = Point;
					return true;
				}
			}
		}

		if (bAnyLink)
		{
			for (int32 PointIndex = 0; PointIndex < Count; ++PointIndex)
			{
				uint64 Link = 0;
				if (!PathfindingPack::ReadVarUInt64(Ptr, End, Link))
				{
					return false;
				}
				if (PointIndex == Index)
				{
					Point.Link = Link;
					if (!bAnyFlags)
					{
						OutPoint = Point;
						return true;
					}
				}
			}
		}

		if (bAnyFlags)
		{
			for (int32 PointIndex = 0; PointIndex <= Index; ++PointIndex)
			{
				uint64 Flags = 0;
				if (!PathfindingPack::ReadVarUInt64(Ptr, End, Flags))
				{
					return false;
				}
				if (PointIndex == Index)
				{
					Point.Flags = static_cast<uint32>(Flags);
				}
			}
		}

		OutPoint = Point;
		return true;
	}

	bool ReadPathfindingPointLocation(const FPathfindingRecord& Record, int32 Index, FVector& OutLocation)
	{
		if (Index < 0)
		{
			return false;
		}

		if (!Record.IsPointsPacked())
		{
			if (Index >= Record.Points.Num())
			{
				return false;
			}
			OutLocation = Record.Points[Index].Location;
			return true;
		}

		const int32 Count = Record.PackedPointCount;
		if (Index >= Count)
		{
			return false;
		}

		const uint8* Ptr = Record.PackedPoints.GetData();
		const uint8* const End = Ptr + Record.PackedPoints.Num();
		const PTRINT LocationBytes = static_cast<PTRINT>(Count) * 3 * static_cast<PTRINT>(sizeof(double));
		if (End - Ptr < 1 + LocationBytes)
		{
			return false;
		}

		const uint8* LocPtr = Ptr + 1 + static_cast<PTRINT>(Index) * 3 * static_cast<PTRINT>(sizeof(double));
		FVector Location;
		if (!PathfindingPack::ReadDouble(LocPtr, End, Location.X)
			|| !PathfindingPack::ReadDouble(LocPtr, End, Location.Y)
			|| !PathfindingPack::ReadDouble(LocPtr, End, Location.Z))
		{
			return false;
		}
		OutLocation = Location;
		return true;
	}

	void UnpackPathfindingCorridor(const FPathfindingRecordedDiagnostics& Diagnostics,
		FUnpackedPathfindingCorridor& OutCorridor)
	{
		if (!Diagnostics.IsCorridorPacked())
		{
			OutCorridor.Corridor = Diagnostics.Corridor;
			OutCorridor.CorridorAreas = Diagnostics.CorridorAreas;
			OutCorridor.CorridorFlags = Diagnostics.CorridorFlags;
			OutCorridor.CorridorCosts = Diagnostics.CorridorCosts;
			return;
		}

		const int32 Count = Diagnostics.PackedCorridorCount;
		OutCorridor.Corridor.Reset();
		OutCorridor.CorridorAreas.Reset();
		OutCorridor.CorridorFlags.Reset();
		OutCorridor.CorridorCosts.Reset();
		if (Count <= 0)
		{
			return;
		}

		const uint8* Ptr = Diagnostics.PackedCorridor.GetData();
		const uint8* const End = Ptr + Diagnostics.PackedCorridor.Num();
		const uint8 PresenceMask = Diagnostics.PackedCorridorPresenceMask;
		const bool bHasAreas = (PresenceMask & PathfindingPack::PresenceAreas) != 0;
		const bool bHasFlags = (PresenceMask & PathfindingPack::PresenceFlags) != 0;
		const bool bHasCosts = (PresenceMask & PathfindingPack::PresenceCosts) != 0;

		OutCorridor.Corridor.SetNumUninitialized(Count);
		uint64 PrevPoly = 0;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			int64 Delta = 0;
			if (!PathfindingPack::ReadVarInt64(Ptr, End, Delta))
			{
				OutCorridor = {};
				return;
			}
			PrevPoly += static_cast<uint64>(Delta);
			OutCorridor.Corridor[Index] = PrevPoly;
		}

		if (bHasAreas)
		{
			OutCorridor.CorridorAreas.SetNumUninitialized(Count);
		}
		if (bHasFlags)
		{
			OutCorridor.CorridorFlags.SetNumUninitialized(Count);
		}
		if (bHasAreas || bHasFlags)
		{
			int32 Written = 0;
			while (Written < Count)
			{
				uint64 Run = 0;
				if (!PathfindingPack::ReadVarUInt64(Ptr, End, Run) || Run == 0
					|| Run > static_cast<uint64>(Count - Written))
				{
					OutCorridor = {};
					return;
				}
				uint8 Area = 0;
				if (bHasAreas)
				{
					if (Ptr >= End)
					{
						OutCorridor = {};
						return;
					}
					Area = *Ptr++;
				}
				uint16 Flags = 0;
				if (bHasFlags)
				{
					uint64 Flags64 = 0;
					if (!PathfindingPack::ReadVarUInt64(Ptr, End, Flags64))
					{
						OutCorridor = {};
						return;
					}
					Flags = static_cast<uint16>(Flags64);
				}
				for (uint64 Offset = 0; Offset < Run; ++Offset)
				{
					if (bHasAreas)
					{
						OutCorridor.CorridorAreas[Written] = Area;
					}
					if (bHasFlags)
					{
						OutCorridor.CorridorFlags[Written] = Flags;
					}
					++Written;
				}
			}
		}

		if (bHasCosts)
		{
			if (Ptr >= End)
			{
				OutCorridor = {};
				return;
			}
			const uint8 CostMode = *Ptr++;
			OutCorridor.CorridorCosts.SetNumUninitialized(Count);
			if (CostMode == 0)
			{
				FMemory::Memzero(OutCorridor.CorridorCosts.GetData(), Count * sizeof(double));
			}
			else if (CostMode == 1)
			{
				for (int32 Index = 0; Index < Count; ++Index)
				{
					float Cost = 0.f;
					if (!PathfindingPack::ReadFloat(Ptr, End, Cost))
					{
						OutCorridor = {};
						return;
					}
					OutCorridor.CorridorCosts[Index] = static_cast<double>(Cost);
				}
			}
			else if (CostMode == 2)
			{
				for (int32 Index = 0; Index < Count; ++Index)
				{
					if (!PathfindingPack::ReadDouble(Ptr, End, OutCorridor.CorridorCosts[Index]))
					{
						OutCorridor = {};
						return;
					}
				}
			}
			else
			{
				OutCorridor = {};
				return;
			}
		}
	}

	int32 FindPathfindingCorridorIndex(const FPathfindingRecordedDiagnostics& Diagnostics, uint64 PolygonRef)
	{
		if (!Diagnostics.IsCorridorPacked())
		{
			return Diagnostics.Corridor.Find(PolygonRef);
		}

		const int32 Count = Diagnostics.PackedCorridorCount;
		const uint8* Ptr = Diagnostics.PackedCorridor.GetData();
		const uint8* const End = Ptr + Diagnostics.PackedCorridor.Num();
		uint64 PrevPoly = 0;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			int64 Delta = 0;
			if (!PathfindingPack::ReadVarInt64(Ptr, End, Delta))
			{
				return INDEX_NONE;
			}
			PrevPoly += static_cast<uint64>(Delta);
			if (PrevPoly == PolygonRef)
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}

	bool ReadPathfindingCorridorMetadata(const FPathfindingRecordedDiagnostics& Diagnostics,
		int32 CorridorIndex, uint8* OutArea, uint16* OutFlags)
	{
		if (CorridorIndex < 0)
		{
			return false;
		}
		if (!Diagnostics.IsCorridorPacked())
		{
			bool bAny = false;
			if (OutArea && Diagnostics.CorridorAreas.IsValidIndex(CorridorIndex))
			{
				*OutArea = Diagnostics.CorridorAreas[CorridorIndex];
				bAny = true;
			}
			if (OutFlags && Diagnostics.bHasCorridorFlags && Diagnostics.CorridorFlags.IsValidIndex(CorridorIndex))
			{
				*OutFlags = Diagnostics.CorridorFlags[CorridorIndex];
				bAny = true;
			}
			return bAny;
		}

		if (CorridorIndex >= Diagnostics.PackedCorridorCount)
		{
			return false;
		}

		const uint8 PresenceMask = Diagnostics.PackedCorridorPresenceMask;
		const bool bHasAreas = (PresenceMask & PathfindingPack::PresenceAreas) != 0;
		const bool bHasFlags = Diagnostics.bHasCorridorFlags && (PresenceMask & PathfindingPack::PresenceFlags) != 0;
		const bool bWantArea = OutArea && bHasAreas;
		const bool bWantFlags = OutFlags && bHasFlags;
		if (!bWantArea && !bWantFlags)
		{
			return false;
		}

		const int32 Count = Diagnostics.PackedCorridorCount;
		const uint8* Ptr = Diagnostics.PackedCorridor.GetData();
		const uint8* const End = Ptr + Diagnostics.PackedCorridor.Num();
		for (int32 PolyIndex = 0; PolyIndex < Count; ++PolyIndex)
		{
			int64 Delta = 0;
			if (!PathfindingPack::ReadVarInt64(Ptr, End, Delta))
			{
				return false;
			}
		}

		const bool bStoredFlags = (PresenceMask & PathfindingPack::PresenceFlags) != 0;
		int32 Written = 0;
		while (Written < Count)
		{
			uint64 Run = 0;
			if (!PathfindingPack::ReadVarUInt64(Ptr, End, Run) || Run == 0
				|| Run > static_cast<uint64>(Count - Written))
			{
				return false;
			}
			uint8 Area = 0;
			if (bHasAreas)
			{
				if (Ptr >= End)
				{
					return false;
				}
				Area = *Ptr++;
			}
			uint16 Flags = 0;
			if (bStoredFlags)
			{
				uint64 Flags64 = 0;
				if (!PathfindingPack::ReadVarUInt64(Ptr, End, Flags64))
				{
					return false;
				}
				Flags = static_cast<uint16>(Flags64);
			}
			if (CorridorIndex < Written + static_cast<int32>(Run))
			{
				if (bWantArea)
				{
					*OutArea = Area;
				}
				if (bWantFlags)
				{
					*OutFlags = Flags;
				}
				return true;
			}
			Written += static_cast<int32>(Run);
		}
		return false;
	}
	static void SerializeRecord(FArchive& Archive, FPathfindingRecord& Record, uint8 Version)
	{
		uint8 Kind = static_cast<uint8>(Record.Kind);
		uint8 Reason = static_cast<uint8>(Record.RejectionReason);
		Archive << Kind << Reason << Record.CallerResultLabel;
		Record.Kind = static_cast<EPathfindingRecordKind>(Kind);
		Record.RejectionReason = static_cast<ENavigationPathfindingRejectionReason>(Reason);
		Archive << Record.Id << Record.OwnerId << Record.NavDataId << Record.WorldId;
		Archive << Record.PathId << Record.FilterId;
		Archive << Record.RecordingTime << Record.DurationSeconds << Record.Cost << Record.Length << Record.CostLimit;
		Archive << Record.Start << Record.End << Record.AgentRadius << Record.AgentHeight;
		Archive << Record.Revision << Record.AsyncId;
		Archive << Record.Result << Record.RepathReason << Record.Purpose;
		uint8 Flags = (Record.bPartial ? 1 : 0) | (Record.bAllowPartial ? 2 : 0)
			| (Record.bRequireNavigableEnd ? 4 : 0) | (Record.bStartNotNavigable ? 8 : 0)
			| (Record.bEndNotNavigable ? 16 : 0);
		Archive << Flags;
		Record.bPartial = (Flags & 1) != 0;
		Record.bAllowPartial = (Flags & 2) != 0;
		Record.bRequireNavigableEnd = (Flags & 4) != 0;
		Record.bStartNotNavigable = (Flags & 8) != 0;
		Record.bEndNotNavigable = (Flags & 16) != 0;
		FPathfindingRecordedDiagnostics& Diagnostics = Record.Diagnostics;
		Archive << Diagnostics.Extent << Diagnostics.ProjectedStart << Diagnostics.ProjectedEnd;
		Archive << Diagnostics.StartPoly << Diagnostics.EndPoly << Diagnostics.Status;
		Archive << Diagnostics.NodePoolCount << Diagnostics.QueryNodes;
		uint8 Stage = static_cast<uint8>(Diagnostics.Stage);
		Archive << Stage;
		Diagnostics.Stage = static_cast<ENavigationPathfindingStage>(Stage);
		uint8 DiagnosticFlags = (Diagnostics.bOutOfNodes ? 1 : 0)
			| (Diagnostics.bHasStartProjection ? 2 : 0) | (Diagnostics.bHasEndProjection ? 4 : 0)
			| (Version != LegacyPathfindingPayloadVersion && !Diagnostics.bHasCorridorFlags ? 8 : 0);
		Archive << DiagnosticFlags;
		Diagnostics.bOutOfNodes = (DiagnosticFlags & 1) != 0;
		Diagnostics.bHasStartProjection = (DiagnosticFlags & 2) != 0;
		Diagnostics.bHasEndProjection = (DiagnosticFlags & 4) != 0;
		const bool bCorridorFlagsUncaptured = Version != LegacyPathfindingPayloadVersion && (DiagnosticFlags & 8) != 0;
		int32 PointCount = Record.Points.Num();
		Archive << PointCount;
		constexpr int64 PointBytes = 3 * sizeof(double) + 2 * sizeof(uint64) + sizeof(uint32);
		if (PointCount < 0 || (Archive.IsLoading() && PointCount > (Archive.TotalSize() - Archive.Tell()) / PointBytes))
		{
			Archive.SetError();
			return;
		}

		if (Archive.IsLoading())
		{
			Record.Points.SetNum(PointCount);
		}

		for (FPathfindingPoint& Point : Record.Points)
		{
			Archive << Point.Location << Point.Polygon << Point.Link << Point.Flags;
		}

		int32 CorridorCount = Diagnostics.Corridor.Num();
		Archive << CorridorCount;
		const bool bHasCorridorFlags = Version != LegacyPathfindingPayloadVersion;
		const int64 CorridorBytes = sizeof(uint64) + sizeof(uint8) + sizeof(double)
			+ (bHasCorridorFlags ? sizeof(uint16) : 0);
		if (CorridorCount < 0 || (Archive.IsLoading() && CorridorCount > (Archive.TotalSize() - Archive.Tell()) / CorridorBytes))
		{
			Archive.SetError();
			return;
		}

		if (Archive.IsLoading())
		{
			Diagnostics.Corridor.SetNum(CorridorCount);
			Diagnostics.CorridorAreas.SetNum(CorridorCount);
			Diagnostics.CorridorFlags.SetNumZeroed(CorridorCount);
			Diagnostics.CorridorCosts.SetNum(CorridorCount);
			Diagnostics.bHasCorridorFlags = bHasCorridorFlags && !bCorridorFlagsUncaptured;
		}

		for (int32 Index = 0; Index < CorridorCount; ++Index)
		{
			Archive << Diagnostics.Corridor[Index];
			Archive << Diagnostics.CorridorAreas[Index];
			if (bHasCorridorFlags)
			{
				Archive << Diagnostics.CorridorFlags[Index];
			}
			Archive << Diagnostics.CorridorCosts[Index];
		}
	}

	void EncodePathfindingRecord(const FPathfindingRecord& Record, TArray<uint8>& OutBytes)
	{
		OutBytes.Reset();
		FMemoryWriter Writer(OutBytes);
		FPathfindingRecord Copy = Record;
		if (Copy.CallerResultLabel.IsEmpty() && Copy.InternedCallerResultLabel)
		{
			Copy.CallerResultLabel = *Copy.InternedCallerResultLabel;
		}
		if (Copy.IsPointsPacked())
		{
			UnpackPathfindingPoints(Record, Copy.Points);
			Copy.PackedPoints.Empty();
			Copy.PackedPointCount = 0;
		}
		if (Copy.Diagnostics.IsCorridorPacked())
		{
			FUnpackedPathfindingCorridor Unpacked;
			UnpackPathfindingCorridor(Record.Diagnostics, Unpacked);
			Copy.Diagnostics.Corridor = MoveTemp(Unpacked.Corridor);
			Copy.Diagnostics.CorridorAreas = MoveTemp(Unpacked.CorridorAreas);
			Copy.Diagnostics.CorridorFlags = MoveTemp(Unpacked.CorridorFlags);
			Copy.Diagnostics.CorridorCosts = MoveTemp(Unpacked.CorridorCosts);
			Copy.Diagnostics.PackedCorridor.Empty();
			Copy.Diagnostics.PackedCorridorCount = 0;
			Copy.Diagnostics.PackedCorridorPresenceMask = 0;
		}
		const int32 CorridorCount = Copy.Diagnostics.Corridor.Num();
		if (CorridorCount > 0)
		{
			if (Copy.Diagnostics.CorridorAreas.Num() < CorridorCount)
			{
				Copy.Diagnostics.CorridorAreas.SetNumZeroed(CorridorCount);
			}
			if (Copy.Diagnostics.CorridorFlags.Num() < CorridorCount)
			{
				Copy.Diagnostics.CorridorFlags.SetNumZeroed(CorridorCount);
			}
			if (Copy.Diagnostics.CorridorCosts.Num() < CorridorCount)
			{
				Copy.Diagnostics.CorridorCosts.SetNumZeroed(CorridorCount);
			}
		}
		SerializeRecord(Writer, Copy, PathfindingPayloadVersion);
	}

	bool DecodePathfindingRecord(TConstArrayView<uint8> Bytes, FPathfindingRecord& OutRecord, uint8 Version)
	{
		if (Version != LegacyPathfindingPayloadVersion && Version != PathfindingPayloadVersion)
		{
			return false;
		}

		TArray<uint8> Storage;
		Storage.Append(Bytes.GetData(), Bytes.Num());
		FMemoryReader Reader(Storage);
		Reader.ArMaxSerializeSize = Storage.Num();
		FPathfindingRecord Record;
		SerializeRecord(Reader, Record, Version);
		if (Reader.IsError() || Reader.Tell() != Reader.TotalSize()
			|| !FMath::IsFinite(Record.RecordingTime) || !FMath::IsFinite(Record.DurationSeconds)
			|| Record.DurationSeconds < 0. || Record.Start.ContainsNaN() || Record.End.ContainsNaN()
			|| Record.Diagnostics.Extent.ContainsNaN() || Record.Diagnostics.ProjectedStart.ContainsNaN()
			|| Record.Diagnostics.ProjectedEnd.ContainsNaN()
			|| !Algo::AllOf(Record.Points, [](const FPathfindingPoint& Point) { return !Point.Location.ContainsNaN(); })
			|| Record.Kind > EPathfindingRecordKind::RejectedAttempt
			|| Record.RejectionReason > ENavigationPathfindingRejectionReason::NoNavigationData
			|| Record.Result > 3 || Record.Purpose > static_cast<uint8>(ENavigationPathfindingPurpose::BackendFallback)
			|| Record.Diagnostics.Stage > ENavigationPathfindingStage::Complete)
		{
			return false;
		}

		OutRecord = MoveTemp(Record);
		return true;
	}
}

