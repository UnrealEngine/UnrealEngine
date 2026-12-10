// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseTestScriptCmd.TestAvailableAttribute.AvailableNativeClass.gen.h"
#include "VerseTestScriptCmd.TestAvailableAttribute.MaybeAvailableClass.gen.h"
#include "VerseTestScriptCore.TestAvailableAttribute.gen.h"

// Never actually created because all the .verse code is versioned out and the file isn't generated
// #include "VerseTestScriptCmd.MissingAvailableModule.gen.h"

namespace verse {
class AvailableNativeClass : public UObject
{
    AVAILABLENATIVECLASS_BODY();
    int64 Returns42() { return 42; }
};

class MaybeAvailableClass : public UObject
{
    MAYBEAVAILABLECLASS_BODY();
    TVal<int64> Value13;
    int64 FuncReturns42() { return 42; }
};
}
