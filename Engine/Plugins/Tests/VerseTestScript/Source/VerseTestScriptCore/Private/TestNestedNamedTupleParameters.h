// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseTestScriptCore.TestNestedNamedTupleParameters.gen.h"
#include "VerseTestScriptCmd.TestNestedNamedTupleParameters.sum_class.gen.h"

namespace verse {
class sum_class : public UObject
{
    SUM_CLASS_BODY();
    int64 AddThreeMethod(TOptional<int64> const& X, TOptional<int64> const& Y);
    TVal<int64> Const1;
};
}
