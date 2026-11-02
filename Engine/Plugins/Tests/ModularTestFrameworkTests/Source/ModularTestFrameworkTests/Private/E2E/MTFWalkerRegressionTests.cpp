// Copyright Epic Games, Inc. All Rights Reserved.

#include "MTFWalkerRegressionTests.h"

#include "E2E/MTFWireSafety.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTFWalkerRegressionTests)

void UMTFWalker_TSubclassOfFieldAccepted::RunTest_Implementation(UModularTestSuite* Suite)
{
	FString FailPath;
	const bool bSafe = UE::MTF::ValidateStructFieldsWireSafe(FMTFWalker_TSubclassOfField::StaticStruct(), FailPath);

	TEST_ASSERT_TRUE(TEXT("walker accepts USTRUCT with TSubclassOf<UObject> field (FClassProperty exclusion)"), bSafe);
	TEST_ASSERT_EQUAL_STRING(TEXT("FailPath empty on accept"), *FailPath, TEXT(""));
}

void UMTFWalker_ActorHandleWrapperAccepted::RunTest_Implementation(UModularTestSuite* Suite)
{
	FString FailPath;
	const bool bSafe = UE::MTF::ValidateStructFieldsWireSafe(FMTFWalker_ContainsActorHandle::StaticStruct(), FailPath);

	TEST_ASSERT_TRUE(TEXT("walker accepts wrapper containing FActorHandle (STRUCT_SerializeNative skip)"), bSafe);
	TEST_ASSERT_EQUAL_STRING(TEXT("FailPath empty on accept"), *FailPath, TEXT(""));
}
