// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "BindableValue/UAFBindableTypes.h"
#include "BindableValue/UAFPropertyBinding.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "EngineLogs.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "UObject/Class.h"
#include "UAFTestVars.h"
#include "Variables/AnimNextVariableReference.h"

#include <catch2/catch_test_macros.hpp>

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

namespace
{

FUAFPropertyBinding MakeTestBinding()
{
	const FProperty* Prop = FUAFTestVars::StaticStruct()->FindPropertyByName(TEXT("FloatVal"));
	check(Prop);

	FUAFPropertyBinding Binding;
	Binding.SourceType     = EUAFBindingSourceType::Variable;
	Binding.SourceVariable = FAnimNextVariableReference::FromProperty(Prop, FUAFTestVars::StaticStruct());
	return Binding;
}

// ---------------------------------------------------------------------------
// Binary serialization helpers
// ---------------------------------------------------------------------------

template<typename BindableType>
BindableType BinaryRoundTrip(const BindableType& Source)
{
	// Serialize — use FObjectAndNameAsStringProxyArchive to handle UObject* references as strings
	TArray<uint8> Buffer;
	FMemoryWriter MemWriter(Buffer);
	FObjectAndNameAsStringProxyArchive Writer(MemWriter, false);
	UScriptStruct* Struct = BindableType::StaticStruct();
	Struct->SerializeItem(Writer, const_cast<BindableType*>(&Source), nullptr);

	// Deserialize
	BindableType Dest;
	FMemoryReader MemReader(Buffer);
	FObjectAndNameAsStringProxyArchive Reader(MemReader, false);
	Struct->SerializeItem(Reader, &Dest, nullptr);
	return Dest;
}

// ---------------------------------------------------------------------------
// Text serialization helpers
// ---------------------------------------------------------------------------

template<typename BindableType>
BindableType TextRoundTrip(const BindableType& Source)
{
	// Export
	FString Text;
	BindableType Default;
	Source.ExportTextItem(Text, Default, nullptr, 0, nullptr);

	// Import
	BindableType Dest;
	const TCHAR* Buffer = *Text;
	const bool bImported = Dest.ImportTextItem(Buffer, 0, nullptr, nullptr);
	REQUIRE(bImported);
	return Dest;
}

// ---------------------------------------------------------------------------
// Editor-style text injection helper (mimics SetBindingViaText)
// ---------------------------------------------------------------------------

/** Mimics the editor flow: set binding on raw data, export, import back. */
template<typename BindableType>
BindableType EditorStyleSetBinding(const BindableType& Source, const FUAFPropertyBinding& InBinding)
{
	// Step 1: Copy source and set binding (like EnumerateRawData + SetBinding)
	BindableType WithBinding = Source;
	WithBinding.SetBinding(InBinding);

	// Step 2: Export to text (like GetValueAsFormattedString → ExportTextItem)
	FString TextValue;
	BindableType Default;
	WithBinding.ExportTextItem(TextValue, Default, nullptr, 0, nullptr);

	// Step 3: Import back (like SetValueFromFormattedString → ImportText_Direct)
	BindableType Dest;
	const TCHAR* Buffer = *TextValue;
	const bool bImported = Dest.ImportTextItem(Buffer, 0, nullptr, nullptr);
	REQUIRE(bImported);
	return Dest;
}

/** Mimics the editor flow: copy struct, clear binding on copy, export, import back.
 *  This matches the real editor path: EnumerateRawData + ClearBinding + NotifyPostChange.
 *  The exported text will contain __Binding=() (the always-emit empty marker), and ImportTextItem
 *  treats that as no-binding. */
template<typename BindableType>
BindableType EditorStyleClearBinding(const BindableType& Source)
{
	// Step 1: Copy source and clear binding (like EnumerateRawData + ClearBinding on a copy)
	BindableType WithCleared = Source;
	WithCleared.ClearBinding();

	// Step 2: Export to text (like GetValueAsFormattedString -> ExportTextItem)
	FString TextValue;
	BindableType Default;
	WithCleared.ExportTextItem(TextValue, Default, nullptr, 0, nullptr);

	// Step 3: Import back (like SetValueFromFormattedString -> ImportText_Direct)
	BindableType Dest;
	const TCHAR* Buffer = *TextValue;
	const bool bImported = Dest.ImportTextItem(Buffer, 0, nullptr, nullptr);
	REQUIRE(bImported);
	return Dest;
}

} // anonymous namespace

// ===========================================================================
// Binary Serialize round-trip tests
// ===========================================================================

TEST_CASE("FBindableBool.BinarySerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableBool Src(true);
	Src.SetBinding(MakeTestBinding());
	FBindableBool Dst = BinaryRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == true);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableBool.BinarySerialize.NoBinding", "[UAF][unit][MustPass]")
{
	FBindableBool Src(true);
	FBindableBool Dst = BinaryRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == true);
	CHECK_FALSE(Dst.HasBinding());
}

TEST_CASE("FBindableFloat.BinarySerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableFloat Src(42.5f);
	Src.SetBinding(MakeTestBinding());
	FBindableFloat Dst = BinaryRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == 42.5f);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableFloat.BinarySerialize.NoBinding", "[UAF][unit][MustPass]")
{
	FBindableFloat Src(42.5f);
	FBindableFloat Dst = BinaryRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == 42.5f);
	CHECK_FALSE(Dst.HasBinding());
}

TEST_CASE("FBindableDouble.BinarySerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableDouble Src(99.9);
	Src.SetBinding(MakeTestBinding());
	FBindableDouble Dst = BinaryRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == 99.9);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableInt32.BinarySerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableInt32 Src(123);
	Src.SetBinding(MakeTestBinding());
	FBindableInt32 Dst = BinaryRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == 123);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableInt64.BinarySerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableInt64 Src(9876543210LL);
	Src.SetBinding(MakeTestBinding());
	FBindableInt64 Dst = BinaryRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == 9876543210LL);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableByte.BinarySerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableByte Src(42);
	Src.SetBinding(MakeTestBinding());
	FBindableByte Dst = BinaryRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == 42);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableName.BinarySerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableName Src(FName(TEXT("TestName")));
	Src.SetBinding(MakeTestBinding());
	FBindableName Dst = BinaryRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == FName(TEXT("TestName")));
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableVector.BinarySerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableVector Src(FVector(1.0, 2.0, 3.0));
	Src.SetBinding(MakeTestBinding());
	FBindableVector Dst = BinaryRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == FVector(1.0, 2.0, 3.0));
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableQuat.BinarySerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableQuat Src(FQuat(1.0, 2.0, 3.0, 4.0));
	Src.SetBinding(MakeTestBinding());
	FBindableQuat Dst = BinaryRoundTrip(Src);
	CHECK(Dst.GetConstantValue().X == 1.0);
	CHECK(Dst.GetConstantValue().W == 4.0);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableTransform.BinarySerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableTransform Src(FTransform(FQuat(1.0, 2.0, 3.0, 4.0), FVector(5.0, 6.0, 7.0)));
	Src.SetBinding(MakeTestBinding());
	FBindableTransform Dst = BinaryRoundTrip(Src);
	CHECK(Dst.GetConstantValue().GetTranslation().X == 5.0);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableEnum.BinarySerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableEnum Src(EUAFTestEnum::ValueB);
	Src.SetBinding(MakeTestBinding());
	FBindableEnum Dst = BinaryRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == static_cast<int32>(EUAFTestEnum::ValueB));
	CHECK(Dst.GetEnumClass() == StaticEnum<EUAFTestEnum>());
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableStruct.BinarySerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableStruct Src(FUAFTestVars::StaticStruct());
	Src.SetBinding(MakeTestBinding());
	FBindableStruct Dst = BinaryRoundTrip(Src);
	CHECK(Dst.GetStructClass() == FUAFTestVars::StaticStruct());
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableObject.BinarySerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableObject Src(UObject::StaticClass());
	Src.SetBinding(MakeTestBinding());
	FBindableObject Dst = BinaryRoundTrip(Src);
	CHECK(Dst.GetObjectClass() == UObject::StaticClass());
	CHECK(Dst.HasBinding());
}

// ===========================================================================
// Text ExportTextItem/ImportTextItem round-trip tests
// ===========================================================================

