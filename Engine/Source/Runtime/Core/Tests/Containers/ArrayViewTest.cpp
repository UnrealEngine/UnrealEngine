// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Containers/ArrayView.h"

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Misc/NotNull.h"
#include "Tests/TestHarnessAdapter.h"

#include <type_traits>

namespace UE::ArrayViewTest
{
	struct FBase
	{
	};

	struct FDerived : FBase
	{
	};

	/** Whether a TArrayView<ViewElementType> can be bound to SourceRangeType. */
	template <typename SourceRangeType, typename ViewElementType>
	constexpr bool CanBindView_V = std::is_convertible_v<SourceRangeType, TArrayView<ViewElementType>>;

	/** Whether a TConstArrayView<ViewElementType> can be bound to SourceRangeType. */
	template <typename SourceRangeType, typename ViewElementType>
	constexpr bool CanBindConstView_V = std::is_convertible_v<SourceRangeType, TConstArrayView<ViewElementType>>;

	/**
	 * Whether an existing TArrayView<ViewElementType> can be reassigned from SourceRangeType.
	 *
	 * TArrayView hand-writes its assignment operators rather than relying on implicit conversion to a
	 * temporary, so assignment has to be tested separately from construction to catch the two sets of
	 * constraints drifting apart.
	 */
	template <typename SourceRangeType, typename ViewElementType>
	constexpr bool CanAssignView_V = std::is_assignable_v<TArrayView<ViewElementType>&, SourceRangeType>;

	template <typename SourceRangeType, typename ViewElementType>
	constexpr bool CanAssignConstView_V = std::is_assignable_v<TConstArrayView<ViewElementType>&, SourceRangeType>;

	/**
	 * Whether a TArrayView<ViewElementType> can be built from a SourceElementType* and a count.
	 *
	 * This only reports whether the constructor's constraint is satisfied, not whether its body
	 * compiles, so anything asserted here also needs to be constructed for real somewhere below.
	 */
	template <typename SourceElementType, typename ViewElementType>
	constexpr bool CanBindViewToPointer_V = std::is_constructible_v<TArrayView<ViewElementType>, SourceElementType*, int32>;

	template <typename SourceElementType, typename ViewElementType>
	constexpr bool CanBindConstViewToPointer_V = std::is_constructible_v<TConstArrayView<ViewElementType>, SourceElementType*, int32>;
}

TEST_CASE_NAMED(FArrayViewElementCompatibilityTest, "System::Core::Containers::ArrayView::ElementCompatibility", "[ApplicationContextMask][SmokeFilter]")
{
	using namespace UE::ArrayViewTest;

	// Baseline pointer-element behavior, which the TNotNull support below must leave untouched.
	// Adding const to the pointee is only legal when the view's element is also const, otherwise the
	// view would hand out a mutable slot that a const pointer could be written into.
	static_assert( CanBindView_V     <TArray<int32*>, int32*>);
	static_assert(!CanBindView_V     <TArray<int32*>, const int32*>);
	static_assert( CanBindConstView_V<TArray<int32*>, int32*>);
	static_assert( CanBindConstView_V<TArray<int32*>, const int32*>);
	static_assert(!CanBindView_V     <TArray<const int32*>, int32*>);
	static_assert(!CanBindConstView_V<TArray<const int32*>, int32*>);
	static_assert(!CanBindView_V     <TArray<FDerived*>, FBase*>);
	static_assert(!CanBindConstView_V<TArray<FDerived*>, FBase*>);
	static_assert(!CanBindView_V     <const TArray<int32*>&, int32*>);
	static_assert( CanBindConstView_V<const TArray<int32*>&, int32*>);
}

#if UE_ENABLE_NOTNULL_WRAPPER

TEST_CASE_NAMED(FArrayViewNotNullLayoutTest, "System::Core::Containers::ArrayView::NotNullLayout", "[ApplicationContextMask][SmokeFilter]")
{
	using namespace UE::ArrayViewTest;

	// TNotNull<T> guarantees that it is a transparent wrapper around a single T, and TArrayView relies
	// on that guarantee when it reinterprets a range of them. Enforcing it is TNotNull's job rather
	// than the view's; these assertions only pin the property from the consumer side, because losing
	// it would make the compatibility rules below silently read at the wrong stride.
	static_assert(sizeof (TNotNull<int32*>) == sizeof (int32*));
	static_assert(alignof(TNotNull<int32*>) == alignof(int32*));
	static_assert(sizeof (TNotNull<const int32*>) == sizeof (const int32*));
	static_assert(alignof(TNotNull<const int32*>) == alignof(const int32*));
}

