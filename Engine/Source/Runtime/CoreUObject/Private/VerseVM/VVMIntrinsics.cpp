// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMIntrinsics.h"

#include "Containers/StringConv.h"
#include "Serialization/AsyncLoadingEvents.h"
#include "VerseVM/Inline/VVMIntInline.h"
#include "VerseVM/Inline/VVMMapInline.h"
#include "VerseVM/Inline/VVMValueInline.h"
#include "VerseVM/VVMAccessor.h"
#include "VerseVM/VVMCppClassInfo.h"
#include "VerseVM/VVMEngineEnvironment.h"
#include "VerseVM/VVMFloat.h"
#include "VerseVM/VVMGlobalProgram.h"
#include "VerseVM/VVMInstantiationContext.h"
#include "VerseVM/VVMInt.h"
#include "VerseVM/VVMMap.h"
#include "VerseVM/VVMNativeRef.h"
#include "VerseVM/VVMOpResult.h"
#include "VerseVM/VVMPackage.h"
#include "VerseVM/VVMRational.h"
#include "VerseVM/VVMRef.h"
#include "VerseVM/VVMRuntimeError.h"
#include "VerseVM/VVMSession.h"
#include "VerseVM/VVMUniqueString.h"
#include "VerseVM/VVMValue.h"

namespace Verse
{

DEFINE_DERIVED_VCPPCLASSINFO(VIntrinsics);
TGlobalTrivialEmergentTypePtr<&VIntrinsics::StaticCppClassInfo> VIntrinsics::GlobalTrivialEmergentType;

void VIntrinsics::Initialize(FAllocationContext Context)
{
	// This VPackage enables cooked data to import intrinsics by Verse path.
	FUtf8StringView VersePackageName = "$BuiltIn";
	FUtf8StringView RootPath = "/Verse.org/Verse";
	VPackage& BuiltInPackage = VPackage::New(Context, VUniqueString::New(Context, VersePackageName), VUniqueString::New(Context, RootPath), 4);
	GlobalProgram->AddPackage(Context, BuiltInPackage.GetName(), BuiltInPackage);

	// This only affects the cooker.
	// Disabling it elsewhere enables VM tests to assume there are no UObject references.
	if (IsRunningCookCommandlet())
	{
		BuiltInPackage.AssociatedUPackage.Set(Context, VValue(FindPackage(nullptr, TEXT("/Script/CoreUObject"))));
	}

	FPackageScope PackageScope = Context.SetCurrentPackage(&BuiltInPackage);
	BuiltInPackage.RecordCells(Context);

	GlobalProgram->AddIntrinsics(Context, VIntrinsics::New(Context, BuiltInPackage));

	NotifyScriptVersePackage(&BuiltInPackage);
}

VIntrinsics::VIntrinsics(FAllocationContext Context, VPackage& BuiltInPackage)
	: VCell(Context, &GlobalTrivialEmergentType.Get(Context))
{
	auto MakeFunction = [](FAllocationContext Context, uint32 NumPositionalParameters, VNativeProcedure::FThunkFn Thunk, FUtf8StringView QualifiedName) -> VFunction& {
		VNativeProcedure& NativeProcedure = VNativeProcedure::New(Context, NumPositionalParameters, Thunk, VUniqueString::New(Context, QualifiedName));
		return VFunction::New(Context, NativeProcedure, GlobalFalse());
	};

	Abs.Set(Context, MakeFunction(Context, 1, &AbsImpl, "(/Verse.org/Verse:)Abs"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)Abs:)Native"), *Abs);

	Ceil.Set(Context, MakeFunction(Context, 1, &CeilImpl, "(/Verse.org/Verse:)Ceil"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)Ceil:)Native"), *Ceil);

	Floor.Set(Context, MakeFunction(Context, 1, &FloorImpl, "(/Verse.org/Verse:)Floor"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)Floor:)Native"), *Floor);

	BitAnd.Set(Context, MakeFunction(Context, 2, &BitAndImpl, "(/Verse.org/Verse:)BitAnd"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)BitAnd:)Native"), *BitAnd);

	BitOr.Set(Context, MakeFunction(Context, 2, &BitOrImpl, "(/Verse.org/Verse:)BitOr"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)BitOr:)Native"), *BitOr);

	BitXor.Set(Context, MakeFunction(Context, 2, &BitXorImpl, "(/Verse.org/Verse:)BitXor"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)BitXor:)Native"), *BitXor);

	BitNot.Set(Context, MakeFunction(Context, 1, &BitNotImpl, "(/Verse.org/Verse:)BitNot"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)BitNot:)Native"), *BitNot);

	BitShiftLeft.Set(Context, MakeFunction(Context, 2, &BitShiftLeftImpl, "(/Verse.org/Verse:)BitShiftLeft"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)BitShiftLeft:)Native"), *BitShiftLeft);

	BitShiftRight.Set(Context, MakeFunction(Context, 2, &BitShiftRightImpl, "(/Verse.org/Verse:)BitShiftRight"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)BitShiftRight:)Native"), *BitShiftRight);

	FloatToBits.Set(Context, MakeFunction(Context, 2, &FloatToBitsImpl, "(/Verse.org/Verse:)ToBits"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)ToBits:)Native"), *FloatToBits);

	IntBitsToFloat.Set(Context, MakeFunction(Context, 2, &IntBitsToFloatImpl, "(/Verse.org/Verse:)BitsToFloat"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)BitsToFloat:)Native"), *IntBitsToFloat);

	ConcatenateMaps.Set(Context, MakeFunction(Context, 2, &ConcatenateMapsImpl, "(/Verse.org/Verse:)ConcatenateMaps"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)ConcatenateMaps:)Native"), *ConcatenateMaps);

	MapRemoveKey.Set(Context, MakeFunction(Context, 2, &MapRemoveKeyImpl, "(/Verse.org/Verse:)RemoveKey"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)RemoveKey:)Native"), *MapRemoveKey);

	WeakMapType.Set(Context, MakeFunction(Context, 1, &WeakMapTypeImpl, "(/Verse.org/Verse:)weak_map"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)weak_map:)Native"), *WeakMapType);

	FitsInPlayerMap.Set(Context, MakeFunction(Context, 1, &FitsInPlayerMapImpl, "(/Verse.org/Verse:)FitsInPlayerMap"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)FitsInPlayerMap:)Native"), *FitsInPlayerMap);

	MakePersistentMap.Set(Context, MakeFunction(Context, 5, &MakePersistentMapImpl, "(/Verse.org/Verse:)MakePersistentMap"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)MakePersistentMap:)Native"), *MakePersistentMap);

	MakeSessionVar.Set(Context, MakeFunction(Context, 2, &MakeSessionVarImpl, "(/Verse.org/Verse:)MakeSessionVar"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)MakeSessionVar:)Native"), *MakeSessionVar);

	NotifyPersistentMapMutation.Set(Context, MakeFunction(Context, 2, &NotifyPersistentMapMutationImpl, "(/Verse.org/Verse:)NotifyPersistentMapMutation"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)NotifyPersistentMapMutation:)Native"), *NotifyPersistentMapMutation);

	MissingProcedure.Set(Context, MakeFunction(Context, 0, &MissingProcedureImpl, "(/Verse.org/Verse:)MissingProcedure"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)MissingProcedure:)Native"), *MissingProcedure);

	ToCodeUnitFromChar.Set(Context, MakeFunction(Context, 2, &ToCodeUnitFromCharImpl, "(/Verse.org/Verse:)ToCodeUnit"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)ToCodeUnit:)Native"), *ToCodeUnitFromChar);

	ToCodePointFromChar32.Set(Context, MakeFunction(Context, 2, &ToCodePointFromChar32Impl, "(/Verse.org/Verse:)ToCodePoint"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)ToCodePoint:)Native"), *ToCodePointFromChar32);

	ToCharFromInt.Set(Context, MakeFunction(Context, 2, &ToCharFromIntImpl, "(/Verse.org/Verse:)ToChar"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)ToChar:)Native"), *ToCharFromInt);

	ToChar32FromInt.Set(Context, MakeFunction(Context, 2, &ToChar32FromIntImpl, "(/Verse.org/Verse:)ToChar32"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)ToChar32/int:)Native"), *ToChar32FromInt);

	ToAsciiChar32FromChar.Set(Context, MakeFunction(Context, 2, &ToAsciiChar32FromCharImpl, "(/Verse.org/Verse:)ToAsciiChar32"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)ToAsciiChar32:)Native"), *ToAsciiChar32FromChar);

	ToCharsFromChar32.Set(Context, MakeFunction(Context, 2, &ToCharsFromChar32Impl, "(/Verse.org/Verse:)ToChars"));
	BuiltInPackage.AddDefinition(Context, VUniqueString::New(Context, "(/Verse.org/Verse/(/Verse.org/Verse:)ToChars:)Native"), *ToCharsFromChar32);
}

FNativeCallResult VIntrinsics::AbsImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	checkSlow(Arguments.Num() == 1); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	V_RETURN(Arguments[0].IsFloat()
				 ? VValue(VFloat(FMath::Abs(Arguments[0].AsFloat().AsDouble())))
				 : VValue(VInt::Abs(Context, VInt(Arguments[0]))));
}

