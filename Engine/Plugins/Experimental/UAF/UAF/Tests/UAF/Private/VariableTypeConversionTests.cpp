// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHarness.h"
#include "Math/UnrealMathUtility.h"
#include "Param/ParamType.h"
#include "Script/UAFRigVMComponent.h"
#include "StructUtils/PropertyBag.h"
#include "UAFTestVars.h"
#include "UObject/EnumProperty.h"
#include "UObject/SoftObjectPtr.h"
#include "Variables/UAFVariableTypeConversion.h"

#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace UE::UAF::Tests
{

// Friend of FUAFRigVMComponent, gives the tests access to the private argument coercion.
struct FCoercionTestAccess
{
	static bool CopyArgumentCoerced(const FProperty* SrcProp, const void* SrcMem, int32 SrcSize, const FProperty* DstProp, void* DstMem, int32 DstSize)
	{
		return FUAFRigVMComponent::CopyArgumentCoerced(SrcProp, SrcMem, SrcSize, DstProp, DstMem, DstSize);
	}
};

struct FVariableTypeConversionTestFixture
{
	FInstancedPropertyBag Bag;

	FVariableTypeConversionTestFixture()
	{
		Bag.AddProperties({
			FPropertyBagPropertyDesc("FloatVar", EPropertyBagPropertyType::Float),
			FPropertyBagPropertyDesc("DoubleVar", EPropertyBagPropertyType::Double),
			FPropertyBagPropertyDesc("Int32Var", EPropertyBagPropertyType::Int32),
			FPropertyBagPropertyDesc("Int64Var", EPropertyBagPropertyType::Int64),
			FPropertyBagPropertyDesc("ByteVar", EPropertyBagPropertyType::Byte),
			FPropertyBagPropertyDesc("BoolVar", EPropertyBagPropertyType::Bool),
			FPropertyBagPropertyDesc("EnumVar", EPropertyBagPropertyType::Enum, StaticEnum<EUAFTestEnum>()),
			FPropertyBagPropertyDesc("VectorVar", EPropertyBagPropertyType::Struct, TBaseStructure<FVector>::Get()),
			FPropertyBagPropertyDesc("NameVar", EPropertyBagPropertyType::Name),
			FPropertyBagPropertyDesc("ObjectVar", EPropertyBagPropertyType::Object, UObject::StaticClass()),
			FPropertyBagPropertyDesc("StructObjectVar", EPropertyBagPropertyType::Object, UScriptStruct::StaticClass()),
			FPropertyBagPropertyDesc("ClassVar", EPropertyBagPropertyType::Class, UObject::StaticClass()),
			FPropertyBagPropertyDesc("DoubleArray", EPropertyBagContainerType::Array, EPropertyBagPropertyType::Double),
			FPropertyBagPropertyDesc("SoftObjectVar", EPropertyBagPropertyType::SoftObject, UObject::StaticClass()),
			FPropertyBagPropertyDesc("SoftStructVar", EPropertyBagPropertyType::SoftObject, UScriptStruct::StaticClass()),
			FPropertyBagPropertyDesc("WideEnumVar", EPropertyBagPropertyType::Enum, StaticEnum<EUAFTestWideEnum>()),
			FPropertyBagPropertyDesc("UnsignedEnumVar", EPropertyBagPropertyType::Enum, StaticEnum<EUAFTestUnsignedEnum>()),
		});
	}

	template<typename T>
	EPropertyBagResult Write(FName InName, const FAnimNextParamType& InType, const T& InValue)
	{
		const FPropertyBagPropertyDesc* Desc = Bag.FindPropertyDescByName(InName);
		REQUIRE(Desc != nullptr);
		uint8* Memory = Desc->CachedProperty->ContainerPtrToValuePtr<uint8>(Bag.GetMutableValue().GetMemory());
		return Private::CopyVariableToProperty(InType, TConstArrayView<uint8>(reinterpret_cast<const uint8*>(&InValue), sizeof(T)), Desc->CachedProperty, Memory);
	}

	template<typename T>
	EPropertyBagResult Write(FName InName, const T& InValue)
	{
		return Write(InName, FAnimNextParamType::GetType<T>(), InValue);
	}

	static FAnimNextParamType EnumType()
	{
		return FAnimNextParamType(EPropertyBagPropertyType::Enum, EPropertyBagContainerType::None, StaticEnum<EUAFTestEnum>());
	}

	static FAnimNextParamType ArrayType(EPropertyBagPropertyType InElementType)
	{
		return FAnimNextParamType(InElementType, EPropertyBagContainerType::Array);
	}
};

TEST_CASE("VariableTypeConversion::WidthChangingNumericWrites", "[UAF][unit][MustPass]")
{
	FVariableTypeConversionTestFixture Fixture;

	REQUIRE(Fixture.Write("DoubleVar", 1.5f) == EPropertyBagResult::Success);
	CHECK(Fixture.Bag.GetValueDouble("DoubleVar").GetValue() == 1.5);

	REQUIRE(Fixture.Write("FloatVar", 2.5) == EPropertyBagResult::Success);
	CHECK(Fixture.Bag.GetValueFloat("FloatVar").GetValue() == 2.5f);

	REQUIRE(Fixture.Write("Int64Var", static_cast<int32>(-7)) == EPropertyBagResult::Success);
	CHECK(Fixture.Bag.GetValueInt64("Int64Var").GetValue() == -7);

	REQUIRE(Fixture.Write("Int32Var", static_cast<uint8>(200)) == EPropertyBagResult::Success);
	CHECK(Fixture.Bag.GetValueInt32("Int32Var").GetValue() == 200);

	REQUIRE(Fixture.Write("Int32Var", static_cast<int64>(123456)) == EPropertyBagResult::Success);
	CHECK(Fixture.Bag.GetValueInt32("Int32Var").GetValue() == 123456);

	REQUIRE(Fixture.Write("DoubleVar", static_cast<int32>(42)) == EPropertyBagResult::Success);
	CHECK(Fixture.Bag.GetValueDouble("DoubleVar").GetValue() == 42.0);
}

TEST_CASE("VariableTypeConversion::FloatToIntegerTruncatesLikeReads", "[UAF][unit][MustPass]")
{
	FVariableTypeConversionTestFixture Fixture;

	REQUIRE(Fixture.Write("Int32Var", 3.75f) == EPropertyBagResult::Success);
	CHECK(Fixture.Bag.GetValueInt32("Int32Var").GetValue() == 3);

	REQUIRE(Fixture.Write("BoolVar", 1.5f) == EPropertyBagResult::Success);
	CHECK(Fixture.Bag.GetValueBool("BoolVar").GetValue() == true);

	REQUIRE(Fixture.Write("BoolVar", 0.25f) == EPropertyBagResult::Success);
	CHECK(Fixture.Bag.GetValueBool("BoolVar").GetValue() == false);
}

TEST_CASE("VariableTypeConversion::EnumAndByteWrites", "[UAF][unit][MustPass]")
{
	FVariableTypeConversionTestFixture Fixture;

	REQUIRE(Fixture.Write("EnumVar", static_cast<uint8>(2)) == EPropertyBagResult::Success);
	CHECK(Fixture.Bag.GetValueEnum<EUAFTestEnum>("EnumVar").GetValue() == EUAFTestEnum::ValueC);

	CHECK(Fixture.Write("EnumVar", static_cast<int32>(1)) == EPropertyBagResult::TypeMismatch);
	CHECK(Fixture.Bag.GetValueEnum<EUAFTestEnum>("EnumVar").GetValue() == EUAFTestEnum::ValueC);

	const uint8 EnumValue = static_cast<uint8>(EUAFTestEnum::ValueB);
	REQUIRE(Fixture.Write("ByteVar", FVariableTypeConversionTestFixture::EnumType(), EnumValue) == EPropertyBagResult::Success);
	CHECK(Fixture.Bag.GetValueByte("ByteVar").GetValue() == 1);
}

TEST_CASE("VariableTypeConversion::EnumWritesFillWideUnderlyingTypes", "[UAF][unit][MustPass]")
{
	const FEnumProperty* EnumProperty = CastField<FEnumProperty>(FUAFWideEnumStruct::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FUAFWideEnumStruct, EnumVal)));
	REQUIRE(EnumProperty != nullptr);
	REQUIRE(EnumProperty->GetElementSize() == sizeof(int32));

	FUAFWideEnumStruct Target;
	Target.Before = 0x11;
	Target.After = 0x22;
	uint8* Memory = EnumProperty->ContainerPtrToValuePtr<uint8>(&Target);

	// Only the first byte is the value; the rest must not be read
	const uint8 Source[4] = { static_cast<uint8>(EUAFTestWideEnum::Small), 0xAA, 0xAA, 0xAA };
	const FAnimNextParamType WideEnumType(EPropertyBagPropertyType::Enum, EPropertyBagContainerType::None, StaticEnum<EUAFTestWideEnum>());
	REQUIRE(Private::CopyVariableToProperty(WideEnumType, TConstArrayView<uint8>(Source, 1), EnumProperty, Memory) == EPropertyBagResult::Success);
	CHECK(Target.EnumVal == EUAFTestWideEnum::Small);
	CHECK(Target.Before == 0x11);
	CHECK(Target.After == 0x22);

	Target.EnumVal = EUAFTestWideEnum::Large;
	const uint8 ByteValue = static_cast<uint8>(EUAFTestWideEnum::Small);
	REQUIRE(Private::CopyVariableToProperty(FAnimNextParamType::GetType<uint8>(), TConstArrayView<uint8>(&ByteValue, 1), EnumProperty, Memory) == EPropertyBagResult::Success);
	CHECK(Target.EnumVal == EUAFTestWideEnum::Small);
}

