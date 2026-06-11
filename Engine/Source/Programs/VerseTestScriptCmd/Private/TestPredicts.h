// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseTestScriptCmd.TestPredictsManagedObjects.func_listener_test_class.gen.h"
#include "VerseTestScriptCmd.TestPredictsManagedObjects.gen.h"
#include "VerseTestScriptCmd.TestPredictsManagedObjects.managed_with_net_relevancy.gen.h"
#include "VerseTestScriptCmd.TestPredictsManagedObjects.managed_with_setobjectid.gen.h"
#include "VerseTestScriptCmd.TestPredictsManagedObjects.some_managed_class.gen.h"
#include "VerseTestScriptCmd.TestPredictsNativeEvent.some_class.gen.h"
#include "VerseTestScriptCmd.TestPredictsPredictedBool.gen.h"
#include "VerseTestScriptCmd.TestPredictsPredictedBool.predicted_bool_test_class.gen.h"

#include "VerseEvent.h"
#include "VersePredicts.h"
#include "VersePredictsUtils.h"

namespace verse {
class some_managed_class : public UObject
{
    SOME_MANAGED_CLASS_BODY()

    TVal<int64> TestField3;

    void CheckContentScopeWorldContext()
    {
        ULANG_ASSERT(VersePredicts().IsClientContentScope(FContentScopeGuard::GetActiveScope()));
        ULANG_ASSERT(FContentScopeGuard::GetActiveScope()->GetWorldContext() != nullptr);
    }

public:
    TVal<TNonNullPtr<subscribable_event_intrnl>> NativeEvent{EDefaultConstructNonNullPtr::UnsafeDoNotUse};

    FVersePredictsNode PredictsNode;
};

class some_class : public UObject
{
    SOME_CLASS_BODY()

    TVal<TNonNullPtr<subscribable_event_intrnl>> SomeEvent{EDefaultConstructNonNullPtr::UnsafeDoNotUse};

    void NativeSignalSomeEvent(int64 Value) { SomeEvent->Signal(FVerseValue{Value}); }

    int64 GetSomeEventSubscriptionCount() { return SomeEvent->GetSubscriptionCount(); }
};

class managed_with_setobjectid : public UObject
{
    MANAGED_WITH_SETOBJECTID_BODY()

public:
    TVal<TNonNullPtr<subscribable_event_intrnl>> Event{EDefaultConstructNonNullPtr::UnsafeDoNotUse};

    int64 GetSecretInt() const { return SecretInt; }

    int SecretInt{0};
};

class managed_with_net_relevancy : public UObject
{
    MANAGED_WITH_NET_RELEVANCY_BODY()

public:
    void SetNetRelevantForClient(bool bRelevant, int64 ClientID);

    void Crash();

    void SetYTo3() { Y.Set(3, this); }

    TSet<FVersePredictsNode> RelevantForNode;
    verse::TPtr<int64> Y;
};

class predicted_bool_test_class : public UObject
{
    PREDICTED_BOOL_TEST_CLASS_BODY()

public:
    predicted_bool_test_class() : bValue{MakeWeakObjectPtr(this), [this] { ++RollbackCount; }} {}

    void ServerSet(bool Value) { bValue = Value; }
    void ClientSet(bool Value) { bValue = Value; }
    void OnServerValueChanged(int64 NewServerEpoch) { bValue.OnServerValueChanged(NewServerEpoch); }

    bool GetValue() const { return bool{bValue}; }
    int64 GetEpoch() const { return bValue.GetEpoch(); }
    int64 GetServerEpoch() const { return bValue.GetServerEpoch(); }
    int64 GetRollbackCount() const { return RollbackCount; }

    void FirePendingTimers() { VersePredicts().DebugCallPendingNextTickFunctions(); }

private:
    FPredictedBool bValue;
    int32 RollbackCount{0};
};

class func_listener_test_class : public UObject
{
    FUNC_LISTENER_TEST_CLASS_BODY()

public:
    TVal<TNonNullPtr<subscribable_event_intrnl>> Event{EDefaultConstructNonNullPtr::UnsafeDoNotUse};

    // Verse-visible getters
    int64 FireCount() const { return Fires.Num(); }
    TOptional<FVerseValue> FireSelfAt(int64 Index) const;
    TOptional<int64> FireFuncIDAt(int64 Index) const;

    // Internal: registers the func-registration listener on this client against `Event`.
    // Called from the managed handler's `ClientSetObjectID` thunk, which runs after
    // post-replication thunks have committed the Event shell into the field.
    void StartListening();

    // Verse-visible: tears down the listener installed by `StartListening`. After this,
    // further <predicts> func registrations against `Event` do not mutate `Fires`.
    void StopListening();

    struct FObservedFire
    {
        FVersePredictsID FuncCellID;
        TWeakObjectPtr<UObject> SelfObject;
    };
    TArray<FObservedFire> Fires;
    FDelegateHandle ListenerHandle;
};

}
