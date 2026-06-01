// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "UAF/UAFCoWRef.h"

#include <catch2/catch_test_macros.hpp>

namespace
{
	// A minimal value type used throughout CoW ref tests.
	struct FCoWTestValue
	{
		int32 Value = 0;
	};
}

// ---------------------------------------------------------------------------
// TUAFCoWRef::MakeFrom
// ---------------------------------------------------------------------------

TEST_CASE("TUAFCoWRef.MakeFromIsMutable", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Ref = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{42});

	CHECK(Ref.IsMutable());
}

TEST_CASE("TUAFCoWRef.MakeFromIsUnique", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Ref = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{42});

	CHECK(Ref.IsUnique());
}

TEST_CASE("TUAFCoWRef.MakeFromPreservesValue", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Ref = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{99});

	CHECK_EQUAL(Ref.Get().Value, 99);
}

// ---------------------------------------------------------------------------
// TUAFCoWRef::MakeMutable
// ---------------------------------------------------------------------------

TEST_CASE("TUAFCoWRef.MakeMutableIsMutable", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	FCoWTestValue OriginalValue{10};
	TUAFCoWRef<FCoWTestValue> Ref = TUAFCoWRef<FCoWTestValue>::MakeMutable(&OriginalValue);

	CHECK(Ref.IsMutable());
}

TEST_CASE("TUAFCoWRef.MakeMutableIsNotUnique", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	FCoWTestValue OriginalValue{10};
	TUAFCoWRef<FCoWTestValue> Ref = TUAFCoWRef<FCoWTestValue>::MakeMutable(&OriginalValue);

	CHECK(!Ref.IsUnique());
}

TEST_CASE("TUAFCoWRef.MakeMutablePreservesValue", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	FCoWTestValue OriginalValue{77};
	TUAFCoWRef<FCoWTestValue> Ref = TUAFCoWRef<FCoWTestValue>::MakeMutable(&OriginalValue);

	CHECK_EQUAL(Ref.Get().Value, 77);
}

// ---------------------------------------------------------------------------
// TUAFCoWRef::MakeImmutable
// ---------------------------------------------------------------------------

TEST_CASE("TUAFCoWRef.MakeImmutableIsNotMutable", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	FCoWTestValue OriginalValue{5};
	TUAFCoWRef<FCoWTestValue> Ref = TUAFCoWRef<FCoWTestValue>::MakeImmutable(&OriginalValue);

	CHECK(!Ref.IsMutable());
}

TEST_CASE("TUAFCoWRef.MakeImmutableIsNotUnique", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	FCoWTestValue OriginalValue{5};
	TUAFCoWRef<FCoWTestValue> Ref = TUAFCoWRef<FCoWTestValue>::MakeImmutable(&OriginalValue);

	CHECK(!Ref.IsUnique());
}

TEST_CASE("TUAFCoWRef.MakeImmutablePreservesValue", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	FCoWTestValue OriginalValue{33};
	TUAFCoWRef<FCoWTestValue> Ref = TUAFCoWRef<FCoWTestValue>::MakeImmutable(&OriginalValue);

	CHECK_EQUAL(Ref.Get().Value, 33);
}

// ---------------------------------------------------------------------------
// TUAFCoWRef::MakeImmutable -- CoW ref overload
// ---------------------------------------------------------------------------

TEST_CASE("TUAFCoWRef.MakeImmutableFromCoWRefIsNotMutable", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{12});
	TUAFCoWRef<FCoWTestValue> Ref = TUAFCoWRef<FCoWTestValue>::MakeImmutable(Source);

	CHECK(!Ref.IsMutable());
}

TEST_CASE("TUAFCoWRef.MakeImmutableFromCoWRefIsNotUnique", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{12});
	TUAFCoWRef<FCoWTestValue> Ref = TUAFCoWRef<FCoWTestValue>::MakeImmutable(Source);

	CHECK(!Ref.IsUnique());
}

TEST_CASE("TUAFCoWRef.MakeImmutableFromCoWRefPreservesValue", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{44});
	TUAFCoWRef<FCoWTestValue> Ref = TUAFCoWRef<FCoWTestValue>::MakeImmutable(Source);

	CHECK_EQUAL(Ref.Get().Value, 44);
}

TEST_CASE("TUAFCoWRef.MakeImmutableFromCoWRefAliasesSourceStorage", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{1});
	TUAFCoWRef<FCoWTestValue> Ref = TUAFCoWRef<FCoWTestValue>::MakeImmutable(Source);

	// The immutable ref is a non-owning view into the source's storage, mutating the source should be observable through the immutable ref.
	Source.GetMutable().Value = 321;

	CHECK_EQUAL(Ref.Get().Value, 321);
}

