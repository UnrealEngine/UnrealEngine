// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "Math/GuardedInt.h"
#include "Templates/TypeHash.h"
#include "VerseVM/VVMInt.h"
#include "VerseVM/VVMRational.h"

namespace Verse
{

inline VFloat VInt::ConvertToFloat() const
{
	if (IsInt32())
	{
		return VFloat(AsInt32());
	}

	return StaticCast<VHeapInt>().ConvertToFloat();
}

inline VInt VInt::Add(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	if (Lhs.IsInt32() && Rhs.IsInt32())
	{
		const int64 Result64 = static_cast<int64>(Lhs.AsInt32()) + static_cast<int64>(Rhs.AsInt32());
		return VInt(Context, Result64);
	}
	else
	{
		return VInt::AddSlowPath(Context, Lhs, Rhs);
	}
}
inline VInt VInt::Sub(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	if (Lhs.IsInt32() && Rhs.IsInt32())
	{
		const int64 Result64 = static_cast<int64>(Lhs.AsInt32()) - static_cast<int64>(Rhs.AsInt32());
		return VInt(Context, Result64);
	}
	else
	{
		return VInt::SubSlowPath(Context, Lhs, Rhs);
	}
}
inline VInt VInt::Mul(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	if (Lhs.IsInt32() && Rhs.IsInt32())
	{
		const int64 Result64 = static_cast<int64>(Lhs.AsInt32()) * static_cast<int64>(Rhs.AsInt32());
		return VInt(Context, Result64);
	}
	else
	{
		return VInt::MulSlowPath(Context, Lhs, Rhs);
	}
}
inline VInt VInt::Div(FAllocationContext Context, VInt Lhs, VInt Rhs, bool* bOutHasNonZeroRemainder /*= nullptr*/)
{
	checkf(!Rhs.IsZero(), TEXT("Division by 0 is undefined!"));
	if (Lhs.IsInt32() && Rhs.IsInt32())
	{
		if (Rhs.AsInt32() == -1 && Lhs.AsInt32() == INT32_MIN)
		{
			if (bOutHasNonZeroRemainder)
			{
				*bOutHasNonZeroRemainder = false;
			}
			return VInt(Context, int64(INT32_MAX) + 1);
		}
		const int32 Lhs32 = Lhs.AsInt32();
		const int32 Rhs32 = Rhs.AsInt32();
		const int32 Result32 = Lhs32 / Rhs32;
		if (bOutHasNonZeroRemainder)
		{
			*bOutHasNonZeroRemainder = (Lhs32 != Rhs32 * Result32);
		}
		return VInt(Result32);
	}
	else
	{
		return VInt::DivSlowPath(Context, Lhs, Rhs, bOutHasNonZeroRemainder);
	}
}
inline VInt VInt::Mod(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	checkf(!Rhs.IsZero(), TEXT("Division by 0 is undefined!"));
	if (Lhs.IsInt32() && Rhs.IsInt32())
	{
		if (Rhs.AsInt32() == -1 || Rhs.AsInt32() == 1)
		{
			return VInt(0);
		}
		const int32 Result32 = Lhs.AsInt32() % Rhs.AsInt32();
		return VInt(Result32);
	}
	else
	{
		return VInt::ModSlowPath(Context, Lhs, Rhs);
	}
}
inline VInt VInt::Neg(FAllocationContext Context, VInt x)
{
	if (x.IsInt32())
	{
		const int64 r64 = static_cast<int64>(x.AsInt32());
		return VInt(Context, -r64);
	}
	return VInt::NegSlowPath(Context, x);
}
inline VInt VInt::Abs(FAllocationContext Context, VInt x)
{
	if (x.IsInt32())
	{
		const int64 r64 = static_cast<int64>(x.AsInt32());
		return VInt(Context, r64 < 0 ? -r64 : r64);
	}
	return VInt::AbsSlowPath(Context, x);
}

inline VInt VInt::BitAnd(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	if (Lhs.IsInt32() && Rhs.IsInt32())
	{
		return VInt(static_cast<int32>(Lhs.AsInt32() & Rhs.AsInt32()));
	}
	return VInt::BitAndSlowPath(Context, Lhs, Rhs);
}

inline VInt VInt::BitOr(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	if (Lhs.IsInt32() && Rhs.IsInt32())
	{
		return VInt(static_cast<int32>(Lhs.AsInt32() | Rhs.AsInt32()));
	}
	return VInt::BitOrSlowPath(Context, Lhs, Rhs);
}

inline VInt VInt::BitXor(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	if (Lhs.IsInt32() && Rhs.IsInt32())
	{
		return VInt(static_cast<int32>(Lhs.AsInt32() ^ Rhs.AsInt32()));
	}
	return VInt::BitXorSlowPath(Context, Lhs, Rhs);
}

inline VInt VInt::BitNot(FAllocationContext Context, VInt N)
{
	if (N.IsInt32())
	{
		return VInt(static_cast<int32>(~N.AsInt32()));
	}
	if (N.IsInt64())
	{
		return VInt(Context, ~N.AsInt64());
	}
	VHeapInt& NHeap = N.StaticCast<VHeapInt>();
	return VInt(*VHeapInt::BitNot(Context, NHeap));
}

inline bool VInt::BitShiftLeft(FAllocationContext Context, VInt Lhs, VInt Count, VInt& OutResult)
{
	checkSlow(!Count.IsNegative());
	if (Lhs.IsInt32() && Count.IsInt32() && Count.AsInt32() < 32)
	{
		OutResult = VInt(Context, static_cast<int64>(Lhs.AsInt32()) << Count.AsInt32());
		return true;
	}
	return VInt::BitShiftLeftSlowPath(Context, Lhs, Count, OutResult);
}

inline VInt VInt::BitShiftRight(FAllocationContext Context, VInt Lhs, VInt Count)
{
	checkSlow(!Count.IsNegative());
	if (Lhs.IsInt32() && Count.IsInt32())
	{
		// Shifting an int32 by >= 32 is UB; any count >= 31 already yields the sign fill (0 or -1), so clamping is exact.
		return VInt(static_cast<int32>(Lhs.AsInt32() >> FMath::Min(Count.AsInt32(), 31)));
	}
	return VInt::BitShiftRightSlowPath(Context, Lhs, Count);
}

inline bool VInt::Eq(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	if (Lhs.IsInt32() && Rhs.IsInt32())
	{
		return Lhs.AsInt32() == Rhs.AsInt32();
	}
	else
	{
		return VInt::EqSlowPath(Context, Lhs, Rhs);
	}
}

inline bool VInt::Eq(FAllocationContext Context, VInt Lhs, VValue Rhs)
{
	if (Rhs.IsInt())
	{
		return VInt::Eq(Context, Lhs, Rhs.AsInt());
	}
	else if (VRational* RhsRational = Rhs.DynamicCast<VRational>())
	{
		return VRational::Eq(Context, *RhsRational, Lhs);
	}
	return false;
}

inline bool VInt::Lt(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	if (Lhs.IsInt32() && Rhs.IsInt32())
	{
		return Lhs.AsInt32() < Rhs.AsInt32();
	}
	return VInt::LtSlowPath(Context, Lhs, Rhs);
}

inline bool VInt::Gt(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	if (Lhs.IsInt32() && Rhs.IsInt32())
	{
		return Lhs.AsInt32() > Rhs.AsInt32();
	}
	return VInt::GtSlowPath(Context, Lhs, Rhs);
}

inline bool VInt::Lte(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	if (Lhs.IsInt32() && Rhs.IsInt32())
	{
		return Lhs.AsInt32() <= Rhs.AsInt32();
	}
	return VInt::LteSlowPath(Context, Lhs, Rhs);
}

inline bool VInt::Gte(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	if (Lhs.IsInt32() && Rhs.IsInt32())
	{
		return Lhs.AsInt32() >= Rhs.AsInt32();
	}
	return VInt::GteSlowPath(Context, Lhs, Rhs);
}

inline VInt VInt::AddSlowPath(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	if (Lhs.IsInt64() && Rhs.IsInt64())
	{
		const int64 Lhs64 = Lhs.AsInt64();
		const int64 Rhs64 = Rhs.AsInt64();
		FGuardedInt64 Result = FGuardedInt64(Lhs64) + FGuardedInt64(Rhs64);
		if (Result.IsValid())
		{
			return VInt(Context, Result.GetChecked());
		}
	}

	VHeapInt& LhsHeapInt = VInt::AsHeapInt(Context, Lhs);
	VHeapInt& RhsHeapInt = VInt::AsHeapInt(Context, Rhs);
	return VInt(*VHeapInt::Add(Context, LhsHeapInt, RhsHeapInt));
}

inline VInt VInt::SubSlowPath(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	if (Lhs.IsInt64() && Rhs.IsInt64())
	{
		const int64 Lhs64 = Lhs.AsInt64();
		const int64 Rhs64 = Rhs.AsInt64();
		FGuardedInt64 Result = FGuardedInt64(Lhs64) - FGuardedInt64(Rhs64);
		if (Result.IsValid())
		{
			return VInt(Context, Result.GetChecked());
		}
	}
	VHeapInt& LhsHeapInt = VInt::AsHeapInt(Context, Lhs);
	VHeapInt& RhsHeapInt = VInt::AsHeapInt(Context, Rhs);
	return VInt(*VHeapInt::Sub(Context, LhsHeapInt, RhsHeapInt));
}

inline VInt VInt::MulSlowPath(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	if (Lhs.IsInt64() && Rhs.IsInt64())
	{
		const int64 Lhs64 = Lhs.AsInt64();
		const int64 Rhs64 = Rhs.AsInt64();
		FGuardedInt64 Result = FGuardedInt64(Lhs64) * FGuardedInt64(Rhs64);
		if (Result.IsValid())
		{
			return VInt(Context, Result.GetChecked());
		}
	}
	VHeapInt& LhsHeapInt = VInt::AsHeapInt(Context, Lhs);
	VHeapInt& RhsHeapInt = VInt::AsHeapInt(Context, Rhs);
	return VInt(*VHeapInt::Multiply(Context, LhsHeapInt, RhsHeapInt));
}

inline VInt VInt::DivSlowPath(FAllocationContext Context, VInt Lhs, VInt Rhs, bool* bOutHasNonZeroRemainder)
{
	if (Lhs.IsInt64() && Rhs.IsInt64())
	{
		const int64 Lhs64 = Lhs.AsInt64();
		const int64 Rhs64 = Rhs.AsInt64();
		FGuardedInt64 Result = FGuardedInt64(Lhs64) / FGuardedInt64(Rhs64);
		if (Result.IsValid())
		{
			if (bOutHasNonZeroRemainder)
			{
				*bOutHasNonZeroRemainder = (Lhs64 != Rhs64 * Result.GetChecked());
			}
			return VInt(Context, Result.GetChecked());
		}
	}
	VHeapInt& LhsHeapInt = VInt::AsHeapInt(Context, Lhs);
	VHeapInt& RhsHeapInt = VInt::AsHeapInt(Context, Rhs);
	return VInt(*VHeapInt::Divide(Context, LhsHeapInt, RhsHeapInt, bOutHasNonZeroRemainder));
}

inline VInt VInt::ModSlowPath(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	if (Lhs.IsInt64() && Rhs.IsInt64())
	{
		const int64 Lhs64 = Lhs.AsInt64();
		const int64 Rhs64 = Rhs.AsInt64();
		FGuardedInt64 Result = FGuardedInt64(Lhs64) % FGuardedInt64(Rhs64);
		if (Result.IsValid())
		{
			return VInt(Context, Result.GetChecked());
		}
	}
	VHeapInt& LhsHeapInt = VInt::AsHeapInt(Context, Lhs);
	VHeapInt& RhsHeapInt = VInt::AsHeapInt(Context, Rhs);
	return VInt(*VHeapInt::Modulo(Context, LhsHeapInt, RhsHeapInt));
}

inline bool VInt::EqSlowPath(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	// TODO: To compare an inline int to a heap int, we have to allocate a heap int... this should be fixed somehow
	VHeapInt& LhsHeapInt = VInt::AsHeapInt(FAllocationContext(Context), Lhs);
	VHeapInt& RhsHeapInt = VInt::AsHeapInt(FAllocationContext(Context), Rhs);
	return VHeapInt::Equals(LhsHeapInt, RhsHeapInt);
}

inline VInt VInt::NegSlowPath(FAllocationContext Context, VInt N)
{
	VHeapInt& NHeap = N.StaticCast<VHeapInt>();
	return VInt(*VHeapInt::UnaryMinus(Context, NHeap));
}

inline VInt VInt::AbsSlowPath(FAllocationContext Context, VInt N)
{
	VHeapInt& NHeap = N.StaticCast<VHeapInt>();
	return VInt(NHeap.GetSign() ? *VHeapInt::UnaryMinus(Context, NHeap) : NHeap);
}

inline VInt VInt::BitAndSlowPath(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	if (Lhs.IsInt64() && Rhs.IsInt64()) // Medium path to handle  > int32 && < int64
	{
		return VInt(Context, Lhs.AsInt64() & Rhs.AsInt64());
	}
	VHeapInt& LhsHeap = VInt::AsHeapInt(Context, Lhs);
	VHeapInt& RhsHeap = VInt::AsHeapInt(Context, Rhs);
	return VInt(*VHeapInt::BitAnd(Context, LhsHeap, RhsHeap));
}

inline VInt VInt::BitOrSlowPath(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	if (Lhs.IsInt64() && Rhs.IsInt64()) // Medium path to handle  > int32 && < int64
	{
		return VInt(Context, Lhs.AsInt64() | Rhs.AsInt64());
	}
	VHeapInt& LhsHeap = VInt::AsHeapInt(Context, Lhs);
	VHeapInt& RhsHeap = VInt::AsHeapInt(Context, Rhs);
	return VInt(*VHeapInt::BitOr(Context, LhsHeap, RhsHeap));
}

inline VInt VInt::BitXorSlowPath(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	if (Lhs.IsInt64() && Rhs.IsInt64()) // Medium path to handle  > int32 && < int64
	{
		return VInt(Context, Lhs.AsInt64() ^ Rhs.AsInt64());
	}
	VHeapInt& LhsHeap = VInt::AsHeapInt(Context, Lhs);
	VHeapInt& RhsHeap = VInt::AsHeapInt(Context, Rhs);
	return VInt(*VHeapInt::BitXor(Context, LhsHeap, RhsHeap));
}

inline bool VInt::BitShiftLeftSlowPath(FAllocationContext Context, VInt Lhs, VInt Count, VInt& OutResult)
{
	if (Lhs.IsZero())
	{
		OutResult = Lhs;
		return true;
	}
	if (!Count.IsInt64())
	{
		return false;
	}

	const uint64 Shift = static_cast<uint64>(Count.AsInt64());
	if (Lhs.IsInt64() && Shift < 64) // Medium path to handle  > int32 && < int64
	{
		const int64 Lhs64 = Lhs.AsInt64();
		if (Lhs64 <= (TNumericLimits<int64>::Max() >> Shift) && Lhs64 >= -(TNumericLimits<int64>::Max() >> Shift) - 1)
		{
			OutResult = VInt(Context, Lhs64 << Shift);
			return true;
		}
	}
	VHeapInt& LhsHeap = VInt::AsHeapInt(Context, Lhs);
	if (Shift > VHeapInt::MaxLengthBits - LhsHeap.GetMagnitudeBits())
	{
		return false;
	}
	OutResult = VInt(*VHeapInt::BitShiftLeft(Context, LhsHeap, static_cast<uint32>(Shift)));
	return true;
}

inline VInt VInt::BitShiftRightSlowPath(FAllocationContext Context, VInt Lhs, VInt Count)
{
	// A count beyond int64 shifts out every bit.
	const uint64 Shift = Count.IsInt64() ? static_cast<uint64>(Count.AsInt64()) : TNumericLimits<uint64>::Max();
	if (Lhs.IsInt64()) // Medium path to handle  > int32 && < int64
	{
		// Same as the int32 fast path: a count >= 64 is UB, and 63 already yields the sign fill.
		return VInt(Context, Lhs.AsInt64() >> FMath::Min<uint64>(Shift, 63));
	}
	VHeapInt& LhsHeap = Lhs.StaticCast<VHeapInt>();
	if (Shift >= LhsHeap.GetMagnitudeBits())
	{
		return VInt(LhsHeap.GetSign() ? -1 : 0);
	}
	return VInt(*VHeapInt::BitShiftRight(Context, LhsHeap, static_cast<uint32>(Shift)));
}

inline bool VInt::LtSlowPath(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	VHeapInt& LhsHeap = VInt::AsHeapInt(Context, Lhs);
	VHeapInt& RhsHeap = VInt::AsHeapInt(Context, Rhs);
	return VHeapInt::Compare(LhsHeap, RhsHeap) == VHeapInt::ComparisonResult::LessThan;
}

inline bool VInt::GtSlowPath(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	VHeapInt& LhsHeap = VInt::AsHeapInt(Context, Lhs);
	VHeapInt& RhsHeap = VInt::AsHeapInt(Context, Rhs);
	return VHeapInt::Compare(LhsHeap, RhsHeap) == VHeapInt::ComparisonResult::GreaterThan;
}

inline bool VInt::LteSlowPath(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	VHeapInt& LhsHeap = VInt::AsHeapInt(Context, Lhs);
	VHeapInt& RhsHeap = VInt::AsHeapInt(Context, Rhs);
	const VHeapInt::ComparisonResult Result = VHeapInt::Compare(LhsHeap, RhsHeap);
	return Result == VHeapInt::ComparisonResult::LessThan || Result == VHeapInt::ComparisonResult::Equal;
}

inline bool VInt::GteSlowPath(FAllocationContext Context, VInt Lhs, VInt Rhs)
{
	VHeapInt& LhsHeap = VInt::AsHeapInt(Context, Lhs);
	VHeapInt& RhsHeap = VInt::AsHeapInt(Context, Rhs);
	const VHeapInt::ComparisonResult Result = VHeapInt::Compare(LhsHeap, RhsHeap);
	return Result == VHeapInt::ComparisonResult::GreaterThan || Result == VHeapInt::ComparisonResult::Equal;
}

inline VHeapInt& VInt::AsHeapInt(FAllocationContext Context, VInt N)
{
	return N.IsInt32()
			 ? VHeapInt::FromInt64(Context, N.AsInt32())
			 : N.StaticCast<VHeapInt>();
}

inline bool VInt::IsInt64() const
{
	if (IsInt32())
	{
		return true;
	}
	if (VHeapInt* HeapInt = DynamicCast<VHeapInt>())
	{
		return HeapInt->IsInt64();
	}
	return false;
}

inline int64 VInt::AsInt64() const
{
	if (IsInt32())
	{
		return static_cast<int64>(AsInt32());
	}
	else
	{
		checkSlow(IsInt64());
		return StaticCast<VHeapInt>().AsInt64();
	}
}

inline bool VInt::IsUint32() const
{
	if (IsInt64())
	{
		int64 I64 = AsInt64();
		return I64 >= 0 && static_cast<uint64>(I64) <= static_cast<uint64>(std::numeric_limits<uint32>::max());
	}

	return false;
}

inline uint32 VInt::AsUint32() const
{
	checkSlow(IsUint32());
	return static_cast<uint32>(AsInt64());
}

inline bool VInt::IsUint64() const
{
	if (IsInt32())
	{
		return AsInt32() >= 0;
	}
	if (VHeapInt* HeapInt = DynamicCast<VHeapInt>())
	{
		return HeapInt->IsUint64();
	}
	return false;
}

inline uint64 VInt::AsUint64() const
{
	checkSlow(IsUint64());
	if (IsInt32())
	{
		return static_cast<uint64>(AsInt32());
	}
	return StaticCast<VHeapInt>().AsUint64();
}

AUTORTFM_OPEN inline uint32 GetTypeHash(VInt Int)
{
	if (Int.IsInt32())
	{
		return ::GetTypeHash(Int.AsInt32());
	}
	if (Int.IsInt64())
	{
		return ::GetTypeHash(Int.AsInt64());
	}
	return GetTypeHash(Int.StaticCast<VHeapInt>());
}
} // namespace Verse
#endif // WITH_VERSE_VM
