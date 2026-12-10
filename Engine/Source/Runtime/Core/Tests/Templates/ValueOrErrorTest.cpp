// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Templates/ValueOrError.h"

#include "Tests/TestHarnessAdapter.h"

#include <type_traits>

TEST_CASE_NAMED(FTemplatesValueOrErrorTest, "System::Core::Templates::ValueOrError", "[Core][Templates][SmokeFilter]")
{
	SECTION("Static")
	{
		STATIC_REQUIRE(!std::is_constructible<TValueOrError<int, int>>::value);

		STATIC_REQUIRE(std::is_copy_constructible<TValueOrError<int, int>>::value);
		STATIC_REQUIRE(std::is_move_constructible<TValueOrError<int, int>>::value);

		STATIC_REQUIRE(std::is_copy_assignable<TValueOrError<int, int>>::value);
		STATIC_REQUIRE(std::is_move_assignable<TValueOrError<int, int>>::value);

		STATIC_REQUIRE(std::is_same_v<decltype(DeclVal<const TValueOrError<int32, int64>&>().GetValueOr(2)), int32>);
		STATIC_REQUIRE(std::is_same_v<decltype(DeclVal<TValueOrError<int32, int64>>().GetValueOr(2)), int32>);
		STATIC_REQUIRE(std::is_same_v<decltype(DeclVal<const TValueOrError<int32, int64>&>().GetErrorOr(2)), int64>);
		STATIC_REQUIRE(std::is_same_v<decltype(DeclVal<TValueOrError<int32, int64>>().GetErrorOr(2)), int64>);
		STATIC_REQUIRE(std::is_same_v<decltype(DeclVal<const TValueOrError<int32, void>&>().GetValueOr(2)), int32>);
		STATIC_REQUIRE(std::is_same_v<decltype(DeclVal<const TValueOrError<void, int64>&>().GetErrorOr(2)), int64>);
	}

	static int ValueCount = 0;
	static int ErrorCount = 0;

	struct FTestValue
	{
		FTestValue() { Value = ++ValueCount; }
		FTestValue(const FTestValue&) { Value = ++ValueCount; }
		FTestValue(FTestValue&& Other) { Value = Other.Value; ++ValueCount; }
		FTestValue(int InValue1, int InValue2, int InValue3) { Value = InValue1 + InValue2 + InValue3; ++ValueCount; }
		~FTestValue() { --ValueCount; }
		FTestValue& operator=(const FTestValue& Other) = delete;
		FTestValue& operator=(FTestValue&& Other) = delete;
		int Value;
	};

	struct FTestError
	{
		FTestError() { Error = ++ErrorCount; }
		FTestError(const FTestError&) { Error = ++ErrorCount; }
		FTestError(FTestError&& Other) { Error = Other.Error; ++ErrorCount; }
		FTestError(int InError1, int InError2) { Error = InError1 + InError2; ++ErrorCount; }
		~FTestError() { --ErrorCount; }
		FTestError& operator=(const FTestError& Other) = delete;
		FTestError& operator=(FTestError&& Other) = delete;
		int Error;
	};

	struct FTestMoveOnly
	{
		FTestMoveOnly() = default;
		FTestMoveOnly(int32 InValue) : Value(InValue) {}
		FTestMoveOnly(const FTestMoveOnly&) = delete;
		FTestMoveOnly(FTestMoveOnly&&) = default;
		int Value = 0;
	};

	struct FTestMoveTracker
	{
		FTestMoveTracker(int32 InValue) : Value(InValue) {}
		FTestMoveTracker(const FTestMoveTracker& Other) : Value(Other.Value), bCopied(true) {}
		FTestMoveTracker(FTestMoveTracker&& Other) : Value(Other.Value), bMoved(true) { Other.bMovedFrom = true; }
		int Value;
		bool bCopied = false;
		bool bMoved = false;
		bool bMovedFrom = false;
	};

	using FTestType = TValueOrError<FTestValue, FTestError>;
	using FTestTrackerType = TValueOrError<FTestMoveTracker, FTestMoveTracker>;

	SECTION("MakeValue Move")
	{
		FTestType ValueOrError = MakeValue(FTestValue());
		CHECK(ValueCount == 1);
		CHECK(ValueOrError.TryGetValue() == &ValueOrError.GetValue());
		CHECK(ValueOrError.GetValue().Value == 1);
		CHECK(ValueOrError.HasValue());
		CHECK(ValueOrError.TryGetError() == nullptr);
		CHECK_FALSE(ValueOrError.HasError());
	}

	SECTION("MakeValue Proxy")
	{
		FTestType ValueOrError = MakeValue(2, 6, 8);
		CHECK(ValueCount == 1);
		CHECK(ValueOrError.TryGetValue() == &ValueOrError.GetValue());
		CHECK(ValueOrError.GetValue().Value == 16);
		CHECK(ValueOrError.HasValue());
		CHECK(ValueOrError.TryGetError() == nullptr);
		CHECK_FALSE(ValueOrError.HasError());
	}

	SECTION("StealValue")
	{
		FTestType ValueOrError = MakeValue(FTestValue());
		FTestValue Value = ValueOrError.StealValue();
		CHECK(ValueCount == 1);
		CHECK(Value.Value == 1);
		CHECK_FALSE(ValueOrError.HasError());
		CHECK_FALSE(ValueOrError.HasValue());
	}

	SECTION("MakeError Move")
	{
		FTestType ValueOrError = MakeError(FTestError());
		CHECK(ErrorCount == 1);
		CHECK(ValueOrError.TryGetError() == &ValueOrError.GetError());
		CHECK(ValueOrError.GetError().Error == 1);
		CHECK(ValueOrError.HasError());
		CHECK(ValueOrError.TryGetValue() == nullptr);
		CHECK_FALSE(ValueOrError.HasValue());
	}

	SECTION("MakeError Proxy")
	{
		FTestType ValueOrError = MakeError(4, 12);
		CHECK(ErrorCount == 1);
		CHECK(ValueOrError.TryGetError() == &ValueOrError.GetError());
		CHECK(ValueOrError.GetError().Error == 16);
		CHECK(ValueOrError.HasError());
		CHECK(ValueOrError.TryGetValue() == nullptr);
		CHECK_FALSE(ValueOrError.HasValue());
	}

	SECTION("StealError")
	{
		FTestType ValueOrError = MakeError();
		FTestError Error = ValueOrError.StealError();
		CHECK(ErrorCount == 1);
		CHECK(Error.Error == 1);
		CHECK_FALSE(ValueOrError.HasValue());
		CHECK_FALSE(ValueOrError.HasError());
	}

	SECTION("Assignment")
	{
		FTestType ValueOrError = MakeValue();
		ValueOrError = MakeValue();
		CHECK(ValueCount == 1);
		CHECK(ValueOrError.GetValue().Value == 2);
		CHECK(ErrorCount == 0);
		ValueOrError = MakeError();
		CHECK(ValueCount == 0);
		CHECK(ErrorCount == 1);
		ValueOrError = MakeError();
		CHECK(ValueCount == 0);
		CHECK(ValueOrError.GetError().Error == 2);
		CHECK(ErrorCount == 1);
		ValueOrError = MakeValue();
		CHECK(ValueCount == 1);
		CHECK(ErrorCount == 0);
		FTestType UnsetValueOrError = MakeValue();
		(void)UnsetValueOrError.StealValue();
		ValueOrError = MoveTemp(UnsetValueOrError);
		CHECK(ValueCount == 0);
		CHECK(ErrorCount == 0);
		CHECK_FALSE(ValueOrError.HasValue());
		CHECK_FALSE(ValueOrError.HasError());
	}

	SECTION("Move-Only Value/Error")
	{
		TValueOrError<FTestMoveOnly, FTestMoveOnly> Value = MakeValue(FTestMoveOnly(1));
		TValueOrError<FTestMoveOnly, FTestMoveOnly> Error = MakeError(FTestMoveOnly(1));
		FTestMoveOnly MovedValue = MoveTemp(Value).GetValue();
		FTestMoveOnly MovedError = MoveTemp(Error).GetError();
		CHECK(MovedValue.Value == 1);
		CHECK(MovedError.Value == 1);
	}

	SECTION("Integer Value/Error")
	{
		TValueOrError<int32, int32> ValueOrError = MakeValue();
		CHECK(ValueOrError.GetValue() == 0);
		ValueOrError = MakeValue(1);
		CHECK(ValueOrError.GetValue() == 1);
		ValueOrError = MakeError();
		CHECK(ValueOrError.GetError() == 0);
		ValueOrError = MakeError(1);
		CHECK(ValueOrError.GetError() == 1);
	}

	SECTION("Value/Void Value")
	{
		TValueOrError<FTestValue, void> ValueOrError = MakeValue(1, 2, 3);
		CHECK(ValueCount == 1);
		CHECK(ValueOrError.HasValue());
		CHECK_FALSE(ValueOrError.HasError());
		CHECK(ValueOrError.GetValue().Value == 6);
		CHECK(ValueOrError.TryGetValue() == &ValueOrError.GetValue());
		FTestValue Value = ValueOrError.StealValue();
		CHECK_FALSE(ValueOrError.HasValue());
		CHECK(Value.Value == 6);
	}

	SECTION("Value/Void Error")
	{
		TValueOrError<FTestValue, void> ValueOrError = MakeError();
		CHECK(ValueCount == 0);
		CHECK(ValueOrError.HasError());
		CHECK_FALSE(ValueOrError.HasValue());
		CHECK(ValueOrError.TryGetValue() == nullptr);
	}

	SECTION("Void/Error Value")
	{
		TValueOrError<void, FTestError> ValueOrError = MakeValue();
		CHECK(ErrorCount == 0);
		CHECK(ValueOrError.HasValue());
		CHECK_FALSE(ValueOrError.HasError());
		CHECK(ValueOrError.TryGetError() == nullptr);
	}

	SECTION("Void/Error Error")
	{
		TValueOrError<void, FTestError> ValueOrError = MakeError(1, 2);
		CHECK(ErrorCount == 1);
		CHECK(ValueOrError.HasError());
		CHECK_FALSE(ValueOrError.HasValue());
		CHECK(ValueOrError.GetError().Error == 3);
		CHECK(ValueOrError.TryGetError() == &ValueOrError.GetError());
		FTestError Error = ValueOrError.StealError();
		CHECK_FALSE(ValueOrError.HasError());
		CHECK(Error.Error == 3);
	}

	SECTION("Void/Void Value")
	{
		TValueOrError<void, void> ValueOrError = MakeValue();
		CHECK(ValueOrError.HasValue());
		CHECK_FALSE(ValueOrError.HasError());
	}

	SECTION("Void/Void Error")
	{
		TValueOrError<void, void> ValueOrError = MakeError();
		CHECK(ValueOrError.HasError());
		CHECK_FALSE(ValueOrError.HasValue());
	}

	SECTION("GetValueOr/GetErrorOr Integer Value")
	{
		TValueOrError<int32, int32> ValueOrError = MakeValue(1);
		CHECK(ValueOrError.GetValueOr(2) == 1);
		CHECK(ValueOrError.GetErrorOr(3) == 3);
	}

	SECTION("GetValueOr/GetErrorOr Integer Error")
	{
		TValueOrError<int32, int32> ValueOrError = MakeError(4);
		CHECK(ValueOrError.GetValueOr(2) == 2);
		CHECK(ValueOrError.GetErrorOr(3) == 4);
	}

	SECTION("GetValueOr/GetErrorOr Braced Default")
	{
		// Braces can't be deduced, so these rely on DefaultType defaulting to the stored type.
		TValueOrError<int32, int32> IntValue = MakeValue(1);
		CHECK(IntValue.GetErrorOr({}) == 0);

		TValueOrError<int32, int32> IntError = MakeError(1);
		CHECK(IntError.GetValueOr({}) == 0);

		FTestType TestValue = MakeValue();
		CHECK(MoveTemp(TestValue).GetErrorOr({4, 5}).Error == 9);

		FTestType TestError = MakeError();
		CHECK(MoveTemp(TestError).GetValueOr({1, 2, 3}).Value == 6);
	}

	SECTION("GetValueOr/GetErrorOr Stolen Value")
	{
		TValueOrError<int32, int32> StolenValue = MakeValue(1);
		(void)StolenValue.StealValue();
		CHECK(StolenValue.GetValueOr(2) == 2);
		CHECK(StolenValue.GetErrorOr(3) == 3);
	}

	SECTION("GetValueOr/GetErrorOr Stolen Error")
	{
		TValueOrError<int32, int32> StolenError = MakeError(1);
		(void)StolenError.StealError();
		CHECK(StolenError.GetValueOr(2) == 2);
		CHECK(StolenError.GetErrorOr(3) == 3);
	}

	SECTION("GetValueOr Conversion")
	{
		TValueOrError<int64, double> ValueOrError = MakeError(1.5);
		const int32 DefaultValue = 7;
		CHECK(ValueOrError.GetValueOr(DefaultValue) == 7);

		TValueOrError<FTestMoveOnly, FTestMoveOnly> MoveOnlyValue = MakeError(1);
		CHECK(MoveTemp(MoveOnlyValue).GetValueOr(5).Value == 5);
	}

	SECTION("GetErrorOr Conversion")
	{
		TValueOrError<int64, double> ValueOrError = MakeValue(1);
		CHECK(ValueOrError.GetErrorOr(2.5f) == 2.5);
	}

	SECTION("GetValueOr Copy/Move")
	{
		{
			FTestTrackerType ValueOrError = MakeValue(1);
			FTestMoveTracker Copied = ValueOrError.GetValueOr(2);
			CHECK(Copied.Value == 1);
			CHECK(Copied.bCopied);
			CHECK_FALSE(ValueOrError.GetValue().bMovedFrom);
		}
		{
			FTestMoveTracker Moved = FTestTrackerType(MakeValue(1)).GetValueOr(2);
			CHECK(Moved.Value == 1);
			CHECK(Moved.bMoved);
		}
	}

	SECTION("GetValueOr Unused Fallback")
	{
		FTestTrackerType ValueOrError = MakeValue(1);
		FTestMoveTracker Fallback(2);
		(void)ValueOrError.GetValueOr(MoveTemp(Fallback));
		(void)FTestTrackerType(MakeValue(1)).GetValueOr(MoveTemp(Fallback));
		// Fallback is read after MoveTemp on purpose: an unused fallback must not be moved from.
		CHECK_FALSE(Fallback.bMovedFrom);
	}

	SECTION("GetValueOr Lvalue Fallback")
	{
		FTestMoveTracker Fallback(2);
		{
			FTestTrackerType ValueOrError = MakeError(1);
			FTestMoveTracker Copied = ValueOrError.GetValueOr(Fallback);
			CHECK(Copied.Value == 2);
			CHECK(Copied.bCopied);
		}
		{
			FTestMoveTracker Copied = FTestTrackerType(MakeError(1)).GetValueOr(Fallback);
			CHECK(Copied.Value == 2);
			CHECK(Copied.bCopied);
		}
		CHECK_FALSE(Fallback.bMovedFrom);
	}

	SECTION("GetValueOr Rvalue Fallback")
	{
		{
			FTestTrackerType ValueOrError = MakeError(1);
			FTestMoveTracker Moved = ValueOrError.GetValueOr(FTestMoveTracker(2));
			CHECK(Moved.Value == 2);
			CHECK(Moved.bMoved);
		}
		{
			FTestMoveTracker Moved = FTestTrackerType(MakeError(1)).GetValueOr(FTestMoveTracker(2));
			CHECK(Moved.Value == 2);
			CHECK(Moved.bMoved);
		}
	}

	SECTION("GetErrorOr Copy/Move")
	{
		{
			FTestTrackerType ValueOrError = MakeError(1);
			FTestMoveTracker Copied = ValueOrError.GetErrorOr(2);
			CHECK(Copied.Value == 1);
			CHECK(Copied.bCopied);
			CHECK_FALSE(ValueOrError.GetError().bMovedFrom);
		}
		{
			FTestMoveTracker Moved = FTestTrackerType(MakeError(1)).GetErrorOr(2);
			CHECK(Moved.Value == 1);
			CHECK(Moved.bMoved);
		}
	}

	SECTION("GetErrorOr Unused Fallback")
	{
		FTestTrackerType ValueOrError = MakeError(1);
		FTestMoveTracker Fallback(2);
		(void)ValueOrError.GetErrorOr(MoveTemp(Fallback));
		(void)FTestTrackerType(MakeError(1)).GetErrorOr(MoveTemp(Fallback));
		// Fallback is read after MoveTemp on purpose: an unused fallback must not be moved from.
		CHECK_FALSE(Fallback.bMovedFrom);
	}

	SECTION("GetErrorOr Lvalue Fallback")
	{
		FTestMoveTracker Fallback(2);
		{
			FTestTrackerType ValueOrError = MakeValue(1);
			FTestMoveTracker Copied = ValueOrError.GetErrorOr(Fallback);
			CHECK(Copied.Value == 2);
			CHECK(Copied.bCopied);
		}
		{
			FTestMoveTracker Copied = FTestTrackerType(MakeValue(1)).GetErrorOr(Fallback);
			CHECK(Copied.Value == 2);
			CHECK(Copied.bCopied);
		}
		CHECK_FALSE(Fallback.bMovedFrom);
	}

	SECTION("GetErrorOr Rvalue Fallback")
	{
		{
			FTestTrackerType ValueOrError = MakeValue(1);
			FTestMoveTracker Moved = ValueOrError.GetErrorOr(FTestMoveTracker(2));
			CHECK(Moved.Value == 2);
			CHECK(Moved.bMoved);
		}
		{
			FTestMoveTracker Moved = FTestTrackerType(MakeValue(1)).GetErrorOr(FTestMoveTracker(2));
			CHECK(Moved.Value == 2);
			CHECK(Moved.bMoved);
		}
	}

	SECTION("GetValueOr/GetErrorOr Move-Only")
	{
		TValueOrError<FTestMoveOnly, FTestMoveOnly> Value = MakeValue(FTestMoveOnly(1));
		CHECK(MoveTemp(Value).GetValueOr(FTestMoveOnly(3)).Value == 1);

		TValueOrError<FTestMoveOnly, FTestMoveOnly> Error = MakeError(FTestMoveOnly(2));
		CHECK(MoveTemp(Error).GetErrorOr(FTestMoveOnly(4)).Value == 2);
	}

	SECTION("Value/Void GetValueOr")
	{
		using FTrackerOrVoid = TValueOrError<FTestMoveTracker, void>;

		FTrackerOrVoid ValueOrError = MakeValue(1);
		FTestMoveTracker Copied = ValueOrError.GetValueOr(2);
		CHECK(Copied.Value == 1);
		CHECK(Copied.bCopied);

		FTestMoveTracker Moved = FTrackerOrVoid(MakeValue(1)).GetValueOr(2);
		CHECK(Moved.Value == 1);
		CHECK(Moved.bMoved);

		FTrackerOrVoid OtherState = MakeError();
		FTestMoveTracker Defaulted = OtherState.GetValueOr(FTestMoveTracker(2));
		CHECK(Defaulted.Value == 2);
		CHECK(Defaulted.bMoved);

		FTestMoveTracker MovedDefault = FTrackerOrVoid(MakeError()).GetValueOr(FTestMoveTracker(3));
		CHECK(MovedDefault.Value == 3);
		CHECK(MovedDefault.bMoved);

		CHECK(TValueOrError<FTestMoveOnly, void>(MakeValue(1)).GetValueOr(2).Value == 1);
	}

	SECTION("Void/Error GetErrorOr")
	{
		using FVoidOrTracker = TValueOrError<void, FTestMoveTracker>;

		FVoidOrTracker ValueOrError = MakeError(1);
		FTestMoveTracker Copied = ValueOrError.GetErrorOr(2);
		CHECK(Copied.Value == 1);
		CHECK(Copied.bCopied);

		FTestMoveTracker Moved = FVoidOrTracker(MakeError(1)).GetErrorOr(2);
		CHECK(Moved.Value == 1);
		CHECK(Moved.bMoved);

		FVoidOrTracker OtherState = MakeValue();
		FTestMoveTracker Defaulted = OtherState.GetErrorOr(FTestMoveTracker(2));
		CHECK(Defaulted.Value == 2);
		CHECK(Defaulted.bMoved);

		FTestMoveTracker MovedDefault = FVoidOrTracker(MakeValue()).GetErrorOr(FTestMoveTracker(3));
		CHECK(MovedDefault.Value == 3);
		CHECK(MovedDefault.bMoved);

		CHECK(TValueOrError<void, FTestMoveOnly>(MakeError(1)).GetErrorOr(2).Value == 1);
	}

	CHECK(ValueCount == 0);
	CHECK(ErrorCount == 0);
}

#endif //WITH_TESTS