// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

// Deliberately included first, to verify that the header is self-contained.
#include "Containers/EnumArray.h"

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Misc/ReverseIterate.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Templates/TypeHash.h"
#include "Templates/UnrealTemplate.h"
#include "Tests/TestHarnessAdapter.h"
#include "Traits/IsContiguousContainer.h"

#include <type_traits>

namespace UE::EnumArrayTest
{
	enum class ECategory
	{
		Cat0,
		Cat1,
		Cat2
	};

	enum class ESingle
	{
		Only
	};

	enum class EEmpty : uint8
	{
	};

	enum class EUint8Backed : uint8
	{
		Val0,
		Val1,
		Val2,
		Val3
	};

	enum EUnscoped
	{
		Unscoped_Val0,
		Unscoped_Val1
	};

	// Records how it was brought into the array, so that the copy/move behavior of aggregate
	// initialization can be observed.
	struct FCopyMoveCounter
	{
		int32 Value = 0;
		int32 NumCopies = 0;
		int32 NumMoves = 0;

		FCopyMoveCounter() = default;

		explicit FCopyMoveCounter(int32 InValue)
			: Value(InValue)
		{
		}

		FCopyMoveCounter(const FCopyMoveCounter& Other)
			: Value(Other.Value)
			, NumCopies(Other.NumCopies + 1)
			, NumMoves(Other.NumMoves)
		{
		}

		FCopyMoveCounter(FCopyMoveCounter&& Other)
			: Value(Other.Value)
			, NumCopies(Other.NumCopies)
			, NumMoves(Other.NumMoves + 1)
		{
		}

		FCopyMoveCounter& operator=(const FCopyMoveCounter&) = default;
		FCopyMoveCounter& operator=(FCopyMoveCounter&&) = default;
	};

	// Detects whether TEnumArray can be declared for a given enum type, i.e. whether it satisfies the
	// CScopedEnum constraint.
	template <typename EnumType>
	concept CCanDeclareEnumArray = requires
	{
		typename TEnumArray<int32, EnumType>;
	};

	// Detects whether a type can be list-initialized from the given arguments.  TEnumArray is an aggregate,
	// so it has no constructors and std::is_constructible_v cannot be used to test its initialization.
	template <typename T, typename... ArgTypes>
	concept CListInitializableFrom = requires
	{
		T{ DeclVal<ArgTypes>()... };
	};

