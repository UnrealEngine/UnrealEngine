// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestGenerators.h"

#include "VerseRuntimeType.h"
#include "VerseTestScriptCmd.TestGenerators.TestBase.gen.ipp"
#include "VerseTestScriptCmd.TestGenerators.TestChild.gen.ipp"
#include "VerseTestScriptCmd.TestGenerators.TestEmptyChild.gen.ipp"
#include "VerseTestScriptCore.TestGenerators.gen.ipp"

namespace verse {

TArray<int64> TestGenerators::GetIntegerArray() { return TArray<int64>({1, 2, 3, 4}); }

TArray<int64> TestGenerators::GetIntegerGenerator() { return TArray<int64>({1, 2, 3, 4}); }
TArray<int64> TestGenerators::GetAnotherIntegerGenerator() { return TArray<int64>({11, 22, 33, 44}); }
TArray<int64> TestGenerators::GetEmptyIntegerGenerator() { return TArray<int64>(); }

TArray<double> TestGenerators::GetFloatGenerator() { return TArray<double>({1.0, 2.0, 4.0, 8.0, 16.0}); }
TArray<double> TestGenerators::GetAnotherFloatGenerator() { return TArray<double>({1.1, 2.2, 4.4, 8.8, 16.16}); }

double TestGenerators::SumFloatGenerator(TArray<double> const& arg)
{
    double total = 0.0;
    for (double value : arg)
    {
        total += value;
    }

    return total;
}

double TestGenerators::GetTestValueFromAnyGenerator(TArray<FVerseValue> const& arg)
{
    // It would be nice to operate on these values in a meaningful way, but we don't have
    // enough information to convert these values to concrete types here. Return something else instead.

    if (arg.Num() == 0)
    {
        return -1.0;
    }

    return sqrt(arg.Num());
}

TOptional<FVerseValue> TestGenerators::First(TArray<FVerseValue> const& iter)
{
    if (iter.Num() == 0)
    {
        return TOptional<FVerseValue>();
    }

    return TOptional<FVerseValue>(iter[0]);
}

TOptional<FVerseValue> TestGenerators::Last(TArray<FVerseValue> const& iter)
{
    if (iter.Num() == 0)
    {
        return TOptional<FVerseValue>();
    }

    return TOptional<FVerseValue>(iter[iter.Num() - 1]);
}

TArray<TNonNullPtr<verse::TestBase>> TestGenerators::GetTestBaseGenerator()
{
    TArray<TNonNullPtr<verse::TestBase>> Result;

    Result.Add(::NewObject<verse::TestBase>(GetTransientPackage()));
    Result.Add(::NewObject<verse::TestBase>(GetTransientPackage()));
    Result.Add(::NewObject<verse::TestBase>(GetTransientPackage()));

    for (int i = 0; i < Result.Num(); ++i)
    {
        Result[i]->Value.Init(i, Result[i]);
    }

    return Result;
}

TArray<TNonNullPtr<verse::TestChild>> TestGenerators::GetTestChildGenerator()
{
    TArray<TNonNullPtr<verse::TestChild>> Result;

    Result.Add(::NewObject<verse::TestChild>(GetTransientPackage()));
    Result.Add(::NewObject<verse::TestChild>(GetTransientPackage()));
    Result.Add(::NewObject<verse::TestChild>(GetTransientPackage()));

    for (int i = 0; i < Result.Num(); ++i)
    {
        Result[i]->Value.Init(i * 10, Result[i]);
        Result[i]->ValueChild.Init(i * 100, Result[i]);
    }

    return Result;
}

TArray<TNonNullPtr<verse::TestEmptyChild>> TestGenerators::GetTestEmptyChildGenerator()
{
    TArray<TNonNullPtr<verse::TestEmptyChild>> Result;

    Result.Add(::NewObject<verse::TestEmptyChild>(GetTransientPackage()));
    Result.Add(::NewObject<verse::TestEmptyChild>(GetTransientPackage()));
    Result.Add(::NewObject<verse::TestEmptyChild>(GetTransientPackage()));

    for (int i = 0; i < Result.Num(); ++i)
    {
        Result[i]->Value.Init(i * 10, Result[i]);
    }

    return Result;
}

TArray<TNonNullPtr<verse::TestEmptyChild>> TestGenerators::GetEmptyTestEmptyChildGenerator()
{
    return TArray<TNonNullPtr<verse::TestEmptyChild>>();
}

}
