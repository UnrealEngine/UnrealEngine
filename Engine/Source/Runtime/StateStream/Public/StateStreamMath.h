// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/BoxSphereBounds.h"
#include "Math/VectorRegister.h"

#include <tuple>
#include <type_traits>

namespace UE::StateStream
{

/** State stream context to be used for interpolation */
struct FStateStreamInterpolateContext
{
	double Factor = 0;
};

namespace Private
{

/** Helper struct to check if we can or not use the base FMath::Lerp on our type. Integral (bool included) and
 *  enum types are excluded although their arithmetic compiles: a lerp truncates them, wraps unsigned deltas,
 *  or produces values that are not enumerators, so they snap to the target instead. */
template <typename T, typename = void>
struct THasMathLerp : std::false_type {};

template <typename T>
struct THasMathLerp<T, std::void_t<
	decltype(std::declval<T>() + std::declval<T>()),
	decltype(std::declval<T>() - std::declval<T>()),
	decltype(std::declval<T>() * 0.0f)
>> : std::bool_constant<!std::is_integral_v<T> && !std::is_enum_v<T>> {};

/** Helper struct to check if a type has a Tie() member function */
template <typename T, typename = void>
struct THasInterpolatedMembers : std::false_type {};

template <typename T>
struct THasInterpolatedMembers<T, std::void_t<decltype(std::declval<T>().GetInterpolatedMembers())>> : std::true_type {};

/** Double-precision types, which blend with the double factor: a float factor (0.50000001 rounds to 0.5) moves a position far from
 *  the world origin off the double matrix placing the same primitive (0.1 unit at 1e7) */
template <typename T>
inline constexpr bool bBlendsWithDouble = std::is_same_v<T, double> || std::is_same_v<T, FVector> || std::is_same_v<T, FVector2D>
	|| std::is_same_v<T, FVector4>;

/** Helper to iterate 3 tuples in lockstep and call a function on each element */
template<typename Func, typename TupleOut, typename TupleFrom, typename TupleTo, size_t... I>
FORCEINLINE void ForEachMemberImpl(TupleOut&& O, TupleFrom&& F, TupleTo&& T, Func&& Fn, std::index_sequence<I...>)
{
	(Fn(std::get<I>(O), std::get<I>(F), std::get<I>(T)), ...);
}

}

template<typename Func, typename TupleOut, typename TupleFrom, typename TupleTo>
FORCEINLINE void ForEachMember(TupleOut&& O, TupleFrom&& F, TupleTo&& T, Func&& Fn)
{
	constexpr auto Size = std::tuple_size_v<std::decay_t<TupleOut>>;
	Private::ForEachMemberImpl(Forward<TupleOut>(O), Forward<TupleFrom>(F), Forward<TupleTo>(T),
		Forward<Func>(Fn), std::make_index_sequence<Size>{});
}

template <typename Type>
FORCEINLINE typename TEnableIf<Private::THasMathLerp<Type>::value, void>::Type StateStreamInterpolate(const FStateStreamInterpolateContext& Context, Type& Out, const Type& From, const Type& To)
{
	// Blend factor is stored as double; cast to float so float-typed members (e.g. FVector2f)
	// interpolate via operator*(float) instead of operator*(double), which would narrow to float.
	if constexpr (Private::bBlendsWithDouble<Type>)
	{
		Out = FMath::Lerp(From, To, Context.Factor);
	}
	else
	{
		Out = FMath::Lerp(From, To, float(Context.Factor));
	}
}

/** State stream function to interpolate in between 2 values given a state stream context - per-member interpolation via GetInterpolatedMembers() */
template <typename Type>
FORCEINLINE typename TEnableIf<!Private::THasMathLerp<Type>::value && Private::THasInterpolatedMembers<Type>::value, void>::Type StateStreamInterpolate(const FStateStreamInterpolateContext& Context, Type& Out, const Type& From, const Type& To)
{
	// Snap all members to the target first, then overwrite the interpolated ones. Members NOT listed
	// in GetInterpolatedMembers() (e.g. discrete selectors / previous-frame values) are not visited by
	// ForEachMember, so without this base copy they would retain Out's stale value instead of snapping.
	Out = To;
	ForEachMember(Out.GetInterpolatedMembers(), From.GetInterpolatedMembers(), To.GetInterpolatedMembers(),
		[&Context](auto& O, const auto& F, const auto& T)
		{
			StateStreamInterpolate(Context, O, F, T);
		});
}

/** What the StateStreamInterpolate overloads that only snap to the target return, and no other: a consumer tells by it the
 *  types nothing blends (CSnapsValues), and shows their values from the ticks with no copy */
struct FSnappedTargetValue
{
};

/** State stream function to interpolate in between 2 values given a state stream context - snap to target */
template <typename Type>
FORCEINLINE typename TEnableIf<!Private::THasMathLerp<Type>::value && !Private::THasInterpolatedMembers<Type>::value, FSnappedTargetValue>::Type StateStreamInterpolate(const FStateStreamInterpolateContext& Context, Type& Out, const Type& From, const Type& To)
{
	Out = To;
	return FSnappedTargetValue();
}

namespace Private
{
	/** Whether the StateStreamInterpolate overload Type resolves to only snaps to the target (see CSnapsValues) */
	template<typename Type>
	inline constexpr bool bSnapsToTarget = std::is_same_v<decltype(StateStreamInterpolate(std::declval<const FStateStreamInterpolateContext&>(),
		std::declval<Type&>(), std::declval<const Type&>(), std::declval<const Type&>())), FSnappedTargetValue>;
}

FORCEINLINE void StateStreamInterpolate(const FStateStreamInterpolateContext& Context, FTransform& Out, const FTransform& From, const FTransform& To)
{
	Out.Blend(From, To, float(Context.Factor));
}

namespace Private
{
	/** One matrix of StateStreamInterpolateAdaptive below, for a factor strictly between 0 and 1: the element-wise lerp,
	 *  plus a per-axis length restoration once the endpoints' rotation delta is large enough for the chord's shrink to
	 *  show. Returns the largest axis stretch applied: 1 for the plain lerp, which moves every point on the straight line
	 *  between its two positions; above 1, points moved off that line toward the arc. */
	template<typename RealType>
	FORCEINLINE RealType InterpolateMatrixAdaptive(UE::Math::TMatrix<RealType>& Out, const UE::Math::TMatrix<RealType>& From,
		const UE::Math::TMatrix<RealType>& To, const RealType Factor)
	{
		// cos^2(11.5 deg): per-axis rotation-delta gate for skipping the length restoration
		constexpr RealType MinCosSqForLinear = RealType(0.9605);

		RealType FromLenSq[3], ToLenSq[3];
		bool bSmallDelta = true;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const RealType* F = From.M[Axis];
			const RealType* T = To.M[Axis];
			FromLenSq[Axis] = F[0] * F[0] + F[1] * F[1] + F[2] * F[2];
			ToLenSq[Axis] = T[0] * T[0] + T[1] * T[1] + T[2] * T[2];
			const RealType AxisDot = F[0] * T[0] + F[1] * T[1] + F[2] * T[2];
			bSmallDelta &= AxisDot > RealType(0) && AxisDot * AxisDot >= MinCosSqForLinear * FromLenSq[Axis] * ToLenSq[Axis];
		}