TEST_CASE("VariableTypeConversion::EnumWritesAcceptNativeEnumWidths", "[UAF][unit][MustPass]")
{
	const FEnumProperty* EnumProperty = CastField<FEnumProperty>(FUAFWideEnumStruct::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FUAFWideEnumStruct, EnumVal)));
	REQUIRE(EnumProperty != nullptr);
	const FAnimNextParamType WideEnumType(EPropertyBagPropertyType::Enum, EPropertyBagContainerType::None, StaticEnum<EUAFTestWideEnum>());

	// Typed callers pass sizeof(T), which is four bytes for an int32 enum
	FUAFWideEnumStruct Target;
	Target.EnumVal = EUAFTestWideEnum::Small;
	const EUAFTestWideEnum Large = EUAFTestWideEnum::Large;
	REQUIRE(Private::CopyVariableToProperty(WideEnumType, TConstArrayView<uint8>(reinterpret_cast<const uint8*>(&Large), sizeof(Large)), EnumProperty, EnumProperty->ContainerPtrToValuePtr<uint8>(&Target)) == EPropertyBagResult::Success);
	CHECK(Target.EnumVal == EUAFTestWideEnum::Large);

	// Enum variables store the enum's underlying type, so the whole value lands
	FVariableTypeConversionTestFixture Fixture;
	REQUIRE(Fixture.Write("WideEnumVar", WideEnumType, EUAFTestWideEnum::Large) == EPropertyBagResult::Success);
	const FPropertyBagPropertyDesc* Desc = Fixture.Bag.FindPropertyDescByName("WideEnumVar");
	REQUIRE(Desc != nullptr);
	const FEnumProperty* VariableProperty = CastField<FEnumProperty>(Desc->CachedProperty);
	REQUIRE(VariableProperty != nullptr);
	CHECK(VariableProperty->GetUnderlyingProperty()->GetSignedIntPropertyValue(VariableProperty->ContainerPtrToValuePtr<void>(Fixture.Bag.GetValue().GetMemory())) == static_cast<int64>(EUAFTestWideEnum::Large));

	// An unsigned enum value above the signed range still fits its storage
	const FAnimNextParamType UnsignedEnumType(EPropertyBagPropertyType::Enum, EPropertyBagContainerType::None, StaticEnum<EUAFTestUnsignedEnum>());
	REQUIRE(Fixture.Write("UnsignedEnumVar", UnsignedEnumType, EUAFTestUnsignedEnum::Large) == EPropertyBagResult::Success);
	const FEnumProperty* UnsignedProperty = CastField<FEnumProperty>(Fixture.Bag.FindPropertyDescByName("UnsignedEnumVar")->CachedProperty);
	REQUIRE(UnsignedProperty != nullptr);
	CHECK(UnsignedProperty->GetUnderlyingProperty()->GetUnsignedIntPropertyValue(UnsignedProperty->ContainerPtrToValuePtr<void>(Fixture.Bag.GetValue().GetMemory())) == static_cast<uint64>(EUAFTestUnsignedEnum::Large));
}

