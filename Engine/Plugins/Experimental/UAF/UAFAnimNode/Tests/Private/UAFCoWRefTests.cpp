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

	// Tallies how many times a tracked value was copied and destroyed.
	struct FCoWCounters
	{
		int32 NumCopyConstructions = 0;
		int32 NumDestructions = 0;
	};

	// A value type that reports copies and destructions, used to prove whether a deep copy occurred.
	struct FCoWTrackedValue
	{
		FCoWTrackedValue(FCoWCounters* InCounters, int32 InValue)
			: Counters(InCounters)
			, Value(InValue)
		{
		}

		FCoWTrackedValue(const FCoWTrackedValue& Other)
			: Counters(Other.Counters)
			, Value(Other.Value)
		{
			Counters->NumCopyConstructions++;
		}

		FCoWTrackedValue(FCoWTrackedValue&& Other)
			: Counters(Other.Counters)
			, Value(Other.Value)
		{
			// A moved-from husk no longer tallies anything so that moves remain invisible to the counters
			Other.Counters = nullptr;
		}

		~FCoWTrackedValue()
		{
			if (Counters != nullptr)
			{
				Counters->NumDestructions++;
			}
		}

		FCoWCounters* Counters = nullptr;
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

TEST_CASE("TUAFCoWRef.CopyCtorIsNotMutable", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{1});
	TUAFCoWRef<FCoWTestValue> Copy(Source);

	CHECK(!Copy.IsMutable());
}

TEST_CASE("TUAFCoWRef.CopyCtorIsNotUnique", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{1});
	TUAFCoWRef<FCoWTestValue> Copy(Source);

	CHECK(!Copy.IsUnique());
}

TEST_CASE("TUAFCoWRef.CopyCtorPreservesValue", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{55});
	TUAFCoWRef<FCoWTestValue> Copy(Source);

	CHECK_EQUAL(Copy.Get().Value, 55);
}

TEST_CASE("TUAFCoWRef.CopyCtorAliasesSourceStorage", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{10});
	TUAFCoWRef<FCoWTestValue> Copy(Source);

	// Both references point at the same value, mutating the source is observable through the copy
	CHECK_EQUAL(&Copy.Get(), &Source.Get());

	Source.GetMutable().Value = 999;

	CHECK_EQUAL(Copy.Get().Value, 999);
}

TEST_CASE("TUAFCoWRef.CopyCtorDoesNotCopyValue", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	FCoWCounters Counters;
	TUAFCoWRef<FCoWTrackedValue> Source = TUAFCoWRef<FCoWTrackedValue>::MakeFrom(FCoWTrackedValue(&Counters, 1));

	{
		TUAFCoWRef<FCoWTrackedValue> Copy(Source);

		CHECK_EQUAL(Counters.NumCopyConstructions, 0);
	}

	// Destroying a shallow copy must leave the shared value alive since the copy never owned it
	CHECK_EQUAL(Counters.NumDestructions, 0);
	CHECK_EQUAL(Source.Get().Value, 1);
}

TEST_CASE("TUAFCoWRef.CopyCtorForceMutablePerformsCopyOnWrite", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{10});
	TUAFCoWRef<FCoWTestValue> Copy(Source);

	Copy.ForceMutable();
	Copy.GetMutable().Value = 999;

	CHECK(Copy.IsMutable());
	CHECK(Copy.IsUnique());
	CHECK_EQUAL(Source.Get().Value, 10);
	CHECK_EQUAL(Copy.Get().Value, 999);
}

// ---------------------------------------------------------------------------
// TUAFCoWRef::MakeCopy
// ---------------------------------------------------------------------------

TEST_CASE("TUAFCoWRef.MakeCopyIsMutable", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{1});
	TUAFCoWRef<FCoWTestValue> Copy = TUAFCoWRef<FCoWTestValue>::MakeCopy(Source);

	CHECK(Copy.IsMutable());
}

TEST_CASE("TUAFCoWRef.MakeCopyIsUnique", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{1});
	TUAFCoWRef<FCoWTestValue> Copy = TUAFCoWRef<FCoWTestValue>::MakeCopy(Source);

	CHECK(Copy.IsUnique());
}

TEST_CASE("TUAFCoWRef.MakeCopyPreservesValue", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{55});
	TUAFCoWRef<FCoWTestValue> Copy = TUAFCoWRef<FCoWTestValue>::MakeCopy(Source);

	CHECK_EQUAL(Copy.Get().Value, 55);
}

TEST_CASE("TUAFCoWRef.MakeCopyIsIndependentFromSource", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{10});
	TUAFCoWRef<FCoWTestValue> Copy = TUAFCoWRef<FCoWTestValue>::MakeCopy(Source);

	CHECK(&Copy.Get() != &Source.Get());

	Copy.GetMutable().Value = 999;

	CHECK_EQUAL(Source.Get().Value, 10);
	CHECK_EQUAL(Copy.Get().Value, 999);
}

