// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Misc/VersePath.h"
#include "Tests/CaptureWarningContext.h"
#include "Verse/VersePathRegistry.h"
#include "VerseString.h"
#include "VerseVM/VVMRuntimeError.h"

#include "VerseTestScriptCmd.access_operation.gen.ipp"
#include "VerseTestScriptCore.gen.h"

// Implements the `can_access` native declared in CanAccess.native.verse. Queries the global VersePathRegistry that the
// current compilation populated, so the paths under test must already be registered (false is returned otherwise).
TOptional<EVerseTrue> verse::VerseTestScriptCmd::can_access(Eaccess_operation Operation,
                                           verse::string const& ContextPath,
                                           verse::string const& TargetPath)
{
    using namespace UE::VersePathRegistry;

    bool bResult = false;
    // FCaptureWarningContext swaps GWarn in the open and only its destructor puts it back, so an abort inside the capture would
    // leave GWarn on a dead object. The query and its capture therefore run in the open, which is harmless for a pure query
    // that may be re-run on retry. Open() copies the returned message into the transaction, so an abort frees it.
    const FString WarningMismatch = AutoRTFM::Open([Operation, &ContextPath, &TargetPath, &bResult]() -> FString
    {
        const FString ContextStr = VerseStringToFString(ContextPath);
        const FString TargetStr = VerseStringToFString(TargetPath);
        const UE::Core::FStrongVersePath ContextVersePath{FWideStringView(ContextStr)};
        const UE::Core::FStrongVersePath TargetVersePath{FWideStringView(TargetStr)};

        const FVersePathRegistry& Registry = FVersePathRegistry::Get();

        // Tests query unregistered paths on purpose, and the registry warns about the first one it can't find, the context
        // before the target. The warning is captured so it doesn't reach the log, where CI counts it as a failure, and
        // checked so a missing or unexpected warning still fails the test.
        FString ExpectedWarning;
        if (Registry.FindPath(ContextVersePath).IsNull())
        {
            ExpectedWarning = FString::Printf(TEXT("Context path %hs does not exist in the Verse Path Registry."), *ContextVersePath.ToString());
        }
        else if (Registry.FindPath(TargetVersePath).IsNull())
        {
            ExpectedWarning = FString::Printf(TEXT("Target path %hs does not exist in the Verse Path Registry."), *TargetVersePath.ToString());
        }

        TArray<FString> Warnings;
        {
            FCaptureWarningContext CapturedWarnings;
            switch (Operation)
            {
            case Eaccess_operation::Read:
                bResult = Registry.CanRead(ContextVersePath, TargetVersePath);
                break;
            case Eaccess_operation::Write:
                bResult = Registry.CanWrite(ContextVersePath, TargetVersePath);
                break;
            case Eaccess_operation::Construct:
                bResult = Registry.CanConstruct(ContextVersePath, TargetVersePath);
                break;
            default:
                break;
            }
            Warnings = CapturedWarnings.GetWarnings();
        }

        const bool bWarningsMatch = ExpectedWarning.IsEmpty()
            ? Warnings.IsEmpty()
            : Warnings.Num() == 1 && Warnings[0].Contains(ExpectedWarning, ESearchCase::CaseSensitive);
        if (bWarningsMatch)
        {
            return FString();
        }
        return FString::Printf(TEXT("can_access expected %s from the Verse Path Registry, but it logged [%s]."),
            ExpectedWarning.IsEmpty() ? TEXT("no warning") : *FString::Printf(TEXT("the warning \"%s\""), *ExpectedWarning),
            *FString::Join(Warnings, TEXT(" | ")));
    });

    if (!WarningMismatch.IsEmpty())
    {
        RAISE_VERSE_RUNTIME_ERROR(::Verse::ERuntimeDiagnostic::ErrRuntime_Internal, WarningMismatch);
        return {};
    }
    return bResult ? TOptional<EVerseTrue>(EVerseTrue::Value) : TOptional<EVerseTrue>{};
}
