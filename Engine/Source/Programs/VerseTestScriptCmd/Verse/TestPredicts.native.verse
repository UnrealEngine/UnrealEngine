# Copyright Epic Games, Inc. All Rights Reserved.

TestPredictsManagedObjects<public> := module:
    some_managed_class<public><native> := class:
        Z<public><predicts>:int = 43

        # some unused fields to test codegen/vni/binding
        TestField1<predicts>:subscribable_event_intrnl(int) = subscribable_event_intrnl(int){}
        TestField2<predicts>:int = 3
        TestField3<predicts><native>:int = 4

        NativeEvent<public><predicts><native>:subscribable_event_intrnl(int) = subscribable_event_intrnl(int){}

        CheckContentScopeWorldContext<public><native>()<predicts>:void

    managed_with_setobjectid<public><native> := class:
        Event<predicts><native>:subscribable_event_intrnl(int) = subscribable_event_intrnl(int){}
        GetSecretInt<native><public>()<predicts>:int

    managed_with_net_relevancy<public><native> := class:
        SetNetRelevantForClient<public><native>(:logic, :int)<transacts>:void
        SetIrisScopeForClient<public><native>(:logic, :int)<transacts>:void
        NotifyIrisScopeChangedForClient<public><native>(:int)<transacts>:void
        SetIrisRelevancyPending<public><native>(:logic)<transacts>:void
        SetAlwaysRelevant<public><native>(:logic)<transacts>:void
        SetNeverRelevant<public><native>(:logic)<transacts>:void
        AssignIrisHandle<public><native>()<transacts>:void
        RetireIrisHandle<public><native>()<transacts>:void
        AsyncStopIrisReplication<public><native>()<transacts>:void
        RegisterWithPredicts<public><native>()<transacts>:void
        IsPredictsRegistered<public><native>()<transacts>:logic
        RelevancyFollowerCount<public><native>()<transacts>:int
        Crash<public><native>()<predicts>:void
        SetYTo3<public><native>()<predicts>:void
        var Y<public><predicts><native>:int = 45

    func_listener_test_class<public><native> := class:
        Event<public><predicts><native>:subscribable_event_intrnl(int) = subscribable_event_intrnl(int){}
        FireCount<public><native>()<transacts>:int
        FireSelfAt<public><native>(Index:int)<transacts><decides>:any
        FireFuncIDAt<public><native>(Index:int)<transacts><decides>:int
        StopListening<public><native>()<transacts>:void

    Setup<public><native>()<transacts>:void

    ServerMakeManagedObject<public><native>()<transacts>:some_managed_class
    ServerMakeManagedObjectWithNetRelevancy<public><native>()<transacts>:managed_with_net_relevancy
    ServerMakeFuncListenerTestObject<public><native>()<transacts>:func_listener_test_class
    ServerMakeRelevancyFollower<public><native>(Source:managed_with_net_relevancy)<transacts>:managed_with_net_relevancy
    RelevancySourceCount<public><native>()<transacts>:int
    FuncCellID<public><native>(SubscriptionID:int)<transacts>:int
    DeferIrisRetireNotifications<public><native>(Defer:logic)<transacts>:void
    DeliverIrisRetireNotifications<public><native>()<transacts>:void
    DeferClientIrisReplicaChanges<public><native>(Defer:logic)<transacts>:void
    ApplyDeferredClientIrisReplicaChanges<public><native>()<transacts>:void

    ClientPretendManagedObjectsHaventReplicatedYet<public><native>(Pretend:logic)<transacts>:void
    ClientPretendManagedClassIsLoading<public><native>(Loading:logic)<transacts>:void
    ClientCallPredictsReplicationRetryFunc<public><native>()<transacts>:void
    ClientAssertNoStagedFields<public><native>(PayloadPending:logic)<transacts>:void
    ClientTestAsyncClassLoading<public><native>()<transacts>:void
    ClientPinTestCreateClass<public><native>()<transacts>:void
    ClientPinTestResolveClass<public><native>()<transacts>:void
    ClientPinTestCompleteClassLoad<public><native>()<transacts>:void
    ClientPinTestIsClassAlive<public><native>()<transacts>:logic
    ClientPinTestMountContent<public><native>()<transacts>:void
    ClientPinTestDismountContent<public><native>()<transacts>:void

TestPredictsNativeEvent<public> := module:
    some_class<public><native> := class:
        NativeSignalSomeEvent<public><native>(:int)<predicts>:void
        GetSomeEventSubscriptionCount<public><native>()<predicts>:int
        SomeEvent<epic_internal><predicts><native>:subscribable_event_intrnl(int) = subscribable_event_intrnl(int){}

TestPredictsPredictedBool<public> := module:
    # wraps a C++ FPredictedBool so unit tests can drive and inspect every state transition
    predicted_bool_test_class<public><native> := class:
        ServerSet<public><native>(:logic)<predicts>:void
        ClientSet<public><native>(:logic)<predicts>:void
        OnServerValueChanged<public><native>(:int)<predicts>:void
        GetValue<public><native>()<predicts>:logic
        GetEpoch<public><native>()<predicts>:int
        GetServerEpoch<public><native>()<predicts>:int
        GetRollbackCount<public><native>()<predicts>:int
        FirePendingTimers<public><native>()<predicts>:void

    ServerMakePredictedBoolTestObject<public><native>()<transacts>:predicted_bool_test_class

TestPredictsNativeStruct<public> := module:
    native_predicts_struct<public><native> := struct<computes>:
        Marked<public><native><predicts>:int = 0
        Unmarked<public><native>:int = 0

    native_predicts_struct_holder<public><native> := class:
        var S<public><predicts><native>:native_predicts_struct = native_predicts_struct{}

TestPredictsClientErrorReport<public> := module:
    ResetClientErrorReport<public><native>()<transacts>:void

    # These fail if no report was received since the last reset
    GetClientErrorReportDiagnosticName<public><native>()<transacts><decides>:string
    GetClientErrorReportMessage<public><native>()<transacts><decides>:string

    ClientErrorReportCallstackContains<public><native>(Text:string)<transacts><decides>:void