		// Both regimes start from the element-wise lerp: translation exact, shear preserved, and for identical endpoints the
		// output is bit-identical to them
		const auto FactorVector = MakeVectorRegister(Factor, Factor, Factor, Factor);
		for (int32 RowIndex = 0; RowIndex < 4; ++RowIndex)
		{
			const auto FromRow = VectorLoad(&From.M[RowIndex][0]);
			const auto ToRow = VectorLoad(&To.M[RowIndex][0]);
			VectorStore(VectorMultiplyAdd(VectorSubtract(ToRow, FromRow), FactorVector, FromRow), &Out.M[RowIndex][0]);
		}
		if (bSmallDelta)
		{
			return RealType(1);
		}

		// Large rotation delta: restore each axis to its interpolated endpoint length. A collapsed axis (rotation delta near
		// 180 deg in one tick) is left on the chord: any reconstruction there is as arbitrary as the collapse, and it lasts
		// at most the sub-frames of one tick
		RealType MaxAxisScale = RealType(1);
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			RealType* O = Out.M[Axis];
			const RealType LenSq = O[0] * O[0] + O[1] * O[1] + O[2] * O[2];
			const RealType TargetLen = FMath::Lerp(FMath::Sqrt(FromLenSq[Axis]), FMath::Sqrt(ToLenSq[Axis]), Factor);
			if (LenSq > FMath::Square(TargetLen * RealType(0.25)) && LenSq > RealType(0))
			{
				const RealType AxisScale = TargetLen * FMath::InvSqrt(LenSq);
				O[0] *= AxisScale;
				O[1] *= AxisScale;
				O[2] *= AxisScale;
				MaxAxisScale = FMath::Max(MaxAxisScale, AxisScale);
			}
		}
		return MaxAxisScale;
	}
}