TEST_CASE_NAMED(FArrayViewNotNullCompatibilityTest, "System::Core::Containers::ArrayView::NotNullCompatibility", "[ApplicationContextMask][SmokeFilter]")
{
	using namespace UE::ArrayViewTest;

	// TNotNull behaves as a qualifier rather than as a conversion, so a view over a range of
	// TNotNull elements may drop the TNotNull and/or add const, but only in the directions that
	// cannot be used to violate either invariant through the view.

	// Permitted: the identity binding, plus every combination of dropping TNotNull and adding
	// const that leaves the view read-only.
	static_assert( CanBindView_V     <TArray<TNotNull<int32*>>, TNotNull<int32*>>);
	static_assert( CanBindConstView_V<TArray<TNotNull<int32*>>, TNotNull<int32*>>);
	static_assert( CanBindConstView_V<TArray<TNotNull<int32*>>, TNotNull<const int32*>>);
	static_assert( CanBindConstView_V<TArray<TNotNull<int32*>>, int32*>);
	static_assert( CanBindConstView_V<TArray<TNotNull<int32*>>, const int32*>);

	// Rejected for the same reasons these bindings are rejected without TNotNull present.
	// Adding const to the pointee in a mutable view would let a const int32* be stored through it.
	static_assert(!CanBindView_V     <TArray<TNotNull<int32*>>, TNotNull<const int32*>>);
	// Dropping const from the pointee is never a legal qualification conversion.
	static_assert(!CanBindView_V     <TArray<TNotNull<const int32*>>, TNotNull<int32*>>);
	static_assert(!CanBindConstView_V<TArray<TNotNull<const int32*>>, int32*>);
	// Derived -> Base may need a pointer adjustment thunk, so it is disallowed at every element level.
	static_assert( CanBindView_V     <TArray<TNotNull<FBase*>>, TNotNull<FBase*>>);
	static_assert( CanBindView_V     <TArray<TNotNull<FDerived*>>, TNotNull<FDerived*>>);
	static_assert(!CanBindView_V     <TArray<TNotNull<FDerived*>>, TNotNull<FBase*>>);
	static_assert(!CanBindView_V     <TArray<TNotNull<FBase*>>, TNotNull<FDerived*>>);
	static_assert(!CanBindConstView_V<TArray<TNotNull<FDerived*>>, TNotNull<FBase*>>);
	static_assert(!CanBindConstView_V<TArray<TNotNull<FDerived*>>, FBase*>);
	static_assert(!CanBindConstView_V<TArray<TNotNull<FDerived*>>, const FBase*>);

	// Rejected because of TNotNull specifically. Dropping TNotNull from a mutable view would let a
	// maybe-null pointer be stored into a not-null container without ever being checked.
	static_assert(!CanBindView_V     <TArray<TNotNull<int32*>>, int32*>);
	static_assert(!CanBindView_V     <TArray<TNotNull<int32*>>, const int32*>);
	static_assert(!CanBindView_V     <TArray<TNotNull<const int32*>>, const int32*>);

	// Rejected in the other direction because validating every element would make view construction
	// O(N), and views are expected to be O(1) to build.
	static_assert(!CanBindView_V     <TArray<int32*>, TNotNull<int32*>>);
	static_assert(!CanBindConstView_V<TArray<int32*>, TNotNull<int32*>>);
	static_assert(!CanBindView_V     <TArray<int32*>, TNotNull<const int32*>>);
	static_assert(!CanBindConstView_V<TArray<int32*>, TNotNull<const int32*>>);
	static_assert(!CanBindConstView_V<TArray<const int32*>, TNotNull<const int32*>>);

	// A const source range carries top-level const onto the unwrapped element, so it can only ever
	// produce a const view. This is the path that relies on the qualifiers being transferred through
	// the TNotNull wrapper rather than being lost with it.
	static_assert(!CanBindView_V     <const TArray<TNotNull<int32*>>&, TNotNull<int32*>>);
	static_assert( CanBindConstView_V<const TArray<TNotNull<int32*>>&, TNotNull<int32*>>);
	static_assert( CanBindConstView_V<const TArray<TNotNull<int32*>>&, TNotNull<const int32*>>);
	static_assert( CanBindConstView_V<const TArray<TNotNull<int32*>>&, int32*>);
	static_assert( CanBindConstView_V<const TArray<TNotNull<int32*>>&, const int32*>);

	// TArrayView has one range constructor for view sources and another for everything else, but both
	// are constrained by the same element compatibility trait, so a view or a C array source is
	// filtered identically to a TArray source. The two constructors are not interchangeable, though:
	// only the non-view one marks its parameter UE_LIFETIMEBOUND, because binding a named view to a
	// temporary container dangles whereas binding one to a temporary view does not.
	static_assert( CanBindConstView_V<TArrayView<TNotNull<int32*>>, const int32*>);
	static_assert(!CanBindView_V     <TArrayView<TNotNull<int32*>>, int32*>);
	static_assert( CanBindConstView_V<TConstArrayView<TNotNull<int32*>>, const int32*>);
	static_assert(!CanBindView_V     <TConstArrayView<TNotNull<int32*>>, TNotNull<int32*>>);
	static_assert( CanBindConstView_V<TNotNull<int32*>(&)[3], const int32*>);
	static_assert(!CanBindView_V     <TNotNull<int32*>(&)[3], int32*>);

	// Where a view source does differ from a container source is that const on a container is deep
	// while const on a view is shallow, so only the container propagates it onto the element type
	// that the TNotNull unwrapping sees. A const container of TNotNull can therefore only produce a
	// const view, while a const view of TNotNull still yields mutable elements.
	static_assert(!CanBindView_V<const TArray64<TNotNull<int32*>>&, TNotNull<int32*>>);
	static_assert( CanBindView_V<const TArrayView64<TNotNull<int32*>>&, TNotNull<int32*>>);
	static_assert(!CanBindView_V<const TArray64<TNotNull<int32*>>&, int32*>);
	static_assert(!CanBindView_V<const TArrayView64<TNotNull<int32*>>&, int32*>);

	// Element size is independent of the view's size type.
	static_assert( std::is_convertible_v<TArray<TNotNull<int32*>>, TConstArrayView64<const int32*>>);
	static_assert(!std::is_convertible_v<TArray<TNotNull<int32*>>, TArrayView64<int32*>>);

	// The pointer-and-count constructor is constrained identically to the range constructors, so a
	// range and its own GetData()/Num() agree about which views they can produce.
	static_assert( CanBindViewToPointer_V     <TNotNull<int32*>, TNotNull<int32*>>);
	static_assert( CanBindConstViewToPointer_V<TNotNull<int32*>, TNotNull<int32*>>);
	static_assert( CanBindConstViewToPointer_V<TNotNull<int32*>, TNotNull<const int32*>>);
	static_assert( CanBindConstViewToPointer_V<TNotNull<int32*>, int32*>);
	static_assert( CanBindConstViewToPointer_V<TNotNull<int32*>, const int32*>);
	static_assert(!CanBindViewToPointer_V     <TNotNull<int32*>, TNotNull<const int32*>>);
	static_assert(!CanBindViewToPointer_V     <TNotNull<int32*>, int32*>);
	static_assert(!CanBindViewToPointer_V     <TNotNull<int32*>, const int32*>);
	static_assert(!CanBindViewToPointer_V     <TNotNull<const int32*>, TNotNull<int32*>>);
	static_assert(!CanBindConstViewToPointer_V<TNotNull<const int32*>, int32*>);
	static_assert(!CanBindViewToPointer_V     <int32*, TNotNull<int32*>>);
	static_assert(!CanBindConstViewToPointer_V<int32*, TNotNull<int32*>>);
	static_assert(!CanBindViewToPointer_V     <TNotNull<FDerived*>, TNotNull<FBase*>>);
	static_assert(!CanBindConstViewToPointer_V<TNotNull<FDerived*>, TNotNull<FBase*>>);
	static_assert(!CanBindConstViewToPointer_V<TNotNull<FDerived*>, const FBase*>);

	// A const element pointer is what a const range hands out, and carries the same restriction.
	static_assert( CanBindConstViewToPointer_V<const TNotNull<int32*>, TNotNull<int32*>>);
	static_assert( CanBindConstViewToPointer_V<const TNotNull<int32*>, const int32*>);
	static_assert(!CanBindViewToPointer_V     <const TNotNull<int32*>, TNotNull<int32*>>);

	// Assignment is constrained identically to construction.
	static_assert( CanAssignView_V     <TArray<TNotNull<int32*>>&, TNotNull<int32*>>);
	static_assert( CanAssignConstView_V<TArray<TNotNull<int32*>>&, const int32*>);
	static_assert( CanAssignConstView_V<TArray<TNotNull<int32*>>&, int32*>);
	static_assert(!CanAssignView_V     <TArray<TNotNull<int32*>>&, int32*>);
	static_assert(!CanAssignView_V     <TArray<TNotNull<int32*>>&, const int32*>);
	static_assert(!CanAssignView_V     <TArray<int32*>&, TNotNull<int32*>>);
	static_assert( CanAssignConstView_V<TArrayView<TNotNull<int32*>>, const int32*>);
}