TEST_CASE("VariableTypeConversion::SoftPointerWritesKeepSoftStorage", "[UAF][unit][MustPass]")
{
	FVariableTypeConversionTestFixture Fixture;
	UObject* Target = UObject::StaticClass();

	// A soft pointer to a narrower class upcasts into a broader soft variable
	const FAnimNextParamType SoftClassObjectType(EPropertyBagPropertyType::SoftObject, EPropertyBagContainerType::None, UClass::StaticClass());
	REQUIRE(Fixture.Write("SoftObjectVar", SoftClassObjectType, TSoftObjectPtr<UObject>(Target)) == EPropertyBagResult::Success);
	CHECK(Fixture.Bag.GetValueSoftPath("SoftObjectVar").GetValue() == FSoftObjectPath(Target));

	// A soft pointer to a broader class does not narrow, and the destination keeps its value
	CHECK(Fixture.Write("SoftStructVar", TSoftObjectPtr<UObject>(Target)) == EPropertyBagResult::TypeMismatch);
	CHECK(Fixture.Bag.GetValueSoftPath("SoftStructVar").GetValue().IsNull());
}

TEST_CASE("VariableTypeConversion::FailedWritesLeaveDestinationUntouched", "[UAF][unit][MustPass]")
{
	FVariableTypeConversionTestFixture Fixture;

	REQUIRE(Fixture.Write("FloatVar", 4.0f) == EPropertyBagResult::Success);
	CHECK(Fixture.Write("FloatVar", FName("NotANumber")) == EPropertyBagResult::TypeMismatch);
	CHECK(Fixture.Bag.GetValueFloat("FloatVar").GetValue() == 4.0f);

	CHECK(Fixture.Write("NameVar", FString(TEXT("Text"))) == EPropertyBagResult::TypeMismatch);
	CHECK(Fixture.Bag.GetValueName("NameVar").GetValue() == NAME_None);

	REQUIRE(Fixture.Write("VectorVar", FVector(1.0, 2.0, 3.0)) == EPropertyBagResult::Success);
	CHECK(Fixture.Write("VectorVar", FQuat::Identity) == EPropertyBagResult::TypeMismatch);
	CHECK((*Fixture.Bag.GetValueStruct<FVector>("VectorVar").GetValue() == FVector(1.0, 2.0, 3.0)));

	// A value whose size disagrees with its declared type is rejected before any write
	const FPropertyBagPropertyDesc* Desc = Fixture.Bag.FindPropertyDescByName("FloatVar");
	uint8* Memory = Desc->CachedProperty->ContainerPtrToValuePtr<uint8>(Fixture.Bag.GetMutableValue().GetMemory());
	const double Wide = 9.0;
	CHECK(Private::CopyVariableToProperty(FAnimNextParamType::GetType<float>(), TConstArrayView<uint8>(reinterpret_cast<const uint8*>(&Wide), sizeof(Wide)), Desc->CachedProperty, Memory) == EPropertyBagResult::TypeMismatch);
	CHECK(Fixture.Bag.GetValueFloat("FloatVar").GetValue() == 4.0f);
}