/** Matrices, double or float, blend adaptively (see StateStreamInterpolateAdaptive): no decompose, so far cheaper, and
 *  shear is kept. A component whose transform can rotate a lot between two ticks and needs a rigid blend opts into
 *  Private::InterpolateMatrixDecomposed from its own StateStreamInterpolate overload. */
FORCEINLINE void StateStreamInterpolate(const FStateStreamInterpolateContext& Context, FMatrix& Out, const FMatrix& From, const FMatrix& To)
{
	if (Context.Factor <= 0.0)
	{
		Out = From;
		return;
	}
	if (Context.Factor >= 1.0)
	{
		Out = To;
		return;
	}
	Private::InterpolateMatrixAdaptive(Out, From, To, Context.Factor);
}

namespace Private
{
	/** Rigid matrix blend: decomposes both endpoints, blends rotation, translation and scale, and recomposes */
	FORCEINLINE void InterpolateMatrixDecomposed(FMatrix& Out, const FMatrix& From, const FMatrix& To, const double Factor)
	{
		// Endpoint shortcut BEFORE the expensive decompose: a factor at/beyond the ends is a plain copy.
		// (FTransform::Blend has its own endpoint check, but only after both matrices were decomposed.)
		if (Factor <= 0.0)
		{
			Out = From;
			return;
		}
		if (Factor >= 1.0)
		{
			Out = To;
			return;
		}

		FTransform OutTransform;
		OutTransform.Blend(FTransform(From), FTransform(To), float(Factor));
		Out = OutTransform.ToMatrixWithScale();
	}
}

FORCEINLINE void StateStreamInterpolate(const FStateStreamInterpolateContext& Context, FMatrix44f& Out, const FMatrix44f& From, const FMatrix44f& To)
{
	const float Factor = float(Context.Factor);
	if (Factor <= 0.0f)
	{
		Out = From;
		return;
	}
	if (Factor >= 1.0f)
	{
		Out = To;
		return;
	}
	Private::InterpolateMatrixAdaptive(Out, From, To, Factor);
}

/** Linear (element-wise) matrix interpolation - the opt-in fast path for high-volume matrix arrays
 *  (skeletal bone palettes). NOT a rigid interpolation: the rotation part travels the chord between
 *  the two orientations, giving a transient uniform scale dip of ~(1-cos(theta/2)) for a theta
 *  rotation delta between the endpoints - O(theta^2), far below what linear blend skinning itself
 *  introduces mixing different bones' matrices (6 deg/tick -> 0.14%). Translation is exact and the
 *  endpoints are exact. Do NOT use it for standalone transforms that can rotate a lot between two
 *  ticks (StateStreamInterpolateAdaptive below or Private::InterpolateMatrixDecomposed stay correct there); a
 *  component opts in from its own StateStreamInterpolate overload. Accuracy (including the pinned
 *  large-delta failure mode) is guarded by the StateStream::LinearMatrixLerp LLT test. */
