// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Misc/AutomationTest.h"

namespace SolarisTestHelpers
{
	template<typename T>
	inline bool TestNotNull(const FString& Description, const T& Expression, FAutomationTestBase* This)
	{
		This->TestNotNull(Description, Expression);
		return Expression != nullptr;
	}

	template<typename T>
	inline bool TestNull(const FString& Description, const T& Expression, FAutomationTestBase* This)
	{
		This->TestNull(Description, Expression);
		return Expression == nullptr;
	}

	template<typename T>
	inline bool TestTrue(const FString& Description, const T& Expression, FAutomationTestBase* This)
	{
		This->TestTrue(Description, Expression);
		return Expression;
	}

	template<typename T, typename U>
	inline bool TestEqual(const FString& Description, const T& LhsExpression, const U& RhsExpression, FAutomationTestBase* This)
	{
		const bool bIsEqual = (LhsExpression == RhsExpression);
		This->TestTrue(Description, bIsEqual);
		return bIsEqual;
	}
}

#define SOL_TEST_NOT_NULL(Expression) \
	SolarisTestHelpers::TestNotNull(TEXT(#Expression), Expression, this)

#define SOL_TEST_NULL(Expression) \
	SolarisTestHelpers::TestNull(TEXT(#Expression " == null"), Expression, this)

#define SOL_TEST_TRUE(Expression) \
	SolarisTestHelpers::TestTrue(TEXT(#Expression), Expression, this)

#define SOL_TEST_EQUAL(TestExpression, ExpectedExpression) \
	SolarisTestHelpers::TestEqual(TEXT("(" #TestExpression ") == (" #ExpectedExpression ")"), TestExpression, ExpectedExpression, this)

#define SOL_TEST_VAL_WAS_RETURNED_AND_EQUALS(ValueWrappedByOptional, ExpectedExpression) \
    if (SolarisTestHelpers::TestTrue(TEXT("Verse returned value for " #ValueWrappedByOptional), ValueWrappedByOptional.IsSet(), this)) { SolarisTestHelpers::TestEqual(TEXT("(" #ValueWrappedByOptional ") == (" #ExpectedExpression ")"), ValueWrappedByOptional.GetValue(), ExpectedExpression, this); }

#define SOL_TEST_VERSE_OK_AND_RESULT_EQUALS(TestExpression, ExpectedExpression) \
    do { \
        auto&& WrappedResult = TestExpression; \
    	SolarisTestHelpers::TestTrue(TEXT(#TestExpression ".IsSet()"), WrappedResult.IsSet(), this); \
        if (WrappedResult.IsSet()) \
        { \
            auto&& Result = WrappedResult.GetValue(); \
        	SolarisTestHelpers::TestEqual(TEXT("(" #TestExpression ".GetValue()) == (" #ExpectedExpression ")"), Result, ExpectedExpression, this); \
        } \
    } while(0)

#define SOL_TEST_VAL_WAS_RETURNED_AND_IS_TRUE(ValueWrappedByOptional) \
    if (SolarisTestHelpers::TestTrue(TEXT("Verse returned value for " #ValueWrappedByOptional), ValueWrappedByOptional.IsSet(), this)) { SolarisTestHelpers::TestTrue(TEXT(#ValueWrappedByOptional), ValueWrappedByOptional.GetValue(), this); }

#define SOL_TEST_FP_EQUAL(TestExpression, ExpectedExpression) \
	TestEqual(TEXT("(" #TestExpression ") == (" #ExpectedExpression ")"), TestExpression, ExpectedExpression)

#define SOL_TEST_VAL_WAS_RETURNED_AND_FP_EQUALS(ValueWrappedByOptional, ExpectedExpression) \
    if (SolarisTestHelpers::TestTrue(TEXT("Verse returned value for " #ValueWrappedByOptional), ValueWrappedByOptional.IsSet(), this)) { TestEqual(TEXT("(" #ValueWrappedByOptional ") == (" #ExpectedExpression ")"), ValueWrappedByOptional.GetValue(), ExpectedExpression); }

#define SOL_TEST_VERSE_OK_AND_RESULT_FP_EQUALS(TestExpression, ExpectedExpression) \
    do { \
        auto&& WrappedResult = TestExpression; \
    	SolarisTestHelpers::TestTrue(TEXT(#TestExpression ".IsSet()"), WrappedResult.IsSet(), this); \
        if (WrappedResult.IsSet()) \
        { \
            auto&& Result = WrappedResult.GetValue(); \
        	TestEqual(TEXT("(" #TestExpression ".GetValue()) == (" #ExpectedExpression ")"), Result, ExpectedExpression); \
        } \
    } while(0)
