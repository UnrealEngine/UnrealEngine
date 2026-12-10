// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Algo/Sort.h"
#include "Containers/Array.h"
#include "Templates/Dereference.h"
#include "Templates/Greater.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Tests/TestHarnessAdapter.h"

#include <type_traits>

namespace UE::Core::Private::DereferenceTest
{
	// Dereferences to different objects depending on its value category, to test that TDereference<void> perfect-forwards
	struct FValueCategoryPointer
	{
		int32 LValueResult = 1;
		int32 RValueResult = 2;

		int32& operator*() &
		{
			return LValueResult;
		}

		const int32& operator*() const&
		{
			return LValueResult;
		}

		int32&& operator*() &&
		{
			return MoveTemp(RValueResult);
		}
	};

	static constexpr int32 ConstexprValue = 5;
	static_assert(UE::TDereference<const int32*>{}(&ConstexprValue) == 5);
	static_assert(UE::Dereference(&ConstexprValue) == 5);
}

TEST_CASE_NAMED(FTemplatesDereferenceTest, "System::Core::Templates::Dereference", "[ApplicationContextMask][SmokeFilter]")
{
	using namespace UE::Core::Private::DereferenceTest;

	SECTION("Raw pointers")
	{
		int32 Value = 3;
		int32* Ptr = &Value;
		const int32* ConstPtr = &Value;

		static_assert(std::is_same_v<decltype(UE::TDereference<int32*>{}(Ptr)), int32&>);
		static_assert(std::is_same_v<decltype(UE::TDereference<const int32*>{}(ConstPtr)), const int32&>);
		static_assert(std::is_same_v<decltype(UE::Dereference(Ptr)), int32&>);
		static_assert(std::is_same_v<decltype(UE::Dereference(ConstPtr)), const int32&>);

		CHECK(&UE::TDereference<int32*>{}(Ptr) == &Value);
		CHECK(&UE::TDereference<const int32*>{}(ConstPtr) == &Value);
		CHECK(&UE::Dereference(Ptr) == &Value);
		CHECK(&UE::Dereference(ConstPtr) == &Value);

		UE::Dereference(Ptr) = 4;
		CHECK(Value == 4);
	}

	SECTION("Smart pointers")
	{
		TSharedPtr<int32> Shared = MakeShared<int32>(6);

		CHECK(&UE::TDereference<TSharedPtr<int32>>{}(Shared) == Shared.Get());
		CHECK(&UE::Dereference(Shared) == Shared.Get());
		CHECK(UE::Dereference(MakeUnique<int32>(7)) == 7);
		CHECK(UE::Dereference(MakeShared<int32>(8)) == 8);
	}

	SECTION("Value category is forwarded")
	{
		FValueCategoryPointer Pointer;
		const FValueCategoryPointer& ConstPointer = Pointer;

		static_assert(std::is_same_v<decltype(UE::Dereference(Pointer)), int32&>);
		static_assert(std::is_same_v<decltype(UE::Dereference(ConstPointer)), const int32&>);
		static_assert(std::is_same_v<decltype(UE::Dereference(MoveTemp(Pointer))), int32&&>);
		static_assert(std::is_same_v<decltype(UE::Dereference(FValueCategoryPointer())), int32&&>);

		// The typed version always dereferences a const lvalue
		static_assert(std::is_same_v<decltype(UE::TDereference<FValueCategoryPointer>{}(FValueCategoryPointer())), const int32&>);

		CHECK(UE::Dereference(Pointer) == 1);
		CHECK(UE::Dereference(ConstPointer) == 1);
		CHECK(UE::Dereference(FValueCategoryPointer()) == 2);
		CHECK(UE::TDereference<FValueCategoryPointer>{}(FValueCategoryPointer()) == 1);
	}

	SECTION("Algo::SortBy on an array of pointers")
	{
		// Pointers start in address order, so sorting by the pointers themselves would not reorder them
		int32 Values[] = { 5, 2, 8, 1, 9, 3 };

		TArray<int32*> Pointers;
		TArray<const int32*> ConstPointers;
		for (int32& Value : Values)
		{
			Pointers.Add(&Value);
			ConstPointers.Add(&Value);
		}

		const int32 Ascending[] = { 1, 2, 3, 5, 8, 9 };
		const int32 Descending[] = { 9, 8, 5, 3, 2, 1 };

		Algo::SortBy(Pointers, UE::Dereference);
		Algo::SortBy(ConstPointers, UE::Dereference);
		for (int32 Index = 0; Index != (int32)UE_ARRAY_COUNT(Values); ++Index)
		{
			CHECK(*Pointers[Index] == Ascending[Index]);
			CHECK(*ConstPointers[Index] == Ascending[Index]);
		}

		Algo::SortBy(Pointers, UE::Dereference, TGreater<>());
		Algo::SortBy(ConstPointers, UE::TDereference<const int32*>{}, TGreater<>());
		for (int32 Index = 0; Index != (int32)UE_ARRAY_COUNT(Values); ++Index)
		{
			CHECK(*Pointers[Index] == Descending[Index]);
			CHECK(*ConstPointers[Index] == Descending[Index]);
		}

		// The values themselves must not have been moved
		CHECK(Values[0] == 5);
		CHECK(Values[5] == 3);
	}
}

#endif // WITH_TESTS
