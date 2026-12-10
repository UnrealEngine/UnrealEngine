// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseTestScriptCmd.TestGenerators.TestBase.gen.h"
#include "VerseTestScriptCmd.TestGenerators.TestChild.gen.h"
#include "VerseTestScriptCmd.TestGenerators.TestEmptyChild.gen.h"

#include "VerseTestScriptCore.TestGenerators.gen.h"

namespace verse {
class TestBase : public UObject
{
    TESTBASE_BODY();

public:
    TVal<int64> Value;
};

class TestChild : public TestBase
{
    TESTCHILD_BODY();

public:
    TVal<int64> ValueChild;
};

class TestEmptyChild : public TestBase
{
    TESTEMPTYCHILD_BODY();
};
}