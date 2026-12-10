# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

### registering Verse objects (ie. class instances) with the <predicts> runtime
PredictsServerRegisterObject<epic_internal><native>(:any)<transacts>:any

### mark object fields for replication
PredictsServerMarkObjectField<epic_internal><native>(Obj:any, FieldName:string)<transacts>:void

### internals
PredictsIsRunningOnServer<epic_internal><native>()<transacts><decides><predicts>:void

### debugging
PredictsDebugServerMode<epic_internal><native>()<transacts>:void
PredictsDebugClientMode<epic_internal><native>(NodeID:int)<transacts><decides>:void
PredictsDebugIsFrankenServer<epic_internal><native>()<transacts><decides>:void
PredictsDebugIsFrankenClient<epic_internal><native>()<transacts><decides>:void
PredictsDebugIsFrankenTest<epic_internal><native>()<transacts><decides>:void
PredictsDebugAddClientWithID<epic_internal><native>(ClientID:int)<transacts>:void
PredictsDebugRemoveClientWithID<epic_internal><native>(ClientID:int)<transacts>:void

PredictsDebugFindObjectID<epic_internal><native>(Obj:any)<transacts><decides>:int
PredictsDebugGetObjectSeq<epic_internal><native>(Obj:any)<transacts><decides>:int
PredictsDebugGetObjectGen<epic_internal><native>(Obj:any)<transacts><decides>:int
PredictsDebugFindObject<epic_internal><native>(ObjectID:int)<decides><transacts>:any
PredictsDebugIsObjectFieldDirty<epic_internal><native>(Obj:any, FieldName:string)<transacts><decides>:void

PredictsDebugNameObject<epic_internal><native>(Obj:any, Name:string)<transacts><decides>:void
PredictsDebugFindObjectNamed<epic_internal><native>(Name:string)<transacts><decides>:any

PredictsDebugNameID<epic_internal><native>(ID:int, Name:string)<transacts>:void
PredictsDebugFindNamedID<epic_internal><native>(Name:string)<transacts><decides>:int

PredictsDebugReplicateToClients<epic_internal><native>()<transacts>:void
PredictsDebugCallPendingTickFunctions<epic_internal><native>()<transacts>:void
PredictsDebugUseReachabilityBasedReplication<epic_internal><native>()<transacts>:void
PredictsDebugSetClientExecutionLimits<epic_internal><native>(FrameBudgetSeconds:float, MaxLoopIterations:int)<transacts>:void
PredictsDebugSetClientHangThresholdSeconds<epic_internal><native>(Seconds:float)<transacts>:void
# charges every client call and coroutine resume `Seconds` against the frame budget instead of its wall time;
# a negative value restores wall-time charging
PredictsDebugSetClientExecutionTimeOverride<epic_internal><native>(Seconds:float)<transacts>:void
PredictsDebugSetCircuitBreakerParams<epic_internal><native>(Capacity:float, LeakRate:float)<transacts>:void
PredictsDebugResetClientCircuitBreaker<epic_internal><native>()<transacts>:void
# makes a client's circuit breaker warn-only, as in vkedit: when it trips on execution failures, the client
# warns and resets the breaker instead of turning client <predicts> off. lasts until the next
# PredictsDebugResetAllDataAndCallbacks
PredictsDebugSetCircuitBreakerWarnOnly<epic_internal><native>(WarnOnly:logic)<transacts>:void
PredictsDebugGetClientExecutionTimeLimit<epic_internal><native>()<predicts><transacts>:float
PredictsDebugGetClientExecutionTimeRemaining<epic_internal><native>()<predicts><transacts>:float
PredictsDebugSetPredictsEnabledCVar<epic_internal><native>(Enabled:logic)<transacts>:void
PredictsDebugSetNativeClassCompatibilityEnforcementCVar<epic_internal><native>(Mode:int)<transacts>:void

PredictsDebugRegisterFunc<epic_internal><native>(:int, :type{_()<predicts>:void})<transacts>:int
PredictsDebugUnregisterFunc<epic_internal><native>(:int)<transacts>:void
PredictsDebugCallFunc<epic_internal><native>(:int)<transacts>:void
PredictsDebugTryCallFunc<epic_internal><native>(:int)<transacts>:logic

PredictsDebugResetAllDataAndCallbacks<epic_internal><native>()<transacts>:void

PredictsDebugGCPinObject<epic_internal><native>(:any)<transacts>:void
PredictsDebugGCUnpinObject<epic_internal><native>(:any)<transacts>:void

PredictsDebugCheckClientAbortedContextAndReset<epic_internal><native>()<decides><transacts>:void
