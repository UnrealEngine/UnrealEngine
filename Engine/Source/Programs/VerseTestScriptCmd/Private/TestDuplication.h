// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseTestScriptCmd.duplication_test_inner_base.gen.h"
#include "VerseTestScriptCmd.duplication_test_outer_base.gen.h"

namespace verse {
class duplication_test_inner_base : public UObject
{
    DUPLICATION_TEST_INNER_BASE_BODY();

public:
    TPtr<int64> X;
};

class duplication_test_outer_base : public UObject
{
    DUPLICATION_TEST_OUTER_BASE_BODY();
};
}