TEST_CASE_NAMED(FArrayViewNotNullBehaviorTest, "System::Core::Containers::ArrayView::NotNullBehavior", "[ApplicationContextMask][SmokeFilter]")
{
	using namespace UE::ArrayViewTest;

	int32 First  = 1;
	int32 Second = 2;
	int32 Third  = 3;

	// Sections must not depend on state left by an earlier section, and must not disturb state a
	// later one reads. Catch2 re-runs this whole body once per SECTION, but the automation adapter
	// defines SECTION as nothing more than a log line, so under automation every section below runs
	// in sequence against this one array. A section that needs to mutate builds its own range.
	// For the same reason, keep REQUIRE for things that make the rest of a section meaningless: the
	// automation adapter implements it as a return, so it abandons every later section too.
	TArray<TNotNull<int32*>> Ptrs;
	Ptrs.Add(&First);
	Ptrs.Add(&Second);
	Ptrs.Add(&Third);

	SECTION("A dropped-TNotNull const view observes the original pointers")
	{
		TConstArrayView<const int32*> View = Ptrs;
		REQUIRE(View.Num() == 3);
		CHECK(View[0] == &First);
		CHECK(View[1] == &Second);
		CHECK(View[2] == &Third);
	}

	SECTION("A retained-TNotNull view observes the original pointers")
	{
		TArrayView<TNotNull<int32*>> View = Ptrs;
		REQUIRE(View.Num() == 3);

		int32* Raw = View[1];
		CHECK(Raw == &Second);
		CHECK(*View[1] == 2);
	}

	SECTION("Writing through a retained-TNotNull view writes into the source range")
	{
		// Mutates a range of its own rather than the shared one, because this file has to behave
		// under both harnesses and only one of them isolates sections. See the note above Ptrs.
		TArray<TNotNull<int32*>> Mutable;
		Mutable.Add(&First);
		Mutable.Add(&Second);

		// This is why dropping TNotNull from a mutable view has to be rejected: the slot really is
		// the array's own element, and only the TNotNull element type keeps the write checked.
		TArrayView<TNotNull<int32*>> View = Mutable;
		View[0] = &Third;

		int32* Raw = Mutable[0];
		CHECK(Raw == &Third);
	}

	SECTION("Slicing a dropped-TNotNull view keeps the original element stride")
	{
		TConstArrayView<const int32*> View = Ptrs;
		TConstArrayView<const int32*> Sliced = View.Slice(1, 2);
		REQUIRE(Sliced.Num() == 2);
		CHECK(Sliced[0] == &Second);
		CHECK(Sliced[1] == &Third);
	}

	SECTION("A const source range produces a const view over the same pointers")
	{
		const TArray<TNotNull<int32*>>& ConstPtrs = Ptrs;
		TConstArrayView<const int32*> View = ConstPtrs;
		REQUIRE(View.Num() == 3);
		CHECK(View[0] == &First);
		CHECK(View[2] == &Third);
	}

	SECTION("A C array of TNotNull binds like a TArray of TNotNull")
	{
		TNotNull<int32*> RawArray[3] = { &First, &Second, &Third };

		TConstArrayView<const int32*> View = RawArray;
		REQUIRE(View.Num() == 3);
		CHECK(View[1] == &Second);
	}

	SECTION("View-to-view conversion drops TNotNull without moving the data pointer")
	{
		TArrayView<TNotNull<int32*>> Source = Ptrs;
		TConstArrayView<const int32*> View = Source;
		REQUIRE(View.Num() == 3);
		CHECK((const void*)View.GetData() == (const void*)Source.GetData());
		CHECK(View[2] == &Third);
	}

	SECTION("Assignment behaves like construction")
	{
		TConstArrayView<const int32*> View;
		View = Ptrs;
		REQUIRE(View.Num() == 3);
		CHECK(View[1] == &Second);
	}

	SECTION("MakeArrayView deduces the range's own element type")
	{
		static_assert(std::is_same_v<decltype(MakeArrayView(Ptrs))::ElementType, TNotNull<int32*>>);
		static_assert(std::is_same_v<decltype(MakeConstArrayView(Ptrs))::ElementType, const TNotNull<int32*>>);

		CHECK(MakeArrayView(Ptrs).Num() == 3);
		CHECK(MakeConstArrayView(Ptrs).Num() == 3);
	}

	SECTION("The pointer-and-count constructor punns exactly like the range constructors")
	{
		// The constraint being satisfied is not enough on its own: the constructor initializes DataPtr
		// from its argument directly rather than going through the trait, so each newly permitted
		// element type has to be constructed for real to prove the body converts it.
		TConstArrayView<const int32*> Const = TConstArrayView<const int32*>(Ptrs.GetData(), Ptrs.Num());
		REQUIRE(Const.Num() == 3);
		CHECK(Const[0] == &First);
		CHECK(Const[2] == &Third);

		TConstArrayView<int32*> ConstMutablePointee(Ptrs.GetData(), Ptrs.Num());
		CHECK(ConstMutablePointee[1] == &Second);

		TConstArrayView<TNotNull<const int32*>> ConstNotNull(Ptrs.GetData(), Ptrs.Num());
		const int32* Raw = ConstNotNull[1];
		CHECK(Raw == &Second);

		TArrayView<TNotNull<int32*>> Identity(Ptrs.GetData(), Ptrs.Num());
		CHECK((void*)Identity.GetData() == (void*)Ptrs.GetData());
	}

	SECTION("An empty range of TNotNull still produces a valid view")
	{
		TArray<TNotNull<int32*>> Empty;
		TConstArrayView<const int32*> View = Empty;
		CHECK(View.Num() == 0);
		CHECK(View.IsEmpty());
	}
}