TEST_CASE("TUAFCoWRef.MakeImmutableFromImmutableCoWRef", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	FCoWTestValue OriginalValue{7};
	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeImmutable(&OriginalValue);
	TUAFCoWRef<FCoWTestValue> Ref = TUAFCoWRef<FCoWTestValue>::MakeImmutable(Source);

	CHECK(!Ref.IsMutable());
	CHECK(!Ref.IsUnique());
	CHECK_EQUAL(Ref.Get().Value, 7);
}

// ---------------------------------------------------------------------------
// TUAFCoWRef -- copy construction
// ---------------------------------------------------------------------------

TEST_CASE("TUAFCoWRef.CopyCtorIsMutable", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{1});
	TUAFCoWRef<FCoWTestValue> Copy(Source);

	CHECK(Copy.IsMutable());
}

TEST_CASE("TUAFCoWRef.CopyCtorIsUnique", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{1});
	TUAFCoWRef<FCoWTestValue> Copy(Source);

	CHECK(Copy.IsUnique());
}

TEST_CASE("TUAFCoWRef.CopyCtorPreservesValue", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{55});
	TUAFCoWRef<FCoWTestValue> Copy(Source);

	CHECK_EQUAL(Copy.Get().Value, 55);
}

TEST_CASE("TUAFCoWRef.CopyCtorIsIndependentFromSource", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{10});
	TUAFCoWRef<FCoWTestValue> Copy(Source);

	Copy.GetMutable().Value = 999;

	CHECK_EQUAL(Source.Get().Value, 10);
	CHECK_EQUAL(Copy.Get().Value, 999);
}

// ---------------------------------------------------------------------------
// TUAFCoWRef -- move construction
// ---------------------------------------------------------------------------

TEST_CASE("TUAFCoWRef.MoveCtorTransfersOwnership", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{7});
	TUAFCoWRef<FCoWTestValue> Moved(MoveTemp(Source));

	CHECK(Moved.IsUnique());
}

TEST_CASE("TUAFCoWRef.MoveCtorPreservesValue", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{88});
	TUAFCoWRef<FCoWTestValue> Moved(MoveTemp(Source));

	CHECK_EQUAL(Moved.Get().Value, 88);
}

TEST_CASE("TUAFCoWRef.MoveCtorPreservesMutability", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{3});
	TUAFCoWRef<FCoWTestValue> Moved(MoveTemp(Source));

	CHECK(Moved.IsMutable());
}

// ---------------------------------------------------------------------------
// TUAFCoWRef -- copy assignment
// ---------------------------------------------------------------------------

TEST_CASE("TUAFCoWRef.CopyAssignIsMutable", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{1});
	TUAFCoWRef<FCoWTestValue> Target = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{2});
	Target = Source;

	CHECK(Target.IsMutable());
}

TEST_CASE("TUAFCoWRef.CopyAssignIsUnique", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{1});
	TUAFCoWRef<FCoWTestValue> Target = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{2});
	Target = Source;

	CHECK(Target.IsUnique());
}

TEST_CASE("TUAFCoWRef.CopyAssignPreservesValue", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{42});
	TUAFCoWRef<FCoWTestValue> Target = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{0});
	Target = Source;

	CHECK_EQUAL(Target.Get().Value, 42);
}

TEST_CASE("TUAFCoWRef.CopyAssignIsIndependentFromSource", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{10});
	TUAFCoWRef<FCoWTestValue> Target = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{0});
	Target = Source;

	Target.GetMutable().Value = 999;

	CHECK_EQUAL(Source.Get().Value, 10);
	CHECK_EQUAL(Target.Get().Value, 999);
}

// ---------------------------------------------------------------------------
// TUAFCoWRef -- move assignment
// ---------------------------------------------------------------------------

TEST_CASE("TUAFCoWRef.MoveAssignTransfersOwnership", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{50});
	TUAFCoWRef<FCoWTestValue> Target = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{0});
	Target = MoveTemp(Source);

	CHECK(Target.IsUnique());
}

TEST_CASE("TUAFCoWRef.MoveAssignPreservesValue", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{66});
	TUAFCoWRef<FCoWTestValue> Target = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{0});
	Target = MoveTemp(Source);

	CHECK_EQUAL(Target.Get().Value, 66);
}

// ---------------------------------------------------------------------------
// TUAFCoWRef -- value assignment (operator=(ValueType&&))
// ---------------------------------------------------------------------------

TEST_CASE("TUAFCoWRef.ValueAssignIsMutable", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	FCoWTestValue OriginalValue{5};
	TUAFCoWRef<FCoWTestValue> Ref = TUAFCoWRef<FCoWTestValue>::MakeMutable(&OriginalValue);
	Ref = FCoWTestValue{123};

	CHECK(Ref.IsMutable());
}