TEST_CASE("FBindableBool.TextSerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableBool Src(true);
	Src.SetBinding(MakeTestBinding());
	FBindableBool Dst = TextRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == true);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableBool.TextSerialize.NoBinding", "[UAF][unit][MustPass]")
{
	FBindableBool Src(true);

	FString Text;
	FBindableBool Default;
	Src.ExportTextItem(Text, Default, nullptr, 0, nullptr);
	// __Binding=() must ALWAYS be emitted (even without a binding) so that the RigVM
	// controller's text comparison detects binding state changes. See ExportBindingText.
	CHECK(Text.Contains(TEXT("__Binding=()")));

	FBindableBool Dst = TextRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == true);
	CHECK_FALSE(Dst.HasBinding());
}

TEST_CASE("FBindableFloat.TextSerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableFloat Src(42.5f);
	Src.SetBinding(MakeTestBinding());
	FBindableFloat Dst = TextRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == 42.5f);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableDouble.TextSerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableDouble Src(99.9);
	Src.SetBinding(MakeTestBinding());
	FBindableDouble Dst = TextRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == 99.9);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableInt32.TextSerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableInt32 Src(123);
	Src.SetBinding(MakeTestBinding());
	FBindableInt32 Dst = TextRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == 123);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableInt64.TextSerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableInt64 Src(9876543210LL);
	Src.SetBinding(MakeTestBinding());
	FBindableInt64 Dst = TextRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == 9876543210LL);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableByte.TextSerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableByte Src(42);
	Src.SetBinding(MakeTestBinding());
	FBindableByte Dst = TextRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == 42);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableName.TextSerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableName Src(FName(TEXT("TestName")));
	Src.SetBinding(MakeTestBinding());
	FBindableName Dst = TextRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == FName(TEXT("TestName")));
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableVector.TextSerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableVector Src(FVector(1.0, 2.0, 3.0));
	Src.SetBinding(MakeTestBinding());
	FBindableVector Dst = TextRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == FVector(1.0, 2.0, 3.0));
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableQuat.TextSerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableQuat Src(FQuat(1.0, 2.0, 3.0, 4.0));
	Src.SetBinding(MakeTestBinding());
	FBindableQuat Dst = TextRoundTrip(Src);
	CHECK(Dst.GetConstantValue().X == 1.0);
	CHECK(Dst.GetConstantValue().W == 4.0);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableTransform.TextSerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableTransform Src(FTransform(FQuat(1.0, 2.0, 3.0, 4.0), FVector(5.0, 6.0, 7.0)));
	Src.SetBinding(MakeTestBinding());
	FBindableTransform Dst = TextRoundTrip(Src);
	CHECK(Dst.GetConstantValue().GetTranslation().X == 5.0);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableEnum.TextSerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableEnum Src(EUAFTestEnum::ValueB);
	Src.SetBinding(MakeTestBinding());
	FBindableEnum Dst = TextRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == static_cast<int32>(EUAFTestEnum::ValueB));
	CHECK(Dst.GetEnumClass() == StaticEnum<EUAFTestEnum>());
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableStruct.TextSerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableStruct Src(FUAFTestVars::StaticStruct());
	Src.SetBinding(MakeTestBinding());
	FBindableStruct Dst = TextRoundTrip(Src);
	CHECK(Dst.GetStructClass() == FUAFTestVars::StaticStruct());
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableObject.TextSerialize.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableObject Src(UObject::StaticClass());
	Src.SetBinding(MakeTestBinding());
	FBindableObject Dst = TextRoundTrip(Src);
	CHECK(Dst.GetObjectClass() == UObject::StaticClass());
	CHECK(Dst.HasBinding());
}

// ===========================================================================
// Editor-style set/clear binding tests (mimics SetBindingViaText flow)
// ===========================================================================

