// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VVMGlobalTrivialEmergentTypePtr.h"
#include "VVMNativeProcedure.h"
#include "VVMType.h"

namespace Verse
{

struct VProgram;
struct VTask;

// A special heap value to store all intrinsic VFunction objects
struct AUTORTFM_DISABLE VIntrinsics : VCell
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VCell);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	TWriteBarrier<VFunction> Abs;
	TWriteBarrier<VFunction> Ceil;
	TWriteBarrier<VFunction> Floor;
	TWriteBarrier<VFunction> BitAnd;
	TWriteBarrier<VFunction> BitOr;
	TWriteBarrier<VFunction> BitXor;
	TWriteBarrier<VFunction> BitNot;
	TWriteBarrier<VFunction> BitShiftLeft;
	TWriteBarrier<VFunction> BitShiftRight;
	TWriteBarrier<VFunction> FloatToBits;
	TWriteBarrier<VFunction> IntBitsToFloat;
	TWriteBarrier<VFunction> ConcatenateMaps;
	TWriteBarrier<VFunction> WeakMapType;
	TWriteBarrier<VFunction> FitsInPlayerMap;
	TWriteBarrier<VFunction> MakePersistentMap;
	TWriteBarrier<VFunction> MakeSessionVar;
	TWriteBarrier<VFunction> NotifyPersistentMapMutation;
	TWriteBarrier<VFunction> MissingProcedure;
	TWriteBarrier<VFunction> ToCodeUnitFromChar;
	TWriteBarrier<VFunction> ToCodePointFromChar32;
	TWriteBarrier<VFunction> ToCharFromInt;
	TWriteBarrier<VFunction> ToChar32FromInt;
	TWriteBarrier<VFunction> ToAsciiChar32FromChar;
	TWriteBarrier<VFunction> ToCharsFromChar32;

	static VIntrinsics& New(FAllocationContext Context, VPackage& BuiltInPackage)
	{
		return *new (Context.AllocateFastCell(sizeof(VIntrinsics))) VIntrinsics(Context, BuiltInPackage);
	}

	static void Initialize(FAllocationContext Context);

private:
	COREUOBJECT_API static FNativeCallResult AbsImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FNativeCallResult CeilImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FNativeCallResult FloorImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FNativeCallResult BitAndImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FNativeCallResult BitOrImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FNativeCallResult BitXorImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FNativeCallResult BitNotImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FNativeCallResult BitShiftLeftImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FNativeCallResult BitShiftRightImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FNativeCallResult FloatToBitsImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FNativeCallResult IntBitsToFloatImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FNativeCallResult ConcatenateMapsImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FNativeCallResult WeakMapTypeImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FNativeCallResult FitsInPlayerMapImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FNativeCallResult MakePersistentMapImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FNativeCallResult MakeSessionVarImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FNativeCallResult NotifyPersistentMapMutationImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FNativeCallResult MissingProcedureImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FNativeCallResult ToCodeUnitFromCharImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FNativeCallResult ToCodePointFromChar32Impl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FNativeCallResult ToCharFromIntImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FNativeCallResult ToChar32FromIntImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FNativeCallResult ToAsciiChar32FromCharImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FNativeCallResult ToCharsFromChar32Impl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments);

	VIntrinsics(FAllocationContext Context, VPackage& BuiltInPackage);
};

} // namespace Verse
#endif // WITH_VERSE_VM