FORCEINLINE void StateStreamInterpolateLinear(const FStateStreamInterpolateContext& Context, FMatrix44f& Out, const FMatrix44f& From, const FMatrix44f& To)
{
	const float Factor = float(Context.Factor);
	if (Factor <= 0.0f)
	{
		Out = From;
		return;
	}
	if (Factor >= 1.0f)
	{
		Out = To;
		return;
	}

	const VectorRegister4Float FactorVector = VectorSetFloat1(Factor);
	for (int32 RowIndex = 0; RowIndex < 4; ++RowIndex)
	{
		const VectorRegister4Float FromRow = VectorLoad(&From.M[RowIndex][0]);
		const VectorRegister4Float ToRow = VectorLoad(&To.M[RowIndex][0]);
		VectorStore(VectorMultiplyAdd(VectorSubtract(ToRow, FromRow), FactorVector, FromRow), &Out.M[RowIndex][0]);
	}
}

FORCEINLINE void StateStreamInterpolateLinear(const FStateStreamInterpolateContext& Context, TArray<FMatrix44f>& Out, const TArray<FMatrix44f>& From, const TArray<FMatrix44f>& To)
{
	const int32 NumElements = To.Num();

	// Element count changed between the ticks (LOD switch mid-window): nothing meaningful to blend.
	if (From.Num() != NumElements)
	{
		Out = To;
		return;
	}

	// Endpoint shortcut: one bulk array copy (same contract as the generic TArray overload).
	const float Factor = float(Context.Factor);
	if (Factor <= 0.0f)
	{
		Out = From;
		return;
	}
	if (Factor >= 1.0f)
	{
		Out = To;
		return;
	}

	Out.SetNum(NumElements);
	const VectorRegister4Float FactorVector = VectorSetFloat1(Factor);
	for (int32 ElementIndex = 0; ElementIndex < NumElements; ++ElementIndex)
	{
		const FMatrix44f& FromMatrix = From[ElementIndex];
		const FMatrix44f& ToMatrix = To[ElementIndex];
		FMatrix44f& OutMatrix = Out[ElementIndex];
		for (int32 RowIndex = 0; RowIndex < 4; ++RowIndex)
		{
			const VectorRegister4Float FromRow = VectorLoad(&FromMatrix.M[RowIndex][0]);
			const VectorRegister4Float ToRow = VectorLoad(&ToMatrix.M[RowIndex][0]);
			VectorStore(VectorMultiplyAdd(VectorSubtract(ToRow, FromRow), FactorVector, FromRow), &OutMatrix.M[RowIndex][0]);
		}
	}
}

/** Adaptive matrix-array interpolation: per element, the element-wise linear (chord) blend above while
 *  the endpoints' rotation delta stays small, plus a per-axis length restoration once the delta is
 *  large enough for the chord's shrink to show. Low game tick rates make large deltas routine -
 *  turn-in-place counter-rotates an entire bone palette by 40-90 degrees in ONE tick, where the raw
 *  chord shrinks the mesh by 1-cos(theta/2) mid-blend (6-30%, a visible full-mesh pulse).
 *
 *  Deliberately NO decompose anywhere: FTransform cannot represent SHEAR, and retargeted skeletons
 *  carry non-uniform scale/shear on bones (e.g. clavicles). A decompose-based blend returns the true
 *  matrix at the endpoints but a shear-flattened one mid-blend, visibly alternating such bones
 *  between two configurations at sub-frame rate - even at rest. Element-wise lerp preserves shear
 *  exactly, and restoring each axis to its interpolated endpoint length removes the chord's only
 *  defect that matters (the shrink); axis directions stay on the chord, whose angle deviates from
 *  the arc by <1.5 deg at a 65 deg delta, transient and endpoint-exact, and lands exactly on the
 *  slerp bisector at mid-blend.
 *
 *  The linear/restore gate is per-axis and SCALE-INVARIANT (squared dot against the product of
 *  squared lengths, encoding cos(11.5 deg) where the shrink crosses ~0.5%), so scaled/sheared bones
 *  with small rotation deltas - every bone at rest - take the plain lerp bit-for-bit.
 *  Guarded by the StateStream::AdaptiveMatrixLerp LLT test. */
