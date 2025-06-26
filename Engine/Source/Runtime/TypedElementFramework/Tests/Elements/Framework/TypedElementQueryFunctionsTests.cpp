// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_TESTS

#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Framework/TypedElementQueryContextMock.h"
#include "Elements/Framework/TypedElementQueryFunctions.h"
#include "Elements/Framework/TypedElementTestColumns.h"
#include "Tests/TestHarnessAdapter.h"

namespace UE::Editor::DataStorage::Queries::Tests
{
	struct FTestQueryFunctionResponse : IQueryFunctionResponse
	{
		virtual ~FTestQueryFunctionResponse() override = default;

		virtual void GetConstColumns(TArrayView<const void*> ColumnsData, TConstArrayView<const UScriptStruct*> ColumnTypes) override
		{
			CHECK_MESSAGE(TEXT("Attempting to get more or less const columns than are available in the mock."), ConstColumns.Num() == ColumnTypes.Num());

			for (int32 Index = 0, Num = ColumnTypes.Num(); Index < Num; ++Index)
			{
				CHECK_MESSAGE(TEXT("Type for requested const column doesn't match the stored type in the mock."),
					ConstColumnTypes[Index] == ColumnTypes[Index]);
				ColumnsData[Index] = ConstColumns[Index];
			}
		}

		virtual void GetMutableColumns(TArrayView<void*> ColumnsData, TConstArrayView<const UScriptStruct*> ColumnTypes) override
		{
			CHECK_MESSAGE(TEXT("Attempting to get more or less mutable columns than are available in the mock."), MutableColumns.Num() == ColumnTypes.Num());

			for (int32 Index = 0, Num = ColumnTypes.Num(); Index < Num; ++Index)
			{
				CHECK_MESSAGE(TEXT("Type for requested mutable column doesn't match the stored type in the mock."),
					MutableColumnTypes[Index] == ColumnTypes[Index]);
				ColumnsData[Index] = MutableColumns[Index];
			}
		}

		template<TColumnType... ColumnType>
		void SetConstColumns(const ColumnType*... Columns)
		{
			(ConstColumns.Add(Columns), ...);
			(ConstColumnTypes.Add(Columns->StaticStruct()), ...);
		}

		template<TColumnType... ColumnType>
		void SetMutableColumns(ColumnType*... Columns)
		{
			(MutableColumns.Add(Columns), ...);
			(MutableColumnTypes.Add(Columns->StaticStruct()), ...);
		}

		TArray<const void*> ConstColumns;
		TArray<const UScriptStruct*> ConstColumnTypes;
		TArray<void*> MutableColumns;
		TArray<const UScriptStruct*> MutableColumnTypes;
	};

	TEST_CASE_NAMED(TQueryFunction_Tests, "Editor::DataStorage::Queries::Query Function (TQueryFunction)", "[ApplicationContextMask][EngineFilter]")
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::DataStorage::Queries;
		
		SECTION("Empty function (void)")
		{
			TQueryFunction<void> Result = BuildQueryFunction<void>([](){});
			
			CHECK_MESSAGE(TEXT("Empty query still has capabilities."), Result.Capabilities.IsEmpty());
			CHECK_MESSAGE(TEXT("Empty query still has const columns."), Result.ConstColumnTypes.IsEmpty());
			CHECK_MESSAGE(TEXT("Empty query still has mutable columns."), Result.MutableColumnTypes.IsEmpty());
		}

		SECTION("Empty function (bool)")
		{
			TQueryFunction<bool> Result = BuildQueryFunction<bool>([]() { return false; });

			CHECK_MESSAGE(TEXT("Empty query still has capabilities."), Result.Capabilities.IsEmpty());
			CHECK_MESSAGE(TEXT("Empty query still has const columns."), Result.ConstColumnTypes.IsEmpty());
			CHECK_MESSAGE(TEXT("Empty query still has mutable columns."), Result.MutableColumnTypes.IsEmpty());
		}

		SECTION("Empty function with capture")
		{
			bool bResult = false;
			TQueryFunction<bool> Result = BuildQueryFunction<bool>([&bResult]() { return bResult; });

			CHECK_MESSAGE(TEXT("Empty query still has capabilities."), Result.Capabilities.IsEmpty());
			CHECK_MESSAGE(TEXT("Empty query still has const columns."), Result.ConstColumnTypes.IsEmpty());
			CHECK_MESSAGE(TEXT("Empty query still has mutable columns."), Result.MutableColumnTypes.IsEmpty());
		}