#else // UE_ENABLE_NOTNULL_WRAPPER

TEST_CASE_NAMED(FArrayViewNotNullDisabledTest, "System::Core::Containers::ArrayView::NotNullDisabled", "[ApplicationContextMask][SmokeFilter]")
{
	using namespace UE::ArrayViewTest;

	// With the wrapper compiled out, TNotNull<T> is an alias for T, so the bindings above collapse
	// onto the plain pointer rules. The one condition that changes meaning is dropping TNotNull in a
	// mutable view, which becomes the identity binding and is therefore allowed.
	static_assert(std::is_same_v<TNotNull<int32*>, int32*>);
	static_assert( CanBindView_V     <TArray<TNotNull<int32*>>, int32*>);
	static_assert( CanBindView_V     <TArray<int32*>, TNotNull<int32*>>);
	static_assert( CanBindConstView_V<TArray<TNotNull<int32*>>, const int32*>);
	static_assert(!CanBindView_V     <TArray<TNotNull<int32*>>, const int32*>);
	static_assert(!CanBindView_V     <TArray<TNotNull<const int32*>>, TNotNull<int32*>>);
	static_assert(!CanBindView_V     <TArray<TNotNull<FDerived*>>, TNotNull<FBase*>>);
}

#endif // UE_ENABLE_NOTNULL_WRAPPER

#endif // WITH_TESTS