TEST_CASE("VariableTypeConversion::SoftPointerWritesResolveToHardPointers", "[UAF][unit][MustPass]")
{
	FVariableTypeConversionTestFixture Fixture;
	UObject* Target = UObject::StaticClass();

	const TSoftObjectPtr<UObject> SoftObject(Target);
	REQUIRE(Fixture.Write("ObjectVar", SoftObject) == EPropertyBagResult::Success);
	CHECK(Fixture.Bag.GetValueObject("ObjectVar").GetValue() == Target);

	const TSoftClassPtr<UObject> SoftClass(Target);
	REQUIRE(Fixture.Write("ClassVar", SoftClass) == EPropertyBagResult::Success);
	CHECK(Fixture.Bag.GetValueClass("ClassVar").GetValue() == Target);

	// A soft pointer to the wrong class is rejected, and the destination keeps its value
	CHECK(Fixture.Write("StructObjectVar", SoftObject) == EPropertyBagResult::TypeMismatch);
	CHECK(Fixture.Bag.GetValueObject("StructObjectVar").GetValue() == nullptr);

	// An unloaded soft pointer writes null, as a read of it would produce
	const TSoftClassPtr<UObject> UnloadedClass(FSoftObjectPath(TEXT("/Script/UAFTests.DoesNotExistClass")));
	REQUIRE(Fixture.Write("ClassVar", UnloadedClass) == EPropertyBagResult::Success);
	CHECK(Fixture.Bag.GetValueClass("ClassVar").GetValue() == nullptr);

	const TSoftObjectPtr<UObject> Unloaded(FSoftObjectPath(TEXT("/Script/UAFTests.DoesNotExist")));
	REQUIRE(Fixture.Write("ObjectVar", Unloaded) == EPropertyBagResult::Success);
	CHECK(Fixture.Bag.GetValueObject("ObjectVar").GetValue() == nullptr);
}