FNativeCallResult VIntrinsics::CeilImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	checkSlow(Arguments.Num() == 1); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	if (Arguments[0].IsInt())
	{
		V_RETURN(Arguments[0]);
	}
	VRational& Argument = Arguments[0].StaticCast<VRational>();
	V_RETURN(Argument.Ceil(Context));
}

FNativeCallResult VIntrinsics::FloorImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	checkSlow(Arguments.Num() == 1); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	if (Arguments[0].IsInt())
	{
		V_RETURN(Arguments[0]);
	}
	VRational& Argument = Arguments[0].StaticCast<VRational>();
	V_RETURN(Argument.Floor(Context));
}

FNativeCallResult VIntrinsics::BitAndImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	checkSlow(Arguments.Num() == 2); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	V_REQUIRE_CONCRETE(Arguments[1]);
	V_RETURN(VValue(VInt::BitAnd(Context, VInt(Arguments[0]), VInt(Arguments[1]))));
}

FNativeCallResult VIntrinsics::BitOrImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	checkSlow(Arguments.Num() == 2); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	V_REQUIRE_CONCRETE(Arguments[1]);
	V_RETURN(VValue(VInt::BitOr(Context, VInt(Arguments[0]), VInt(Arguments[1]))));
}

FNativeCallResult VIntrinsics::BitXorImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	checkSlow(Arguments.Num() == 2); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	V_REQUIRE_CONCRETE(Arguments[1]);
	V_RETURN(VValue(VInt::BitXor(Context, VInt(Arguments[0]), VInt(Arguments[1]))));
}