		SECTION("Function with context")
		{
			TQueryFunction<void> Result = BuildQueryFunction<void>([](TQueryContext<SingleRowInfo>& Context) {});

			CHECK_MESSAGE(TEXT("Expected exactly one capability."), Result.Capabilities.Num() == 1);
			CHECK_MESSAGE(TEXT("Query with only context shouldn't have const columns."), Result.ConstColumnTypes.IsEmpty());
			CHECK_MESSAGE(TEXT("Query with only context shouldn't have mutable columns."), Result.MutableColumnTypes.IsEmpty());
		}

		SECTION("Function with columns")
		{
			TQueryFunction<void> Result = BuildQueryFunction<void>(
				[](FTestColumnInt& ColumnA, const FTestColumnString& ColumnB)
				{
				});

			CHECK_MESSAGE(TEXT("Query with only columns shouldn't have capabilities."), Result.Capabilities.IsEmpty());
			CHECK_MESSAGE(TEXT("Expected exactly one const column."), Result.ConstColumnTypes.Num() == 1);
			CHECK_MESSAGE(TEXT("Expected exactly one mutable column."), Result.MutableColumnTypes.Num() == 1);
		}

		SECTION("Function with context and columns")
		{
			TQueryFunction<void> Result = BuildQueryFunction<void>(
				[](TQueryContext<SingleRowInfo>& Context, FTestColumnInt& ColumnA, const FTestColumnString& ColumnB)
				{
				});

			CHECK_MESSAGE(TEXT("Expected exactly one capability."), Result.Capabilities.Num() == 1);
			CHECK_MESSAGE(TEXT("Expected exactly one const column."), Result.ConstColumnTypes.Num() == 1);
			CHECK_MESSAGE(TEXT("Expected exactly one mutable column."), Result.MutableColumnTypes.Num() == 1);

			CHECK_MESSAGE(TEXT("Incorrect const column set."), Result.ConstColumnTypes[0] == FTestColumnString::StaticStruct());
			CHECK_MESSAGE(TEXT("Incorrect mutable column set."), Result.MutableColumnTypes[0] == FTestColumnInt::StaticStruct());
		}

		SECTION("Function with context and columns at random location")
		{
			TQueryFunction<void> Result = BuildQueryFunction<void>(
				[](FTestColumnInt& ColumnA, TQueryContext<SingleRowInfo>& Context, const FTestColumnString& ColumnB)
				{
				});

			CHECK_MESSAGE(TEXT("Expected exactly one capability."), Result.Capabilities.Num() == 1);
			CHECK_MESSAGE(TEXT("Expected exactly one const column."), Result.ConstColumnTypes.Num() == 1);
			CHECK_MESSAGE(TEXT("Expected exactly one mutable column."), Result.MutableColumnTypes.Num() == 1);

			CHECK_MESSAGE(TEXT("Incorrect const column set."), Result.ConstColumnTypes[0] == FTestColumnString::StaticStruct());
			CHECK_MESSAGE(TEXT("Incorrect mutable column set."), Result.MutableColumnTypes[0] == FTestColumnInt::StaticStruct());
		}

		SECTION("Call without arguments")
		{
			TQueryFunction<bool> Function = BuildQueryFunction<bool>(
				[]()
				{
					return true;
				});
			
			bool bResult = false;
			QueryContextMock Context;
			FTestQueryFunctionResponse Response;
			bResult = Function.Call(Context, Response);
			CHECK_MESSAGE(TEXT("Query function wasn't called."), bResult);
		}

		SECTION("Call setting column value")
		{
			TQueryFunction<void> Function = BuildQueryFunction<void>(
				[](FTestColumnString& Column)
				{
					Column.TestString = TEXT("Callback");
				});

			QueryContextMock Context;
			FTestColumnString Column;
			
			FTestQueryFunctionResponse Response;
			Response.SetMutableColumns(&Column);
			Function.Call(Context, Response);
			
			CHECK_MESSAGE(TEXT("Query function wasn't called."), Column.TestString == TEXT("Callback"));
		}

		SECTION("Call setting const and mutable columns")
		{
			TQueryFunction<void> Function = BuildQueryFunction<void>(
				[](FTestColumnString& ColumnA, const FTestColumnInt& ColumnB)
				{
					ColumnA.TestString = FString::Printf(TEXT("Test: %i"), ColumnB.TestInt);
				});

			QueryContextMock Context;
			FTestColumnString ColumnA;
			FTestColumnInt ColumnB;
			ColumnB.TestInt = 42;

			FTestQueryFunctionResponse Response;
			Response.SetMutableColumns(&ColumnA);
			Response.SetConstColumns(&ColumnB);
			Function.Call(Context, Response);

			CHECK_MESSAGE(TEXT("Query function wasn't called."), ColumnA.TestString == TEXT("Test: 42"));
		}
	}
} // namespace UE::Editor::DataStorage::Queries::Tests

#endif // WITH_TEST