TEST_CASE("VariableTypeConversion::ArrayWritesConvertPerElementOrNotAtAll", "[UAF][unit][MustPass]")
{
	FVariableTypeConversionTestFixture Fixture;

	const TArray<float> Floats = { 1.0f, 2.0f, 3.0f };
	REQUIRE(Fixture.Write("DoubleArray", FVariableTypeConversionTestFixture::ArrayType(EPropertyBagPropertyType::Float), Floats) == EPropertyBagResult::Success);
	{
		const FPropertyBagArrayRef Doubles = Fixture.Bag.GetArrayRef("DoubleArray").GetValue();
		REQUIRE(Doubles.Num() == 3);
		CHECK(Doubles.GetValueDouble(0).GetValue() == 1.0);
		CHECK(Doubles.GetValueDouble(1).GetValue() == 2.0);
		CHECK(Doubles.GetValueDouble(2).GetValue() == 3.0);
	}

	const TArray<FName> Names = { FName("A"), FName("B") };
	CHECK(Fixture.Write("DoubleArray", FVariableTypeConversionTestFixture::ArrayType(EPropertyBagPropertyType::Name), Names) == EPropertyBagResult::TypeMismatch);
	{
		const FPropertyBagArrayRef Doubles = Fixture.Bag.GetArrayRef("DoubleArray").GetValue();
		REQUIRE(Doubles.Num() == 3);
		CHECK(Doubles.GetValueDouble(2).GetValue() == 3.0);
	}

	const TArray<int32> Integers = { 5 };
	CHECK(Fixture.Write("FloatVar", FVariableTypeConversionTestFixture::ArrayType(EPropertyBagPropertyType::Int32), Integers) == EPropertyBagResult::TypeMismatch);
}

// --- Function arguments --------------------------------------------------------
// FUAFRigVMComponent::CopyArgumentCoerced converts property to property with the same conversion as the variable
// writes above. These cases cover what a variable can't express (int8, int16, uint16, uint32 and uint64 arguments),
// plus what only arguments have: the object downcast and the raw copy for a side without reflection info.

struct FArgumentConversionTestFixture
{
	FUAFCoercionVars Src;
	FUAFCoercionVars Dst;

	static const FProperty* Property(FName InName)
	{
		const FProperty* Property = FUAFCoercionVars::StaticStruct()->FindPropertyByName(InName);
		REQUIRE(Property != nullptr);
		return Property;
	}

	static bool Copy(const FProperty* InSrcProp, const void* InSrc, int32 InSrcSize, const FProperty* InDstProp, void* OutDst, int32 InDstSize)
	{
		return FCoercionTestAccess::CopyArgumentCoerced(InSrcProp, InSrc, InSrcSize, InDstProp, OutDst, InDstSize);
	}

	// Copies one FUAFCoercionVars field into another, both sides typed by their reflected property
	template<typename TSrc, typename TDst>
	static bool CopyField(FName InSrcName, const TSrc& InSrc, FName InDstName, TDst& OutDst)
	{
		return Copy(Property(InSrcName), &InSrc, sizeof(TSrc), Property(InDstName), &OutDst, sizeof(TDst));
	}
};

#define ARGUMENT_FIELD(Name) GET_MEMBER_NAME_CHECKED(FUAFCoercionVars, Name)

