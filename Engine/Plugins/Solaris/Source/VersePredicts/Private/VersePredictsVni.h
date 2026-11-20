// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "VersePredictsTypes.h"

#include "VersePredictsVni.generated.h"

namespace verse
{
VMODULE(Verse = (name = "Predicts"))
class VersePredicts_Verse_org_Predicts_module_impl : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(Verse = (verse_callable))
	static FVerseValue PredictsServerRegisterObject(FVerseValue const& __0);

	UFUNCTION(Verse = (verse_callable))
	static void PredictsServerMarkObjectField(FVerseValue const& Obj, verse::string const& FieldName);

	UFUNCTION(Verse = (verse_callable, decides))
	static TOptional<EVerseTrue> PredictsIsRunningOnServer();

	UFUNCTION(Verse = (verse_callable))
	static void PredictsDebugServerMode();

	UFUNCTION(Verse = (verse_callable, decides))
	static TOptional<EVerseTrue> PredictsDebugClientMode(int64 NodeID);

	UFUNCTION(Verse = (verse_callable, decides))
	static TOptional<EVerseTrue> PredictsDebugIsFrankenServer();

	UFUNCTION(Verse = (verse_callable, decides))
	static TOptional<EVerseTrue> PredictsDebugIsFrankenClient();

	UFUNCTION(Verse = (verse_callable, decides))
	static TOptional<EVerseTrue> PredictsDebugIsFrankenTest();

	UFUNCTION(Verse = (verse_callable))
	static void PredictsDebugAddClientWithID(int64 ClientID);

	UFUNCTION(Verse = (verse_callable))
	static void PredictsDebugRemoveClientWithID(int64 ClientID);

	UFUNCTION(Verse = (verse_callable, decides))
	static TOptional<int64> PredictsDebugFindObjectID(FVerseValue const& Obj);

	UFUNCTION(Verse = (verse_callable, decides))
	static TOptional<int64> PredictsDebugGetObjectSeq(FVerseValue const& Obj);

	UFUNCTION(Verse = (verse_callable, decides))
	static TOptional<int64> PredictsDebugGetObjectGen(FVerseValue const& Obj);

	UFUNCTION(Verse = (verse_callable, decides))
	static TOptional<FVerseValue> PredictsDebugFindObject(int64 ObjectID);

	UFUNCTION(Verse = (verse_callable, decides))
	static TOptional<EVerseTrue> PredictsDebugNameObject(FVerseValue const& Obj, verse::string const& Name);

	UFUNCTION(Verse = (verse_callable, decides))
	static TOptional<FVerseValue> PredictsDebugFindObjectNamed(verse::string const& Name);

	UFUNCTION(Verse = (verse_callable))
	static void PredictsDebugNameID(int64 ID, verse::string const& Name);

	UFUNCTION(Verse = (verse_callable, decides))
	static TOptional<int64> PredictsDebugFindNamedID(verse::string const& Name);

	UFUNCTION(Verse = (verse_callable))
	static void PredictsDebugReplicateToClients();

	UFUNCTION(Verse = (verse_callable))
	static void PredictsDebugCallPendingNextTickFunctions();

	UFUNCTION(Verse = (verse_callable))
	static void PredictsDebugUseReachabilityBasedReplication();

	UFUNCTION(Verse = (verse_callable))
	static void PredictsDebugSetClientExecutionLimits(double FrameBudgetSeconds, int64 MaxLoopIterations);

	UFUNCTION(Verse = (verse_callable))
	static void PredictsDebugSetClientExecutionTimeOverride(double Seconds);

	UFUNCTION(Verse = (verse_callable))
	static void PredictsDebugSetCircuitBreakerParams(double Capacity, double LeakRate);

	UFUNCTION(Verse = (verse_callable))
	static void PredictsDebugResetClientCircuitBreaker();

	UFUNCTION(Verse = (verse_callable))
	static void PredictsDebugSetCircuitBreakerWarnOnly(bool bWarnOnly);

	UFUNCTION(Verse = (verse_callable))
	static double PredictsDebugGetClientExecutionTimeLimit();

	UFUNCTION(Verse = (verse_callable))
	static double PredictsDebugGetClientExecutionTimeRemaining();

	UFUNCTION(Verse = (verse_callable))
	static void PredictsDebugSetPredictsEnabledCVar(bool bEnabled);

	UFUNCTION(Verse = (verse_callable))
	static void PredictsDebugSetNativeClassCompatibilityEnforcementCVar(int64 Mode);

	UFUNCTION(Verse = (verse_callable, name = "PredictsDebugRegisterFunc(:int,:type{_()<predicts>:void})"))
	static int64 PredictsDebugRegisterFunc(int64 __0, TVerseFunction<void()> __1);

	UFUNCTION(Verse = (verse_callable))
	static void PredictsDebugUnregisterFunc(int64 __0);

	UFUNCTION(Verse = (verse_callable))
	static void PredictsDebugCallFunc(int64 __0);

	UFUNCTION(Verse = (verse_callable))
	static bool PredictsDebugTryCallFunc(int64 __0);

	UFUNCTION(Verse = (verse_callable))
	static void PredictsDebugResetAllDataAndCallbacks();

	UFUNCTION(Verse = (verse_callable))
	static void PredictsDebugGCPinObject(FVerseValue const& __0);

	UFUNCTION(Verse = (verse_callable))
	static void PredictsDebugGCUnpinObject(FVerseValue const& __0);

	UFUNCTION(Verse = (verse_callable, decides))
	static TOptional<EVerseTrue> PredictsDebugCheckClientAbortedContextAndReset();
};
}