// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cooker/CookCoreTypes.h"

#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformTLS.h"
#include "Math/NumericLimits.h"
#include "Misc/Char.h"
#include "Misc/StringBuilder.h"

namespace UE::Cook
{

const TCHAR* LexToString(EStateChangeReason Reason)
{
	switch (Reason)
	{
	case EStateChangeReason::Completed: return TEXT("Completed");
	case EStateChangeReason::DoneForNow: return TEXT("DoneForNow");
	case EStateChangeReason::SaveError: return TEXT("SaveError");
	case EStateChangeReason::RecreateObjectCache: return TEXT("RecreateObjectCache");
	case EStateChangeReason::CookerShutdown: return TEXT("CookerShutdown");
	case EStateChangeReason::ReassignAbortedPackages: return TEXT("ReassignAbortedPackages");
	case EStateChangeReason::Retraction: return TEXT("Retraction");
	case EStateChangeReason::Discovered: return TEXT("Discovered");
	case EStateChangeReason::Requested: return TEXT("Requested");
	case EStateChangeReason::RequestCluster: return TEXT("RequestCluster");
	case EStateChangeReason::CoordinatorRequest: return TEXT("CoordinatorRequest");
	case EStateChangeReason::Loaded: return TEXT("Loaded");
	case EStateChangeReason::Saved: return TEXT("Saved");
	case EStateChangeReason::CookSuppressed: return TEXT("CookSuppressed");
	case EStateChangeReason::GarbageCollected: return TEXT("GarbageCollected");
	case EStateChangeReason::GeneratorPreGarbageCollected: return TEXT("GeneratorPreGarbageCollected");
	case EStateChangeReason::ForceRecook: return TEXT("ForceRecook");
	case EStateChangeReason::UrgencyUpdated: return TEXT("UrgencyUpdated");
	default: return TEXT("Invalid");
	}
}

bool IsTerminalStateChange(EStateChangeReason Reason)
{
	switch (Reason)
	{
	case EStateChangeReason::Completed: return true;
	case EStateChangeReason::SaveError: return true;
	case EStateChangeReason::CookerShutdown: return true;
	case EStateChangeReason::CookSuppressed: return true;
	default: return false;
	}
}

const TCHAR* LexToString(ESuppressCookReason Reason)
{
	switch (Reason)
	{
	case ESuppressCookReason::Invalid: return TEXT("Invalid");
	case ESuppressCookReason::NotSuppressed: return TEXT("NotSuppressed");
	case ESuppressCookReason::AlreadyCooked: return TEXT("AlreadyCooked");
	case ESuppressCookReason::NeverCook: return TEXT("NeverCook");
	case ESuppressCookReason::DoesNotExistInWorkspaceDomain: return TEXT("DoesNotExistInWorkspaceDomain");
	case ESuppressCookReason::ScriptPackage: return TEXT("ScriptPackage");
	case ESuppressCookReason::NotInCurrentPlugin: return TEXT("NotInCurrentPlugin");
	case ESuppressCookReason::Redirected: return TEXT("Redirected");
	case ESuppressCookReason::OrphanedGenerated: return TEXT("OrphanedGenerated");
	case ESuppressCookReason::LoadError: return TEXT("LoadError");
	case ESuppressCookReason::ValidationError: return TEXT("ValidationError");
	case ESuppressCookReason::SaveError: return TEXT("SaveError");
	case ESuppressCookReason::NotReachableOnTarget: return TEXT("NotReachableOnTarget");
	case ESuppressCookReason::CookCanceled: return TEXT("CookCanceled");
	case ESuppressCookReason::MultiprocessAssignmentError: return TEXT("MultiprocessAssignmentError");
	case ESuppressCookReason::RetractedByCoordinator: return TEXT("RetractedByCoordinator");
	case ESuppressCookReason::CookFilter: return TEXT("CookFilter");
	case ESuppressCookReason::NotYetReadyForRequest: return TEXT("NotYetReadyForRequest");
	case ESuppressCookReason::GeneratedPackageNeedsRequestUpdate: return TEXT("GeneratedPackageNeedsRequestUpdate");
	case ESuppressCookReason::AssetManagerRejectedBeforeLoad: return TEXT("AssetManagerRejectedBeforeLoad");
	default: return TEXT("Invalid");
	}
}

const TCHAR* LexToString(EPackageState Reason)
{
	static_assert(static_cast<int>(EPackageState::Count) == 7);
	switch (Reason)
	{
	case EPackageState::Idle: return TEXT("Idle");
	case EPackageState::Request: return TEXT("Request");
	case EPackageState::AssignedToWorker: return TEXT("AssignedToWorker");
	case EPackageState::Load: return TEXT("Load");
	case EPackageState::SaveActive: return TEXT("SaveActive");
	case EPackageState::SaveStalledRetracted: return TEXT("SaveStalledRetracted");
	case EPackageState::SaveStalledAssignedToWorker: return TEXT("SaveStalledAssignedToWorker");
	default: return TEXT("Invalid");
	}
}

const TCHAR* LexToString(EPreloaderState State)
{
	static_assert(static_cast<int>(EPreloaderState::Count) == 4);
	switch (State)
	{
	case EPreloaderState::Inactive: return TEXT("Inactive");
	case EPreloaderState::PendingKick: return TEXT("PendingKick");
	case EPreloaderState::ActivePreload: return TEXT("ActivePreload");
	case EPreloaderState::ReadyForLoad: return TEXT("ReadyForLoad");
	default: return TEXT("Invalid");
	}
}

const TCHAR* LexToString(ESaveSubState State)
{
	static_assert(static_cast<int>(ESaveSubState::Count) == 17);
	switch (State)
	{
	case ESaveSubState::StartSave: return TEXT("StartSave");
	case ESaveSubState::FirstCookedPlatformData_CreateObjectCache: return TEXT("FirstCookedPlatformData_CreateObjectCache");
	case ESaveSubState::FirstCookedPlatformData_CallingBegin: return TEXT("FirstCookedPlatformData_CallingBegin");
	case ESaveSubState::FirstCookedPlatformData_CheckForGenerator: return TEXT("FirstCookedPlatformData_CheckForGenerator");
	case ESaveSubState::FirstCookedPlatformData_CheckForGeneratorAfterWaitingForIsLoaded: return TEXT("FirstCookedPlatformData_CheckForGeneratorAfterWaitingForIsLoaded");
	case ESaveSubState::Generation_TryReportGenerationManifest: return TEXT("Generation_TryReportGenerationManifest");
	case ESaveSubState::Generation_QueueGeneratedPackages: return TEXT("Generation_QueueGeneratedPackages");
	case ESaveSubState::CheckForIsGenerated: return TEXT("CheckForIsGenerated");
	case ESaveSubState::Generation_PreMoveCookedPlatformData_WaitingForIsLoaded: return TEXT("Generation_PreMoveCookedPlatformData_WaitingForIsLoaded");
	case ESaveSubState::Generation_CallObjectsToMove: return TEXT("Generation_CallObjectsToMove");
	case ESaveSubState::Generation_BeginCacheObjectsToMove: return TEXT("Generation_BeginCacheObjectsToMove");
	case ESaveSubState::Generation_FinishCacheObjectsToMove: return TEXT("Generation_FinishCacheObjectsToMove");
	case ESaveSubState::Generation_CallPreSave: return TEXT("Generation_CallPreSave");
	case ESaveSubState::Generation_CallGetPostMoveObjects: return TEXT("Generation_CallGetPostMoveObjects");
	case ESaveSubState::LastCookedPlatformData_CallingBegin: return TEXT("LastCookedPlatformData_CallingBegin");
	case ESaveSubState::LastCookedPlatformData_WaitingForIsLoaded: return TEXT("LastCookedPlatformData_WaitingForIsLoaded");
	case ESaveSubState::ReadyForSave: return TEXT("ReadyForSave");
	default: return TEXT("Invalid");
	}
}

const TCHAR* LexToString(EUrgency Urgency)
{
	static_assert(static_cast<int>(EUrgency::Count) == 3);
	switch (Urgency)
	{
	case EUrgency::Normal: return TEXT("Normal");
	case EUrgency::High: return TEXT("High");
	case EUrgency::Blocking: return TEXT("Blocking");
	default: return TEXT("Invalid");
	}
}

const TCHAR* LexToString(ECookPhase Phase)
{
	static_assert(static_cast<int>(ECookPhase::Count) == 2);
	switch (Phase)
	{
	case ECookPhase::Cook: return TEXT("Cook");
	case ECookPhase::BuildDependencies: return TEXT("BuildDependencies");
	default: return TEXT("Invalid");
	}
}

const TCHAR* GetRequiredReachabilityValidValuesDisplayText()
{
	static_assert(static_cast<int>(ERequiredReachability::Count) == 3);
	return TEXT("\n\tEditor: Packages reachable by any reference, even Editor-Only references, will be cooked.")
		TEXT("\n\tUsedInGame: Only packages reachable by UsedInGame references will be cooked.")
		TEXT("\n\tTargetPlatform: Only packages reachable by the references the cooked packages contain will be staged.");
}

bool TryParseRequiredReachability(FStringView Text, ERequiredReachability& OutRequiredReachability)
{
	static_assert(static_cast<int>(ERequiredReachability::Count) == 3);
	Text.TrimStartAndEndInline();
	if (Text.Equals(TEXT("Editor"), ESearchCase::IgnoreCase))
	{
		OutRequiredReachability = ERequiredReachability::Editor;
		return true;
	}
	if (Text.Equals(TEXT("UsedInGame"), ESearchCase::IgnoreCase))
	{
		OutRequiredReachability = ERequiredReachability::UsedInGame;
		return true;
	}
	if (Text.Equals(TEXT("TargetPlatform"), ESearchCase::IgnoreCase))
	{
		OutRequiredReachability = ERequiredReachability::TargetPlatform;
		return true;
	}
	return false;
}

const TCHAR* LexToString(ERequiredReachability RequiredReachability)
{
	static_assert(static_cast<int>(ERequiredReachability::Count) == 3);
	switch (RequiredReachability)
	{
	case ERequiredReachability::Editor: return TEXT("Editor");
	case ERequiredReachability::UsedInGame: return TEXT("UsedInGame");
	case ERequiredReachability::TargetPlatform: return TEXT("TargetPlatform");
	default: return TEXT("<Invalid>");
	}
}

EStateChangeReason ConvertToStateChangeReason(ESuppressCookReason Reason)
{
	switch (Reason)
	{
	case ESuppressCookReason::OrphanedGenerated: return EStateChangeReason::SaveError;
	case ESuppressCookReason::LoadError: return EStateChangeReason::SaveError;
	case ESuppressCookReason::ValidationError: return EStateChangeReason::SaveError;
	case ESuppressCookReason::SaveError: return EStateChangeReason::SaveError;
	case ESuppressCookReason::CookCanceled: return EStateChangeReason::CookerShutdown;
	case ESuppressCookReason::MultiprocessAssignmentError: return EStateChangeReason::ReassignAbortedPackages;
	case ESuppressCookReason::RetractedByCoordinator: return EStateChangeReason::Retraction;
	case ESuppressCookReason::NotYetReadyForRequest: return EStateChangeReason::Retraction;
	case ESuppressCookReason::GeneratedPackageNeedsRequestUpdate: return EStateChangeReason::Retraction;
	default: return EStateChangeReason::CookSuppressed;
	}
}

FCookerTimer::FCookerTimer(float InTimeSlice)
	: TickStartTime(FPlatformTime::Seconds()), ActionStartTime(TickStartTime)
	, TickTimeSlice(InTimeSlice), ActionTimeSlice(InTimeSlice)
{
}

FCookerTimer::FCookerTimer(EForever)
	: FCookerTimer(MAX_flt)
{
}

FCookerTimer::FCookerTimer(ENoWait)
	: FCookerTimer(0.0f)
{
}

float FCookerTimer::GetTickTimeSlice() const
{
	return TickTimeSlice;
}

double FCookerTimer::GetTickEndTimeSeconds() const
{
	return FMath::Min(TickStartTime + TickTimeSlice, MAX_flt);
}

bool FCookerTimer::IsTickTimeUp() const
{
	return IsTickTimeUp(FPlatformTime::Seconds());
}

bool FCookerTimer::IsTickTimeUp(double CurrentTimeSeconds) const
{
	return CurrentTimeSeconds - TickStartTime > TickTimeSlice;
}

double FCookerTimer::GetTickTimeRemain() const
{
	return TickTimeSlice - (FPlatformTime::Seconds() - TickStartTime);
}

double FCookerTimer::GetTickTimeTillNow() const
{
	return FPlatformTime::Seconds() - TickStartTime;
}

float FCookerTimer::GetActionTimeSlice() const
{
	return ActionTimeSlice;
}

void FCookerTimer::SetActionTimeSlice(float InTimeSlice)
{
	double TickEndTime = GetTickEndTimeSeconds();
	ActionTimeSlice = FMath::Min(InTimeSlice, FMath::Max(0, TickEndTime - ActionStartTime));
}

void FCookerTimer::SetActionStartTime()
{
	SetActionStartTime(FPlatformTime::Seconds());
}

void FCookerTimer::SetActionStartTime(double CurrentTimeSeconds)
{
	ActionStartTime = CurrentTimeSeconds;
	double TickEndTime = GetTickEndTimeSeconds();
	ActionTimeSlice = FMath::Min(ActionTimeSlice, FMath::Max(0, TickEndTime - ActionStartTime));
}

double FCookerTimer::GetActionEndTimeSeconds() const
{
	return FMath::Min(ActionStartTime + ActionTimeSlice, MAX_flt);
}

bool FCookerTimer::IsActionTimeUp() const
{
	return IsActionTimeUp(FPlatformTime::Seconds());
}

bool FCookerTimer::IsActionTimeUp(double CurrentTimeSeconds) const
{
	return CurrentTimeSeconds - ActionStartTime > ActionTimeSlice;
}

double FCookerTimer::GetActionTimeRemain() const
{
	return ActionTimeSlice - (FPlatformTime::Seconds() - ActionStartTime);
}

double FCookerTimer::GetActionTimeTillNow() const
{
	return FPlatformTime::Seconds() - ActionStartTime;
}

static uint32 SchedulerThreadTlsSlot = FPlatformTLS::InvalidTlsSlot;
void InitializeTls()
{
	if (!FPlatformTLS::IsValidTlsSlot(SchedulerThreadTlsSlot))
	{
		SchedulerThreadTlsSlot = FPlatformTLS::AllocTlsSlot();
		SetIsSchedulerThread(true);
	}
}

bool IsSchedulerThread()
{
	return FPlatformTLS::GetTlsValue(SchedulerThreadTlsSlot) != 0;
}

void SetIsSchedulerThread(bool bValue)
{
	FPlatformTLS::SetTlsValue(SchedulerThreadTlsSlot, bValue ? (void*)0x1 : (void*)0x0);
}

bool IsCookIgnoreTimeouts()
{
	static bool bIsIgnoreCookTimeouts = FParse::Param(FCommandLine::Get(), TEXT("CookIgnoreTimeouts"));
	return bIsIgnoreCookTimeouts;
}

TConstArrayView<const TCHAR*> GetCommandLineDelimiterStrs()
{
	static const TCHAR* Delimiters[] = { TEXT(","), TEXT("+"), TEXT(";") };
	return TConstArrayView<const TCHAR*>(Delimiters, UE_ARRAY_COUNT(Delimiters));
}

TConstArrayView<const TCHAR> GetCommandLineDelimiterChars()
{
	static const TCHAR Delimiters[] = { ',', '+', ';' };
	return TConstArrayView<TCHAR>(Delimiters, UE_ARRAY_COUNT(Delimiters));
}

void ParseBoolParamOrValue(const TCHAR* CommandLine, const TCHAR* ParamNameNoDashOrEquals, bool& bInOutValue,
	bool* bOutExists)
{
	FString ParamText;
	TStringBuilder<256> ParamStr(InPlace, TEXT("-"), ParamNameNoDashOrEquals, TEXT("="));
	if (FParse::Value(CommandLine, *ParamStr, ParamText))
	{
		LexFromString(bInOutValue, *ParamText);
		if (bOutExists)
		{
			*bOutExists = true;
		}
		return;
	}
	bool bParamWithNoValuePresent = FParse::Param(CommandLine, ParamNameNoDashOrEquals);
	if (bParamWithNoValuePresent)
	{
		bInOutValue = true;
		if (bOutExists)
		{
			*bOutExists = true;
		}
		return;
	}
	if (bOutExists)
	{
		*bOutExists = false;
	}
}

bool TryParseBool(FStringView Token, bool& bOutValue)
{
	FStringView Digits = Token;
	if (Digits.StartsWith(TEXT('-')))
	{
		Digits.RightChopInline(1);
	}
	if (!Digits.IsEmpty() && Algo::AllOf(Digits, [](TCHAR Char) { return FChar::IsDigit(Char); }))
	{
		// Compare digits against '0' rather than calling Atoi to avoid overflow on long strings of digits.
		bOutValue = Algo::AnyOf(Digits, [](TCHAR Char) { return Char != TEXT('0'); });
		return true;
	}
	for (FStringView TrueLiteral : { TEXTVIEW("true"), TEXTVIEW("on"), TEXTVIEW("t"), TEXTVIEW("yes") })
	{
		if (Token.Equals(TrueLiteral, ESearchCase::IgnoreCase))
		{
			bOutValue = true;
			return true;
		}
	}
	for (FStringView FalseLiteral : { TEXTVIEW("false"), TEXTVIEW("off"), TEXTVIEW("f"), TEXTVIEW("no") })
	{
		if (Token.Equals(FalseLiteral, ESearchCase::IgnoreCase))
		{
			bOutValue = false;
			return true;
		}
	}
	return false;
}

} // namespace UE::Cook