TEST_CASE("VariableTypeConversion::ArgumentIntegerWidening sign- or zero-extends by the source type", "[UAF][unit][MustPass]")
{
	FArgumentConversionTestFixture F;

	F.Src.Int8Val = -5;
	REQUIRE(F.CopyField(ARGUMENT_FIELD(Int8Val), F.Src.Int8Val, ARGUMENT_FIELD(Int32Val), F.Dst.Int32Val));
	CHECK(F.Dst.Int32Val == -5);

	F.Src.Int16Val = -300;
	REQUIRE(F.CopyField(ARGUMENT_FIELD(Int16Val), F.Src.Int16Val, ARGUMENT_FIELD(Int64Val), F.Dst.Int64Val));
	CHECK(F.Dst.Int64Val == -300);

	F.Src.Uint16Val = 50000;
	REQUIRE(F.CopyField(ARGUMENT_FIELD(Uint16Val), F.Src.Uint16Val, ARGUMENT_FIELD(Int64Val), F.Dst.Int64Val));
	CHECK(F.Dst.Int64Val == 50000);
}

TEST_CASE("VariableTypeConversion::ArgumentIntegerNarrowing keeps the low bits", "[UAF][unit][MustPass]")
{
	FArgumentConversionTestFixture F;

	F.Src.Int32Val = -5;
	REQUIRE(F.CopyField(ARGUMENT_FIELD(Int32Val), F.Src.Int32Val, ARGUMENT_FIELD(Int8Val), F.Dst.Int8Val));
	CHECK(F.Dst.Int8Val == -5);

	F.Src.Int64Val = 0x12345678ABCDLL;
	REQUIRE(F.CopyField(ARGUMENT_FIELD(Int64Val), F.Src.Int64Val, ARGUMENT_FIELD(Int16Val), F.Dst.Int16Val));
	CHECK(F.Dst.Int16Val == static_cast<int16>(0x12345678ABCDLL));

	F.Src.FloatVal = -1.75f;
	REQUIRE(F.CopyField(ARGUMENT_FIELD(FloatVal), F.Src.FloatVal, ARGUMENT_FIELD(Int8Val), F.Dst.Int8Val));
	CHECK(F.Dst.Int8Val == -1);
}

TEST_CASE("VariableTypeConversion::ArgumentSameWidthSignChange reinterprets the bits", "[UAF][unit][MustPass]")
{
	FArgumentConversionTestFixture F;

	F.Src.Uint8Val = 0xFF;
	REQUIRE(F.CopyField(ARGUMENT_FIELD(Uint8Val), F.Src.Uint8Val, ARGUMENT_FIELD(Int8Val), F.Dst.Int8Val));
	CHECK(F.Dst.Int8Val == -1);

	F.Src.Uint32Val = 0xFFFFFFFFu;
	REQUIRE(F.CopyField(ARGUMENT_FIELD(Uint32Val), F.Src.Uint32Val, ARGUMENT_FIELD(Int32Val), F.Dst.Int32Val));
	CHECK(F.Dst.Int32Val == -1);

	F.Src.Int32Val = -1;
	REQUIRE(F.CopyField(ARGUMENT_FIELD(Int32Val), F.Src.Int32Val, ARGUMENT_FIELD(Uint32Val), F.Dst.Uint32Val));
	CHECK(F.Dst.Uint32Val == 0xFFFFFFFFu);

	F.Src.Uint64Val = 0xFFFFFFFFFFFFFFFFULL;
	REQUIRE(F.CopyField(ARGUMENT_FIELD(Uint64Val), F.Src.Uint64Val, ARGUMENT_FIELD(Int64Val), F.Dst.Int64Val));
	CHECK(F.Dst.Int64Val == -1);

	F.Src.Int64Val = -1;
	REQUIRE(F.CopyField(ARGUMENT_FIELD(Int64Val), F.Src.Int64Val, ARGUMENT_FIELD(Uint64Val), F.Dst.Uint64Val));
	CHECK(F.Dst.Uint64Val == 0xFFFFFFFFFFFFFFFFULL);
}

TEST_CASE("VariableTypeConversion::ArgumentNonFiniteFloats pass through to double unchanged", "[UAF][unit][MustPass]")
{
	FArgumentConversionTestFixture F;

	F.Src.FloatVal = std::numeric_limits<float>::quiet_NaN();
	REQUIRE(F.CopyField(ARGUMENT_FIELD(FloatVal), F.Src.FloatVal, ARGUMENT_FIELD(DoubleVal), F.Dst.DoubleVal));
	CHECK(FMath::IsNaN(F.Dst.DoubleVal));

	F.Src.FloatVal = -std::numeric_limits<float>::infinity();
	REQUIRE(F.CopyField(ARGUMENT_FIELD(FloatVal), F.Src.FloatVal, ARGUMENT_FIELD(DoubleVal), F.Dst.DoubleVal));
	CHECK(F.Dst.DoubleVal == -std::numeric_limits<double>::infinity());

	F.Src.FloatVal = std::numeric_limits<float>::denorm_min();
	REQUIRE(F.CopyField(ARGUMENT_FIELD(FloatVal), F.Src.FloatVal, ARGUMENT_FIELD(DoubleVal), F.Dst.DoubleVal));
	CHECK(F.Dst.DoubleVal == static_cast<double>(std::numeric_limits<float>::denorm_min()));
}

