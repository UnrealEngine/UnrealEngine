// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestUtils.h"
#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "Containers/VersePath.h"
#include "ISolarisIde.h"
#include "ISolarisModule.h"
#include "ISolarisRuntime.h"
#include "UObject/UnrealType.h"
#include "VerseTestScriptCmd.TestUtils.autortfm_some_class.gen.ipp"
#include "VerseTestScriptCore.TestUtils.gen.ipp"
#include "VerseTestScriptCmd.TestUtils.native_class.gen.ipp"

#include "VerseVM/VVMVerseClass.h"
#include <cstdio>

#include "VerseValue.h"

namespace verse {

TOptional<EVerseTrue> TestUtils::CauseAutoRTFMLanguageAbort()
{
    // Call a cstdio function that has no closed implementation.
    // When run from the closed, the attempt to call a function with no closed
    // variant will trigger a EContextStatus::AbortedByLanguage failure and
    // will throw to the inner AutoRTFM::Close() or AutoRTFM::Transact().
    // When run without AutoRTFM instrumentation the function will be
    // successfully called and will return EVerseTrue::Value.
    [[maybe_unused]] int Ignored = feof(stdout);
    return {EVerseTrue::Value};
}

TOptional<EVerseTrue> TestUtils::CauseAutoRTFMRuntimeAbort()
{
    if (AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
    {
        AutoRTFM::AbortTransaction();
    }
    return {EVerseTrue::Value};
}

void TestUtils::CauseAutoRTFMCascadingAbort()
{
    if (AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
    {
        AutoRTFM::CascadingAbortTransaction();
    }
}

namespace {
void CauseAutoRTFMRetryTransactionOnce(bool& bDoRetry)
{
    if (AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
    {
        if (AutoRTFM::ForTheRuntime::GetRetryTransaction() == AutoRTFM::ForTheRuntime::RetryNestedToo)
        {
            // If the testing mode is --autortfm-retry=nestedtoo, then we'll already
            // be retrying every transaction. Without this check, bDoRetry will
            // be flipped by both AutoRTFM::CascadingRetryTransaction() and by
            // RetryNestedToo, and the transaction will be retried forever with no
            // forward progress.
            return;
        }

        if (bDoRetry)
        {
            AutoRTFM::OnRetry([&bDoRetry] { bDoRetry = false; });
            AutoRTFM::CascadingRetryTransaction();
        }
        else
        {
            AutoRTFM::OnAbort([&bDoRetry] { bDoRetry = true; });
            AutoRTFM::OnCommit([&bDoRetry] { bDoRetry = true; });
        }
    }
}
} // namespace

TOptional<EVerseTrue> TestUtils::CauseAutoRTFMRetryTransaction()
{
    static bool bDoRetry = true;
    CauseAutoRTFMRetryTransactionOnce(bDoRetry);
    return {EVerseTrue::Value};
}

FVerseResult TestUtils::SuspendThenRetryOnCancel(TVerseCall<void> Call)
{
    FExecutionContext ExecContext = FExecutionContext::GetActiveContext();
    Call.Defer(ExecContext, [] {
        static bool bDoRetry = true;
        CauseAutoRTFMRetryTransactionOnce(bDoRetry);
    });
    return Call.Suspend(ExecContext);
}

void TestUtils::AwaitThenRetry(FVerseTask Task)
{
    Task.Await(FExecutionContext::GetActiveContext(), [](FVerseTask) {
        static bool bDoRetry = true;
        CauseAutoRTFMRetryTransactionOnce(bDoRetry);
    });
}

TNonNullPtr<verse::autortfm_some_class> TestUtils::MakeAutoRTFMObject() { return NewObject<autortfm_some_class>(); }

int64 TestUtils::GetAndSetNativeStatic(int64 I)
{
    static int64 Cache = 0;
    const int64 Return = Cache;
    Cache = I;

    // Wipe the static back to its original state when the transaction ends (so that we don't have cross test bleeding).
    AutoRTFM::OnComplete([&] { Cache = 0; });
    AutoRTFM::OnRetry([&] { Cache = 0; });

    return Return;
}

bool TestUtils::InvokeDecides(TVerseFunction<void(FDecidesContext, int64)> F, int64 Arg)
{
    return FDecidesContext::Transact([&](FDecidesContext Context) {
               TIfNoRuntimeError<TOptional<EVerseTrue>> Result = F(FExecutionContext::GetActiveContext(), Context, Arg);
               return Result ? *Result : TOptional<EVerseTrue>{};
           })
        .IsSet();
}

TOptional<EVerseTrue> TestUtils::InvokeTransacts(TVerseFunction<void(FDecidesContext)> F)
{
    FDecidesContext Context(FDecidesContext::EDefaultContruct::UnsafeDoNotUse);
    TIfNoRuntimeError<TOptional<EVerseTrue>> Result = F(FExecutionContext::GetActiveContext(), Context);
    return Result ? *Result : TOptional<EVerseTrue>{};
}

TOptional<EVerseTrue> TestUtils::InvokeTransactsNested(TVerseFunction<void(FDecidesContext)> F)
{
    return FDecidesContext::Transact([&](FDecidesContext Context) {
        TIfNoRuntimeError<TOptional<EVerseTrue>> Result = F(FExecutionContext::GetActiveContext(), Context);
        return Result ? *Result : TOptional<EVerseTrue>{};
    });
}

TOptional<verse::type> TestUtils::AreClassesEqual(verse::type lhs, verse::type rhs)
{
    TOptional<verse::type> Result;
    if (lhs.IsEqualUnsafeDoNotUse(rhs))
    {
        Result = lhs;
    }
    return Result;
}

#if WITH_VERSE_BPVM
TArray<string> TestUtils::GetVersePathsOfModuleScopedInstances(verse::type SubTypeOf)
{
    TArray<string> VersePaths;
#if WITH_EDITORONLY_DATA
    // The registry query is AutoRTFM-disabled and only reads, so it runs in the open. The paths are
    // returned as FStrings, which are safe to copy back into the closed.
    UClass* SubTypeOfClass = SubTypeOf.AsUEClassCheckedUnsafeDoNotUse();
    const TArray<FString> Paths = AutoRTFM::Open([SubTypeOfClass] {
        TArray<FModuleScopedInstance> Instances;
        ISolarisModule::Get().GetRuntime()->GatherAllModuleScopedInstances(
            Instances, SubTypeOfClass, ISolIdeDataSource::DefaultDataSourceName);
        TArray<FString> Result;
        Result.Reserve(Instances.Num());
        for (const FModuleScopedInstance& Instance : Instances)
        {
            Result.Add(Instance.VersePath.ToString());
        }
        return Result;
    });
    VersePaths.Reserve(Paths.Num());
    for (const FString& Path : Paths)
    {
        VersePaths.Add(FStringToVerseString(Path));
    }
#endif
    return VersePaths;
}

TArray<string> TestUtils::GetVersePathsOfEditableClasses(verse::type SubTypeOf)
{
    TArray<string> VersePaths;
#if WITH_EDITORONLY_DATA
    // The registry query is AutoRTFM-disabled and only reads, so it runs in the open. The paths are
    // returned as FStrings, which are safe to copy back into the closed.
    UClass* SubTypeOfClass = SubTypeOf.AsUEClassCheckedUnsafeDoNotUse();
    const TArray<FString> Paths = AutoRTFM::Open([SubTypeOfClass] {
        TArray<UVerseClass*> Classes;
        ISolarisModule::Get().GetRuntime()->GatherAllEditableClasses(
            Classes, SubTypeOfClass, ISolIdeDataSource::DefaultDataSourceName);
        TArray<FString> Result;
        Result.Reserve(Classes.Num());
        for (UVerseClass* Class : Classes)
        {
            const UE::Core::FVersePath VersePath = Class->GetVersePath();
            if (VersePath.IsValid())
            {
                Result.Add(VersePath.ToString());
            }
        }
        return Result;
    });
    VersePaths.Reserve(Paths.Num());
    for (const FString& Path : Paths)
    {
        VersePaths.Add(FStringToVerseString(Path));
    }
#endif
    return VersePaths;
}

int64 TestUtils::GetOwnPropertyCount(const verse::type ClassType)
{
    const UClass* Class = ClassType.AsUEClassCheckedUnsafeDoNotUse();
    int64 PropertyCount = 0;
    for (TFieldIterator<FProperty> PropertyIt(Class, EFieldIterationFlags::IncludeDeprecated); PropertyIt; ++PropertyIt)
    {
        ++PropertyCount;
    }
    return PropertyCount;
}
#endif // WITH_VERSE_BPVM

}