FNativeCallResult VIntrinsics::BitNotImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	checkSlow(Arguments.Num() == 1); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	V_RETURN(VValue(VInt::BitNot(Context, VInt(Arguments[0]))));
}

FNativeCallResult VIntrinsics::BitShiftLeftImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	checkSlow(Arguments.Num() == 2); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	V_REQUIRE_CONCRETE(Arguments[1]);
	const VInt Value(Arguments[0]);
	const VInt Count(Arguments[1]);
	if (Count.IsNegative())
	{
		return {FOpResult::Fail};
	}
	VInt Result(static_cast<int32>(0));
	if (!VInt::BitShiftLeft(Context, Value, Count, Result))
	{
		Context.RaiseVerseRuntimeError(ERuntimeDiagnostic::ErrRuntime_MathIntrinsicCallFailure, FText::FromString(FString::Printf(TEXT("integer shift left result exceeds the maximum integer size of %u bits"), VHeapInt::MaxLengthBits)));
		return {FOpResult::Error};
	}
	V_RETURN(VValue(Result));
}

FNativeCallResult VIntrinsics::BitShiftRightImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	checkSlow(Arguments.Num() == 2); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	V_REQUIRE_CONCRETE(Arguments[1]);
	const VInt Count(Arguments[1]);
	if (Count.IsNegative())
	{
		return {FOpResult::Fail};
	}
	V_RETURN(VValue(VInt::BitShiftRight(Context, VInt(Arguments[0]), Count)));
}

