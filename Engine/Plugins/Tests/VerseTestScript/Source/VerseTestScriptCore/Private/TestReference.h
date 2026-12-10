// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseTestScriptCmd.reference_test_base.gen.h"

namespace verse {

class reference_test_base : public UObject
{
    REFERENCE_TEST_BASE_BODY();

public:
    void ValidateObjectInstanceGraph();
};

}
