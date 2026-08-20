// Copyright Epic Games, Inc. All Rights Reserved.

#include "Concurrency.h"
#include "CoroUtils.h"
#include "VerseTestScriptCmd.gen.h"
#include "VerseTestScriptCmd.test_native_defers.gen.ipp"
#include "VerseVM/VVMCoroutine.h"
#include "VerseVM/VVMExecutionContext.h"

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

void VerseTestScriptCmd::CancelAndForget(FVerseTask Task) { Task.Cancel(FExecutionContext::GetActiveContext()); }

} // namespace verse
