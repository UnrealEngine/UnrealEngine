// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM.h"
#include "Containers/Utf8String.h"
#include "Misc/VersePath.h"
#include "VerseString.h"
#include "VerseVM/VVMVerseSubobjectBase.h"

#include "VerseTestScriptCore.gen.h"

// Implements the `caller_verse_path` native declared in CanAccess.native.verse.
verse::string verse::VerseTestScriptCmd::caller_verse_path()
{
    // Converting a path to a string takes the path table's plain FRWLock, which AutoRTFM cannot run closed. Returning the string
    // from the open copies it into the transaction, so an abort frees it like any closed allocation instead of leaking it.
    const FUtf8String CallerPath = AutoRTFM::Open([]() { return UE::AccessSpecifier::GetCallerVersePath().ToString(); });
    return FUtf8StringViewToVerseString(CallerPath);
}