TEST_CASE("VariableTypeConversion::ArgumentBoolAndEnumToInt32 read the value", "[UAF][unit][MustPass]")
{
	FArgumentConversionTestFixture F;

	F.Src.bBool = true;
	REQUIRE(F.CopyField(ARGUMENT_FIELD(bBool), F.Src.bBool, ARGUMENT_FIELD(Int32Val), F.Dst.Int32Val));
	CHECK(F.Dst.Int32Val == 1);

	F.Src.EnumVal = EUAFTestEnum::ValueC;
	REQUIRE(F.CopyField(ARGUMENT_FIELD(EnumVal), F.Src.EnumVal, ARGUMENT_FIELD(Int32Val), F.Dst.Int32Val));
	CHECK(F.Dst.Int32Val == static_cast<int32>(EUAFTestEnum::ValueC));

	F.Src.ByteEnumVal = EUAFTestByteEnum::ByteC;
	REQUIRE(F.CopyField(ARGUMENT_FIELD(ByteEnumVal), F.Src.ByteEnumVal, ARGUMENT_FIELD(Int32Val), F.Dst.Int32Val));
	CHECK(F.Dst.Int32Val == static_cast<int32>(EUAFTestByteEnum::ByteC));
}

TEST_CASE("VariableTypeConversion::ArgumentEnumFromByte is refused, unlike a byte variable write", "[UAF][unit][MustPass]")
{
	// EnumAndByteWrites accepts a uint8 value into an enum variable; an enum argument only takes a value of its own enum
	FArgumentConversionTestFixture F;
	F.Src.Uint8Val = static_cast<uint8>(EUAFTestEnum::ValueB);
	F.Dst.EnumVal = EUAFTestEnum::ValueC;

	CHECK_FALSE(F.CopyField(ARGUMENT_FIELD(Uint8Val), F.Src.Uint8Val, ARGUMENT_FIELD(EnumVal), F.Dst.EnumVal));
	CHECK(F.Dst.EnumVal == EUAFTestEnum::ValueC);
}

TEST_CASE("VariableTypeConversion::ArgumentObjects upcast, and downcast only an object of the destination's class", "[UAF][unit][MustPass]")
{
	FArgumentConversionTestFixture F;
	const FProperty* BaseProp = F.Property(ARGUMENT_FIELD(ObjectVal));
	const FProperty* DerivedProp = F.Property(ARGUMENT_FIELD(StructObjectVal));

	F.Src.StructObjectVal = TBaseStructure<FVector>::Get();
	REQUIRE(F.Copy(DerivedProp, &F.Src.StructObjectVal, sizeof(UScriptStruct*), BaseProp, &F.Dst.ObjectVal, sizeof(UObject*)));
	CHECK(F.Dst.ObjectVal == TBaseStructure<FVector>::Get());

	// A base-typed reference to a UScriptStruct downcasts
	F.Src.ObjectVal = TBaseStructure<FVector>::Get();
	REQUIRE(F.Copy(BaseProp, &F.Src.ObjectVal, sizeof(UObject*), DerivedProp, &F.Dst.StructObjectVal, sizeof(UScriptStruct*)));
	CHECK(F.Dst.StructObjectVal == TBaseStructure<FVector>::Get());

	// A null reference downcasts to null
	F.Src.ObjectVal = nullptr;
	REQUIRE(F.Copy(BaseProp, &F.Src.ObjectVal, sizeof(UObject*), DerivedProp, &F.Dst.StructObjectVal, sizeof(UScriptStruct*)));
	CHECK(F.Dst.StructObjectVal == nullptr);

	// An object of another class is refused and leaves the destination untouched
	F.Src.ObjectVal = StaticEnum<EUAFTestEnum>();
	F.Dst.StructObjectVal = TBaseStructure<FVector>::Get();
	CHECK_FALSE(F.Copy(BaseProp, &F.Src.ObjectVal, sizeof(UObject*), DerivedProp, &F.Dst.StructObjectVal, sizeof(UScriptStruct*)));
	CHECK(F.Dst.StructObjectVal == TBaseStructure<FVector>::Get());
}