// Extension methods: Arguments[0] is the receiver, and Arguments[1] the call's empty argument tuple.

FNativeCallResult VIntrinsics::FloatToBitsImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	checkSlow(Arguments.Num() == 2); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	V_RETURN(VValue(VInt::FromUint64(Context, Arguments[0].AsFloat().ToCanonicalBits())));
}

FNativeCallResult VIntrinsics::IntBitsToFloatImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	checkSlow(Arguments.Num() == 2); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	VInt Bits(Arguments[0]);
	V_FAIL_UNLESS(Bits.IsUint64());
	V_RETURN(VValue(VFloat::FromBitsCanonical(Bits.AsUint64())));
}

FNativeCallResult VIntrinsics::ConcatenateMapsImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	checkSlow(Arguments.Num() == 2); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	V_REQUIRE_CONCRETE(Arguments[1]);
	VMap& Lhs = Arguments[0].StaticCast<VMap>();
	VMap& Rhs = Arguments[1].StaticCast<VMap>();
	V_RETURN(VMapBase::New<VMap>(Context, Lhs.Num() + Rhs.Num(), [&](int32 I) {
		if (I < Lhs.Num())
		{
			return TPair<VValue, VValue>{Lhs.GetKey(I), Lhs.GetValue(I)};
		}
		checkSlow(I >= Lhs.Num());
		return TPair<VValue, VValue>{Rhs.GetKey(I - Lhs.Num()), Rhs.GetValue(I - Lhs.Num())};
	}));
}

FNativeCallResult VIntrinsics::MapRemoveKeyImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	checkSlow(Arguments.Num() == 2); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	V_REQUIRE_CONCRETE(Arguments[1]);

	if (Arguments[0].IsCellOfType<VAccessorRef>())
	{
		// A var overridden with custom accessors (e.g. by a subclass or an interface
		// implementation) is read and written through them, which can't remove a key yet
		Context.RaiseVerseRuntimeError(ERuntimeDiagnostic::ErrRuntime_NativeInternal, FText::FromString("Removing a key from a `var` with custom `<getter>` and `<setter>` accessors is not supported yet."));
		return {FOpResult::Error};
	}
	if (VNativeRef* NativeRef = Arguments[0].DynamicCast<VNativeRef>())
	{
		// A <native> field's map lives in C++, so remove through its ref
		FOpResult Result = NativeRef->Remove(Context, Arguments[1]);
		if (!Result.IsReturn())
		{
			return Result;
		}
		V_RETURN(GlobalFalse());
	}

	VMutableMap& Map = Arguments[0].StaticCast<VMutableMap>();
	Map.RemoveTransactionally(Context, Arguments[1]);
	V_RETURN(GlobalFalse());
}

FNativeCallResult VIntrinsics::WeakMapTypeImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	checkSlow(Arguments.Num() == 1); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	VArray& MapType = Arguments[0].StaticCast<VArray>();
	V_RETURN(VWeakMapType::New(Context, MapType.GetValue(0), MapType.GetValue(1)));
}

FNativeCallResult VIntrinsics::FitsInPlayerMapImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	checkSlow(Arguments.Num() == 1); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	V_FAIL_UNLESS(VerseVM::GetEngineEnvironment()->FitsInPlayerMap(Arguments[0]));
	V_RETURN(Arguments[0]);
}

