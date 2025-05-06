// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_TESTS

#include "CoreTypes.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "Templates/AlignmentTemplates.h"
#include "Tests/TestHarnessAdapter.h"

// Tests for traits and constexpr use of TOptional
namespace UE::Core::Private
{
	// TIsTOptional_V of optionals
	static_assert(TIsTOptional_V<      TOptional<float>>, "Expected TIsTOptional_V<TOptional> to be true");
	static_assert(TIsTOptional_V<const TOptional<float>>, "Expected TIsTOptional_V<const TOptional> to be true");

	// TIsTOptional_V of non-optionals (references are not optionals)
	static_assert(TIsTOptional_V<      TOptional<float>&>  == false, "Expected TIsTOptional_V<TOptional&> to be false");
	static_assert(TIsTOptional_V<const TOptional<float>&>  == false, "Expected TIsTOptional_V<const TOptional&> to be false");
	static_assert(TIsTOptional_V<      TOptional<float>&&> == false, "Expected TIsTOptional_V<TOptional&&> to be false");
	static_assert(TIsTOptional_V<      bool>               == false, "Expected TIsTOptional_V<non-TOptional> to be false");

	// Ensure that TOptional has a trivial destructor if the inner type does
    // NOTE: This is not presently true because of compile failures on an older version of clang when using a requires clause on the destructor
	// static_assert( std::is_trivially_destructible_v<TOptional<int>>);
	// static_assert( std::is_trivially_destructible_v<TOptional<FVector>>);
	// static_assert(!std::is_trivially_destructible_v<FString>);
	// static_assert(!std::is_trivially_destructible_v<TOptional<FString>>);
	// static_assert(!std::is_trivially_destructible_v<TOptional<FText>>);

    template<bool bIntrusive>
	struct TTestValue
	{
		static constexpr inline bool bHasIntrusiveUnsetOptionalState = bIntrusive;
		using IntrusiveUnsetOptionalStateType = TTestValue<true>;
		constexpr TTestValue(FIntrusiveUnsetOptionalState) requires bIntrusive
		: Value(0)
		{
		}
		constexpr TTestValue(int32 InValue)
		: Value(InValue)
		{
		}
        constexpr TTestValue(const TTestValue&) = default;
        constexpr TTestValue& operator=(const TTestValue&) = default;
        constexpr TTestValue(TTestValue&&) = default;
        constexpr TTestValue& operator=(TTestValue&&) = default;

        [[nodiscard]] constexpr bool operator==(FIntrusiveUnsetOptionalState) const requires bIntrusive
        {
            return Value == 0;
        }

        [[nodiscard]] constexpr bool operator==(const TTestValue&) const = default;

		int32 Value;
	};

    using FIntrusive = TTestValue<true>;
	using FNonIntrusive = TTestValue<false>;

	static_assert(sizeof(TOptional<FIntrusive>) == sizeof(FIntrusive), "Expected intrusive optional to be the same size as the inner type");
	static_assert(sizeof(TOptional<FNonIntrusive>) > sizeof(FNonIntrusive), "Expected non-intrusive optional to be larger than the inner type");
	static_assert(sizeof(TOptional<FNonIntrusive>) <= Align(sizeof(FNonIntrusive) + 1, alignof(FNonIntrusive)),
        "Expected non-intrusive optional to be larger than the inner type by at most the alignment of the inner type");

    // Tests for constexpr use of optional
    template<typename InnerType>
    constexpr bool TestConstexprOptionalUse()
    {
        InnerType Value{32};
        TOptional<InnerType> O1; // Default construction
        TOptional<InnerType> O2{NullOpt}; // Explicit empty construction;
        TOptional<InnerType> O3(Value); // Copying inner type
        TOptional<InnerType> O4(Forward<InnerType>(InnerType(30))); // Moving inner type
        TOptional<InnerType> O5(InPlace, 29); // In-place construction
        if constexpr (false) // At present, copy and move construction are not constexpr-safe
        {
            TOptional<InnerType> O6(O3); // Copy construction
            TOptional<InnerType> O7(MoveTemp(O4)); // Move construction
        }
        bool bTestResult = (O1 == O2) && (O4 != O5);
        bTestResult = !O1.IsSet() && O3.IsSet() && bTestResult;
        const TOptional<InnerType> C1(InPlace, 33);
        const InnerType& I1 = C1.GetValue();
        O5.GetValue().Value++;
        O5->Value = C1->Value;
        bTestResult = ((*O5) == (*C1)) && bTestResult;
        const InnerType& I2 = O1.Get(Value);
        *O4.GetPtrOrNull() = *C1.GetPtrOrNull();

        return bTestResult;
    }

    static_assert(TestConstexprOptionalUse<FIntrusive>(), "Constexpr tests for TOptional<FIntrusive> failed");
    static_assert(TestConstexprOptionalUse<FNonIntrusive>(), "Constexpr tests for TOptional<FNonIntrusive> failed");
};

#endif // WITH_TESTS