FORCEINLINE void StateStreamInterpolateAdaptive(const FStateStreamInterpolateContext& Context, TArray<FMatrix44f>& Out, const TArray<FMatrix44f>& From, const TArray<FMatrix44f>& To)
{
	const int32 NumElements = To.Num();

	// Element count changed between the ticks (LOD switch mid-window): nothing meaningful to blend.
	if (From.Num() != NumElements)
	{
		Out = To;
		return;
	}

	// Endpoint shortcut: one bulk array copy (same contract as the linear array kernel).
	const float Factor = float(Context.Factor);
	if (Factor <= 0.0f)
	{
		Out = From;
		return;
	}
	if (Factor >= 1.0f)
	{
		Out = To;
		return;
	}

	Out.SetNum(NumElements);
	for (int32 ElementIndex = 0; ElementIndex < NumElements; ++ElementIndex)
	{
		Private::InterpolateMatrixAdaptive(Out[ElementIndex], From[ElementIndex], To[ElementIndex], Factor);
	}
}

/** Double bounds blend with the double factor, as a double matrix does: a float factor would move the origin off the matrix's far from
 *  the world origin (0.1 unit at 1e7). */
FORCEINLINE void StateStreamInterpolate(const FStateStreamInterpolateContext& Context, FBoxSphereBounds& Out, const FBoxSphereBounds& From, const FBoxSphereBounds& To)
{
	Out.Origin = FMath::Lerp(From.Origin, To.Origin, Context.Factor);
	Out.BoxExtent = FMath::Lerp(From.BoxExtent, To.BoxExtent, Context.Factor);
	Out.SphereRadius = FMath::Lerp(From.SphereRadius, To.SphereRadius, Context.Factor);
}

/** Whether two bounds differ in any member: origin, box extent or sphere radius */
FORCEINLINE bool HaveBoundsChanged(const FBoxSphereBounds& FromBounds, const FBoxSphereBounds& ToBounds)
{
	return FromBounds.Origin != ToBounds.Origin || FromBounds.BoxExtent != ToBounds.BoxExtent || FromBounds.SphereRadius != ToBounds.SphereRadius;
}

/** Blends a matrix and the world bounds of what it places, for a factor strictly between 0 and 1. The bounds blend on their own, so
 *  they keep their producer's shape (tighter than the transformed local bounds for instances or bones), and cover the geometry the
 *  plain lerp moves in a straight line between its two positions, as long as the geometry is the same at both ends. Two cases move
 *  points out of them, both covered by the local bounds placed at the blended matrix:
 *  - a large rotation within the tick stretches the axes back onto the arc;
 *  - local bounds that differ between the ticks: the geometry changed with the matrix (a mesh shrinking as its scale grows), and the
 *    proxy shows one tick's geometry or the other at the blended matrix, so both ticks' local bounds are placed there.
 *  Required of the caller: geometry that changes between the ticks under the same local bounds (instances moved inside them) is not
 *  blended. Its tick's value is shown as written instead, so these bounds are never asked to cover two different shapes. */
