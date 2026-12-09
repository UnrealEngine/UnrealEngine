// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OpacityMicromapCurve.h"

namespace UE::OpacityMicromap
{
	namespace Private
	{
		struct FLatticeTriangle
		{
			FIntPoint A;
			FIntPoint B;
			FIntPoint C;
		};

		// Children in curve order: nearest A, the middle one (winding flipped), nearest B, nearest C (winding flipped).
		// Each child is labelled so it is entered at its first corner and left at its third, which keeps the curve connected.
		static FLatticeTriangle GetChild(const FLatticeTriangle& Parent, uint32 ChildIndex)
		{
			const FIntPoint MidAB = (Parent.A + Parent.B) / 2;
			const FIntPoint MidBC = (Parent.B + Parent.C) / 2;
			const FIntPoint MidAC = (Parent.A + Parent.C) / 2;

			switch (ChildIndex)
			{
			case 0:
				return { Parent.A, MidAB, MidAC };
			case 1:
				return { MidAC, MidBC, MidAB };
			case 2:
				return { MidAB, Parent.B, MidBC };
			default:
				return { MidBC, MidAC, Parent.C };
			}
		}

		static int64 Orient(const FIntPoint& From, const FIntPoint& To, const FIntPoint& Point)
		{
			return int64(To.X - From.X) * int64(Point.Y - From.Y) - int64(To.Y - From.Y) * int64(Point.X - From.X);
		}

		static bool IsStrictlyInside(const FLatticeTriangle& Triangle, const FIntPoint& Point)
		{
			const int64 Edge0 = Orient(Triangle.A, Triangle.B, Point);
			const int64 Edge1 = Orient(Triangle.B, Triangle.C, Point);
			const int64 Edge2 = Orient(Triangle.C, Triangle.A, Point);
			return (Edge0 > 0 && Edge1 > 0 && Edge2 > 0) || (Edge0 < 0 && Edge1 < 0 && Edge2 < 0);
		}
	}

	FMicroTriangleCorners GetMicroTriangleCorners(uint32 MicroTriangleIndex, uint32 SubdivisionLevel)
	{
		const int32 LatticeSize = 1 << SubdivisionLevel;
		Private::FLatticeTriangle Triangle = { FIntPoint(0, 0), FIntPoint(LatticeSize, 0), FIntPoint(0, LatticeSize) };

		for (uint32 Level = 0; Level < SubdivisionLevel; ++Level)
		{
			const uint32 Digit = (MicroTriangleIndex >> (2 * (SubdivisionLevel - 1 - Level))) & 3;
			Triangle = Private::GetChild(Triangle, Digit);
		}

		return { { Triangle.A, Triangle.B, Triangle.C } };
	}

	uint32 FindMicroTriangle(const FIntPoint& TripledLatticePoint, uint32 SubdivisionLevel)
	{
		// Scale the base triangle by 3 * 2^Level so every midpoint along the way stays on the integer lattice.
		const int32 Size = 3 << SubdivisionLevel;
		Private::FLatticeTriangle Triangle = { FIntPoint(0, 0), FIntPoint(Size, 0), FIntPoint(0, Size) };

		if (!Private::IsStrictlyInside(Triangle, TripledLatticePoint))
		{
			return MAX_uint32;
		}

		uint32 MicroTriangleIndex = 0;
		for (uint32 Level = 0; Level < SubdivisionLevel; ++Level)
		{
			uint32 FoundChild = MAX_uint32;
			for (uint32 ChildIndex = 0; ChildIndex < 4; ++ChildIndex)
			{
				const Private::FLatticeTriangle Child = Private::GetChild(Triangle, ChildIndex);
				if (Private::IsStrictlyInside(Child, TripledLatticePoint))
				{
					FoundChild = ChildIndex;
					Triangle = Child;
					break;
				}
			}

			if (FoundChild == MAX_uint32)
			{
				return MAX_uint32;
			}

			MicroTriangleIndex = (MicroTriangleIndex << 2) | FoundChild;
		}

		return MicroTriangleIndex;
	}
}
