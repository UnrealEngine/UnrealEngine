// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Concurrency.h"
#include "CoroUtils.h"
#include "VerseTestScriptCore.gen.h"
#include "VerseTestScriptCmd.test_native_defers.gen.ipp"
#include "VerseVM/VVMCoroutine.h"
#include "VerseVM/VVMExecutionContext.h"
#if WITH_VERSE_BPVM
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "VerseTask.h"
#endif

namespace verse {

TEST_NATIVE_DEFERS_IMPL()
void test_native_defers::SpawnTask() { Task = TaskA(FExecutionContext::GetActiveContext()); }

void test_native_defers::CancelTask_Native() { Task.Cancel(FExecutionContext::GetActiveContext()); }

void test_native_defers::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
    Super::AddReferencedObjects(InThis, Collector);
    test_native_defers* This = (test_native_defers*)InThis;
    This->Task.AddReferencedObjects(Collector);
}

void VerseTestScriptCmd::RoundTripTaskProperties(FVerseTask Task)
{
#if WITH_VERSE_BPVM
    TArray<uint8> Bytes;
    FObjectWriter Writer(Task._Task.Get(), Bytes);
    FObjectReader Reader(Task._Task.Get(), Bytes);
#endif
}

} // namespace verse
