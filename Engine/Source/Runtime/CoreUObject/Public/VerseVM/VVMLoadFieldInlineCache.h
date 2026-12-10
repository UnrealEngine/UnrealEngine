// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "AutoRTFM/Defines.h"
#include "VVMAccessor.h"
#include "VVMCell.h"
#include "VVMContext.h"
#include "VVMGlobalTrivialEmergentTypePtr.h"
#include "VVMValue.h"
#include "VVMWriteBarrier.h"

namespace Verse
{

struct VFunction;

struct AUTORTFM_DISABLE FLoadFieldCacheCase
{
	FLoadFieldCacheCase() = default;
	FLoadFieldCacheCase(const FLoadFieldCacheCase& Other)
		: Kind(Other.Kind)
		, EmergentTypeOffset(Other.EmergentTypeOffset)
	{
		U.Offset = Other.U.Offset;
	}

	FLoadFieldCacheCase& operator=(const FLoadFieldCacheCase& Other)
	{
		Kind = Other.Kind;
		EmergentTypeOffset = Other.EmergentTypeOffset;
		U.Offset = Other.U.Offset;
		return *this;
	}

	enum class EKind : uint8
	{
		Offset,
		ConstantValue,
		ConstantFunction,
		Accessor,
		/// Unbound method for LoadFieldForCall.
		/// It is keyed separately from ConstantFunction.
		Method,
		Invalid
	};

	static FLoadFieldCacheCase Offset(VEmergentType* EmergentType, uint64 Offset)
	{
		FLoadFieldCacheCase Result;
		Result.Kind = EKind::Offset;
		Result.EmergentTypeOffset = FHeap::EmergentTypePtrToOffset(EmergentType);
		Result.U.Offset = Offset;
		return Result;
	}

	static FLoadFieldCacheCase Constant(VEmergentType* EmergentType, VValue Value)
	{
		FLoadFieldCacheCase Result;
		Result.Kind = EKind::ConstantValue;
		Result.EmergentTypeOffset = FHeap::EmergentTypePtrToOffset(EmergentType);
		Result.U.Value = Value;
		return Result;
	}

	static FLoadFieldCacheCase Function(VEmergentType* EmergentType, VFunction* Function)
	{
		FLoadFieldCacheCase Result;
		Result.Kind = EKind::ConstantFunction;
		Result.EmergentTypeOffset = FHeap::EmergentTypePtrToOffset(EmergentType);
		Result.U.Function = Function;
		V_DIE_UNLESS(Function);
		return Result;
	}

	static FLoadFieldCacheCase Method(VEmergentType* EmergentType, VFunction* Function)
	{
		FLoadFieldCacheCase Result;
		Result.Kind = EKind::Method;
		Result.EmergentTypeOffset = FHeap::EmergentTypePtrToOffset(EmergentType);
		Result.U.Function = Function;
		V_DIE_UNLESS(Function);
		return Result;
	}

	static FLoadFieldCacheCase Accessor(VEmergentType* EmergentType, VAccessor* Accessor)
	{
		FLoadFieldCacheCase Result;
		Result.Kind = EKind::Accessor;
		Result.EmergentTypeOffset = FHeap::EmergentTypePtrToOffset(EmergentType);
		Result.U.Accessor = Accessor;
		V_DIE_UNLESS(Accessor);
		return Result;
	}

	explicit operator bool() { return Kind != EKind::Invalid; }

	EKind Kind = EKind::Invalid;
	uint32 EmergentTypeOffset = 0;
	union
	{
		uint64 Offset = 0;
		VValue Value;
		VFunction* Function;
		VAccessor* Accessor;
	} U;
};

/// Immutable LoadField cache entry, read through one aligned pointer.
/// The full entry is too wide to read atomically.
/// The guard type owns one entry per field index and opcode family.
struct AUTORTFM_DISABLE VLoadFieldCacheEntry : VCell
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VCell);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	static VLoadFieldCacheEntry& New(FAllocationContext Context, const FLoadFieldCacheCase& CacheCase)
	{
		return *new (Context.AllocateFastCell(sizeof(VLoadFieldCacheEntry))) VLoadFieldCacheEntry(Context, CacheCase);
	}

	/// Payload kind.
	/// The opcode and the pointer are not published or loaded together (see LoadFieldImpl), so a hit path can load an entry of another
	/// kind; check it before reading the payload.
	FLoadFieldCacheCase::EKind Kind;

	/// Required value of the object's EmergentTypeOffset.
	uint32 EmergentTypeOffset;

	/// Byte offset of the field's `VRestValue` within the object.
	/// Only for `EKind::Offset`.
	uint64 Offset;

	/// The constant, the unbound method or the accessor.
	/// Not used by `EKind::Offset`.
	TWriteBarrier<VValue> Value;

private:
	VLoadFieldCacheEntry(FAllocationContext Context, const FLoadFieldCacheCase& CacheCase)
		: VCell(Context, &GlobalTrivialEmergentType.Get(Context))
		, Kind(CacheCase.Kind)
		, EmergentTypeOffset(CacheCase.EmergentTypeOffset)
		, Offset(CacheCase.Kind == FLoadFieldCacheCase::EKind::Offset ? CacheCase.U.Offset : 0)
	{
		switch (CacheCase.Kind)
		{
			case FLoadFieldCacheCase::EKind::ConstantValue:
				Value.Set(Context, CacheCase.U.Value);
				break;
			case FLoadFieldCacheCase::EKind::ConstantFunction:
			case FLoadFieldCacheCase::EKind::Method:
				Value.Set(Context, VValue(*CacheCase.U.Function));
				break;
			case FLoadFieldCacheCase::EKind::Accessor:
				Value.Set(Context, VValue(*CacheCase.U.Accessor));
				break;
			case FLoadFieldCacheCase::EKind::Offset:
				break;
			case FLoadFieldCacheCase::EKind::Invalid:
				checkNoEntry();
				break;
		}
	}
};

} // namespace Verse
#endif // WITH_VERSE_VM