TEST_CASE("TUAFCoWRef.MakeCopyFromImmutableSourceIsMutable", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	FCoWTestValue OriginalValue{7};
	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeImmutable(&OriginalValue);
	TUAFCoWRef<FCoWTestValue> Copy = TUAFCoWRef<FCoWTestValue>::MakeCopy(Source);

	Copy.GetMutable().Value = 999;

	CHECK(Copy.IsMutable());
	CHECK(Copy.IsUnique());
	CHECK_EQUAL(OriginalValue.Value, 7);
	CHECK_EQUAL(Copy.Get().Value, 999);
}

TEST_CASE("TUAFCoWRef.MakeCopyCopiesValueOnce", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	FCoWCounters Counters;
	TUAFCoWRef<FCoWTrackedValue> Source = TUAFCoWRef<FCoWTrackedValue>::MakeFrom(FCoWTrackedValue(&Counters, 1));

	{
		TUAFCoWRef<FCoWTrackedValue> Copy = TUAFCoWRef<FCoWTrackedValue>::MakeCopy(Source);

		CHECK_EQUAL(Counters.NumCopyConstructions, 1);
	}

	// The copy owned its value, destroying it must destroy that value and leave the source untouched
	CHECK_EQUAL(Counters.NumDestructions, 1);
	CHECK_EQUAL(Source.Get().Value, 1);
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

TEST_CASE("TUAFCoWRef.CopyAssignIsNotMutable", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{1});
	TUAFCoWRef<FCoWTestValue> Target = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{2});
	Target = Source;

	CHECK(!Target.IsMutable());
}

TEST_CASE("TUAFCoWRef.CopyAssignIsNotUnique", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{1});
	TUAFCoWRef<FCoWTestValue> Target = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{2});
	Target = Source;

	CHECK(!Target.IsUnique());
}

TEST_CASE("TUAFCoWRef.CopyAssignPreservesValue", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{42});
	TUAFCoWRef<FCoWTestValue> Target = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{0});
	Target = Source;

	CHECK_EQUAL(Target.Get().Value, 42);
}

TEST_CASE("TUAFCoWRef.CopyAssignAliasesSourceStorage", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Source = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{10});
	TUAFCoWRef<FCoWTestValue> Target = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{0});
	Target = Source;

	// Both references point at the same value, mutating the source is observable through the target
	CHECK_EQUAL(&Target.Get(), &Source.Get());

	Source.GetMutable().Value = 999;

	CHECK_EQUAL(Target.Get().Value, 999);
}

TEST_CASE("TUAFCoWRef.CopyAssignDoesNotCopyValue", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	FCoWCounters SourceCounters;
	FCoWCounters TargetCounters;
	TUAFCoWRef<FCoWTrackedValue> Source = TUAFCoWRef<FCoWTrackedValue>::MakeFrom(FCoWTrackedValue(&SourceCounters, 1));
	TUAFCoWRef<FCoWTrackedValue> Target = TUAFCoWRef<FCoWTrackedValue>::MakeFrom(FCoWTrackedValue(&TargetCounters, 2));

	Target = Source;

	CHECK_EQUAL(SourceCounters.NumCopyConstructions, 0);

	// The target owned a value prior to the assignment, it must have been released
	CHECK_EQUAL(TargetCounters.NumDestructions, 1);
	CHECK_EQUAL(Target.Get().Value, 1);
}

TEST_CASE("TUAFCoWRef.SelfCopyAssignIsANoOp", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Ref = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{17});
	const FCoWTestValue* ValuePtr = &Ref.Get();

	// Aliased through a reference to keep compilers from diagnosing the self assignment
	const TUAFCoWRef<FCoWTestValue>& SelfRef = Ref;
	Ref = SelfRef;

	CHECK(Ref.IsMutable());
	CHECK(Ref.IsUnique());
	CHECK_EQUAL(&Ref.Get(), ValuePtr);
	CHECK_EQUAL(Ref.Get().Value, 17);
}

TEST_CASE("TUAFCoWRef.CopyAssignFromAliasOfOwnValueIsANoOp", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	TUAFCoWRef<FCoWTestValue> Ref = TUAFCoWRef<FCoWTestValue>::MakeFrom(FCoWTestValue{23});
	const TUAFCoWRef<FCoWTestValue> Alias(Ref);

	// Assigning from an alias of our own value must not free the value out from under it
	Ref = Alias;

	CHECK(Ref.IsUnique());
	CHECK_EQUAL(Ref.Get().Value, 23);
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
