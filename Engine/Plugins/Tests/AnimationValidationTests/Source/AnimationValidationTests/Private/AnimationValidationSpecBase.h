// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimationValidationTestHelpers.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "ModularSpec.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

#include "AnimationValidationSpecBase.generated.h"

class UClass;
class UObject;

/**
 * What every asset type's scripting-surface specs share: a capture of the type's controller log category, rejections declared before the call that causes them and checked when the It ends, the clean-asset check, and the coverage of the described functions against the exposed ones.
 * A type's base derives from it with its fixture and its asset accessors; its specs call SetupSpec from BeforeEach and TeardownSpec from AfterEach.
 */
UCLASS(Abstract)
class UAnimationValidationSpecBase : public UModularSpec
{
	GENERATED_BODY()

protected:
	// Captures the log category unless it is NAME_None, and resets the declared rejections
	void SetupSpec(FName LogCategory = NAME_None);
	// No captured line was undeclared (the framework checks that each declared rejection was logged as often as declared); then the capture ends
	void TeardownSpec();

	// Runs the family's validator on the asset and asserts it finds nothing
	void AssertValidatesClean(UObject& Asset);

	// Describe an exposed function and remember that it was described
	void DescribeFunction(const TCHAR* Function, TFunction<void()> Body);
	// The coverage It: every described function is exposed by one of the classes and every exposed function is described
	void DescribeCoverage(const TArray<UClass*>& Classes);

	// Declared once per It, before the calls that cause it: the text of the line the controller logs (the catalogue rule it protects, or the element that does not exist) and how often; a second declaration of the same text replaces the first
	void ExpectRejection(const TCHAR* Text, int32 Occurrences = 1);

	TUniquePtr<UE::AnimationValidation::Tests::FScopedLogCategoryCapture> Log;
	// The texts an It declared; every captured line must contain one of them
	TArray<FString> ExpectedRejections;
	TSet<FName> DescribedFunctions;
};