	using FIntArray = UE::TEnumArray<int32, ECategory>;
	using FSingleArray = UE::TEnumArray<int32, ESingle>;
	using FEmptyArray = UE::TEnumArray<int32, EEmpty>;

TEST_CASE_NAMED(FEnumArrayTest, "System::Core::Containers::EnumArray", "[ApplicationContextMask][SmokeFilter]")
{
	SECTION("Size defaults to the enumerator count")
	{
		STATIC_REQUIRE(sizeof(TEnumArray<int32, ECategory>) == 3 * sizeof(int32));
		STATIC_REQUIRE(sizeof(TEnumArray<int32, ESingle>) == 1 * sizeof(int32));
		STATIC_REQUIRE(sizeof(TEnumArray<int32, EUint8Backed>) == 4 * sizeof(int32));

		constexpr FIntArray Array{ 1, 2, 3 };
		STATIC_REQUIRE(Array.Num() == 3);
		STATIC_REQUIRE(std::is_same_v<decltype(Array.Num()), int32>);
	}

	SECTION("Size can be overridden")
	{
		// The array can be made larger than the enum, for enums which do not meet the assumptions of
		// UE::GeneratedEnumeratorCount, or which are expected to grow.
		using FOverriddenArray = TEnumArray<int32, ECategory, 5>;

		STATIC_REQUIRE(sizeof(FOverriddenArray) == 5 * sizeof(int32));

		FOverriddenArray Array{ 1, 2, 3, 4, 5 };
		CHECK(Array.Num() == 5);

		// Indices beyond the named enumerators are addressable when the size is overridden.
		CHECK(Array[(ECategory)3] == 4);
		CHECK(Array[(ECategory)4] == 5);
	}

	SECTION("Element type")
	{
		STATIC_REQUIRE(std::is_same_v<FIntArray::ElementType, int32>);
		STATIC_REQUIRE(std::is_same_v<FEmptyArray::ElementType, int32>);
	}

	SECTION("A single element array")
	{
		FSingleArray Array{ 42 };

		CHECK_FALSE(Array.IsEmpty());
		CHECK(Array.Num() == 1);

		REQUIRE(Array.GetData());
		CHECK(Array[ESingle::Only] == 42);
		CHECK(Array.GetData() == &Array[ESingle::Only]);

		Array[ESingle::Only] = 43;
		CHECK(Array[ESingle::Only] == 43);

		CHECK(Array.end() - Array.begin() == 1);

		int32 Count = 0;
		for (int32 Value : Array)
		{
			CHECK(Value == 43);
			++Count;
		}
		CHECK(Count == 1);

		Count = 0;
		for (UE::TReversePointerIterator<int32> It = Array.rbegin(); It != Array.rend(); ++It)
		{
			CHECK(*It == 43);
			++Count;
		}
		CHECK(Count == 1);

		CHECK(GetTypeHash(Array) == GetTypeHash(FSingleArray{ 43 }));
	}

	SECTION("An empty array")
	{
		FEmptyArray Array{};

		CHECK(Array.IsEmpty());
		CHECK(Array.Num() == 0);
		CHECK(Array.GetData() == nullptr);
		CHECK(Array.begin() == Array.end());

		int32 Count = 0;
		for (int32 Value : Array)
		{
			(void)Value;
			++Count;
		}
		CHECK(Count == 0);

		Count = 0;
		for (UE::TReversePointerIterator<int32> It = Array.rbegin(); It != Array.rend(); ++It)
		{
			++Count;
		}
		CHECK(Count == 0);

		// An empty array occupies no more space than an empty type must.
		STATIC_REQUIRE(sizeof(FEmptyArray) == 1);

		// Hashing an empty array is well defined.
		CHECK(GetTypeHash(Array) == 0);

		// All empty arrays of a given type are equal.
		FEmptyArray Other{};
		CHECK(Array == Other);
		CHECK_FALSE(Array != Other);
	}

	SECTION("An empty array rejects element initializers")
	{
		STATIC_REQUIRE(CListInitializableFrom<FEmptyArray>);

		// The whole point of the unconvertible empty member type - supplying a value must not compile.
		STATIC_REQUIRE(!CListInitializableFrom<FEmptyArray, int32>);
		STATIC_REQUIRE(!CListInitializableFrom<FEmptyArray, int32, int32>);
	}

	SECTION("IsEmpty")
	{
		FIntArray Array{ 1, 2, 3 };

		CHECK_FALSE(Array.IsEmpty());
		STATIC_REQUIRE(FIntArray{}.IsEmpty() == false);
		STATIC_REQUIRE(FEmptyArray{}.IsEmpty() == true);
	}

	SECTION("Is an aggregate")
	{
		// TEnumArray declares no constructors, so that it can be aggregate-initialized.
		STATIC_REQUIRE(std::is_aggregate_v<FIntArray>);
		STATIC_REQUIRE(std::is_trivially_copyable_v<FIntArray>);
		STATIC_REQUIRE(std::is_trivially_default_constructible_v<FIntArray>);
	}

	SECTION("Aggregate initialization from a full set of values")
	{
		FIntArray Array{ 10, 20, 30 };

		CHECK(Array[ECategory::Cat0] == 10);
		CHECK(Array[ECategory::Cat1] == 20);
		CHECK(Array[ECategory::Cat2] == 30);

		// Copy-list-initialization, as shown in the header's documentation comment.
		FIntArray Copied = { 10, 20, 30 };
		CHECK(Copied == Array);

		// The braces around the element list may also be written explicitly, rather than relying on
		// brace elision into the Elements member.
		FIntArray Nested{ { 10, 20, 30 } };
		CHECK(Nested == Array);
	}

	SECTION("Aggregate initialization from a partial set of values")
	{
		// Trailing elements are value-initialized.
		FIntArray Array{ 10, 20 };

		CHECK(Array[ECategory::Cat0] == 10);
		CHECK(Array[ECategory::Cat1] == 20);
		CHECK(Array[ECategory::Cat2] == 0);

		FIntArray Single{ 10 };

		CHECK(Single[ECategory::Cat0] == 10);
		CHECK(Single[ECategory::Cat1] == 0);
		CHECK(Single[ECategory::Cat2] == 0);
	}

	SECTION("Value-initialization zeroes every element")
	{
		FIntArray Array{};

		CHECK(Array[ECategory::Cat0] == 0);
		CHECK(Array[ECategory::Cat1] == 0);
		CHECK(Array[ECategory::Cat2] == 0);
	}

	SECTION("Initializability")
	{
		STATIC_REQUIRE(CListInitializableFrom<FIntArray, int32, int32, int32>);
		STATIC_REQUIRE(CListInitializableFrom<FIntArray, int32, int32>);
		STATIC_REQUIRE(CListInitializableFrom<FIntArray, int32>);
		STATIC_REQUIRE(CListInitializableFrom<FIntArray>);
		STATIC_REQUIRE(std::is_default_constructible_v<FIntArray>);

		// More values than the array has elements.
		STATIC_REQUIRE(!CListInitializableFrom<FIntArray, int32, int32, int32, int32>);

		// Values which are not convertible to the element type.
		STATIC_REQUIRE(!CListInitializableFrom<FIntArray, const TCHAR*>);
	}

	SECTION("Element access")
	{
		FIntArray Array{ 1, 2, 3 };

		Array[ECategory::Cat0] += 5;
		Array[ECategory::Cat2] *= 5;

		CHECK(Array[ECategory::Cat0] == 6);
		CHECK(Array[ECategory::Cat1] == 2);
		CHECK(Array[ECategory::Cat2] == 15);

		const FIntArray& ConstArray = Array;
		CHECK(ConstArray[ECategory::Cat0] == 6);
		CHECK(ConstArray[ECategory::Cat1] == 2);
		CHECK(ConstArray[ECategory::Cat2] == 15);

		STATIC_REQUIRE(std::is_same_v<decltype(Array[ECategory::Cat0]), int32&>);
		STATIC_REQUIRE(std::is_same_v<decltype(ConstArray[ECategory::Cat0]), const int32&>);
	}

	SECTION("Element access is usable in a constant expression")
	{
		constexpr FIntArray Array{ 1, 2, 3 };

		STATIC_REQUIRE(Array[ECategory::Cat0] == 1);
		STATIC_REQUIRE(Array[ECategory::Cat1] == 2);
		STATIC_REQUIRE(Array[ECategory::Cat2] == 3);
	}

	SECTION("GetData")
	{
		FIntArray Array{ 1, 2, 3 };

		int32* Data = Array.GetData();
		REQUIRE(Data);
		CHECK(Data == &Array[ECategory::Cat0]);
		CHECK(Data[2] == 3);

		const FIntArray& ConstArray = Array;
		const int32* ConstData = ConstArray.GetData();
		CHECK(ConstData == Data);

		STATIC_REQUIRE(std::is_same_v<decltype(Array.GetData()), int32*>);
		STATIC_REQUIRE(std::is_same_v<decltype(ConstArray.GetData()), const int32*>);
	}

	SECTION("Copy and move")
	{
		FIntArray Source{ 1, 2, 3 };

		// The implicit copy/move members remain available now that the defaulted ones have been removed.
		FIntArray Copied(Source);
		CHECK(Copied == Source);

		FIntArray Assigned{ 9, 9, 9 };
		Assigned = Source;
		CHECK(Assigned == Source);

		FIntArray Moved(MoveTemp(Copied));
		CHECK(Moved == Source);

		FIntArray MoveAssigned{ 9, 9, 9 };
		MoveAssigned = MoveTemp(Assigned);
		CHECK(MoveAssigned == Source);
	}

	SECTION("Equality")
	{
		constexpr FIntArray Array{ 1, 2, 3 };
		constexpr FIntArray Same{ 1, 2, 3 };
		constexpr FIntArray Different{ 1, 2, 4 };

		CHECK(Array == Same);
		CHECK(Array != Different);
		CHECK_FALSE(Array == Different);

		// The defaulted operator== is implicitly constexpr.
		STATIC_REQUIRE(Array == Same);
		STATIC_REQUIRE(Array != Different);
	}

	SECTION("Forward iteration")
	{
		FIntArray Array{ 1, 2, 3 };

		int32 Expected = 1;
		int32 Count = 0;
		for (int32 Value : Array)
		{
			CHECK(Value == Expected);
			++Expected;
			++Count;
		}
		CHECK(Count == 3);

		// Writing through the iterator.
		for (int32& Value : Array)
		{
			Value *= 2;
		}
		CHECK(Array == FIntArray{ 2, 4, 6 });

		const FIntArray& ConstArray = Array;
		Count = 0;
		for (int32 Value : ConstArray)
		{
			CHECK(Value == 2 * (Count + 1));
			++Count;
		}
		CHECK(Count == 3);

		CHECK(Array.end() - Array.begin() == 3);
	}

	SECTION("Reverse iteration")
	{
		FIntArray Array{ 1, 2, 3 };

		int32 Expected = 3;
		int32 Count = 0;
		for (UE::TReversePointerIterator<int32> It = Array.rbegin(); It != Array.rend(); ++It)
		{
			CHECK(*It == Expected);
			--Expected;
			++Count;
		}
		CHECK(Count == 3);

		const FIntArray& ConstArray = Array;
		Expected = 3;
		Count = 0;
		for (UE::TReversePointerIterator<const int32> It = ConstArray.rbegin(); It != ConstArray.rend(); ++It)
		{
			CHECK(*It == Expected);
			--Expected;
			++Count;
		}
		CHECK(Count == 3);
	}

	SECTION("Aggregate initialization moves and copies elements as written")
	{
		FCopyMoveCounter First(1);
		FCopyMoveCounter Second(2);
		FCopyMoveCounter Third(3);

		TEnumArray<FCopyMoveCounter, ECategory> Array{ MoveTemp(First), Second, MoveTemp(Third) };

		CHECK(Array[ECategory::Cat0].Value == 1);
		CHECK(Array[ECategory::Cat0].NumMoves == 1);
		CHECK(Array[ECategory::Cat0].NumCopies == 0);

		CHECK(Array[ECategory::Cat1].Value == 2);
		CHECK(Array[ECategory::Cat1].NumMoves == 0);
		CHECK(Array[ECategory::Cat1].NumCopies == 1);

		CHECK(Array[ECategory::Cat2].Value == 3);
		CHECK(Array[ECategory::Cat2].NumMoves == 1);
		CHECK(Array[ECategory::Cat2].NumCopies == 0);
	}

	SECTION("Non-trivial element types are value-initialized when not supplied")
	{
		FCopyMoveCounter First(1);

		TEnumArray<FCopyMoveCounter, ECategory> Array{ MoveTemp(First) };

		CHECK(Array[ECategory::Cat0].Value == 1);
		CHECK(Array[ECategory::Cat1].Value == 0);
		CHECK(Array[ECategory::Cat2].Value == 0);
		CHECK(Array[ECategory::Cat1].NumCopies == 0);
		CHECK(Array[ECategory::Cat1].NumMoves == 0);
	}

	SECTION("Only scoped enums are accepted")
	{
		STATIC_REQUIRE(CCanDeclareEnumArray<ECategory>);
		STATIC_REQUIRE(CCanDeclareEnumArray<EUint8Backed>);
		STATIC_REQUIRE(!CCanDeclareEnumArray<EUnscoped>);
		STATIC_REQUIRE(!CCanDeclareEnumArray<int32>);
	}

	SECTION("Is a contiguous container")
	{
		STATIC_REQUIRE(TIsContiguousContainer<FIntArray>::Value);
		STATIC_REQUIRE(TIsContiguousContainer<TEnumArray<int32, ECategory, 5>>::Value);

		FIntArray Array{ 1, 2, 3 };

		// The generic GetData/GetNum helpers, which the contiguous container protocol relies on.
		CHECK(GetData(Array) == Array.GetData());
		CHECK(GetNum(Array) == 3);

		const FIntArray& ConstArray = Array;
		CHECK(GetData(ConstArray) == ConstArray.GetData());
		CHECK(GetNum(ConstArray) == 3);

		// Views should bind without an explicit length.
		TArrayView<int32> View = MakeArrayView(Array);
		REQUIRE(View.Num() == 3);
		CHECK(View.GetData() == Array.GetData());
		CHECK(View[1] == 2);

		View[1] = 20;
		CHECK(Array[ECategory::Cat1] == 20);

		TConstArrayView<int32> ConstView = MakeArrayView(ConstArray);
		REQUIRE(ConstView.Num() == 3);
		CHECK(ConstView[1] == 20);
	}

	SECTION("Archive serialization round-trips")
	{
		FIntArray Written{ 11, 22, 33 };

		TArray<uint8> Bytes;
		{
			// FMemoryWriter is derived from FArchive, so this exercises the derived-archive overload.
			FMemoryWriter Writer(Bytes);
			Writer << Written;
		}

		CHECK(Bytes.Num() == 3 * sizeof(int32));

		FIntArray Read{ 0, 0, 0 };
		{
			FMemoryReader Reader(Bytes);
			Reader << Read;
		}

		CHECK(Read == Written);
	}

	SECTION("Archive serialization through an FArchive reference")
	{
		FIntArray Written{ 11, 22, 33 };

		TArray<uint8> Bytes;
		{
			FMemoryWriter Writer(Bytes);

			// Binding to FArchive& exercises the base-archive overload.
			FArchive& Ar = Writer;
			Ar << Written;
		}

		FIntArray Read{ 0, 0, 0 };
		{
			FMemoryReader Reader(Bytes);
			FArchive& Ar = Reader;
			Ar << Read;
		}

		CHECK(Read == Written);
	}

	SECTION("GetTypeHash does not hide the global overloads")
	{
		// Regression test.  This test lives in namespace UE, so if GetTypeHash for TEnumArray is
		// declared inside namespace UE, unqualified name lookup finds it and stops, hiding every
		// global GetTypeHash overload.  ADL cannot recover them for fundamental types, because
		// those have no associated namespace.  Compiling this section at all is the test.
		const uint32 Value32 = 0x12345678;
		const uint64 Value64 = 0x123456789ABCDEF0ull;

		CHECK(GetTypeHash(Value32) == GetTypeHash(Value32));
		CHECK(GetTypeHash(Value64) == GetTypeHash(Value64));
	}

	SECTION("GetTypeHash")
	{
		FIntArray Array{ 1, 2, 3 };
		FIntArray Same{ 1, 2, 3 };
		FIntArray Different{ 1, 2, 4 };

		CHECK(GetTypeHash(Array) == GetTypeHash(Same));
		CHECK(GetTypeHash(Array) != GetTypeHash(Different));

		// Hashing is what makes the array usable as a key.
		TSet<FIntArray> Set;
		Set.Add(Array);
		Set.Add(Same);
		Set.Add(Different);

		CHECK(Set.Num() == 2);
		CHECK(Set.Contains(Array));
		CHECK(Set.Contains(Different));
	}
}

}  // namespace UE::EnumArrayTest

#endif	// WITH_TESTS
