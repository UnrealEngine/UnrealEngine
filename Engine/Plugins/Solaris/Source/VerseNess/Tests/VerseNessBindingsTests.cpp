// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_TESTS && !defined(PLATFORM_COMPILER_IWYU)

#include "VerseNessBindings.h"
#include "NessBuildSchema.h"
#include "NessLoad.h"
#include "NessMount.h"
#include "NessSave.h"
#include "NessWrite.h"
#include "UObject/DynamicallyTypedValue.h"
#include "VerseRuntimeType.h"
#include "Tests/TestHarnessAdapter.h"

namespace UE::Ness::Test
{

static ::UE::FDynamicallyTypedValue MakeTypedValue(::UE::Verse::FRuntimeType& Type)
{
	::UE::FDynamicallyTypedValue Value;
	Value.InitializeAsType(Type);
	return Value;
}

// Performs a full Save → WriteSchemas/Members → ValidateSchemas → CreateLoadPlans → LoadStruct
// roundtrip for a single FDynamicallyTypedValue. 
// Returns true if the loaded value matches Src.
static bool RoundtripDynValue(const ::UE::FDynamicallyTypedValue& Src)
{
	FDualStructId Id = GUE.Structs.DynamicallyTypedValue;
	FScratchAllocator Scratch;

	FBuiltStruct* Built = SaveStruct(&Src, Id, {{GUE.Schemas, GUE.Customs}, Scratch});

	FBindDeclarations Decls(GUE.Enums, GUE.Customs, GUE.Schemas);
	FSchemasBuilder SchemaBuilders(GUE.Names, Decls, Scratch, ESchemaFormat::InMemoryNames);
	SchemaBuilders.NoteStructAndMembers(Id, *Built);
	FBuiltSchemas BuiltSchemas = SchemaBuilders.Build();
	TArray<FStructId> RuntimeIds = ExtractRuntimeIds(BuiltSchemas);

	// Write schema and member bytes to separate buffers.
	FWriter Writer(GUE.Names, Decls, BuiltSchemas, ESchemaFormat::InMemoryNames);
	TArray64<uint8> SchemaBytes;
	Writer.WriteSchemas(SchemaBytes);
	TArray64<uint8> MemberBytes;
	FStructSchemaId WriteId = Writer.WriteMembers(MemberBytes, Id, *Built);

	// Mount the saved schemas and build load plans that map to runtime GUE IDs.
	const FSchemaBatch* SavedSchemas = ValidateSchemas(FMemoryView(SchemaBytes.GetData(), (uint64)SchemaBytes.Num()));
	FSchemaBatchId Batch = MountReadSchemas(SavedSchemas);
	FLoadBatchPtr Plans = CreateLoadPlans(Batch, GUE.Customs, GUE.Schemas, RuntimeIds, ESchemaFormat::InMemoryNames);

	::UE::FDynamicallyTypedValue Dst;
	LoadStruct(&Dst, FByteReader(FMemoryView(MemberBytes.GetData(), (uint64)MemberBytes.Num())), WriteId, *Plans);

	Plans.Reset();
	UnmountReadSchemas(Batch);

	return !FDynamicallyTypedValueBinding::Diff(Src, Dst, FBindContext{ GUE.Schemas, GUE.Customs });
}

TEST_CASE_NAMED(FVerseNessDynamicTypeTest,
	"System::Core::Serialization::Ness::Verse::DynamicallyTypedValue",
	"[Core][Ness][SmokeFilter]")
{
	SECTION("Diff_Null_vs_Null")
	{
		::UE::FDynamicallyTypedValue A;
		A.SetToNull();
		::UE::FDynamicallyTypedValue B;
		B.SetToNull();
		CHECK_FALSE(FDynamicallyTypedValueBinding::Diff(A, B, FBindContext{GUE.Schemas, GUE.Customs}));
	}

	SECTION("Diff_Null_vs_Int64")
	{
		::UE::FDynamicallyTypedValue Null;
		Null.SetToNull();
		::UE::FDynamicallyTypedValue Int = MakeTypedValue(::UE::Verse::FRuntimeTypeInt64::Get());
		*static_cast<int64*>(Int.GetDataPointer()) = 42;
		CHECK(FDynamicallyTypedValueBinding::Diff(Null, Int, FBindContext{GUE.Schemas, GUE.Customs}));
		CHECK(FDynamicallyTypedValueBinding::Diff(Int, Null, FBindContext{GUE.Schemas, GUE.Customs}));
	}

	SECTION("Diff_Same_Type_Same_Value")
	{
		::UE::FDynamicallyTypedValue A = MakeTypedValue(::UE::Verse::FRuntimeTypeInt64::Get());
		*static_cast<int64*>(A.GetDataPointer()) = 42;
		::UE::FDynamicallyTypedValue B = MakeTypedValue(::UE::Verse::FRuntimeTypeInt64::Get());
		*static_cast<int64*>(B.GetDataPointer()) = 42;
		CHECK_FALSE(FDynamicallyTypedValueBinding::Diff(A, B, FBindContext{GUE.Schemas, GUE.Customs}));
	}

	SECTION("Diff_Same_Type_Different_Value")
	{
		::UE::FDynamicallyTypedValue A = MakeTypedValue(::UE::Verse::FRuntimeTypeInt64::Get());
		*static_cast<int64*>(A.GetDataPointer()) = 42;
		::UE::FDynamicallyTypedValue B = MakeTypedValue(::UE::Verse::FRuntimeTypeInt64::Get());
		*static_cast<int64*>(B.GetDataPointer()) = 99;
		CHECK(FDynamicallyTypedValueBinding::Diff(A, B, FBindContext{GUE.Schemas, GUE.Customs}));
	}

	SECTION("Diff_Different_Primitive_Types")
	{
		::UE::FDynamicallyTypedValue Int = MakeTypedValue(::UE::Verse::FRuntimeTypeInt64::Get());
		*static_cast<int64*>(Int.GetDataPointer()) = 0;
		::UE::FDynamicallyTypedValue Flt = MakeTypedValue(::UE::Verse::FRuntimeTypeFloat::Get());
		*static_cast<double*>(Flt.GetDataPointer()) = 0.0;
		CHECK(FDynamicallyTypedValueBinding::Diff(Int, Flt, FBindContext{GUE.Schemas, GUE.Customs}));
	}

	SECTION("Diff_Logic")
	{
		::UE::FDynamicallyTypedValue A = MakeTypedValue(::UE::Verse::FRuntimeTypeLogic::Get());
		*static_cast<bool*>(A.GetDataPointer()) = true;
		::UE::FDynamicallyTypedValue B = MakeTypedValue(::UE::Verse::FRuntimeTypeLogic::Get());
		*static_cast<bool*>(B.GetDataPointer()) = true;
		CHECK_FALSE(FDynamicallyTypedValueBinding::Diff(A, B, FBindContext{GUE.Schemas, GUE.Customs}));

		*static_cast<bool*>(B.GetDataPointer()) = false;
		CHECK(FDynamicallyTypedValueBinding::Diff(A, B, FBindContext{GUE.Schemas, GUE.Customs}));
	}

	SECTION("Diff_Float")
	{
		::UE::FDynamicallyTypedValue A = MakeTypedValue(::UE::Verse::FRuntimeTypeFloat::Get());
		*static_cast<double*>(A.GetDataPointer()) = 3.14;
		::UE::FDynamicallyTypedValue B = MakeTypedValue(::UE::Verse::FRuntimeTypeFloat::Get());
		*static_cast<double*>(B.GetDataPointer()) = 3.14;
		CHECK_FALSE(FDynamicallyTypedValueBinding::Diff(A, B, FBindContext{GUE.Schemas, GUE.Customs}));

		*static_cast<double*>(B.GetDataPointer()) = 2.71;
		CHECK(FDynamicallyTypedValueBinding::Diff(A, B, FBindContext{GUE.Schemas, GUE.Customs}));
	}

	SECTION("Diff_Default_Initialized_Same_Type")
	{
		// Two values initialized to the same type without writing data should be identical.
		::UE::FDynamicallyTypedValue A = MakeTypedValue(::UE::Verse::FRuntimeTypeInt64::Get());
		::UE::FDynamicallyTypedValue B = MakeTypedValue(::UE::Verse::FRuntimeTypeInt64::Get());
		CHECK_FALSE(FDynamicallyTypedValueBinding::Diff(A, B, FBindContext{GUE.Schemas, GUE.Customs}));
	}

	// Save/Load roundtrip tests — exercise FDynamicallyTypedValueBinding::Save and Load.

	SECTION("Roundtrip_Null")
	{
		::UE::FDynamicallyTypedValue V;
		V.SetToNull();
		CHECK(RoundtripDynValue(V));
	}

	SECTION("Roundtrip_Int64")
	{
		::UE::FDynamicallyTypedValue V = MakeTypedValue(::UE::Verse::FRuntimeTypeInt64::Get());
		*static_cast<int64*>(V.GetDataPointer()) = 42;
		CHECK(RoundtripDynValue(V));
	}

	SECTION("Roundtrip_Float")
	{
		::UE::FDynamicallyTypedValue V = MakeTypedValue(::UE::Verse::FRuntimeTypeFloat::Get());
		*static_cast<double*>(V.GetDataPointer()) = 3.14;
		CHECK(RoundtripDynValue(V));
	}

	SECTION("Roundtrip_Logic")
	{
		::UE::FDynamicallyTypedValue V = MakeTypedValue(::UE::Verse::FRuntimeTypeLogic::Get());
		*static_cast<bool*>(V.GetDataPointer()) = true;
		CHECK(RoundtripDynValue(V));
	}

	SECTION("Roundtrip_Int64_Negative")
	{
		::UE::FDynamicallyTypedValue V = MakeTypedValue(::UE::Verse::FRuntimeTypeInt64::Get());
		*static_cast<int64*>(V.GetDataPointer()) = -1;
		CHECK(RoundtripDynValue(V));
	}

	SECTION("Roundtrip_Float_Zero")
	{
		::UE::FDynamicallyTypedValue V = MakeTypedValue(::UE::Verse::FRuntimeTypeFloat::Get());
		*static_cast<double*>(V.GetDataPointer()) = 0.0;
		CHECK(RoundtripDynValue(V));
	}
}

} // namespace UE::Ness::Test

#endif // WITH_TESTS && !defined(PLATFORM_COMPILER_IWYU)
