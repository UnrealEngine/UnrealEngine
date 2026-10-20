// Copyright Epic Games, Inc. All Rights Reserved.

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
	Out = FMath::Lerp(From, To, float(Context.Factor));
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

/** State stream function to interpolate in between 2 values given a state stream context - snap to target */
template <typename Type>
FORCEINLINE typename TEnableIf<!Private::THasMathLerp<Type>::value && !Private::THasInterpolatedMembers<Type>::value, void>::Type StateStreamInterpolate(const FStateStreamInterpolateContext& Context, Type& Out, const Type& From, const Type& To)
{
	Out = To;
}

FORCEINLINE void StateStreamInterpolate(const FStateStreamInterpolateContext& Context, FTransform& Out, const FTransform& From, const FTransform& To)
{
	Out.Blend(From, To, float(Context.Factor));
}

FORCEINLINE void StateStreamInterpolate(const FStateStreamInterpolateContext& Context, FMatrix& Out, const FMatrix& From, const FMatrix& To)
{
	// Endpoint shortcut BEFORE the expensive decompose: a factor at/beyond the ends is a plain copy.
	// (FTransform::Blend has its own endpoint check, but only after both matrices were decomposed.)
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

	FTransform FromTransform(From), ToTransform(To), OutTransform;

	StateStreamInterpolate(Context, OutTransform, FromTransform, ToTransform);
	Out = OutTransform.ToMatrixWithScale();
}

FORCEINLINE void StateStreamInterpolate(const FStateStreamInterpolateContext& Context, FMatrix44f& Out, const FMatrix44f& From, const FMatrix44f& To)
{
	// Endpoint shortcut BEFORE the double-precision conversion + decompose (per bone per frame on
	// skeletal components - this is the hottest interpolation path).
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

	const FMatrix FromMatrix = FMatrix(From);
	const FMatrix ToMatrix = FMatrix(To);

	FTransform FromTransform(FromMatrix),  ToTransform(ToMatrix), OutTransform;

	StateStreamInterpolate(Context, OutTransform, FromTransform, ToTransform);
	Out = FMatrix44f(OutTransform.ToMatrixWithScale());
}

/** Linear (element-wise) matrix interpolation - the opt-in fast path for high-volume matrix arrays
 *  (skeletal bone palettes). NOT a rigid interpolation: the rotation part travels the chord between
 *  the two orientations, giving a transient uniform scale dip of ~(1-cos(theta/2)) for a theta
 *  rotation delta between the endpoints - O(theta^2), far below what linear blend skinning itself
 *  introduces mixing different bones' matrices (6 deg/tick -> 0.14%). Translation is exact and the
 *  endpoints are exact. Do NOT use it for standalone transforms that can rotate a lot between two
 *  ticks (the decompose+blend StateStreamInterpolate specialization above stays correct there); a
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

	// cos^2(11.5 deg): per-axis rotation-delta gate for skipping the length restoration.
	constexpr float MinCosSqForLinear = 0.9605f;

	Out.SetNum(NumElements);
	const VectorRegister4Float FactorVector = VectorSetFloat1(Factor);
	for (int32 ElementIndex = 0; ElementIndex < NumElements; ++ElementIndex)
	{
		const FMatrix44f& FromMatrix = From[ElementIndex];
		const FMatrix44f& ToMatrix = To[ElementIndex];
		FMatrix44f& OutMatrix = Out[ElementIndex];

		float FromLenSq[3], ToLenSq[3];
		bool bSmallDelta = true;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const float* F = FromMatrix.M[Axis];
			const float* T = ToMatrix.M[Axis];
			FromLenSq[Axis] = F[0] * F[0] + F[1] * F[1] + F[2] * F[2];
			ToLenSq[Axis] = T[0] * T[0] + T[1] * T[1] + T[2] * T[2];
			const float AxisDot = F[0] * T[0] + F[1] * T[1] + F[2] * T[2];
			bSmallDelta &= AxisDot > 0.0f && AxisDot * AxisDot >= MinCosSqForLinear * FromLenSq[Axis] * ToLenSq[Axis];
		}

		// Both regimes start from the element-wise lerp: translation exact, shear preserved, and for
		// identical endpoints the output is bit-identical to them.
		for (int32 RowIndex = 0; RowIndex < 4; ++RowIndex)
		{
			const VectorRegister4Float FromRow = VectorLoad(&FromMatrix.M[RowIndex][0]);
			const VectorRegister4Float ToRow = VectorLoad(&ToMatrix.M[RowIndex][0]);
			VectorStore(VectorMultiplyAdd(VectorSubtract(ToRow, FromRow), FactorVector, FromRow), &OutMatrix.M[RowIndex][0]);
		}
		if (bSmallDelta)
		{
			continue;
		}

		// Large rotation delta: restore each axis to its interpolated endpoint length. A collapsed
		// axis (rotation delta near 180 deg in one tick) is left on the chord - any reconstruction
		// there is as arbitrary as the collapse, and it lasts at most the sub-frames of one tick.
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			float* O = OutMatrix.M[Axis];
			const float LenSq = O[0] * O[0] + O[1] * O[1] + O[2] * O[2];
			const float TargetLen = FMath::Lerp(FMath::Sqrt(FromLenSq[Axis]), FMath::Sqrt(ToLenSq[Axis]), Factor);
			if (LenSq > FMath::Square(TargetLen * 0.25f) && LenSq > 0.0f)
			{
				const float AxisScale = TargetLen * FMath::InvSqrt(LenSq);
				O[0] *= AxisScale;
				O[1] *= AxisScale;
				O[2] *= AxisScale;
			}
		}
	}
}

FORCEINLINE void StateStreamInterpolate(const FStateStreamInterpolateContext& Context, FBoxSphereBounds& Out, const FBoxSphereBounds& From, const FBoxSphereBounds& To)
{
	StateStreamInterpolate(Context, Out.Origin, From.Origin, To.Origin);
	StateStreamInterpolate(Context, Out.BoxExtent, From.BoxExtent, To.BoxExtent);
	StateStreamInterpolate(Context, Out.SphereRadius, From.SphereRadius, To.SphereRadius);
}

template<typename Type>
FORCEINLINE void StateStreamInterpolate(const FStateStreamInterpolateContext& Context, TArray<Type>& Out, const TArray<Type>& From, const TArray<Type>& To)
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

}

