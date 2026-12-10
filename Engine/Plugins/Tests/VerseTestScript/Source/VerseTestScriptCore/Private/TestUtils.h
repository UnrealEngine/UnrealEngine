// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseTestScriptCmd.TestUtils.autortfm_some_class.gen.h"
#include "VerseTestScriptCore.TestUtils.gen.h"
#include "VerseTestScriptCmd.TestUtils.native_class.gen.h"

namespace verse {

class autortfm_some_class : public UObject
{
    AUTORTFM_SOME_CLASS_BODY();
    TVal<int64> Const;
};

class native_class : public UObject
{
    NATIVE_CLASS_BODY();

public:
    void NativeSetter([[maybe_unused]] Eaccessor Accessor, [[maybe_unused]] int64 Value) // const
    {
    }

    int64 NativeGetter([[maybe_unused]] Eaccessor Accessor) // const
    {
        return 42;
    }
};

}