FNativeCallResult VIntrinsics::MakePersistentMapImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	checkSlow(Arguments.Num() == 5); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	V_REQUIRE_CONCRETE(Arguments[1]);
	V_REQUIRE_CONCRETE(Arguments[2]);
	V_REQUIRE_CONCRETE(Arguments[3]);
	V_REQUIRE_CONCRETE(Arguments[4]);

	VRef& Out = Arguments[0].StaticCast<VRef>();
	FString Path = FString(Arguments[1].StaticCast<VUniqueString>().AsStringView());
	FString RelativePath = FString(Arguments[2].StaticCast<VUniqueString>().AsStringView());
	EPersistenceExternalAccess ExternalAccess = static_cast<EPersistenceExternalAccess>(Arguments[3].AsInt32());
	UObject* Outer = FInstantiationScope::Context.Outer;
	VValue ValueType = Arguments[4];
	Out.SetNonTransactionally(Context, VPersistentMap::Register(Context, ::MoveTemp(Path), ::MoveTemp(RelativePath), ExternalAccess, Outer, ValueType));

	V_RETURN(VValue());
}

FNativeCallResult VIntrinsics::MakeSessionVarImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	checkSlow(Arguments.Num() == 2); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	V_REQUIRE_CONCRETE(Arguments[1]);

	VPackage& Package = Arguments[0].StaticCast<VPackage>();
	VRef& SessionVar = Arguments[1].StaticCast<VRef>();
	Package.AddSessionMap(Context, SessionVar);

	V_RETURN(VValue());
}

FNativeCallResult VIntrinsics::NotifyPersistentMapMutationImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	checkSlow(Arguments.Num() == 2); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	V_REQUIRE_CONCRETE(Arguments[1]);

	if (VPersistentMap* Map = Arguments[0].DynamicCast<VPersistentMap>())
	{
		Map->NotifyKeyUpdate(Context, Arguments[1]);
	}
	V_RETURN(VValue());
}

FNativeCallResult VIntrinsics::MissingProcedureImpl(FRunningContext Context, VValue, VNativeProcedure::Args)
{
	Context.RaiseVerseRuntimeError(ERuntimeDiagnostic::ErrRuntime_InvalidFunctionCall, FText::FromString("Attempted to call an uninitialized function."));
	return {FOpResult::Error};
}

// (Byte:char).ToCodeUnit() -> int
// Converts a char (byte value 0-255) to its integer representation.
// Always succeeds. Effect: <converges>
FNativeCallResult VIntrinsics::ToCodeUnitFromCharImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	// Extension method: Arguments[0] is the receiver, Arguments[1] the call's (empty) argument tuple
	checkSlow(Arguments.Num() == 2); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	uint8 CharValue = Arguments[0].AsChar();
	V_RETURN(VValue::FromInt32(static_cast<int32>(CharValue)));
}

// (Character:char32).ToCodePoint() -> int
// Converts a char32 (Unicode scalar value) to its integer code point.
// Always succeeds. Effect: <converges>
FNativeCallResult VIntrinsics::ToCodePointFromChar32Impl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	// Extension method: Arguments[0] is the receiver, Arguments[1] the call's (empty) argument tuple
	checkSlow(Arguments.Num() == 2); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	UTF32CHAR Char32Value = Arguments[0].AsChar32();
	V_RETURN(VValue::FromInt32(static_cast<int32>(Char32Value)));
}

// (Value:int).ToChar[] -> char <converges><decides>
// Converts an integer to a char (single byte).
// Fails unless 0 <= Value <= 255.
// Effect: <converges><decides>
FNativeCallResult VIntrinsics::ToCharFromIntImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	// Extension method: Arguments[0] is the receiver, Arguments[1] the call's (empty) argument tuple
	checkSlow(Arguments.Num() == 2); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	VInt IntValue(Arguments[0]);
	V_FAIL_UNLESS(IntValue.IsUint32()); // Reject negative numbers and values > UINT32_MAX
	uint32 Value = IntValue.AsUint32();
	V_FAIL_UNLESS(Value <= 255); // Enforce byte range
	V_RETURN(VValue::Char(static_cast<uint8>(Value)));
}

