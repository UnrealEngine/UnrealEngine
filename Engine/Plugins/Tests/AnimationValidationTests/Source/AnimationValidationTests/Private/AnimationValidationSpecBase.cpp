// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimationValidationSpecBase.h"

#include "AnimationValidationTestHarnessLibrary.h"
#include "AnimationValidationTestHelpers.h"
#include "Misc/DataValidation.h"
#include "UObject/Class.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimationValidationSpecBase)

void UAnimationValidationSpecBase::SetupSpec(const FName LogCategory)
{
	using namespace UE::AnimationValidation::Tests;

	ExpectedRejections.Reset();
	if (LogCategory != NAME_None)
	{
		Log = MakeUnique<FScopedLogCategoryCapture>(LogCategory);
	}
}

void UAnimationValidationSpecBase::TeardownSpec()
{
	if (Log.IsValid())
	{
		const TArray<FString> Lines = Log->TakeLines();
		for (const FString& Line : Lines)
		{
			bool bDeclared = false;
			for (const FString& Expected : ExpectedRejections)
			{
				bDeclared |= Line.Contains(Expected);
			}
			AssertTrue(FString::Printf(TEXT("every controller log line was declared (%s)"), *Line), bDeclared);
		}
	}

	Log.Reset();
}

void UAnimationValidationSpecBase::AssertValidatesClean(UObject& Asset)
{
	using namespace UE::AnimationValidation::Tests;

	FDataValidationContext Context;
	RunValidator(*this, Asset, Context);
	AssertEqual_Int(FString::Printf(TEXT("the validator finds nothing afterwards (%s)"), *DescribeIssues(Context)), Context.GetIssues().Num(), 0);
}

void UAnimationValidationSpecBase::DescribeFunction(const TCHAR* Function, TFunction<void()> Body)
{
	DescribedFunctions.Add(FName(Function));
	Describe(Function, MoveTemp(Body));
}

void UAnimationValidationSpecBase::DescribeCoverage(const TArray<UClass*>& Classes)
{
	Describe(TEXT("the scripting surface"), [this, Classes]()
	{
		It(TEXT("has a description for every exposed function and nothing more"), [this, Classes]()
		{
			TSet<FString> Exposed;
			for (UClass* Class : Classes)
			{
				Exposed.Append(UAnimationValidationTestHarnessLibrary::GetExposedFunctionNames(Class));
			}

			for (const FName& Function : DescribedFunctions)
			{
				AssertTrue(FString::Printf(TEXT("%s is described and exposed"), *Function.ToString()), Exposed.Contains(Function.ToString()));
			}
			for (const FString& Function : Exposed)
			{
				AssertTrue(FString::Printf(TEXT("%s is exposed and described"), *Function), DescribedFunctions.Contains(FName(*Function)));
			}
		});
	});
}

void UAnimationValidationSpecBase::ExpectRejection(const TCHAR* Text, const int32 Occurrences)
{
	AddExpectedMessage(Text, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, Occurrences, false);
	ExpectedRejections.Add(Text);
}