TEST_CASE("TUAFCoWRef.ValueAssignIsUnique", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	FCoWTestValue OriginalValue{5};
	TUAFCoWRef<FCoWTestValue> Ref = TUAFCoWRef<FCoWTestValue>::MakeMutable(&OriginalValue);
	Ref = FCoWTestValue{123};

	CHECK(Ref.IsUnique());
}

TEST_CASE("TUAFCoWRef.ValueAssignPreservesValue", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	FCoWTestValue OriginalValue{5};
	TUAFCoWRef<FCoWTestValue> Ref = TUAFCoWRef<FCoWTestValue>::MakeMutable(&OriginalValue);
	Ref = FCoWTestValue{777};

	CHECK_EQUAL(Ref.Get().Value, 777);
}

// ---------------------------------------------------------------------------
// TUAFCoWRef::GetMutable
// ---------------------------------------------------------------------------

TEST_CASE("TUAFCoWRef.GetMutableAllowsMutation", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Ref = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{0});
	Ref.GetMutable().Value = 42;

	CHECK_EQUAL(Ref.Get().Value, 42);
}

// ---------------------------------------------------------------------------
// TUAFCoWRef::ForceMutable
// ---------------------------------------------------------------------------

TEST_CASE("TUAFCoWRef.ForceMutableAlreadyMutableIsNoOp", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Ref = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{5});

	REQUIRE(Ref.IsMutable());
	REQUIRE(Ref.IsUnique());

	Ref.ForceMutable();

	CHECK(Ref.IsMutable());
	CHECK(Ref.IsUnique());
	CHECK_EQUAL(Ref.Get().Value, 5);
}

TEST_CASE("TUAFCoWRef.ForceMutableImmutableNonUniqueCopiesValue", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	FCoWTestValue OriginalValue{100};
	TUAFCoWRef<FCoWTestValue> Ref = TUAFCoWRef<FCoWTestValue>::MakeImmutable(&OriginalValue);

	REQUIRE(!Ref.IsMutable());
	REQUIRE(!Ref.IsUnique());

	Ref.ForceMutable();

	CHECK(Ref.IsMutable());
	CHECK(Ref.IsUnique());
	CHECK_EQUAL(Ref.Get().Value, 100);
}

TEST_CASE("TUAFCoWRef.ForceMutableImmutableNonUniqueDoesNotAffectOriginal", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	FCoWTestValue OriginalValue{200};
	TUAFCoWRef<FCoWTestValue> Ref = TUAFCoWRef<FCoWTestValue>::MakeImmutable(&OriginalValue);

	Ref.ForceMutable();
	Ref.GetMutable().Value = 999;

	CHECK_EQUAL(OriginalValue.Value, 200);
	CHECK_EQUAL(Ref.Get().Value, 999);
}

// ---------------------------------------------------------------------------
// FindMutableCoWRef
// ---------------------------------------------------------------------------

TEST_CASE("FindMutableCoWRef.ReturnsArg0WhenArg0IsMutable", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	FCoWTestValue Value0{10};
	FCoWTestValue Value1{20};
	TUAFCoWRef<FCoWTestValue> Ref0 = TUAFCoWRef<FCoWTestValue>::MakeMutable(&Value0);
	TUAFCoWRef<FCoWTestValue> Ref1 = TUAFCoWRef<FCoWTestValue>::MakeMutable(&Value1);

	TUAFCoWRef<FCoWTestValue>& Result = FindMutableCoWRef(Ref0, Ref1);

	CHECK_EQUAL(&Result.Get(), &Value0);
}

TEST_CASE("FindMutableCoWRef.ReturnsArg1WhenOnlyArg1IsMutable", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	FCoWTestValue Value0{10};
	FCoWTestValue Value1{20};
	TUAFCoWRef<FCoWTestValue> Ref0 = TUAFCoWRef<FCoWTestValue>::MakeImmutable(&Value0);
	TUAFCoWRef<FCoWTestValue> Ref1 = TUAFCoWRef<FCoWTestValue>::MakeMutable(&Value1);

	TUAFCoWRef<FCoWTestValue>& Result = FindMutableCoWRef(Ref0, Ref1);

	CHECK_EQUAL(&Result.Get(), &Value1);
}

TEST_CASE("FindMutableCoWRef.BothImmutableNonUniqueForceMutatesArg1", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	FCoWTestValue Value0{10};
	FCoWTestValue Value1{20};
	TUAFCoWRef<FCoWTestValue> Ref0 = TUAFCoWRef<FCoWTestValue>::MakeImmutable(&Value0);
	TUAFCoWRef<FCoWTestValue> Ref1 = TUAFCoWRef<FCoWTestValue>::MakeImmutable(&Value1);

	TUAFCoWRef<FCoWTestValue>& Result = FindMutableCoWRef(Ref0, Ref1);

	CHECK(Result.IsMutable());
	CHECK(Result.IsUnique());
	CHECK_EQUAL(Result.Get().Value, Value1.Value);
}