bool LexTryParseString(FPlatformMemoryStats::EMemoryPressureStatus& OutValue, FStringView Text)
{
	if (Text == TEXTVIEW("None")) { OutValue = FPlatformMemoryStats::EMemoryPressureStatus::Unknown; return true; }
	if (Text == TEXTVIEW("Unknown")) { OutValue = FPlatformMemoryStats::EMemoryPressureStatus::Unknown; return true; }
	if (Text == TEXTVIEW("Nominal")) { OutValue = FPlatformMemoryStats::EMemoryPressureStatus::Nominal; return true; }
	if (Text == TEXTVIEW("Critical")) { OutValue = FPlatformMemoryStats::EMemoryPressureStatus::Critical; return true; }
	OutValue = FPlatformMemoryStats::EMemoryPressureStatus::Unknown;
	return false;
}

FString LexToString(FPlatformMemoryStats::EMemoryPressureStatus Value)
{
	switch (Value)
	{
	case FPlatformMemoryStats::EMemoryPressureStatus::Unknown: return FString(TEXTVIEW("None"));
	case FPlatformMemoryStats::EMemoryPressureStatus::Nominal: return FString(TEXTVIEW("Nominal"));
	case  FPlatformMemoryStats::EMemoryPressureStatus::Critical: return FString(TEXTVIEW("Critical"));
	default: return FString(TEXTVIEW("None"));
	}
}

const TCHAR* LexToString(UE::Cook::ECookResult CookResult)
{
	using namespace UE::Cook;
	switch (CookResult)
	{
	case ECookResult::NotAttempted:
		return TEXT("NotAttempted");
	case ECookResult::Succeeded:
		return TEXT("Succeeded");
	case ECookResult::Failed:
		return TEXT("Failed");
	case ECookResult::NeverCookPlaceholder:
		return TEXT("NeverCookPlaceholder");
	case ECookResult::Invalid:
		[[fallthrough]];
	default:
		return TEXT("Invalid");
	}
}
