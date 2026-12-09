// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Math/Box.h"
#include "Misc/HashBuilder.h"

namespace UE::EntityStreaming
{
	struct FCellCoord
	{
		FCellCoord()
			: Size(0)
			, Level(INDEX_NONE)
			, Index(0)
		{}

		FCellCoord(int64 InX, int64 InY, int64 InZ, int32 InSize, int32 InLevel)
			: X(InX)
			, Y(InY)
			, Z(InZ)
			, Size(InSize)
			, Level(InLevel)
			, Index(0)
		{}

		inline bool operator==(const FCellCoord& Other) const
		{
			return (X == Other.X) && (Y == Other.Y) && (Z == Other.Z) && (Size == Other.Size) && (Level == Other.Level) && (Index == Other.Index);
		}

		static inline int32 GetLevelForBox(const FBox& InBox, int32 InCellSize, const FVector& InOrigin = FVector::ZeroVector)
		{
			check(InCellSize > 0);
			const FVector Extent = InBox.GetSize();
			const FVector::FReal MaxLength = Extent.GetMax();
			const int32 Level = FMath::CeilToInt32(FMath::Max<FVector::FReal>(FMath::Log2(MaxLength / InCellSize), 0));
			return Level;
		}

		static inline FCellCoord GetCellCoords(const FVector& InPos, int32 InCellSize, int32 InLevel, const FVector& InOrigin = FVector::ZeroVector)
		{
			check(InLevel >= 0);
			check(InCellSize > 0);
			const int64 CellSizeForLevel = (int64)InCellSize * (1LL << InLevel);
			return FCellCoord(
				FMath::FloorToInt((InPos.X - InOrigin.X) / CellSizeForLevel),
				FMath::FloorToInt((InPos.Y - InOrigin.Y) / CellSizeForLevel),
				FMath::FloorToInt((InPos.Z - InOrigin.Z) / CellSizeForLevel),
				InCellSize,
				InLevel
			);
		}

		static inline FBox GetCellBounds(const FCellCoord& InCellCoord, int32 InCellSize, const FVector& InOrigin = FVector::ZeroVector)
		{
			check(InCellCoord.Level >= 0);
			check(InCellSize > 0);
			const int64 CellSizeForLevel = (int64)InCellSize * (1LL << InCellCoord.Level);
			const FVector Min = InOrigin + FVector(
				static_cast<FVector::FReal>(InCellCoord.X * CellSizeForLevel), 
				static_cast<FVector::FReal>(InCellCoord.Y * CellSizeForLevel), 
				static_cast<FVector::FReal>(InCellCoord.Z * CellSizeForLevel)
			);
			const FVector Max = Min + FVector(static_cast<double>(CellSizeForLevel));
			return FBox(Min, Max);
		}

		friend uint32 GetTypeHash(const FCellCoord& CellCoord)
		{
			FHashBuilder HashBuilder;
			HashBuilder << CellCoord.X << CellCoord.Y << CellCoord.Z << CellCoord.Size << CellCoord.Level << CellCoord.Index;
			return HashBuilder.GetHash();
		}

		static FCellCoord FromBoundsAndStreamingDistance(const FBox& InBounds, double InStreamingDistance)
		{
			static const int32 MaxStreamingDistanceLog2 = 30;
			const double NodeStreamingDistance = FMath::Max(InStreamingDistance, 1.0);
			const int32 StreamingDistanceLog2 = FMath::Clamp(FMath::CeilToInt32(FMath::Log2(NodeStreamingDistance)), 0, MaxStreamingDistanceLog2);
			const int32 CellSize = 1 << StreamingDistanceLog2;
			const int32 GridLevel = GetLevelForBox(InBounds, CellSize);
			return GetCellCoords(InBounds.GetCenter(), CellSize, GridLevel);
		}

		int64 X;
		int64 Y;
		int64 Z;
		int32 Size;
		int32 Level;
		int32 Index;
	};

} // namespace UE::EntityStreaming