// (CodePoint:int).ToChar32[] -> char32 <converges><decides>
FNativeCallResult VIntrinsics::ToChar32FromIntImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	// Extension method: Arguments[0] is the receiver, Arguments[1] the call's (empty) argument tuple
	checkSlow(Arguments.Num() == 2); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	VInt IntValue(Arguments[0]);
	V_FAIL_UNLESS(IntValue.IsUint32()); // Reject negative numbers and values > UINT32_MAX
	uint32 Value = IntValue.AsUint32();
	// ENCODED_SURROGATE_END_CODEPOINT is 0x10FFFF, the last Unicode code point. Surrogates
	// are excluded because they are a UTF-16 encoding device, not scalar values of their own.
	// Note this deliberately does not use StringConv::IsValidCodepoint, which additionally
	// rejects the noncharacters U+FFFE and U+FFFF; those are perfectly good scalar values.
	V_FAIL_UNLESS(Value <= ENCODED_SURROGATE_END_CODEPOINT);
	V_FAIL_UNLESS(!StringConv::IsHighSurrogate(Value) && !StringConv::IsLowSurrogate(Value));
	V_RETURN(VValue::Char32(static_cast<UTF32CHAR>(Value)));
}

// (Byte:char).ToAsciiChar32[] -> char32 <converges><decides>
// ASCII only: bytes 128-255 only occur within multi-byte UTF-8 sequences, so they have no
// meaning as a standalone code point.
FNativeCallResult VIntrinsics::ToAsciiChar32FromCharImpl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	// Extension method: Arguments[0] is the receiver, Arguments[1] the call's (empty) argument tuple
	checkSlow(Arguments.Num() == 2); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	uint8 CharValue = Arguments[0].AsChar();
	V_FAIL_UNLESS(CharValue <= 0x7F);
	V_RETURN(VValue::Char32(static_cast<UTF32CHAR>(CharValue)));
}

// (Character:char32).ToChars() -> []char
// Encodes a code point as UTF-8, which takes one to four bytes.
//
// Hand-rolled rather than calling FPlatformString::Convert or Utf8FromCodepoint, because
// those substitute '?' for anything StringConv::IsValidCodepoint rejects -- which includes
// the noncharacters U+FFFE and U+FFFF. `ToChar32[]` accepts those, so going through the
// engine helper would silently break the `C.ToChars()` round trip for them.
FNativeCallResult VIntrinsics::ToCharsFromChar32Impl(FRunningContext Context, VValue Self, VNativeProcedure::Args Arguments)
{
	// Extension method: Arguments[0] is the receiver, Arguments[1] the call's (empty) argument tuple
	checkSlow(Arguments.Num() == 2); // The interpreter already checks this
	V_REQUIRE_CONCRETE(Arguments[0]);
	const UTF32CHAR Char32Value = Arguments[0].AsChar32();

	// UTF-8 spreads a code point over a lead byte carrying a length prefix followed by
	// continuation bytes, each holding the next six bits:
	//
	//   <= 0x7F      0xxxxxxx                                the code point unchanged
	//   <= 0x7FF     110xxxxx 10xxxxxx                       11 payload bits
	//   <= 0xFFFF    1110xxxx 10xxxxxx 10xxxxxx              16 payload bits
	//   otherwise    11110xxx 10xxxxxx 10xxxxxx 10xxxxxx     21 payload bits
	//
	// So each lead byte ors in its prefix (0xC0, 0xE0, 0xF0) over the top bits, and every
	// continuation byte is 0x80 or'd with the next six bits down, masked with 0x3F.
	uint8 UTF8Bytes[4];
	uint32 NumBytes;
	if (Char32Value <= 0x7F)
	{
		UTF8Bytes[0] = static_cast<uint8>(Char32Value);
		NumBytes = 1;
	}
	else if (Char32Value <= 0x7FF)
	{
		UTF8Bytes[0] = static_cast<uint8>(0xC0 | ((Char32Value >> 6) & 0x1F));
		UTF8Bytes[1] = static_cast<uint8>(0x80 | (Char32Value & 0x3F));
		NumBytes = 2;
	}
	else if (Char32Value <= 0xFFFF)
	{
		UTF8Bytes[0] = static_cast<uint8>(0xE0 | ((Char32Value >> 12) & 0x0F));
		UTF8Bytes[1] = static_cast<uint8>(0x80 | ((Char32Value >> 6) & 0x3F));
		UTF8Bytes[2] = static_cast<uint8>(0x80 | (Char32Value & 0x3F));
		NumBytes = 3;
	}
	else
	{
		UTF8Bytes[0] = static_cast<uint8>(0xF0 | ((Char32Value >> 18) & 0x07));
		UTF8Bytes[1] = static_cast<uint8>(0x80 | ((Char32Value >> 12) & 0x3F));
		UTF8Bytes[2] = static_cast<uint8>(0x80 | ((Char32Value >> 6) & 0x3F));
		UTF8Bytes[3] = static_cast<uint8>(0x80 | (Char32Value & 0x3F));
		NumBytes = 4;
	}

	VArray& Result = VArray::New(Context, NumBytes, [&UTF8Bytes](uint32 Index) -> VValue {
		return VValue::Char(UTF8Bytes[Index]);
	});

	V_RETURN(VValue(Result));
}

