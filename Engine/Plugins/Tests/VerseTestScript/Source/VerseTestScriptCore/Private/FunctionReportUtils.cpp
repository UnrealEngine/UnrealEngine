// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM.h"
#include "HAL/IConsoleManager.h"
#include "IVerseNativeModule.h"
#include "VerseFunctionReport.h"
#include "VerseString.h"
#include "VerseVM/VVMExecutionContext.h"
#if WITH_VERSE_VM
#include "VerseVM/VVMFunctionReport.h"
#endif

#include "VerseTestScriptCore.FunctionReportUtils.gen.h"
#include "VerseTestScriptCore.FunctionReportUtils.gen.ipp"

namespace verse {
namespace {
// Saved by the first BeginFunctionReport (it can run again after a failed assert), restored by EndFunctionReport.
bool GPreviousLogEpicAPICalls = false;
bool GFunctionReportInProgress = false;

IConsoleVariable& GetLogEpicAPICallsCVar()
{
    IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Verse.LogEpicAPICalls"));
    check(CVar);
    return *CVar;
}

int64 CountReportedCalls(const verse::string& Name, const verse::string* Qualifier)
{
    const FString NameString = VerseStringToFString(Name);
    const FString NamePrefix = NameString + TEXT("(");
    const FString QualifierString = Qualifier ? VerseStringToFString(*Qualifier) : FString();
    int64 NumCalls = 0;
    for (const FFunctionReport& Report : FVerseFunctionReport::GetRuntime().GetFunctionReport())
    {
        if (Qualifier && Report.FunctionData.Qualifier.ToString() != QualifierString)
        {
            continue;
        }
        const FString ReportName = Report.FunctionData.Name.ToString();
        if (ReportName == NameString || ReportName.StartsWith(NamePrefix, ESearchCase::CaseSensitive))
        {
            NumCalls += Report.NumCalls;
        }
    }
    return NumCalls;
}

bool IsQualifierUnderPath(const FString& Qualifier, const FString& Path)
{
    return Qualifier == Path || Qualifier.StartsWith(Path + TEXT("/"), ESearchCase::CaseSensitive);
}
} // namespace

// Console variables aren't transactional, so the cvar is set in the open.
void FunctionReportUtils::BeginFunctionReport()
{
    UE_AUTORTFM_OPEN
    {
        IConsoleVariable& CVar = GetLogEpicAPICallsCVar();
        if (!GFunctionReportInProgress)
        {
            GPreviousLogEpicAPICalls = CVar.GetBool();
            GFunctionReportInProgress = true;
        }
        CVar.Set(true);
    };
    // On the VerseVM this also discards any calls counted while the cvar was off.
    FVerseFunctionReport::GetRuntime().EmptyFunctionReport();
}

void FunctionReportUtils::EndFunctionReport()
{
    FVerseFunctionReport::GetRuntime().EmptyFunctionReport();
    UE_AUTORTFM_OPEN
    {
        GetLogEpicAPICallsCVar().Set(GPreviousLogEpicAPICalls);
        GFunctionReportInProgress = false;
    };
}

int64 FunctionReportUtils::GetReportedCallCount(const verse::string& Name)
{
    return CountReportedCalls(Name, nullptr);
}

int64 FunctionReportUtils::GetReportedCallCountInScope(const verse::string& Name, const verse::string& Qualifier)
{
    return CountReportedCalls(Name, &Qualifier);
}

int64 FunctionReportUtils::ReportedNativeLeaf(int64 X)
{
    return X + 1;
}

int64 FunctionReportUtils::ReportedNativeNamed(int64 X, TOptional<int64> const& Y)
{
    return X + (Y.IsSet() ? Y.GetValue() : 10);
}

int64 FunctionReportUtils::ReportedNativeTuple(int64 X, int64 A, int64 B)
{
    return X + A + B;
}

TOptional<int64> FunctionReportUtils::ReportedNativeFails(int64 X)
{
    if (X < 0)
    {
        return {};
    }
    return X;
}

int64 FunctionReportUtils::InvokeNTimes(TVerseFunction<int64(int64)> F, int64 N)
{
    int64 NumCalls = 0;
    for (int64 I = 0; I < N; ++I)
    {
        TIfNoRuntimeError<int64> Result = F(FExecutionContext::GetActiveContext(), I);
        if (!Result.IsSet())
        {
            break;
        }
        ++NumCalls;
    }
    return NumCalls;
}

int64 FunctionReportUtils::GetReportedCallCountUnderPath(const verse::string& Path)
{
    const FString PathString = VerseStringToFString(Path);
    int64 NumCalls = 0;
    for (const FFunctionReport& Report : FVerseFunctionReport::GetRuntime().GetFunctionReport())
    {
        if (IsQualifierUnderPath(Report.FunctionData.Qualifier.ToString(), PathString))
        {
            NumCalls += Report.NumCalls;
        }
    }
    return NumCalls;
}

void FunctionReportUtils::AddTestReportedCalls(const verse::string& Name,
                                               const verse::string& Qualifier,
                                               int64 NumCalls)
{
#if WITH_VERSE_VM
    // Counted in the open, like the interpreter.
    UE_AUTORTFM_OPEN
    {
        Verse::FReportedFunction& Function = Verse::FReportedFunctions::FindOrAdd(FName(VerseStringToFString(Name)), FName(VerseStringToFString(Qualifier)));
        for (int64 I = 0; I < NumCalls; ++I)
        {
            Function.CountCall();
        }
    };
#endif
}

} // namespace verse
