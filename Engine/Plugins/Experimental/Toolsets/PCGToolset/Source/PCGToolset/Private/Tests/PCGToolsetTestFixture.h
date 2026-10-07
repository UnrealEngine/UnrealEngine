// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "PCGGraph.h"
#include "Templates/UniquePtr.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "UObject/Package.h"

namespace PCGToolsetTest
{
	// Default flags applied to every spec in this plugin.
	const auto Flags =
		EAutomationTestFlags::EditorContext |
		EAutomationTestFlags::ProductFilter |
		EAutomationTestFlags::CriticalPriority;

	inline UPCGGraph* MakeTransientGraph(const FName Name = NAME_None)
	{
		return NewObject<UPCGGraph>(GetTransientPackage(), Name);
	}

}  // namespace PCGToolsetTest

/* Drops the standard ExceptionHandler storage + assertion helpers into a BEGIN_DEFINE_SPEC
 * body. Use CaptureErrorsIn([&]{...}) then ExpectNoException / ExpectException /
 * ExpectExceptionContains to assert what fired.
 */
#define PCG_TEST_EXCEPTION_HELPERS()                                                       \
	void ExpectNoException()                                                               \
	{                                                                                      \
		check(ExceptionHandler.IsValid());                                                 \
		TestEqual(TEXT("Error"), *ExceptionHandler->GetException(), TEXT(""));             \
		ExceptionHandler.Reset();                                                          \
	}                                                                                      \
	void ExpectException()                                                                 \
	{                                                                                      \
		check(ExceptionHandler.IsValid());                                                 \
		TestNotEqual(TEXT("Has Error"), *ExceptionHandler->GetException(), TEXT(""));      \
		ExceptionHandler.Reset();                                                          \
	}                                                                                      \
	void ExpectExceptionContains(const FString& ErrorMessage)                              \
	{                                                                                      \
		check(ExceptionHandler.IsValid());                                                 \
		TestTrue(                                                                          \
			*FString::Printf(TEXT("Error contains '%s'"), *ErrorMessage),                  \
			ExceptionHandler->GetException().Contains(ErrorMessage));                      \
		ExceptionHandler.Reset();                                                          \
	}                                                                                      \
	TUniquePtr<UE::ToolsetRegistry::FToolCallExceptionHandler> ExceptionHandler;

#endif  // WITH_DEV_AUTOMATION_TESTS
