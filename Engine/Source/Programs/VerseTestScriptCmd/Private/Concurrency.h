// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "VerseTestScriptCmd.test_native_defers.gen.h"

namespace verse {
class test_native_defers : public UObject
{
    TEST_NATIVE_DEFERS_DEF()

    void SpawnTask();
    void CancelTask_Native();

    static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

private:
    FVerseTask Task = nullptr;
};

} // namespace verse
