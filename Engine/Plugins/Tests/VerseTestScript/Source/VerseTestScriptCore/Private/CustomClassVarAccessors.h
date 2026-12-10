// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "VerseTestScriptCmd.accessors_test.gen.h"
#include "VerseTestScriptCmd.accessors_test_runtime_error.gen.h"

namespace verse {
class accessors_test : public UObject
{
    ACCESSORS_TEST_BODY()

    int64 GetX(Eaccessor __0);         // const;
    void SetX(Eaccessor __1, int64 N); // const;
    verse::TPtr<int64> XData = 0;
};

class accessors_test_runtime_error : public UObject
{
    ACCESSORS_TEST_RUNTIME_ERROR_BODY()

    int64 GetX(Eaccessor __0);         // const;
    void SetX(Eaccessor __1, int64 N); // const;
    verse::TPtr<int64> XData = 0;
};
}
