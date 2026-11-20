// Copyright Epic Games, Inc. All Rights Reserved.

#include "VersePredictsVni.h"

#include "IVersePredictsModule.h"
#include "Modules/ModuleManager.h"
#include "VerseNativeCVars.h"
#include "VersePredictsContext.h"
#include "VersePredictsNetTypes.h"
#include "VerseString.h"
#include "VerseVM/VVMContentScope.h"
#include "VerseVM/VVMRuntimeError.h"
#include "VerseVM/VVMVerseHangDetection.h"

#include "Templates/Casts.h"

#if WITH_ENGINE
#include "Net/Core/PushModel/PushModel.h"
#include "Net/UnrealNetwork.h"
#include "Engine/World.h"
#endif

static UWorld* GetVerseExecutionWorld()
{
#if WITH_ENGINE
	const UObject* WorldContext = verse::FContentScopeGuard::GetActiveScope()->GetWorldContext();
	return WorldContext ? WorldContext->GetWorld() : nullptr;
#else
	return nullptr;
#endif
}

struct VersePredictsCompilerIntrinsics
{
	static FVerseValue PredictsServerRegisterObject(const FVerseValue& AnyValue)
	{
#if WITH_VERSE_BPVM
		UObject* Obj = AnyValue.AsUObjectChecked();
		const FVersePredictsID& ObjectID = VersePredicts().ServerRegisterObject(GetVerseExecutionWorld(), Obj);
		return FVerseValue{int64(ObjectID.Value)};
#else
		return FVerseValue{int64(FVersePredictsID{}.Value)};
#endif
	}

	static void PredictsServerMarkObjectField(const FVerseValue& MaybeObj, const verse::string& Field)
	{
		UObject* Obj = MaybeObj.AsUObjectChecked();
		VersePredicts().ServerMarkObjectFieldDirty(GetVerseExecutionWorld(), Obj, Field);
	}
};