TEST_CASE("VariableTypeConversion::ArgumentSizesAreIgnored when both sides are typed", "[UAF][unit][MustPass]")
{
	FArgumentConversionTestFixture F;
	F.Src.Int32Val = -5;

	// The size checks only guard the raw copy; typed sides convert by their properties
	REQUIRE(F.Copy(F.Property(ARGUMENT_FIELD(Int32Val)), &F.Src.Int32Val, 0, F.Property(ARGUMENT_FIELD(Int64Val)), &F.Dst.Int64Val, 0));
	CHECK(F.Dst.Int64Val == -5);
}

TEST_CASE("VariableTypeConversion::ArgumentRawCopy needs matching non-zero sizes", "[UAF][unit][MustPass]")
{
	FArgumentConversionTestFixture F;

	// Neither side typed
	const int32 Src = static_cast<int32>(0xDEADBEEF);
	int32 Dst = 0;
	REQUIRE(F.Copy(nullptr, &Src, sizeof(Src), nullptr, &Dst, sizeof(Dst)));
	CHECK(Dst == Src);

	int8 SmallDst = 99;
	CHECK_FALSE(F.Copy(nullptr, &Src, sizeof(Src), nullptr, &SmallDst, sizeof(SmallDst)));
	CHECK(SmallDst == 99);

	Dst = 99;
	CHECK_FALSE(F.Copy(nullptr, &Src, sizeof(Src), nullptr, &Dst, 0));
	CHECK(Dst == 99);

	// Typed source, untyped destination
	const FProperty* FloatProp = F.Property(ARGUMENT_FIELD(FloatVal));
	F.Src.FloatVal = 1.5f;
	float RawFloat = 0.0f;
	REQUIRE(F.Copy(FloatProp, &F.Src.FloatVal, sizeof(float), nullptr, &RawFloat, sizeof(RawFloat)));
	CHECK(RawFloat == 1.5f);

	SmallDst = 99;
	CHECK_FALSE(F.Copy(FloatProp, &F.Src.FloatVal, sizeof(float), nullptr, &SmallDst, sizeof(SmallDst)));
	CHECK(SmallDst == 99);

	// Untyped source, typed destination
	const FProperty* Int32Prop = F.Property(ARGUMENT_FIELD(Int32Val));
	const int32 RawInt = 42;
	REQUIRE(F.Copy(nullptr, &RawInt, sizeof(RawInt), Int32Prop, &F.Dst.Int32Val, sizeof(int32)));
	CHECK(F.Dst.Int32Val == 42);

	const int64 WideSrc = 7;
	F.Dst.Int32Val = 99;
	CHECK_FALSE(F.Copy(nullptr, &WideSrc, sizeof(WideSrc), Int32Prop, &F.Dst.Int32Val, sizeof(int32)));
	CHECK(F.Dst.Int32Val == 99);
}

TEST_CASE("VariableTypeConversion::ArgumentRawCopy refuses a typed side that isn't plain old data", "[UAF][unit][MustPass]")
{
	FArgumentConversionTestFixture F;
	const FProperty* StringProp = F.Property(ARGUMENT_FIELD(StringVal));
	REQUIRE_FALSE(StringProp->HasAnyPropertyFlags(CPF_IsPlainOldData));

	F.Src.StringVal = TEXT("Source");
	FString RawDst = TEXT("Untouched");
	CHECK_FALSE(F.Copy(StringProp, &F.Src.StringVal, sizeof(FString), nullptr, &RawDst, sizeof(FString)));
	CHECK(RawDst == TEXT("Untouched"));

	const FString RawSrc = TEXT("Source");
	F.Dst.StringVal = TEXT("Untouched");
	CHECK_FALSE(F.Copy(nullptr, &RawSrc, sizeof(FString), StringProp, &F.Dst.StringVal, sizeof(FString)));
	CHECK(F.Dst.StringVal == TEXT("Untouched"));
}

#undef ARGUMENT_FIELD

} // namespace UE::UAF::Tests
