// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoRTFM.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Misc/VersePath.h"
#include "Verse/VersePathRegistry.h"
#include "VerseString.h"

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
    // Interning Verse paths and querying the registry take RW locks that are not transactionally safe, so run the whole
    // read in the open. can_access is a pure query, so re-running it if the enclosing transaction retries is harmless.
    UE_AUTORTFM_OPEN
    {
        const FString ContextStr = VerseStringToFString(ContextPath);
        const FString TargetStr = VerseStringToFString(TargetPath);
        const UE::Core::FStrongVersePath ContextVersePath{FWideStringView(ContextStr)};
        const UE::Core::FStrongVersePath TargetVersePath{FWideStringView(TargetStr)};

        const FVersePathRegistry& Registry = FVersePathRegistry::Get();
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
    };
    return bResult ? TOptional<EVerseTrue>(EVerseTrue::Value) : TOptional<EVerseTrue>{};
}