template <typename TVisitor>
void VIntrinsics::VisitReferencesImpl(TVisitor& Visitor)
{
	Visitor.Visit(Abs, TEXT("Abs"));
	Visitor.Visit(Ceil, TEXT("Ceil"));
	Visitor.Visit(Floor, TEXT("Floor"));
	Visitor.Visit(BitAnd, TEXT("BitAnd"));
	Visitor.Visit(BitOr, TEXT("BitOr"));
	Visitor.Visit(BitXor, TEXT("BitXor"));
	Visitor.Visit(BitNot, TEXT("BitNot"));
	Visitor.Visit(BitShiftLeft, TEXT("BitShiftLeft"));
	Visitor.Visit(BitShiftRight, TEXT("BitShiftRight"));
	Visitor.Visit(FloatToBits, TEXT("FloatToBits"));
	Visitor.Visit(IntBitsToFloat, TEXT("IntBitsToFloat"));
	Visitor.Visit(ConcatenateMaps, TEXT("ConcatenateMaps"));
	Visitor.Visit(MapRemoveKey, TEXT("MapRemoveKey"));
	Visitor.Visit(WeakMapType, TEXT("WeakMapType"));
	Visitor.Visit(FitsInPlayerMap, TEXT("FitsInPlayerMap"));
	Visitor.Visit(MakePersistentMap, TEXT("MakePersistentMap"));
	Visitor.Visit(MakeSessionVar, TEXT("MakeSessionVar"));
	Visitor.Visit(NotifyPersistentMapMutation, TEXT("NotifyPersistentMapMutation"));
	Visitor.Visit(MissingProcedure, TEXT("MissingProcedure"));
	Visitor.Visit(ToCharFromInt, TEXT("ToCharFromInt"));
	Visitor.Visit(ToChar32FromInt, TEXT("ToChar32FromInt"));
	Visitor.Visit(ToCodeUnitFromChar, TEXT("ToCodeUnitFromChar"));
	Visitor.Visit(ToCodePointFromChar32, TEXT("ToCodePointFromChar32"));
	Visitor.Visit(ToAsciiChar32FromChar, TEXT("ToAsciiChar32FromChar"));
	Visitor.Visit(ToCharsFromChar32, TEXT("ToCharsFromChar32"));
}

} // namespace Verse
#endif