FORCEINLINE void InterpolateBoundedMatrix(const FStateStreamInterpolateContext& Context, FMatrix& OutMatrix, FBoxSphereBounds& OutWorldBounds,
	const FMatrix& FromMatrix, const FMatrix& ToMatrix, const FBoxSphereBounds& FromWorldBounds, const FBoxSphereBounds& ToWorldBounds,
	const FBoxSphereBounds& FromLocalBounds, const FBoxSphereBounds& ToLocalBounds)
{
	StateStreamInterpolate(Context, OutWorldBounds, FromWorldBounds, ToWorldBounds);
	const bool bIsStretched = Private::InterpolateMatrixAdaptive(OutMatrix, FromMatrix, ToMatrix, Context.Factor) > 1.0;
	const bool bLocalBoundsChange = HaveBoundsChanged(FromLocalBounds, ToLocalBounds);
	if (bIsStretched || bLocalBoundsChange)
	{
		// The transformed box covers the geometry exactly; its sphere does not when the blended matrix shears (the sphere scales by
		// the longest axis, a sheared matrix stretches further): the sphere around the union box covers it.
		const FBoxSphereBounds PlacedBounds = bLocalBoundsChange ? FromLocalBounds + ToLocalBounds : ToLocalBounds;
		OutWorldBounds = FBoxSphereBounds((OutWorldBounds + PlacedBounds.TransformBy(OutMatrix)).GetBox());
	}
}

/** An array blends element-wise; an array of elements that only snap snaps whole */
template<typename Type>
FORCEINLINE std::conditional_t<Private::bSnapsToTarget<Type>, FSnappedTargetValue, void> StateStreamInterpolate(const FStateStreamInterpolateContext& Context,
	TArray<Type>& Out, const TArray<Type>& From, const TArray<Type>& To)
{
	if constexpr (Private::bSnapsToTarget<Type>)
	{
		Out = To;
		return FSnappedTargetValue();
	}
	else
	{
	const int32 NumElements = To.Num();

	if (From.Num() != NumElements)
	{
		Out = To;
		return;
	}

	// Endpoint shortcut: bulk-copy the whole array instead of per-element interpolation (for skeletal
	// bone/morph arrays this replaces a decompose+blend per element with one array copy).
	const float Factor = float(Context.Factor);
	if (Factor <= 0.0f)
	{
		Out = From;
		return;
	}
	if (Factor >= 1.0f)
	{
		Out = To;
		return;
	}

	Out.SetNum(NumElements);
	for (int32 ElementIndex = 0; ElementIndex < NumElements; ++ElementIndex)
	{
		StateStreamInterpolate(Context, Out[ElementIndex], From[ElementIndex], To[ElementIndex]);
	}
	}
}

/** State stream function to check if 2 values are equal */
template<typename Type>
FORCEINLINE bool StateStreamEquals(const Type& A, const Type& B)
{
	return A == B;
}

FORCEINLINE bool StateStreamEquals(const FTransform& A, const FTransform& B)
{
	return false;
}

template<typename Type>
FORCEINLINE bool StateStreamEquals(const TArray<Type>& A, const TArray<Type>& B)
{
	const int32 NumElements = B.Num();
	if (A.Num() != NumElements)
	{
		return false;
	}
	for (int32 ElementIndex = 0; ElementIndex < NumElements; ++ElementIndex)
	{
		if (!StateStreamEquals( A[ElementIndex], B[ElementIndex]))
		{
			return false;
		}
	}
	return true;
}

/** A component type nothing blends: the StateStreamInterpolate overload it resolves to only snaps to the target (no lerp, no
 *  DECLARE_COMPONENT_INTERPOLATED_MEMBERS, no overload of its own, or an array of such). Its value between two ticks is the
 *  newer tick's as is, so a consumer frame between ticks copies none of its values: it shows them from the ticks' snapshots,
 *  a value holding memory (an array) allocating nothing. Defined after every overload here, which the lookup must see. */
template<typename ValueType>
concept CSnapsValues = std::is_same_v<decltype(StateStreamInterpolate(std::declval<const FStateStreamInterpolateContext&>(),
	std::declval<ValueType&>(), std::declval<const ValueType&>(), std::declval<const ValueType&>())), FSnappedTargetValue>;

}