namespace verse
{
TOptional<EVerseTrue> VersePredicts_Verse_org_Predicts_module_impl::PredictsIsRunningOnServer()
{
#if WITH_ENGINE
	UWorld* World = GetVerseExecutionWorld();
	if (!World || !World->IsGameWorld() || World->IsNetMode(NM_Client))
	{
		return {};
	}
#else
	if (Verse::Predicts::Testing::NodeID)
	{
		return {};
	}
#endif

	return TOptional<EVerseTrue>{EVerseTrue::Value};
}

FVerseValue VersePredicts_Verse_org_Predicts_module_impl::PredictsServerRegisterObject(const FVerseValue& AnyValue)
{
	return VersePredictsCompilerIntrinsics::PredictsServerRegisterObject(AnyValue);
}

void VersePredicts_Verse_org_Predicts_module_impl::PredictsServerMarkObjectField(const FVerseValue& MaybeObj, const verse::string& Field)
{
	return VersePredictsCompilerIntrinsics::PredictsServerMarkObjectField(MaybeObj, Field);
}

/// debugging/testing functions
void VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugServerMode()
{
	VersePredicts().DebugNetModeOverrideServer();
}

void VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugAddClientWithID(int64 ClientID)
{
#if WITH_ENGINE
	unimplemented()
#else
	check(FVersePredictsNode{Verse::Predicts::Testing::NodeID}.IsServer());
	if (VersePredicts().DebugServerIsKnownClient(ClientID))
	{
		return;
	}

	APlayerController* PC = NewObject<APlayerController>();
	PC->PlayerId = ClientID;
	VersePredicts().ServerOnPlayerJoined(PC);
#endif
}

void VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugRemoveClientWithID(int64 ClientID)
{
#if WITH_ENGINE
	unimplemented()
#else
	check(FVersePredictsNode{Verse::Predicts::Testing::NodeID}.IsServer());
	check(VersePredicts().DebugServerIsKnownClient(ClientID));
	VersePredicts().DebugRemoveClientWithID(ClientID);
#endif
}

TOptional<EVerseTrue> VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugClientMode(int64 NodeID)
{
#if WITH_ENGINE
	unimplemented();
	return NullOpt;
#else
	if (Verse::Predicts::Testing::IsFrankenServer())
	{
		return TOptional<EVerseTrue>{EVerseTrue::Value};
	}

	if (!VersePredicts().DebugServerIsKnownClient(NodeID))
	{
		return NullOpt;
	}

	VersePredicts().DebugNetModeOverrideClient(NodeID);
	return TOptional<EVerseTrue>{EVerseTrue::Value};
#endif
}

TOptional<EVerseTrue> VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugIsFrankenServer()
{
#if WITH_ENGINE
	unimplemented();
	return NullOpt;
#else
	return Verse::Predicts::Testing::IsFrankenServer()
		? TOptional<EVerseTrue>{EVerseTrue::Value}
		: NullOpt;
#endif
}

TOptional<EVerseTrue> VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugIsFrankenTest()
{
#if WITH_ENGINE
	unimplemented();
	return NullOpt;
#else
	namespace TestEnv = Verse::Predicts::Testing;
	return TestEnv::GetTestMode() != TestEnv::ETestMode::ServerAndClient
		? TOptional<EVerseTrue>{EVerseTrue::Value}
		: NullOpt;
#endif
}

TOptional<EVerseTrue> VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugIsFrankenClient()
{
#if WITH_ENGINE
	unimplemented();
	return NullOpt;
#else
	return Verse::Predicts::Testing::IsFrankenClient()
		? TOptional<EVerseTrue>{EVerseTrue::Value}
		: NullOpt;
#endif
}

void VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugUseReachabilityBasedReplication()
{
#if WITH_ENGINE
	unimplemented();
#else
	Verse::Predicts::Testing::bUseReachabilityBasedReplication = true;
#endif
}

void VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugSetClientExecutionLimits(double FrameBudgetSeconds, int64 MaxLoopIterations)
{
	Verse::CVarPredictsClientPerTickBudgetSeconds->Set(static_cast<float>(FrameBudgetSeconds), ECVF_SetByCode);
	Verse::CVarPredictsClientCallMaxLoopIterations->Set(static_cast<int32>(MaxLoopIterations), ECVF_SetByCode);
}

void VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugSetClientExecutionTimeOverride(double Seconds)
{
#if WITH_ENGINE
	unimplemented();
#else
	Verse::Predicts::Testing::ClientExecutionTimeOverrideSeconds = Seconds;
#endif
}

void VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugSetCircuitBreakerParams(double Capacity, double LeakRate)
{
	Verse::CVarPredictsCircuitBreakerCapacity->Set(static_cast<float>(Capacity), ECVF_SetByCode);
	Verse::CVarPredictsCircuitBreakerLeakRate->Set(static_cast<float>(LeakRate), ECVF_SetByCode);
}

void VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugResetClientCircuitBreaker()
{
	VersePredicts().ClientResetCircuitBreaker();
}

void VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugSetCircuitBreakerWarnOnly(bool bWarnOnly)
{
#if WITH_ENGINE
	unimplemented();
#else
	Verse::Predicts::Testing::bCircuitBreakerWarnOnly = bWarnOnly;
#endif
}

double VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugGetClientExecutionTimeLimit()
{
	return VerseHangDetection::VerseHangThreshold();
}

double VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugGetClientExecutionTimeRemaining()
{
	return verse::FPredictsContextDelegates::GetClientExecutionTimeRemaining.Execute(verse::GetTLSPredictsClientContextNodeID());
}

void VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugSetPredictsEnabledCVar(bool bEnabled)
{
	Verse::CVarPredictsEnabled->Set(bEnabled, ECVF_SetByCode);
}

void VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugSetNativeClassCompatibilityEnforcementCVar(int64 Mode)
{
	Verse::CVarPredictsNativeClassCompatibilityEnforcement->Set(static_cast<int32>(Mode), ECVF_SetByCode);
}

void VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugReplicateToClients()
{
	VersePredicts().DebugReplicateToClients();
}

void VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugCallPendingNextTickFunctions()
{
	VersePredicts().DebugCallPendingNextTickFunctions();
}


static TOptional<FVersePredictsID> DebugLookupObjectID(const FVerseValue& SomeValue)
{
#if WITH_ENGINE
	unimplemented();
	return NullOpt;
#else
	if (UObject* Obj = SomeValue.ExtractUObject();
		Obj && VersePredicts().IsObjectRegistered(Obj))
	{
		return VersePredicts().ObjectIdOf(Obj);
	}
	return NullOpt;
#endif
}

TOptional<int64> VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugFindObjectID(const FVerseValue& SomeValue)
{
	if (TOptional<FVersePredictsID> MaybeID = DebugLookupObjectID(SomeValue))
	{
		return {int64(MaybeID->Value)};
	}
	return NullOpt;
}

TOptional<int64> VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugGetObjectSeq(const FVerseValue& SomeValue)
{
	if (TOptional<FVersePredictsID> MaybeID = DebugLookupObjectID(SomeValue))
	{
		return {int64(MaybeID->Seq())};
	}
	return NullOpt;
}

TOptional<int64> VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugGetObjectGen(const FVerseValue& SomeValue)
{
	if (TOptional<FVersePredictsID> MaybeID = DebugLookupObjectID(SomeValue))
	{
		return {int64(MaybeID->Gen())};
	}
	return NullOpt;
}

TOptional<FVerseValue> VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugFindObject(const int64 ObjectID)
{
	if (UObject* MaybeObj = VersePredicts().DebugFindObjectWithID(FVersePredictsID{ObjectID}))
	{
		return {FVerseValue{TObjectPtr<UObject>{MaybeObj}}};
	}
	return {};
}

TOptional<EVerseTrue> VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugNameObject(const FVerseValue& MaybeObj, const verse::string& Name)
{
#if WITH_ENGINE
	unimplemented();
	return NullOpt;
#else
	UObject* Obj = MaybeObj.AsUObjectChecked();
	const FVersePredictsID ObjID = VersePredicts().ServerRegisterObject(GetVerseExecutionWorld(), Obj);
	Verse::Predicts::Testing::SetNameOfObjectWithID(FAnsiString{FUtf8StringView{&Name[0], Name.Len()}}, ObjID.Value);
	return TOptional<EVerseTrue>{EVerseTrue::Value};
#endif
}

// TODO: this function should only be callable in client mode, and its counterpart in server mode
TOptional<FVerseValue> VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugFindObjectNamed(const verse::string& Name)
{
#if WITH_ENGINE
	unimplemented();
	return NullOpt;
#else
	FVersePredictsID SelfID = FVersePredictsID{Verse::Predicts::Testing::FindIDOfObjectNamed(FUtf8StringView{*Name, Name.Len()})};
	if (UObject* Obj = VersePredicts().DebugFindObjectWithID(SelfID))
	{
		return TOptional<FVerseValue>{FVerseValue{TObjectPtr<UObject>{Obj}}};
	}

	return NullOpt;
#endif
}

void VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugNameID(int64 ID, const verse::string& Name)
{
#if !WITH_ENGINE
	Verse::Predicts::Testing::SetNameOfObjectWithID(
		FAnsiString{FUtf8StringView{&Name[0], Name.Len()}}, ID);
#endif
}

TOptional<int64> VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugFindNamedID(const verse::string& Name)
{
#if !WITH_ENGINE
	int64 ID = Verse::Predicts::Testing::FindIDOfObjectNamed(FUtf8StringView{*Name, Name.Len()});
	if (ID != 0)
	{
		return {ID};
	}
#endif
	return NullOpt;
}

void VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugResetAllDataAndCallbacks()
{
	VersePredicts().ResetAllDataAndCallbacks();

	// some <predicts> unit tests change these CVars; reset ordinary tests to run without
	// the client-call limiter unless they explicitly opt in.
	auto&& ResetCVarToDefault = [](IConsoleVariable* CVar)
	{
		CVar->Set(*CVar->GetDefaultValue(), ECVF_SetByCode);
	};
	Verse::CVarPredictsClientPerTickBudgetSeconds->Set(9999.0f, ECVF_SetByCode);
	Verse::CVarPredictsClientCallMaxLoopIterations->Set(INT32_MAX, ECVF_SetByCode);
	ResetCVarToDefault(Verse::CVarPredictsClientLoadRetryDelaySeconds.AsVariable());
	ResetCVarToDefault(Verse::CVarPredictsCircuitBreakerCapacity.AsVariable());
	ResetCVarToDefault(Verse::CVarPredictsCircuitBreakerLeakRate.AsVariable());
	ResetCVarToDefault(Verse::CVarPredictsClientErrorReportMaxUncompressedSize.AsVariable());
	ResetCVarToDefault(Verse::CVarPredictsClientErrorReportMaxTextSize.AsVariable());
	ResetCVarToDefault(&*Verse::CVarPredictsTransportUseDataStreams);
	ResetCVarToDefault(&*Verse::CVarPredictsDefinitionsMaxEnqueuedBytes);
	ResetCVarToDefault(&*Verse::CVarPredictsFieldLaneMaxInlineValueBytes);
	ResetCVarToDefault(&*Verse::CVarPredictsFieldLaneCoalesceFrames);
	ResetCVarToDefault(&*Verse::CVarPredictsFieldLaneMaxQueuedFrames);
	ResetCVarToDefault(&*Verse::CVarPredictsFieldLaneDebugSkipPassPeriod);
	ResetCVarToDefault(&*Verse::CVarPredictsFieldLaneDebugSkipPassCount);
	ResetCVarToDefault(&*Verse::CVarPredictsFieldLaneDebugSkipPassChance);
#if WITH_ENGINE
	ResetCVarToDefault(Verse::CVarPredictsNativeClassCompatibilityEnforcement.AsVariable());
#else
	// The check is off by default in the engine, so unit tests enforce it: a test fixture class that <predicts>
	// replicates without @predicts_compatible fails its test.
	Verse::CVarPredictsNativeClassCompatibilityEnforcement->Set(
		static_cast<int32>(Verse::EPredictsNativeClassCompatibilityEnforcement::RuntimeErrorAndIgnoreObject), ECVF_SetByCode);
#endif
}

int64 VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugRegisterFunc(int64 Context, TVerseFunction<void()> F)
{
	const FVersePredictsID ContextID{Context};
	UObject* ContextObject = ContextID.IsValid() ? VersePredicts().DebugFindObjectWithID(ContextID) : nullptr;

	return VersePredicts().ServerRegisterPredictsFunc(GetVerseExecutionWorld(), ContextObject, F).Value;
}

void VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugUnregisterFunc(int64 FuncIDValue)
{
	VersePredicts().ServerUnregisterPredictsFunc(FVersePredictsID{FuncIDValue});
}

bool VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugTryCallFunc(int64 FuncIDValue)
{
	TOptional<FVersePredictsFunction> Func =
		VersePredicts().DebugClientFindPredictsFunc(FVersePredictsID{FuncIDValue});
	if (!Func)
	{
		return false;
	}
	Func->Invoke(FVerseValue{FVerseValue::EConstruct::UninitializedValue});
	return true;
}

void VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugCallFunc(int64 FuncIDValue)
{
	ULANG_ASSERT(PredictsDebugTryCallFunc(FuncIDValue));
}

TOptional<EVerseTrue> PredictsDebugIsObjectRegistered(const FVerseValue& MaybeObject)
{
#if WITH_VERSE_BPVM && !WITH_ENGINE
	UObject* Obj = MaybeObject.AsUObjectChecked();
	return VersePredicts().IsObjectRegistered(Obj)
		? TOptional<EVerseTrue>{EVerseTrue::Value}
		: TOptional<EVerseTrue>{};
#else
	unimplemented();
	return TOptional<EVerseTrue>{};
#endif
}

void VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugGCPinObject(const FVerseValue& MaybeObject)
{
	UObject* Obj = MaybeObject.AsUObjectChecked();
	Obj->AddToRoot();
}

void VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugGCUnpinObject(const FVerseValue& MaybeObject)
{
	UObject* Obj = MaybeObject.AsUObjectChecked();
	Obj->RemoveFromRoot();
}

TOptional<EVerseTrue> VersePredicts_Verse_org_Predicts_module_impl::PredictsDebugCheckClientAbortedContextAndReset()
{
#if WITH_ENGINE
	unimplemented();
	return NullOpt;
#else
	const bool bAborted = Verse::Predicts::Testing::bClientAborted;
	Verse::Predicts::Testing::bClientAborted = false;
	return bAborted ? TOptional<EVerseTrue>{EVerseTrue::Value} : NullOpt;
#endif
}
}
