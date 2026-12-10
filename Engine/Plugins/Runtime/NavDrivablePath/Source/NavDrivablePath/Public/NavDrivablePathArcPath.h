// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "CoreTypes.h"
#include "Math/Box2D.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "NavDrivablePathPlanarGeometry.h"
#include "NavDrivablePathTypes.h"
#include "Templates/Function.h"

#define UE_API NAVDRIVABLEPATH_API

namespace UE::NavDrivablePath
{
	/** In world space (Z up) a turn that increases the heading angle atan2(Y, X) is a right turn. */
	enum class EArcPathPrimitive : uint8
	{
		TurnLeft,
		TurnRight,
		Straight,
	};

	/** Chains arcs and straight segments driven from a planar start state; the result type of every planner. */
	struct FArcPath
	{
		struct FPrimitive
		{
			EArcPathPrimitive Type = EArcPathPrimitive::Straight;
			double Length = 0.;
			/** Turning radius of an arc, which must be positive; zero for a straight. */
			double Radius = 0.;
		};

		/**
		 * The planar shape one primitive traces from a state: its ends, its box and, for an arc, its circle. A turn without a positive
		 * radius traces a straight, as Advance drives it. Costs one sine and cosine for an arc's end and none for a straight.
		 */
		struct FPrimitiveGeometry
		{
			UE_API FPrimitiveGeometry(const FDirectedLocation2D& State, const FPrimitive& Primitive);

			/** Returns the point at Parameter, from 0 at the start to 1 at the end. */
			FVector2D GetPointAtParameter(const double Parameter) const
			{
				return bIsStraight ? FMath::Lerp(Start, End.Location, Parameter) : Arc.GetPointAtAngle(Arc.StartAngle + Arc.SweepAngle * Parameter);
			}

			bool bIsStraight = true;
			FVector2D Start = FVector2D::ZeroVector;
			/** Holds the state after the primitive, which is the next primitive's start. */
			FDirectedLocation2D End;
			/** Holds the arc traced from Start, with its ends; a straight leaves it default-constructed. */
			FArc Arc;
			FBox2D Bounds = FBox2D(ForceInit);
		};

		FDirectedLocation2D Start;
		/** A Dubins word is three primitives, so a solve result never allocates. */
		TArray<FPrimitive, TInlineAllocator<4>> Primitives;

		UE_API double GetLength() const;
		UE_API FDirectedLocation2D GetEnd() const;

		/** State after driving Distance along the path; clamped between 0 and GetLength(). */
		UE_API FDirectedLocation2D GetDirectedLocationAtDistance(double Distance) const;

		/** State after driving Length along one primitive from State. */
		static UE_API FDirectedLocation2D Advance(const FDirectedLocation2D& State, const FPrimitive& Primitive, double Length);

		static FDirectedLocation2D Advance(const FDirectedLocation2D& State, const FPrimitive& Primitive)
		{
			return Advance(State, Primitive, Primitive.Length);
		}

		/** Center of the turning circle of an arc primitive that starts at State. */
		static UE_API FVector2D GetArcCenter(const FDirectedLocation2D& State, EArcPathPrimitive Type, double Radius);

		UE_API FBox2D GetBounds() const;

		/**
		 * Returns the polyline whose chord error stays under ChordTolerance; a tolerance that is not positive logs a warning and returns
		 * the primitive end points. OutPrimitiveIndexPerPoint holds, per point, the index of the primitive the point ends; the first
		 * point maps to primitive 0.
		 */
		UE_API void Tessellate(double ChordTolerance, TArray<FVector2D>& OutPoints, TArray<int32>& OutPrimitiveIndexPerPoint) const;

		/**
		 * Tessellates as above, then splits a chord of an arc that AcceptsChord rejects in two, again and again, until the predicate accepts
		 * it or its sagitta is under MinChordTolerance, which has to be positive; a straight is one chord whatever the predicate says.
		 */
		UE_API void Tessellate(double ChordTolerance
			, double MinChordTolerance
			, TFunctionRef<bool(const FVector2D& A, const FVector2D& B)> AcceptsChord
			, TArray<FVector2D>& OutPoints
			, TArray<int32>& OutPrimitiveIndexPerPoint) const;

		/**
		 * Appends Next, whose start must be this path's end; an empty path takes Next's start instead. A same-type
		 * same-radius primitive merges into the last one and zero-length primitives are dropped.
		 */
		UE_API void Append(const FArcPath& Next);
	};
}

#undef UE_API