TEST_CASE("FBindableBool.EditorSetBinding", "[UAF][unit][MustPass]")
{
	FBindableBool Src(true);
	FBindableBool Dst = EditorStyleSetBinding(Src, MakeTestBinding());
	CHECK(Dst.GetConstantValue() == true);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableFloat.EditorSetBinding", "[UAF][unit][MustPass]")
{
	FBindableFloat Src(42.5f);
	FBindableFloat Dst = EditorStyleSetBinding(Src, MakeTestBinding());
	CHECK(Dst.GetConstantValue() == 42.5f);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableDouble.EditorSetBinding", "[UAF][unit][MustPass]")
{
	FBindableDouble Src(99.9);
	FBindableDouble Dst = EditorStyleSetBinding(Src, MakeTestBinding());
	CHECK(Dst.GetConstantValue() == 99.9);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableInt32.EditorSetBinding", "[UAF][unit][MustPass]")
{
	FBindableInt32 Src(123);
	FBindableInt32 Dst = EditorStyleSetBinding(Src, MakeTestBinding());
	CHECK(Dst.GetConstantValue() == 123);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableInt64.EditorSetBinding", "[UAF][unit][MustPass]")
{
	FBindableInt64 Src(9876543210LL);
	FBindableInt64 Dst = EditorStyleSetBinding(Src, MakeTestBinding());
	CHECK(Dst.GetConstantValue() == 9876543210LL);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableByte.EditorSetBinding", "[UAF][unit][MustPass]")
{
	FBindableByte Src(42);
	FBindableByte Dst = EditorStyleSetBinding(Src, MakeTestBinding());
	CHECK(Dst.GetConstantValue() == 42);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableName.EditorSetBinding", "[UAF][unit][MustPass]")
{
	FBindableName Src(FName(TEXT("TestName")));
	FBindableName Dst = EditorStyleSetBinding(Src, MakeTestBinding());
	CHECK(Dst.GetConstantValue() == FName(TEXT("TestName")));
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableVector.EditorSetBinding", "[UAF][unit][MustPass]")
{
	FBindableVector Src(FVector(1.0, 2.0, 3.0));
	FBindableVector Dst = EditorStyleSetBinding(Src, MakeTestBinding());
	CHECK(Dst.GetConstantValue() == FVector(1.0, 2.0, 3.0));
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableQuat.EditorSetBinding", "[UAF][unit][MustPass]")
{
	FBindableQuat Src(FQuat(1.0, 2.0, 3.0, 4.0));
	FBindableQuat Dst = EditorStyleSetBinding(Src, MakeTestBinding());
	CHECK(Dst.GetConstantValue().X == 1.0);
	CHECK(Dst.GetConstantValue().W == 4.0);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableTransform.EditorSetBinding", "[UAF][unit][MustPass]")
{
	FBindableTransform Src(FTransform(FQuat(1.0, 2.0, 3.0, 4.0), FVector(5.0, 6.0, 7.0)));
	FBindableTransform Dst = EditorStyleSetBinding(Src, MakeTestBinding());
	CHECK(Dst.GetConstantValue().GetTranslation().X == 5.0);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableEnum.EditorSetBinding", "[UAF][unit][MustPass]")
{
	FBindableEnum Src(EUAFTestEnum::ValueB);
	FBindableEnum Dst = EditorStyleSetBinding(Src, MakeTestBinding());
	CHECK(Dst.GetConstantValue() == static_cast<int32>(EUAFTestEnum::ValueB));
	CHECK(Dst.GetEnumClass() == StaticEnum<EUAFTestEnum>());
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableStruct.EditorSetBinding", "[UAF][unit][MustPass]")
{
	FBindableStruct Src(FUAFTestVars::StaticStruct());
	FBindableStruct Dst = EditorStyleSetBinding(Src, MakeTestBinding());
	CHECK(Dst.GetStructClass() == FUAFTestVars::StaticStruct());
	CHECK(Dst.HasBinding());
}

// ===========================================================================
// Self-comparison export tests (simulates FRigVMMemoryStorageStruct::GetDataAsString
// which passes Data as both value and default)
// ===========================================================================

template<typename BindableType>
BindableType SelfComparisonRoundTrip(const BindableType& Source)
{
	// Simulate GetDataAsString(Data, Data): export with self as default
	FString Text;
	Source.ExportTextItem(Text, Source, nullptr, 0, nullptr);

	// Verify the text is well-formed (no leading comma after opening paren)
	CHECK_FALSE(Text.StartsWith(TEXT("(,")));

	// Import into a fresh instance
	BindableType Dest;
	const TCHAR* Buffer = *Text;
	const bool bImported = Dest.ImportTextItem(Buffer, 0, nullptr, nullptr);
	REQUIRE(bImported);
	return Dest;
}

TEST_CASE("FBindableBool.SelfComparisonExport.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableBool Src(true);
	Src.SetBinding(MakeTestBinding());
	FBindableBool Dst = SelfComparisonRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == true);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableBool.SelfComparisonExport.NoBinding", "[UAF][unit][MustPass]")
{
	FBindableBool Src(true);
	FBindableBool Dst = SelfComparisonRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == true);
	CHECK_FALSE(Dst.HasBinding());
}

TEST_CASE("FBindableFloat.SelfComparisonExport.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableFloat Src(42.5f);
	Src.SetBinding(MakeTestBinding());
	FBindableFloat Dst = SelfComparisonRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == 42.5f);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableVector.SelfComparisonExport.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableVector Src(FVector(1.0, 2.0, 3.0));
	Src.SetBinding(MakeTestBinding());
	FBindableVector Dst = SelfComparisonRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == FVector(1.0, 2.0, 3.0));
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableTransform.SelfComparisonExport.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableTransform Src(FTransform(FQuat::Identity, FVector(1.0, 2.0, 3.0)));
	Src.SetBinding(MakeTestBinding());
	FBindableTransform Dst = SelfComparisonRoundTrip(Src);
	CHECK(Dst.GetConstantValue().GetTranslation() == FVector(1.0, 2.0, 3.0));
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableEnum.SelfComparisonExport.WithBinding", "[UAF][unit][MustPass]")
{
	FBindableEnum Src(EUAFTestEnum::ValueB);
	Src.SetBinding(MakeTestBinding());
	FBindableEnum Dst = SelfComparisonRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == static_cast<int32>(EUAFTestEnum::ValueB));
	CHECK(Dst.GetEnumClass() == StaticEnum<EUAFTestEnum>());
	CHECK(Dst.HasBinding());
}

// Editor-style clear binding
TEST_CASE("FBindableBool.EditorClearBinding", "[UAF][unit][MustPass]")
{
	FBindableBool Src(true);
	Src.SetBinding(MakeTestBinding());
	REQUIRE(Src.HasBinding());
	FBindableBool Dst = EditorStyleClearBinding(Src);
	CHECK(Dst.GetConstantValue() == true);
	CHECK_FALSE(Dst.HasBinding());
}

TEST_CASE("FBindableVector.EditorClearBinding", "[UAF][unit][MustPass]")
{
	FBindableVector Src(FVector(1.0, 2.0, 3.0));
	Src.SetBinding(MakeTestBinding());
	REQUIRE(Src.HasBinding());
	FBindableVector Dst = EditorStyleClearBinding(Src);
	CHECK(Dst.GetConstantValue() == FVector(1.0, 2.0, 3.0));
	CHECK_FALSE(Dst.HasBinding());
}

TEST_CASE("FBindableTransform.EditorClearBinding", "[UAF][unit][MustPass]")
{
	FBindableTransform Src(FTransform(FQuat::Identity, FVector(1.0, 2.0, 3.0)));
	Src.SetBinding(MakeTestBinding());
	REQUIRE(Src.HasBinding());
	FBindableTransform Dst = EditorStyleClearBinding(Src);
	CHECK(Dst.GetConstantValue().GetTranslation() == FVector(1.0, 2.0, 3.0));
	CHECK_FALSE(Dst.HasBinding());
}

// ===========================================================================
// FBindableEnum zero-value tests — validates that enum values whose underlying
// int is 0 survive text serialization. Previously ConstantValue=0 was omitted
// because it matched the default int32 value; the round-trip result would still
// be 0 "by accident" (it is the default), so we directly assert that the
// exported text contains the ConstantValue field.
// ===========================================================================

TEST_CASE("FBindableEnum.TextSerialize.ZeroValueIsExported", "[UAF][unit][MustPass]")
{
	FBindableEnum Src(EUAFTestEnum::ValueA); // ValueA == 0

	FString Text;
	FBindableEnum Default;
	Src.ExportTextItem(Text, Default, nullptr, 0, nullptr);

	// The exported text must explicitly contain ConstantValue=0, not omit it
	CHECK(Text.Contains(TEXT("ConstantValue=0")));
	CHECK(Text.Contains(TEXT("EnumClass=")));

	// Verify round-trip import also works
	FBindableEnum Dst;
	const TCHAR* Buffer = *Text;
	REQUIRE(Dst.ImportTextItem(Buffer, 0, nullptr, nullptr));
	CHECK(Dst.GetConstantValue() == static_cast<int32>(EUAFTestEnum::ValueA));
	CHECK(Dst.GetEnumClass() == StaticEnum<EUAFTestEnum>());
}

TEST_CASE("FBindableEnum.TextSerialize.ZeroValueOverwritesNonZero", "[UAF][unit][MustPass]")
{
	// Export ValueA (== 0), then import into a struct that already has ValueB (== 1).
	// If ConstantValue=0 was omitted from the export, the import would leave
	// the destination at ValueB — proving the bug.
	FBindableEnum Src(EUAFTestEnum::ValueA);

	FString Text;
	FBindableEnum Default;
	Src.ExportTextItem(Text, Default, nullptr, 0, nullptr);

	FBindableEnum Dst(EUAFTestEnum::ValueB);
	const TCHAR* Buffer = *Text;
	REQUIRE(Dst.ImportTextItem(Buffer, 0, nullptr, nullptr));
	CHECK(Dst.GetConstantValue() == static_cast<int32>(EUAFTestEnum::ValueA));
	CHECK(Dst.GetEnumClass() == StaticEnum<EUAFTestEnum>());
}

TEST_CASE("FBindableEnum.SelfComparisonExport.ZeroValueIsExported", "[UAF][unit][MustPass]")
{
	// The RigVM path passes Data as both value and default
	FBindableEnum Src(EUAFTestEnum::ValueA); // ValueA == 0

	FString Text;
	Src.ExportTextItem(Text, Src, nullptr, 0, nullptr);

	CHECK_FALSE(Text.StartsWith(TEXT("(,")));
	CHECK(Text.Contains(TEXT("ConstantValue=0")));
	CHECK(Text.Contains(TEXT("EnumClass=")));

	FBindableEnum Dst;
	const TCHAR* Buffer = *Text;
	REQUIRE(Dst.ImportTextItem(Buffer, 0, nullptr, nullptr));
	CHECK(Dst.GetConstantValue() == static_cast<int32>(EUAFTestEnum::ValueA));
	CHECK(Dst.GetEnumClass() == StaticEnum<EUAFTestEnum>());
}

// ===========================================================================
// Sibling binding isolation tests — when multiple FBindableXxx members are
// inside the same parent struct, ImportTextItem receives the full remaining
// buffer. A member MUST NOT pick up __Binding from a later sibling.
// ===========================================================================

TEST_CASE("FBindableBool.ImportTextItem.DoesNotPickUpSiblingBinding", "[UAF][unit][MustPass]")
{
	// Simulate the buffer that UScriptStruct::ImportText passes when importing
	// BoolVal inside a parent struct where a LATER sibling (Int64Val) has a binding:
	//   (BoolVal=(ConstantValue=True),Int64Val=(ConstantValue=0,__Binding=(...)))
	// When importing BoolVal, the buffer starts at "(ConstantValue=True),Int64Val=..."
	const FString Buffer = TEXT("(ConstantValue=True),Int64Val=(ConstantValue=0,__Binding=(SourceType=Variable,SourceVariable=(Name=\"FloatVal\")))");
	const TCHAR* Ptr = *Buffer;

	FBindableBool Dst;
	const bool bImported = Dst.ImportTextItem(Ptr, 0, nullptr, nullptr);
	REQUIRE(bImported);
	CHECK(Dst.GetConstantValue() == true);
	CHECK_FALSE(Dst.HasBinding()); // Must NOT pick up Int64Val's __Binding
}

TEST_CASE("FBindableFloat.ImportTextItem.DoesNotPickUpSiblingBinding", "[UAF][unit][MustPass]")
{
	const FString Buffer = TEXT("(ConstantValue=42.500000),NextProp=(ConstantValue=0,__Binding=(SourceType=Variable,SourceVariable=(Name=\"FloatVal\")))");
	const TCHAR* Ptr = *Buffer;

	FBindableFloat Dst;
	const bool bImported = Dst.ImportTextItem(Ptr, 0, nullptr, nullptr);
	REQUIRE(bImported);
	CHECK(Dst.GetConstantValue() == 42.5f);
	CHECK_FALSE(Dst.HasBinding());
}

TEST_CASE("FBindableInt64.ImportTextItem.PicksUpOwnBinding", "[UAF][unit][MustPass]")
{
	// The member that DOES have the binding should still import it correctly
	const FString Buffer = TEXT("(ConstantValue=99,__Binding=(SourceType=Variable,SourceVariable=(Name=\"FloatVal\")))");
	const TCHAR* Ptr = *Buffer;

	FBindableInt64 Dst;
	const bool bImported = Dst.ImportTextItem(Ptr, 0, nullptr, nullptr);
	REQUIRE(bImported);
	CHECK(Dst.GetConstantValue() == 99);
	CHECK(Dst.HasBinding());
}

TEST_CASE("FBindableVector.ImportTextItem.DoesNotPickUpSiblingBinding", "[UAF][unit][MustPass]")
{
	// FVector has nested parens in its ConstantValue — make sure the struct boundary detection handles this
	const FString Buffer = TEXT("(ConstantValue=(X=1.000000,Y=2.000000,Z=3.000000)),Sibling=(ConstantValue=0,__Binding=(SourceType=Variable,SourceVariable=(Name=\"FloatVal\")))");
	const TCHAR* Ptr = *Buffer;

	FBindableVector Dst;
	const bool bImported = Dst.ImportTextItem(Ptr, 0, nullptr, nullptr);
	REQUIRE(bImported);
	CHECK(Dst.GetConstantValue() == FVector(1.0, 2.0, 3.0));
	CHECK_FALSE(Dst.HasBinding());
}

TEST_CASE("FBindableTransform.ImportTextItem.DoesNotPickUpSiblingBinding", "[UAF][unit][MustPass]")
{
	// FTransform has deeply nested parens -- verify struct boundary detection handles it
	const FString Buffer = TEXT("(ConstantValue=(Rotation=(X=0.000000,Y=0.000000,Z=0.000000,W=1.000000),Translation=(X=1.000000,Y=2.000000,Z=3.000000),Scale3D=(X=1.000000,Y=1.000000,Z=1.000000))),Sibling=(ConstantValue=0,__Binding=(SourceType=Variable,SourceVariable=(Name=\"FloatVal\")))");
	const TCHAR* Ptr = *Buffer;

	FBindableTransform Dst;
	const bool bImported = Dst.ImportTextItem(Ptr, 0, nullptr, nullptr);
	REQUIRE(bImported);
	CHECK(Dst.GetConstantValue().GetTranslation() == FVector(1.0, 2.0, 3.0));
	CHECK_FALSE(Dst.HasBinding());
}

// ===========================================================================
// Plain value text import tests -- text saved before a property became a
// bindable holds the bare value, e.g. NextUpdateInterruptMode=DoNotInterrupt.
// ===========================================================================

TEST_CASE("FBindableFloat.ImportTextItem.PlainValue", "[UAF][unit][MustPass]")
{
	const FString Buffer = TEXT("0.200000,NextProp=(ConstantValue=0,__Binding=())");
	const TCHAR* Ptr = *Buffer;

	FBindableFloat Dst;
	REQUIRE(Dst.ImportTextItem(Ptr, 0, nullptr, nullptr));
	CHECK(Dst.GetConstantValue() == 0.2f);
	CHECK_FALSE(Dst.HasBinding());
	CHECK(FString(Ptr).StartsWith(TEXT(",NextProp=")));
}

TEST_CASE("FBindableFloat.ImportTextItem.BindingFirstIsNotPlainValue", "[UAF][unit][MustPass]")
{
	FBindableFloat Src;
	Src.SetBinding(MakeTestBinding());
	FString Exported;
	Src.ExportTextItem(Exported, FBindableFloat(), nullptr, 0, nullptr);
	const int32 BindingIndex = Exported.Find(TEXT("__Binding="));
	REQUIRE(BindingIndex != INDEX_NONE);

	const FString Buffer = TEXT("(") + Exported.Mid(BindingIndex) + TEXT(",NextProp=(ConstantValue=0)");
	const TCHAR* Ptr = *Buffer;

	FBindableFloat Dst(0.5f);
	REQUIRE(Dst.ImportTextItem(Ptr, 0, nullptr, nullptr));
	CHECK(Dst.HasBinding());
	CHECK(Dst.GetConstantValue() == 0.5f);
	CHECK(FString(Ptr).StartsWith(TEXT(",NextProp=")));
}

TEST_CASE("FBindableBool.ImportTextItem.PlainValue", "[UAF][unit][MustPass]")
{
	const FString Buffer = TEXT("True,NextProp=(ConstantValue=0)");
	const TCHAR* Ptr = *Buffer;

	FBindableBool Dst;
	REQUIRE(Dst.ImportTextItem(Ptr, 0, nullptr, nullptr));
	CHECK(Dst.GetConstantValue() == true);
	CHECK(FString(Ptr).StartsWith(TEXT(",NextProp=")));
}

TEST_CASE("FBindableEnum.ImportTextItem.PlainValue", "[UAF][unit][MustPass]")
{
	const FString Buffer = TEXT("ValueC,NextProp=(ConstantValue=0,__Binding=())");
	const TCHAR* Ptr = *Buffer;

	FBindableEnum Dst(EUAFTestEnum::ValueA);
	REQUIRE(Dst.ImportTextItem(Ptr, 0, nullptr, nullptr));
	CHECK(Dst.GetConstantValue() == static_cast<int32>(EUAFTestEnum::ValueC));
	CHECK(Dst.GetEnumClass() == StaticEnum<EUAFTestEnum>());
	CHECK(FString(Ptr).StartsWith(TEXT(",NextProp=")));
}

TEST_CASE("FBindableEnum.ImportTextItem.PlainValue.Flags", "[UAF][unit][MustPass]")
{
	const FString Buffer = TEXT("FlagA | FlagC,NextProp=(ConstantValue=0,__Binding=())");
	const TCHAR* Ptr = *Buffer;

	FBindableEnum Dst(StaticEnum<EUAFTestFlagsEnum>());
	REQUIRE(Dst.ImportTextItem(Ptr, 0, nullptr, nullptr));
	CHECK(Dst.GetConstantValue() == static_cast<int32>(EUAFTestFlagsEnum::FlagA | EUAFTestFlagsEnum::FlagC));
	CHECK(FString(Ptr).StartsWith(TEXT(",NextProp=")));
}

TEST_CASE("FBindableEnum.ImportTextItem.PlainValue.Number", "[UAF][unit][MustPass]")
{
	const FString Buffer = TEXT("2,NextProp=(ConstantValue=0,__Binding=())");
	const TCHAR* Ptr = *Buffer;

	FBindableEnum Dst(EUAFTestEnum::ValueA);
	REQUIRE(Dst.ImportTextItem(Ptr, 0, nullptr, nullptr));
	CHECK(Dst.GetConstantValue() == static_cast<int32>(EUAFTestEnum::ValueC));
	CHECK(FString(Ptr).StartsWith(TEXT(",NextProp=")));
}

TEST_CASE("FBindableEnum.ImportTextItem.PlainValue.ClearsBinding", "[UAF][unit][MustPass]")
{
	const FString Buffer = TEXT("ValueB");
	const TCHAR* Ptr = *Buffer;

	FBindableEnum Dst(EUAFTestEnum::ValueA);
	Dst.SetBinding(MakeTestBinding());
	REQUIRE(Dst.ImportTextItem(Ptr, 0, nullptr, nullptr));
	CHECK(Dst.GetConstantValue() == static_cast<int32>(EUAFTestEnum::ValueB));
	CHECK_FALSE(Dst.HasBinding());
}

TEST_CASE("FBindableEnum.ImportTextItem.PlainValue.UnknownName", "[UAF][unit][MustPass]")
{
	const FString Buffer = TEXT("NotAValue,NextProp=(ConstantValue=0)");
	const TCHAR* Ptr = *Buffer;

	FBindableEnum Dst(EUAFTestEnum::ValueB);
	CHECK_FALSE(Dst.ImportTextItem(Ptr, 0, nullptr, nullptr));
	CHECK(Dst.GetConstantValue() == static_cast<int32>(EUAFTestEnum::ValueB));
	CHECK(Ptr == *Buffer);
}

TEST_CASE("FBindableEnum.ImportTextItem.PlainValue.NoEnumClass", "[UAF][unit][MustPass]")
{
	const FString Buffer = TEXT("ValueC");
	const TCHAR* Ptr = *Buffer;

	FBindableEnum Dst;
	CHECK_FALSE(Dst.ImportTextItem(Ptr, 0, nullptr, nullptr));
	CHECK(Ptr == *Buffer);
}

TEST_CASE("FBindableVector.ImportTextItem.PlainValue", "[UAF][unit][MustPass]")
{
	const FString Buffer = TEXT("(X=1.000000,Y=2.000000,Z=3.000000),NextProp=(ConstantValue=0)");
	const TCHAR* Ptr = *Buffer;

	FBindableVector Dst;
	REQUIRE(Dst.ImportTextItem(Ptr, 0, nullptr, nullptr));
	CHECK(Dst.GetConstantValue() == FVector(1.0, 2.0, 3.0));
	CHECK_FALSE(Dst.HasBinding());
	CHECK(FString(Ptr).StartsWith(TEXT(",NextProp=")));
}

TEST_CASE("FBindableQuat.ImportTextItem.PlainValue", "[UAF][unit][MustPass]")
{
	const FString Buffer = TEXT("(X=0.000000,Y=0.000000,Z=0.707000,W=0.707000)");
	const TCHAR* Ptr = *Buffer;

	FBindableQuat Dst;
	REQUIRE(Dst.ImportTextItem(Ptr, 0, nullptr, nullptr));
	CHECK(Dst.GetConstantValue().Equals(FQuat(0.0, 0.0, 0.707, 0.707)));
}

TEST_CASE("FBindableTransform.ImportTextItem.PlainValue", "[UAF][unit][MustPass]")
{
	const FString Buffer = TEXT("(Rotation=(X=0.000000,Y=0.000000,Z=0.000000,W=1.000000),Translation=(X=1.000000,Y=2.000000,Z=3.000000),Scale3D=(X=1.000000,Y=1.000000,Z=1.000000)),NextProp=(ConstantValue=0)");
	const TCHAR* Ptr = *Buffer;

	FBindableTransform Dst;
	REQUIRE(Dst.ImportTextItem(Ptr, 0, nullptr, nullptr));
	CHECK(Dst.GetConstantValue().GetTranslation() == FVector(1.0, 2.0, 3.0));
	CHECK(FString(Ptr).StartsWith(TEXT(",NextProp=")));
}

TEST_CASE("FBindableStruct.ImportTextItem.PlainValue", "[UAF][unit][MustPass]")
{
	const FString Buffer = TEXT("(Vec=(X=4.000000,Y=5.000000,Z=6.000000)),NextProp=(ConstantValue=0)");
	const TCHAR* Ptr = *Buffer;

	FBindableStruct Dst(FUAFNestedTestStruct::StaticStruct());
	REQUIRE(Dst.ImportTextItem(Ptr, 0, nullptr, nullptr));
	const FUAFNestedTestStruct* Imported = Dst.GetConstantValue().GetPtr<FUAFNestedTestStruct>();
	REQUIRE(Imported != nullptr);
	CHECK(Imported->Vec == FVector(4.0, 5.0, 6.0));
	CHECK(Dst.GetStructClass() == FUAFNestedTestStruct::StaticStruct());
	CHECK(FString(Ptr).StartsWith(TEXT(",NextProp=")));
}

TEST_CASE("FBindableStruct.ImportTextItem.PlainValue.NativeToken", "[UAF][unit][MustPass]")
{
	// FGuid has a native ExportTextItem that writes a bare token with no brackets.
	const FGuid Guid(0x01234567, 0x89ABCDEF, 0x02468ACE, 0x13579BDF);
	FString Buffer;
	TBaseStructure<FGuid>::Get()->ExportText(Buffer, &Guid, nullptr, nullptr, PPF_None, nullptr);
	REQUIRE_FALSE(Buffer.StartsWith(TEXT("(")));
	Buffer += TEXT(",NextProp=(ConstantValue=0)");
	const TCHAR* Ptr = *Buffer;

	FBindableStruct Dst(TBaseStructure<FGuid>::Get());
	REQUIRE(Dst.ImportTextItem(Ptr, 0, nullptr, nullptr));
	const FGuid* Imported = Dst.GetConstantValue().GetPtr<FGuid>();
	REQUIRE(Imported != nullptr);
	CHECK(*Imported == Guid);
	CHECK(Dst.GetStructClass() == TBaseStructure<FGuid>::Get());
	CHECK(FString(Ptr).StartsWith(TEXT(",NextProp=")));
}

TEST_CASE("FBindableStruct.ImportTextItem.PlainValue.NoStructClass", "[UAF][unit][MustPass]")
{
	const FString Buffer = TEXT("(Vec=(X=4.000000,Y=5.000000,Z=6.000000))");
	const TCHAR* Ptr = *Buffer;

	FBindableStruct Dst;
	CHECK_FALSE(Dst.ImportTextItem(Ptr, 0, nullptr, nullptr));
	CHECK(Ptr == *Buffer);
}

TEST_CASE("FUAFBindableMismatchNewFormat.ImportText.PlainValues", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchOldFormat Old;
	Old.EnumVal = EUAFTestEnum::ValueC;
	Old.ByteEnumVal = EUAFTestByteEnum::ByteC;
	Old.StructVal.Vec = FVector(4.0, 5.0, 6.0);

	FString Text;
	FUAFBindableMismatchOldFormat::StaticStruct()->ExportText(Text, &Old, nullptr, nullptr, PPF_None, nullptr);

	// EnumClass and StructClass come from the owning type's default constructor in real data.
	FUAFBindableMismatchNewFormat New;
	New.EnumVal = FBindableEnum(EUAFTestEnum::ValueA);
	New.ByteEnumVal = FBindableEnum(StaticEnum<EUAFTestByteEnum::Type>());
	New.StructVal = FBindableStruct(FUAFNestedTestStruct::StaticStruct());

	REQUIRE(FUAFBindableMismatchNewFormat::StaticStruct()->ImportText(*Text, &New, nullptr, PPF_None, nullptr, TEXT("FUAFBindableMismatchNewFormat")) != nullptr);
	CHECK(New.bBoolVal.GetConstantValue() == true);
	CHECK(New.FloatVal.GetConstantValue() == 42.5f);
	CHECK(New.DoubleVal.GetConstantValue() == 3.14);
	CHECK(New.Int32Val.GetConstantValue() == 123);
	CHECK(New.Int64Val.GetConstantValue() == 9876543210LL);
	CHECK(New.ByteVal.GetConstantValue() == 7);
	CHECK(New.NameVal.GetConstantValue() == FName(TEXT("TestName")));
	CHECK(New.VectorVal.GetConstantValue() == FVector(1.0, 2.0, 3.0));
	CHECK(New.QuatVal.GetConstantValue().Equals(Old.QuatVal));
	CHECK(New.TransformVal.GetConstantValue().GetTranslation() == FVector(10.0, 20.0, 30.0));
	REQUIRE(New.StructVal.GetConstantValue().GetPtr<FUAFNestedTestStruct>() != nullptr);
	CHECK(New.StructVal.GetConstantValue().GetPtr<FUAFNestedTestStruct>()->Vec == FVector(4.0, 5.0, 6.0));
	CHECK(New.EnumVal.GetConstantValue() == static_cast<int32>(EUAFTestEnum::ValueC));
	CHECK(New.ByteEnumVal.GetConstantValue() == static_cast<int32>(EUAFTestByteEnum::ByteC));
	CHECK(New.ObjectVal.GetConstantValue() == nullptr);
}

// ===========================================================================
// Binding-clear change detection tests -- verifies that the RigVM controller's
// SetPinDefaultValue text comparison (RigVMController.cpp) can detect when a
// binding is set or cleared. This is the bug that the always-emit __Binding=()
// behavior in ExportBindingText was introduced to fix.
// ===========================================================================

TEST_CASE("FBindableFloat.TextSerialize.BindingClearProducesDifferentText", "[UAF][unit][MustPass]")
{
	FBindableFloat Default;

	// 1. Export with no binding
	FBindableFloat Unbound(42.5f);
	FString UnboundText;
	Unbound.ExportTextItem(UnboundText, Default, nullptr, 0, nullptr);

	// 2. Set a binding and export
	FBindableFloat Bound(42.5f);
	Bound.SetBinding(MakeTestBinding());
	FString BoundText;
	Bound.ExportTextItem(BoundText, Default, nullptr, 0, nullptr);

	// 3. Clear the binding and export
	FBindableFloat Cleared(42.5f);
	Cleared.SetBinding(MakeTestBinding());
	Cleared.ClearBinding();
	FString ClearedText;
	Cleared.ExportTextItem(ClearedText, Default, nullptr, 0, nullptr);

	// Bound text differs from unbound (binding is visible in exported text)
	CHECK(BoundText != UnboundText);
	// Cleared text differs from bound (clearing is detectable by text comparison)
	CHECK(ClearedText != BoundText);
	// Cleared text contains the empty binding marker
	CHECK(ClearedText.Contains(TEXT("__Binding=()")));
	// Unbound also has the empty marker (always-emit behavior)
	CHECK(UnboundText.Contains(TEXT("__Binding=()")));
}

TEST_CASE("FBindableFloat.TextSerialize.HashStability", "[UAF][unit][MustPass]")
{
	FBindableFloat Src(42.5f);
	FBindableFloat Default;

	FString Text1, Text2;
	Src.ExportTextItem(Text1, Default, nullptr, 0, nullptr);
	Src.ExportTextItem(Text2, Default, nullptr, 0, nullptr);

	CHECK(GetTypeHash(Text1) == GetTypeHash(Text2));
}

// ===========================================================================
// SerializeFromMismatchedTag upgrade tests
// ===========================================================================

#if WITH_SERIALIZE_FROM_MISMATCHED_TAG

namespace
{

/** Serialize OldStruct data, deserialize into NewStruct — triggers SerializeFromMismatchedTag. */
template<typename TOld, typename TNew>
TNew MismatchRoundTrip(const TOld& OldInstance)
{
	FLogScopedVerbosityOverride AnimLogSuppressor(&LogAnimation, ELogVerbosity::Fatal);
	FLogScopedVerbosityOverride ClassLogSuppressor(&LogClass, ELogVerbosity::Error);

	UScriptStruct* OldStruct = TOld::StaticStruct();
	UScriptStruct* NewStruct = TNew::StaticStruct();

	TArray<uint8> Buffer;
	FMemoryWriter MemWriter(Buffer);
	FObjectAndNameAsStringProxyArchive Writer(MemWriter, false);
	OldStruct->SerializeTaggedProperties(Writer, (uint8*)&OldInstance, OldStruct, nullptr);

	TNew NewInstance;
	FMemoryReader MemReader(Buffer);
	FObjectAndNameAsStringProxyArchive Reader(MemReader, false);
	NewStruct->SerializeTaggedProperties(Reader, (uint8*)&NewInstance, NewStruct, nullptr);

	return NewInstance;
}

} /* anonymous namespace */

// ===========================================================================
// 1. POD type upgrades — happy path
// ===========================================================================

TEST_CASE("FBindableBool.MismatchedTag.Upgrade", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchOldFormat Old;
	Old.bBoolVal = true;
	auto New = MismatchRoundTrip<FUAFBindableMismatchOldFormat, FUAFBindableMismatchNewFormat>(Old);
	CHECK(New.bBoolVal.GetConstantValue() == true);
	CHECK_FALSE(New.bBoolVal.HasBinding());
}

TEST_CASE("FBindableFloat.MismatchedTag.Upgrade", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchOldFormat Old;
	Old.FloatVal = 42.5f;
	auto New = MismatchRoundTrip<FUAFBindableMismatchOldFormat, FUAFBindableMismatchNewFormat>(Old);
	CHECK(New.FloatVal.GetConstantValue() == 42.5f);
	CHECK_FALSE(New.FloatVal.HasBinding());
}

TEST_CASE("FBindableDouble.MismatchedTag.Upgrade", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchOldFormat Old;
	Old.DoubleVal = 3.14;
	auto New = MismatchRoundTrip<FUAFBindableMismatchOldFormat, FUAFBindableMismatchNewFormat>(Old);
	CHECK(New.DoubleVal.GetConstantValue() == 3.14);
}

TEST_CASE("FBindableInt32.MismatchedTag.Upgrade", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchOldFormat Old;
	Old.Int32Val = -999;
	auto New = MismatchRoundTrip<FUAFBindableMismatchOldFormat, FUAFBindableMismatchNewFormat>(Old);
	CHECK(New.Int32Val.GetConstantValue() == -999);
}

TEST_CASE("FBindableInt64.MismatchedTag.Upgrade", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchOldFormat Old;
	Old.Int64Val = 9876543210LL;
	auto New = MismatchRoundTrip<FUAFBindableMismatchOldFormat, FUAFBindableMismatchNewFormat>(Old);
	CHECK(New.Int64Val.GetConstantValue() == 9876543210LL);
}

TEST_CASE("FBindableByte.MismatchedTag.Upgrade", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchOldFormat Old;
	Old.ByteVal = 255;
	auto New = MismatchRoundTrip<FUAFBindableMismatchOldFormat, FUAFBindableMismatchNewFormat>(Old);
	CHECK(New.ByteVal.GetConstantValue() == 255);
}

TEST_CASE("FBindableName.MismatchedTag.Upgrade", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchOldFormat Old;
	Old.NameVal = FName(TEXT("SomeTestName"));
	auto New = MismatchRoundTrip<FUAFBindableMismatchOldFormat, FUAFBindableMismatchNewFormat>(Old);
	CHECK(New.NameVal.GetConstantValue() == FName(TEXT("SomeTestName")));
}

TEST_CASE("FBindableName.MismatchedTag.Upgrade.EmptyName", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchOldFormat Old;
	Old.NameVal = NAME_None;
	auto New = MismatchRoundTrip<FUAFBindableMismatchOldFormat, FUAFBindableMismatchNewFormat>(Old);
	CHECK(New.NameVal.GetConstantValue() == NAME_None);
	CHECK_FALSE(New.NameVal.HasBinding());
}

// ===========================================================================
// 2. Struct-value type upgrades — happy path
// ===========================================================================

TEST_CASE("FBindableVector.MismatchedTag.Upgrade", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchOldFormat Old;
	Old.VectorVal = FVector(1.0, 2.0, 3.0);
	auto New = MismatchRoundTrip<FUAFBindableMismatchOldFormat, FUAFBindableMismatchNewFormat>(Old);
	CHECK(New.VectorVal.GetConstantValue().Equals(FVector(1.0, 2.0, 3.0)));
}

TEST_CASE("FBindableQuat.MismatchedTag.Upgrade", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchOldFormat Old;
	Old.QuatVal = FQuat(0.0, 0.0, 0.707, 0.707);
	auto New = MismatchRoundTrip<FUAFBindableMismatchOldFormat, FUAFBindableMismatchNewFormat>(Old);
	CHECK(New.QuatVal.GetConstantValue().Equals(FQuat(0.0, 0.0, 0.707, 0.707), KINDA_SMALL_NUMBER));
}

TEST_CASE("FBindableTransform.MismatchedTag.Upgrade", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchOldFormat Old;
	Old.TransformVal = FTransform(FQuat::Identity, FVector(10.0, 20.0, 30.0), FVector(2.0));
	auto New = MismatchRoundTrip<FUAFBindableMismatchOldFormat, FUAFBindableMismatchNewFormat>(Old);
	CHECK(New.TransformVal.GetConstantValue().GetTranslation().Equals(FVector(10.0, 20.0, 30.0)));
	CHECK(New.TransformVal.GetConstantValue().GetRotation().Equals(FQuat::Identity, KINDA_SMALL_NUMBER));
	CHECK(New.TransformVal.GetConstantValue().GetScale3D().Equals(FVector(2.0)));
}

// ===========================================================================
// 3. Struct-value LWC cross-precision upgrades
// ===========================================================================

TEST_CASE("FBindableVector.MismatchedTag.Upgrade.FromVector3f", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchLWCFloat Old;
	Old.VectorVal = FVector3f(4.0f, 5.0f, 6.0f);
	auto New = MismatchRoundTrip<FUAFBindableMismatchLWCFloat, FUAFBindableMismatchLWCNewFormat>(Old);
	CHECK(New.VectorVal.GetConstantValue().Equals(FVector(4.0, 5.0, 6.0), KINDA_SMALL_NUMBER));
}

TEST_CASE("FBindableVector.MismatchedTag.Upgrade.FromVector3d", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchLWCDouble Old;
	Old.VectorVal = FVector3d(7.0, 8.0, 9.0);
	auto New = MismatchRoundTrip<FUAFBindableMismatchLWCDouble, FUAFBindableMismatchLWCNewFormat>(Old);
	CHECK(New.VectorVal.GetConstantValue().Equals(FVector(7.0, 8.0, 9.0), KINDA_SMALL_NUMBER));
}

TEST_CASE("FBindableQuat.MismatchedTag.Upgrade.FromQuat4f", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchLWCFloat Old;
	Old.QuatVal = FQuat4f(0.0f, 1.0f, 0.0f, 0.0f);
	auto New = MismatchRoundTrip<FUAFBindableMismatchLWCFloat, FUAFBindableMismatchLWCNewFormat>(Old);
	CHECK(New.QuatVal.GetConstantValue().Equals(FQuat(0.0, 1.0, 0.0, 0.0), KINDA_SMALL_NUMBER));
}

TEST_CASE("FBindableQuat.MismatchedTag.Upgrade.FromQuat4d", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchLWCDouble Old;
	Old.QuatVal = FQuat4d(0.0, 0.0, 1.0, 0.0);
	auto New = MismatchRoundTrip<FUAFBindableMismatchLWCDouble, FUAFBindableMismatchLWCNewFormat>(Old);
	CHECK(New.QuatVal.GetConstantValue().Equals(FQuat(0.0, 0.0, 1.0, 0.0), KINDA_SMALL_NUMBER));
}

TEST_CASE("FBindableTransform.MismatchedTag.Upgrade.FromTransform3f", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchLWCFloat Old;
	Old.TransformVal = FTransform3f(FQuat4f::Identity, FVector3f(11.0f, 22.0f, 33.0f), FVector3f(2.0f));
	auto New = MismatchRoundTrip<FUAFBindableMismatchLWCFloat, FUAFBindableMismatchLWCNewFormat>(Old);
	CHECK(New.TransformVal.GetConstantValue().GetTranslation().Equals(FVector(11.0, 22.0, 33.0), KINDA_SMALL_NUMBER));
	CHECK(New.TransformVal.GetConstantValue().GetScale3D().Equals(FVector(2.0), KINDA_SMALL_NUMBER));
}

TEST_CASE("FBindableTransform.MismatchedTag.Upgrade.FromTransform3d", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchLWCDouble Old;
	Old.TransformVal = FTransform3d(FQuat4d::Identity, FVector3d(44.0, 55.0, 66.0), FVector3d(3.0));
	auto New = MismatchRoundTrip<FUAFBindableMismatchLWCDouble, FUAFBindableMismatchLWCNewFormat>(Old);
	CHECK(New.TransformVal.GetConstantValue().GetTranslation().Equals(FVector(44.0, 55.0, 66.0), KINDA_SMALL_NUMBER));
	CHECK(New.TransformVal.GetConstantValue().GetScale3D().Equals(FVector(3.0), KINDA_SMALL_NUMBER));
}

// ===========================================================================
// 4. Enum upgrades — type recovery
// ===========================================================================

TEST_CASE("FBindableEnum.MismatchedTag.Upgrade", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchOldFormat Old;
	Old.EnumVal = EUAFTestEnum::ValueC;
	auto New = MismatchRoundTrip<FUAFBindableMismatchOldFormat, FUAFBindableMismatchNewFormat>(Old);
	CHECK(New.EnumVal.GetConstantValue() == static_cast<int32>(EUAFTestEnum::ValueC));
	CHECK(New.EnumVal.GetEnumClass() == StaticEnum<EUAFTestEnum>());
}

TEST_CASE("FBindableEnum.MismatchedTag.Upgrade.ZeroValue", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchOldFormat Old;
	Old.EnumVal = EUAFTestEnum::ValueA;
	auto New = MismatchRoundTrip<FUAFBindableMismatchOldFormat, FUAFBindableMismatchNewFormat>(Old);
	CHECK(New.EnumVal.GetConstantValue() == static_cast<int32>(EUAFTestEnum::ValueA));
	CHECK(New.EnumVal.GetEnumClass() != nullptr);
}

TEST_CASE("FBindableEnum.MismatchedTag.Upgrade.ByteProperty", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchOldFormat Old;
	Old.ByteEnumVal = EUAFTestByteEnum::ByteC;
	auto New = MismatchRoundTrip<FUAFBindableMismatchOldFormat, FUAFBindableMismatchNewFormat>(Old);
	CHECK(New.ByteEnumVal.GetConstantValue() == static_cast<int32>(EUAFTestByteEnum::ByteC));
	CHECK(New.ByteEnumVal.GetEnumClass() != nullptr);
	CHECK_FALSE(New.ByteEnumVal.HasBinding());
}

// ===========================================================================
// 5. Struct upgrade — type and value recovery
// ===========================================================================

TEST_CASE("FBindableStruct.MismatchedTag.Upgrade", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchOldFormat Old;
	Old.StructVal.Vec = FVector(100.0, 200.0, 300.0);
	Old.StructVal.Quat = FQuat(0.0, 1.0, 0.0, 0.0);
	auto New = MismatchRoundTrip<FUAFBindableMismatchOldFormat, FUAFBindableMismatchNewFormat>(Old);

	CHECK(New.StructVal.GetStructClass() == FUAFNestedTestStruct::StaticStruct());
	CHECK_FALSE(New.StructVal.HasBinding());

	const FUAFNestedTestStruct* Loaded = reinterpret_cast<const FUAFNestedTestStruct*>(New.StructVal.GetConstantValue().GetMemory());
	REQUIRE(Loaded != nullptr);
	CHECK(Loaded->Vec.Equals(FVector(100.0, 200.0, 300.0)));
	CHECK(Loaded->Quat.Equals(FQuat(0.0, 1.0, 0.0, 0.0), KINDA_SMALL_NUMBER));
}

TEST_CASE("FBindableStruct.MismatchedTag.Upgrade.DefaultValues", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchOldFormat Old;
	/* StructVal keeps defaults */
	auto New = MismatchRoundTrip<FUAFBindableMismatchOldFormat, FUAFBindableMismatchNewFormat>(Old);

	CHECK(New.StructVal.GetStructClass() == FUAFNestedTestStruct::StaticStruct());
	const FUAFNestedTestStruct* Loaded = reinterpret_cast<const FUAFNestedTestStruct*>(New.StructVal.GetConstantValue().GetMemory());
	REQUIRE(Loaded != nullptr);
	CHECK(Loaded->Vec.Equals(FVector::ZeroVector));
	CHECK(Loaded->Transform.Equals(FTransform::Identity));
}

// ===========================================================================
// 6. Object upgrade — null, non-null, and class recovery
// ===========================================================================

TEST_CASE("FBindableObject.MismatchedTag.Upgrade.Null", "[UAF][unit][MustPass]")
{
	FUAFBindableMismatchOldFormat Old;
	Old.ObjectVal = nullptr;
	auto New = MismatchRoundTrip<FUAFBindableMismatchOldFormat, FUAFBindableMismatchNewFormat>(Old);
	CHECK(New.ObjectVal.GetConstantValue() == nullptr);
	CHECK_FALSE(New.ObjectVal.HasBinding());
}

TEST_CASE("FBindableObject.MismatchedTag.Upgrade.NonNull", "[UAF][unit][MustPass]")
{
	/* Use a statically-available UObject — no NewObject needed. */
	UObject* TestObj = FUAFTestVars::StaticStruct();
	REQUIRE(TestObj != nullptr);

	FUAFBindableMismatchOldFormat Old;
	Old.ObjectVal = TestObj;
	auto New = MismatchRoundTrip<FUAFBindableMismatchOldFormat, FUAFBindableMismatchNewFormat>(Old);

	CHECK(New.ObjectVal.GetConstantValue() == TestObj);
	CHECK_FALSE(New.ObjectVal.HasBinding());
}

TEST_CASE("FBindableObject.MismatchedTag.Upgrade.NonNull.ClassRecovery", "[UAF][unit][MustPass]")
{
	/* Verify ObjectClass is recovered — either from the tag type parameter or from the object itself. */
	UObject* TestObj = FUAFTestVars::StaticStruct();
	REQUIRE(TestObj != nullptr);

	FUAFBindableMismatchOldFormat Old;
	Old.ObjectVal = TestObj;
	auto New = MismatchRoundTrip<FUAFBindableMismatchOldFormat, FUAFBindableMismatchNewFormat>(Old);

	/* ObjectClass should be recovered — either from the tag's type parameter
	 * or from the loaded object's GetClass(). Either way it should not be null. */
	CHECK(New.ObjectVal.GetObjectClass() != nullptr);
}

// ===========================================================================
// 7. Failure cases — incompatible type conversions
// ===========================================================================

TEST_CASE("FBindableStruct.MismatchedTag.Fail.FromFloat", "[UAF][unit][MustPass]")
{
	/* Old struct has float StructVal — FBindableStruct expects NAME_StructProperty, gets NAME_FloatProperty.
	 * SerializeFromMismatchedTag should return false, property keeps default. */
	FUAFBindableMismatchIncompatible Old;
	Old.StructVal = 99.f;
	auto New = MismatchRoundTrip<FUAFBindableMismatchIncompatible, FUAFBindableMismatchNewFormat>(Old);

    /* FBindableStruct should remain default-constructed (empty FInstancedStruct, null StructClass) */
	CHECK(New.StructVal.GetConstantValue().GetMemory() == nullptr);
	CHECK(New.StructVal.GetStructClass() == nullptr);
	CHECK_FALSE(New.StructVal.HasBinding());
}

TEST_CASE("FBindableObject.MismatchedTag.Fail.FromInt", "[UAF][unit][MustPass]")
{
	/* Old struct has int32 ObjectVal — FBindableObject expects NAME_ObjectProperty, gets NAME_IntProperty. */
	FUAFBindableMismatchIncompatible Old;
	Old.ObjectVal = 42;
	auto New = MismatchRoundTrip<FUAFBindableMismatchIncompatible, FUAFBindableMismatchNewFormat>(Old);

	CHECK(New.ObjectVal.GetConstantValue() == nullptr);
	CHECK(New.ObjectVal.GetObjectClass() == nullptr);
	CHECK_FALSE(New.ObjectVal.HasBinding());
}

TEST_CASE("FBindableEnum.MismatchedTag.Fail.FromBool", "[UAF][unit][MustPass]")
{
	/* Old struct has bool EnumVal — FBindableEnum expects NAME_EnumProperty/NAME_ByteProperty, gets NAME_BoolProperty. */
	FUAFBindableMismatchIncompatible Old;
	Old.EnumVal = true;
	auto New = MismatchRoundTrip<FUAFBindableMismatchIncompatible, FUAFBindableMismatchNewFormat>(Old);

	CHECK(New.EnumVal.GetConstantValue() == 0);
	CHECK(New.EnumVal.GetEnumClass() == nullptr);
}

// ===========================================================================
// 8. Unresolvable type — direct call with hand-crafted tags
// ===========================================================================

TEST_CASE("FBindableStruct.MismatchedTag.Fail.UnresolvableStruct", "[UAF][unit][MustPass]")
{
	FLogScopedVerbosityOverride AnimLogSuppressor(&LogAnimation, ELogVerbosity::Fatal);

    /* Hand-craft a FPropertyTag with a struct type that doesn't exist. */
	FPropertyTag FakeTag;
	FakeTag.Type = NAME_StructProperty;
	UE::FPropertyTypeNameBuilder Builder;
	Builder.AddName(NAME_StructProperty);
	Builder.BeginParameters();
	Builder.AddName(FName(TEXT("FDeletedNonExistentStruct")));
	Builder.EndParameters();
	FakeTag.SetType(Builder.Build());
	FakeTag.Name = FName(TEXT("StructVal"));

    /* Create a buffer with some dummy data — the handler should fail before reading. */
	TArray<uint8> DummyBuffer;
	DummyBuffer.SetNumZeroed(64);
	FMemoryReader MemReader(DummyBuffer);
	FStructuredArchiveFromArchive Archive(MemReader);
	FStructuredArchive::FSlot Slot = Archive.GetSlot();

	FBindableStruct Dest;
	const bool bConverted = Dest.SerializeFromMismatchedTag(FakeTag, Slot);

	CHECK_FALSE(bConverted);
	CHECK(Dest.GetStructClass() == nullptr);
	CHECK(Dest.GetConstantValue().GetMemory() == nullptr);
}

TEST_CASE("FBindableEnum.MismatchedTag.Fail.UnresolvableEnum", "[UAF][unit][MustPass]")
{
	FLogScopedVerbosityOverride AnimLogSuppressor(&LogAnimation, ELogVerbosity::Fatal);

    /* Hand-craft a FPropertyTag with an enum type that doesn't exist. */
	FPropertyTag FakeTag;
	FakeTag.Type = NAME_EnumProperty;
	UE::FPropertyTypeNameBuilder Builder;
	Builder.AddName(NAME_EnumProperty);
	Builder.BeginParameters();
	Builder.AddName(FName(TEXT("EDeletedNonExistentEnum")));
	Builder.EndParameters();
	FakeTag.SetType(Builder.Build());
	FakeTag.Name = FName(TEXT("EnumVal"));

    /* Write an FName into a buffer — that's what EnumProperty serializes. */
	TArray<uint8> Buffer;
	FMemoryWriter MemWriter(Buffer);
	FName FakeEnumValueName(TEXT("SomeValue"));
	MemWriter << FakeEnumValueName;

	FMemoryReader MemReader(Buffer);
	FStructuredArchiveFromArchive Archive(MemReader);
	FStructuredArchive::FSlot Slot = Archive.GetSlot();

	FBindableEnum Dest;
	const bool bConverted = Dest.SerializeFromMismatchedTag(FakeTag, Slot);

    /* Should still return true (data was consumed), but EnumClass is null
     * and ConstantValue is 0 (GetValueByName fails → INDEX_NONE → fallback to 0). */
	CHECK(bConverted == true);
	CHECK(Dest.GetEnumClass() == nullptr);
	CHECK(Dest.GetConstantValue() == 0);
}

TEST_CASE("FBindableObject.MismatchedTag.Upgrade.UnresolvableClass", "[UAF][unit][MustPass]")
{
	FLogScopedVerbosityOverride AnimLogSuppressor(&LogAnimation, ELogVerbosity::Fatal);

	/* Hand-craft a tag with an object class that doesn't exist.
	 * The object itself is null, so GetClass() fallback also returns null. */
	FPropertyTag FakeTag;
	FakeTag.Type = NAME_ObjectProperty;
	UE::FPropertyTypeNameBuilder Builder;
	Builder.AddName(NAME_ObjectProperty);
	Builder.BeginParameters();
	Builder.AddName(FName(TEXT("UDeletedNonExistentClass")));
	Builder.EndParameters();
	FakeTag.SetType(Builder.Build());
	FakeTag.Name = FName(TEXT("ObjectVal"));

	/* Write a null UObject* to the buffer. */
	TArray<uint8> Buffer;
	FMemoryWriter MemWriter(Buffer);
	FObjectAndNameAsStringProxyArchive Writer(MemWriter, false);
	UObject* NullObj = nullptr;
	Writer << NullObj;

	FMemoryReader MemReader(Buffer);
	FObjectAndNameAsStringProxyArchive Reader(MemReader, false);
	FStructuredArchiveFromArchive Archive(Reader);
	FStructuredArchive::FSlot Slot = Archive.GetSlot();

	FBindableObject Dest;
	const bool bConverted = Dest.SerializeFromMismatchedTag(FakeTag, Slot);

	CHECK(bConverted == true);
	CHECK(Dest.GetConstantValue() == nullptr);
	CHECK(Dest.GetObjectClass() == nullptr);
}

// ===========================================================================
// 9. Same-type round-trip regression — ensure mismatch trait doesn't break normal serialization
// ===========================================================================

TEST_CASE("FBindableFloat.MismatchedTag.SameTypeRoundTrip", "[UAF][unit][MustPass]")
{
	FBindableFloat Src(42.5f);
	FBindableFloat Dst = BinaryRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == 42.5f);
	CHECK_FALSE(Dst.HasBinding());
}

TEST_CASE("FBindableEnum.MismatchedTag.SameTypeRoundTrip", "[UAF][unit][MustPass]")
{
	FBindableEnum Src(EUAFTestEnum::ValueC);
	FBindableEnum Dst = BinaryRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == static_cast<int32>(EUAFTestEnum::ValueC));
	CHECK(Dst.GetEnumClass() == StaticEnum<EUAFTestEnum>());
}

TEST_CASE("FBindableStruct.MismatchedTag.SameTypeRoundTrip", "[UAF][unit][MustPass]")
{
	FUAFNestedTestStruct Inner;
	Inner.Vec = FVector(1.0, 2.0, 3.0);
	FBindableStruct Src(Inner);
	FBindableStruct Dst = BinaryRoundTrip(Src);
	CHECK(Dst.GetStructClass() == FUAFNestedTestStruct::StaticStruct());
	const FUAFNestedTestStruct* Loaded = reinterpret_cast<const FUAFNestedTestStruct*>(Dst.GetConstantValue().GetMemory());
	REQUIRE(Loaded != nullptr);
	CHECK(Loaded->Vec.Equals(FVector(1.0, 2.0, 3.0)));
}

TEST_CASE("FBindableObject.MismatchedTag.SameTypeRoundTrip", "[UAF][unit][MustPass]")
{
	FBindableObject Src((UObject*)nullptr);
	FBindableObject Dst = BinaryRoundTrip(Src);
	CHECK(Dst.GetConstantValue() == nullptr);
	CHECK_FALSE(Dst.HasBinding());
}

TEST_CASE("FBindableObject.MismatchedTag.SameTypeRoundTrip.NonNull", "[UAF][unit][MustPass]")
{
	/* Verify normal FBindableObject serialization still works with a non-null value. */
	UObject* TestObj = FUAFTestVars::StaticStruct();
	REQUIRE(TestObj != nullptr);

	FBindableObject Src(TestObj);
	FBindableObject Dst = BinaryRoundTrip(Src);

	CHECK(Dst.GetConstantValue() == TestObj);
	CHECK_FALSE(Dst.HasBinding());
}

#endif /* WITH_SERIALIZE_FROM_MISMATCHED_TAG */
