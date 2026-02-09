// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	TickTaskManager.cpp: Manager for ticking tasks
=============================================================================*/

#include "TimerManager.h"
#include "AutoRTFM.h"
#include "Containers/StringConv.h"
#include "Engine/GameInstance.h"
#include "Engine/TimerHandle.h"
#include "Logging/LogScopedCategoryAndVerbosityOverride.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CoreDelegates.h"
#include "Misc/StringOutputDevice.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Stats/StatsTrace.h"
#include "UnrealEngine.h"
#include "Misc/TimeGuard.h"
#include "HAL/PlatformStackWalk.h"

DECLARE_CYCLE_STAT(TEXT("SetTimer"), STAT_SetTimer, STATGROUP_Engine);
DECLARE_CYCLE_STAT(TEXT("SetTimeForNextTick"), STAT_SetTimerForNextTick, STATGROUP_Engine);
DECLARE_CYCLE_STAT(TEXT("ClearTimer"), STAT_ClearTimer, STATGROUP_Engine);
DECLARE_CYCLE_STAT(TEXT("ClearAllTimers"), STAT_ClearAllTimers, STATGROUP_Engine);

CSV_DECLARE_CATEGORY_MODULE_EXTERN(CORE_API, Basic);

/** Track the last assigned handle globally */
uint64 FTimerManager::LastAssignedSerialNumber = 0;

static float DumpTimerLogsThreshold = 0.f;
static FAutoConsoleVariableRef CVarDumpTimerLogsThreshold(
	TEXT("TimerManager.DumpTimerLogsThreshold"), DumpTimerLogsThreshold,
	TEXT("Threshold (in milliseconds) after which we log timer info to try and help track down spikes in the timer code. Disabled when set to 0"),
	ECVF_Default);

static int32 DumpTimerLogResolveVirtualFunctions = 1;
static FAutoConsoleVariableRef CVarDumpTimerLogResolveVirtualFunctions(
	TEXT("TimerManager.DumpTimerLogResolveVirtualFunctions"), DumpTimerLogResolveVirtualFunctions,
	TEXT("When logging timer info virtual functions will be resolved, if possible."),
	ECVF_Default);

static int32 DumpTimerLogSymbolNames = 1;
static FAutoConsoleVariableRef CVarDumpTimerLogSymbolNames(
	TEXT("TimerManager.DumpTimerLogSymbolNames"), DumpTimerLogSymbolNames,
	TEXT("When logging timer info, symbol names will be included if set to 1."),
	ECVF_Default);

static int32 MaxExpiredTimersToLog = 30;
static FAutoConsoleVariableRef CVarMaxExpiredTimersToLog(
	TEXT("TimerManager.MaxExpiredTimersToLog"), 
	MaxExpiredTimersToLog,
	TEXT("Maximum number of TimerData exceeding the threshold to log in a single frame."));

static int32 GuaranteeEngineTickDelay = 0;
static FAutoConsoleVariableRef CVarTimerManagerGuaranteeEngineTickDelay(
	TEXT("TimerManager.GuaranteeEngineTickDelay"),
	GuaranteeEngineTickDelay,
	TEXT("If true, timers delayed until next tick will guarantee the engine tick has advanced. If false, these could run during the same engine tick (default behavior prior to 5.5)."));

#ifndef UE_ENABLE_DUMPALLTIMERLOGSTHRESHOLD
#define UE_ENABLE_DUMPALLTIMERLOGSTHRESHOLD !UE_BUILD_SHIPPING
#endif

#if UE_ENABLE_DUMPALLTIMERLOGSTHRESHOLD
static int32 DumpAllTimerLogsThreshold = -1;
static FAutoConsoleVariableRef CVarDumpAllTimerLogsThreshold(
	TEXT("TimerManager.DumpAllTimerLogsThreshold"),
	DumpAllTimerLogsThreshold,
	TEXT("Threshold (in count of active timers) at which to dump info about all active timers to logs. -1 means this is disabled. NOTE: This will only be dumped once per process launch."));
#endif // #if UE_ENABLE_DUMPALLTIMERLOGSTHRESHOLD


#if UE_ENABLE_TRACKING_TIMER_SOURCES
static int32 GBuildTimerSourceList = 0;
static FAutoConsoleVariableRef CVarGBuildTimerSourceList(
	TEXT("TimerManager.BuildTimerSourceList"), GBuildTimerSourceList,
	TEXT("When non-zero, tracks which timers expire each frame, dumping them during shutdown or when the flag is changed back to 0.")
	TEXT("\n  0: Off")
	TEXT("\n  1: On - Group timers by class (useful to focus on entire systems of things, especially bad spikey frames where we care about aggregates)")
	TEXT("\n  2: On - Do not group timers by class (useful if individual instances are problematic)"),
	ECVF_Default);

// Information about a single timer or timer source being tracked
struct FTimerSourceEntry
{
	uint64 TotalCount = 0;
	double SumApproxRate = 0.0;
	uint32 LastFrameID = 0;
	uint32 NumThisFrame = 0;
	uint32 MaxPerFrame = 0;

	void UpdateEntry(float Rate, uint32 FrameID, int32 CallCount)
	{
		TotalCount += CallCount;
		SumApproxRate += Rate;

		if (LastFrameID != FrameID)
		{
			LastFrameID = FrameID;
			NumThisFrame = 0;
		}
		NumThisFrame += CallCount;

		MaxPerFrame = FMath::Max(NumThisFrame, MaxPerFrame);
	}
};

// List of information about all timers that have expired during a tracking window
struct FTimerSourceList
{
	TMap<FString, FTimerSourceEntry> Entries;
	UGameInstance* OwningGameInstance = nullptr;

	// This is similar to FTimerUnifiedDelegate::ToString() but it tries to find the base class / exclude vptr printout info so that timers are collapsed/aggregated better
	static FString GetPartialDeduplicateDelegateToString(const FTimerUnifiedDelegate& Delegate)
	{
		FString FunctionNameStr = "NotBound!";
		FString ObjectNameStr = "NotBound!";

		if (const FTimerDelegate* FuncDelegate = Delegate.VariantDelegate.TryGet<FTimerDelegate>())
		{
			if (FuncDelegate->IsBound())
			{
				ObjectNameStr = TEXT("NonDynamicDelegate");
				FName FunctionName;
#if USE_DELEGATE_TRYGETBOUNDFUNCTIONNAME
				FunctionName = FuncDelegate->TryGetBoundFunctionName();
#endif
				if (FunctionName.IsNone())
				{
					uint64 ProgramCounter = FuncDelegate->GetBoundProgramCounterForTimerManager();
					if (ProgramCounter != 0)
					{
						// Add the function address
						if (DumpTimerLogSymbolNames)
						{
							// Try to resolve the function address to a symbol
							FProgramCounterSymbolInfo SymbolInfo;
							FPlatformStackWalk::ProgramCounterToSymbolInfo(ProgramCounter, /*out*/ SymbolInfo);
							FunctionNameStr = FString::Printf(TEXT("%s [%s:%d]"), ANSI_TO_TCHAR(SymbolInfo.FunctionName), ANSI_TO_TCHAR(SymbolInfo.Filename), SymbolInfo.LineNumber);
						}
						else
						{
							FunctionNameStr = FString::Printf(TEXT("func: 0x%llx"), ProgramCounter);
						}
					}
					else
					{
						FunctionNameStr = TEXT("0x0");
					}
				}
				else
				{
					FunctionNameStr = FunctionName.ToString();
				}
			}
		}
		else if (const FTimerDynamicDelegate* FuncDynDelegate = Delegate.VariantDelegate.TryGet<FTimerDynamicDelegate>())
		{
			if (FuncDynDelegate->IsBound())
			{
				const FName FuncFName = FuncDynDelegate->GetFunctionName();
				FunctionNameStr = FuncFName.ToString();

				UClass* SourceClass = nullptr;
				if (const UObject* Object = FuncDynDelegate->GetUObject())
				{
					SourceClass = Object->GetClass();
					if (UFunction* Func = SourceClass->FindFunctionByName(FuncFName))
					{
						SourceClass = Func->GetOwnerClass();
					}
				}

				ObjectNameStr = GetPathNameSafe(SourceClass);
			}
		}
		else if (const FTimerFunction* TimerFunction = Delegate.VariantDelegate.TryGet<FTimerFunction>())
		{
			if (*TimerFunction)
			{
				FunctionNameStr = TEXT("TFunction");
				ObjectNameStr = TEXT("");	
			}
		}

		return FString::Printf(TEXT("%s,\"%s\""), *ObjectNameStr, *FunctionNameStr);
	}

	void AddEntry(const FTimerData& Data, int32 CallCount)
	{
		Entries.FindOrAdd((GBuildTimerSourceList == 2) ? Data.TimerDelegate.ToString() : GetPartialDeduplicateDelegateToString(Data.TimerDelegate)).UpdateEntry(Data.Rate, GFrameCounter, CallCount);
	}

	void DumpEntries()
	{
		FString AdditionalInfoAboutGameInstance;
		if (OwningGameInstance != nullptr)
		{
			if (FWorldContext* WorldContext = OwningGameInstance->GetWorldContext())
			{
				if (WorldContext->RunAsDedicated)
				{
					AdditionalInfoAboutGameInstance = TEXT(" (dedicated server)");
				}
			}
		}

		UE_LOG(LogEngine, Log, TEXT("-----------------------"));
		UE_LOG(LogEngine, Log, TEXT("Listing Expired Timer Stats for OwningGameInstance=%s%s"), *GetPathNameSafe(OwningGameInstance), *AdditionalInfoAboutGameInstance);
		
		UE_LOG(LogEngine, Log, TEXT("TotalExpires,RateAvg,PeakInFrame,ObjectOrClass,FunctionName"));
		Entries.ValueSort([](const FTimerSourceEntry& A, const FTimerSourceEntry& B) { return A.TotalCount > B.TotalCount; });
		for (const auto& KVP : Entries)
		{
			UE_LOG(LogEngine, Log, TEXT("%llu,%.2f,%u,%s"), KVP.Value.TotalCount, KVP.Value.SumApproxRate / KVP.Value.TotalCount, KVP.Value.MaxPerFrame, *KVP.Key);
		}

		UE_LOG(LogEngine, Log, TEXT("-----------------------"));
	}

	~FTimerSourceList()
	{
		DumpEntries();
	}
};
#endif // UE_ENABLE_TRACKING_TIMER_SOURCES

namespace
{
	void DescribeFTimerDataSafely(FOutputDevice& Ar, const FTimerData& Data)
	{
		Ar.Logf(
			TEXT("TimerData %p : bLoop=%s, bRequiresDelegate=%s, Status=%d, Rate=%f, ExpireTime=%f, Delegate=%s"),
			&Data,
			Data.bLoop ? TEXT("true") : TEXT("false"),
			Data.bRequiresDelegate ? TEXT("true") : TEXT("false"),
			static_cast<int32>(Data.Status),
			Data.Rate,
			Data.ExpireTime,
			*Data.TimerDelegate.ToString()
		);
	}

	FString GetFTimerDataSafely(const FTimerData& Data)
	{
		FStringOutputDevice Output;
		DescribeFTimerDataSafely(Output, Data);
		return MoveTemp(Output);
	}

	#if UE_WITH_REMOTE_OBJECT_HANDLE
	/**
	* Returns true if the TimerData target is locally resident. When a target is locally resident, you can
	* execute the TimerDelegate without causing (an initial) migration. The delegate itself may cause other migrations.
	*/
	bool IsTimerTargetResident(const FTimerUnifiedDelegate& TimerDelegate)
	{
		using namespace UE::RemoteObject::Handle;

		FRemoteObjectId RemoteObjectId = UE::RemoteObject::Handle::GetRemoteObjectId([&TimerDelegate]()
		{
			const UObject* TargetObject;
			switch (TimerDelegate.VariantDelegate.GetIndex())
			{
				case FTimerDelegateVariant::IndexOfType<FTimerDelegate>():
					TargetObject = TimerDelegate.VariantDelegate.Get<FTimerDelegate>().GetUObject();
					break;

				case FTimerDelegateVariant::IndexOfType<FTimerDynamicDelegate>():
					TargetObject = TimerDelegate.VariantDelegate.Get<FTimerDynamicDelegate>().GetUObject();
					break;

				case FTimerDelegateVariant::IndexOfType<FTimerFunction>():
					// fallthrough -- TFunction does not know about an underlying UObject, so we always consider it local.
				default:
					TargetObject = nullptr;
					break;
			}

			return TargetObject;
		});

		return GetResidence(RemoteObjectId) == EResidence::Local;
	}
	#endif
}

struct FTimerHeapOrder
{
	explicit FTimerHeapOrder(const TSparseArray<FTimerData>& InTimers)
		: Timers(InTimers)
		, NumTimers(InTimers.Num())
	{
	}

	bool operator()(FTimerHandle LhsHandle, FTimerHandle RhsHandle) const
	{
		int32 LhsIndex = LhsHandle.GetIndex();
		int32 RhsIndex = RhsHandle.GetIndex();

		const FTimerData& LhsData = Timers[LhsIndex];
		const FTimerData& RhsData = Timers[RhsIndex];

		return LhsData.ExpireTime < RhsData.ExpireTime;
	}

	const TSparseArray<FTimerData>& Timers;
	int32 NumTimers;
};

FTimerManager::FTimerManager(UGameInstance* GameInstance)
	: InternalTime(0.0)
	, LastTickedFrame(static_cast<uint64>(-1))
	, OwningGameInstance(nullptr)
{
	if (IsRunningDedicatedServer())
	{
		// Off by default, reenable if needed
		//FCoreDelegates::OnHandleSystemError.AddRaw(this, &FTimerManager::OnCrash);
	}

	if (GameInstance)
	{
		SetGameInstance(GameInstance);
	}
}

FTimerManager::~FTimerManager()
{
	checkf(!AutoRTFM::IsTransactional(), TEXT("FTimerManager must not be destructed while inside a transaction"));
	if (IsRunningDedicatedServer())
	{
		FCoreDelegates::OnHandleSystemError.RemoveAll(this);
	}
}

void FTimerManager::OnCrash()
{
	UE_LOG(LogEngine, Warning, TEXT("TimerManager %p on crashing delegate called, dumping extra information"), this);

	UE_LOG(LogEngine, Log, TEXT("------- %d Active Timers (including expired) -------"), ActiveTimerHeap.Num());
	int32 ExpiredActiveTimerCount = 0;
	for (FTimerHandle Handle : ActiveTimerHeap)
	{
		const FTimerData& Timer = GetTimer(Handle);
		if (Timer.Status == ETimerStatus::ActivePendingRemoval)
		{
			++ExpiredActiveTimerCount;
		}
		else
		{
			DescribeFTimerDataSafely(*GLog, Timer);
		}
	}
	UE_LOG(LogEngine, Log, TEXT("------- %d Expired Active Timers -------"), ExpiredActiveTimerCount);

	UE_LOG(LogEngine, Log, TEXT("------- %d Paused Timers -------"), PausedTimerSet.Num());
	for (FTimerHandle Handle : PausedTimerSet)
	{
		const FTimerData& Timer = GetTimer(Handle);
		DescribeFTimerDataSafely(*GLog, Timer);
	}

	UE_LOG(LogEngine, Log, TEXT("------- %d Pending Timers -------"), PendingTimerSet.Num());
	for (FTimerHandle Handle : PendingTimerSet)
	{
		const FTimerData& Timer = GetTimer(Handle);
		DescribeFTimerDataSafely(*GLog, Timer);
	}

	UE_LOG(LogEngine, Log, TEXT("------- %d Total Timers -------"), PendingTimerSet.Num() + PausedTimerSet.Num() + ActiveTimerHeap.Num() - ExpiredActiveTimerCount);

	UE_LOG(LogEngine, Warning, TEXT("TimerManager %p dump ended"), this);
}

void FTimerUnifiedDelegate::Execute() const
{
	switch (VariantDelegate.GetIndex())
	{
	case FTimerDelegateVariant::IndexOfType<FTimerDelegate>():
		{
			const FTimerDelegate& FuncDelegate = VariantDelegate.Get<FTimerDelegate>();

#if UE_WITH_REMOTE_OBJECT_HANDLE && UE_AUTORTFM
			const FName WorkName{ TEXT("TimerManager::Execute FTimerDelegate") };
			UE::RemoteExecutor::ExecuteTransactional(WorkName, [&FuncDelegate]()
			{
#endif
				if (FuncDelegate.IsBound())
				{
					FScopeCycleCounterUObject Context(FuncDelegate.GetUObject());
					FuncDelegate.Execute();
				}
#if UE_WITH_REMOTE_OBJECT_HANDLE && UE_AUTORTFM
			});
#endif
			break;
		}
	case FTimerDelegateVariant::IndexOfType<FTimerDynamicDelegate>():
		{
			const FTimerDynamicDelegate& FuncDynDelegate = VariantDelegate.Get<FTimerDynamicDelegate>();
#if UE_WITH_REMOTE_OBJECT_HANDLE && UE_AUTORTFM
			const FName WorkName { TEXT("TimerManager::Execute FTimerDynamicDelegate") };
			UE::RemoteExecutor::ExecuteTransactional(WorkName, [&FuncDynDelegate]()
			{
#endif
				if (FuncDynDelegate.IsBound())
				{
					// stat scope is handled by UObject::ProcessEvent for the UFunction.
					FuncDynDelegate.ProcessDelegate<UObject>(nullptr);
				}
#if UE_WITH_REMOTE_OBJECT_HANDLE && UE_AUTORTFM
			});
#endif
			break;
		}
	case FTimerDelegateVariant::IndexOfType<FTimerFunction>():
		{
			if (const FTimerFunction& TimerFunction = VariantDelegate.Get<FTimerFunction>())
			{
				QUICK_SCOPE_CYCLE_COUNTER(STAT_FTimerUnifiedDelegate_Execute);
				TimerFunction();
			}
			break;
		}
	default:
		break;
	}
}

bool FTimerUnifiedDelegate::IsBound() const
{
	switch (VariantDelegate.GetIndex())
	{
	case FTimerDelegateVariant::IndexOfType<FTimerDelegate>():
		return VariantDelegate.Get<FTimerDelegate>().IsBound();
	case FTimerDelegateVariant::IndexOfType<FTimerDynamicDelegate>():
		return VariantDelegate.Get<FTimerDynamicDelegate>().IsBound();
	case FTimerDelegateVariant::IndexOfType<FTimerFunction>():
		return VariantDelegate.Get<FTimerFunction>()!=nullptr;
	default:
		return false;
	}
}

const void* FTimerUnifiedDelegate::GetBoundObject() const
{
	switch (VariantDelegate.GetIndex())
	{
	case FTimerDelegateVariant::IndexOfType<FTimerDelegate>():
		{
			const FTimerDelegate& FuncDelegate = VariantDelegate.Get<FTimerDelegate>();
			if (FuncDelegate.IsBound())
			{
				return FuncDelegate.GetObjectForTimerManager();
			}
			break;
		}
	case FTimerDelegateVariant::IndexOfType<FTimerDynamicDelegate>():
		{
			const FTimerDynamicDelegate& FuncDynDelegate = VariantDelegate.Get<FTimerDynamicDelegate>();
			if (FuncDynDelegate.IsBound())
			{
				return FuncDynDelegate.GetUObject();
			}
			break;
		}
	default:
		break;
	}
	return nullptr;
}

FString FTimerUnifiedDelegate::ToString() const
{
	switch (VariantDelegate.GetIndex())
	{
	case FTimerDelegateVariant::IndexOfType<FTimerDelegate>():
		{
			const FTimerDelegate& FuncDelegate = VariantDelegate.Get<FTimerDelegate>();
			if (FuncDelegate.IsBound())
			{
				FString FunctionNameStr;
				FName FunctionName;
#if USE_DELEGATE_TRYGETBOUNDFUNCTIONNAME
				FunctionName = FuncDelegate.TryGetBoundFunctionName();
#endif
				if (FunctionName.IsNone())
				{
					void** VtableAddr = nullptr;
#if PLATFORM_COMPILER_CLANG || defined(_MSC_VER)
					// Add the vtable address
					const void* UserObject = FuncDelegate.GetObjectForTimerManager();
					if (UserObject)
					{
						VtableAddr = *(void***)UserObject;
						FunctionNameStr = FString::Printf(TEXT("vtbl: %p"), VtableAddr);
					}
#endif // PLATFORM_COMPILER_CLANG

					uint64 ProgramCounter = FuncDelegate.GetBoundProgramCounterForTimerManager();
					if (ProgramCounter != 0)
					{
						// Add the function address

#if PLATFORM_COMPILER_CLANG
						// See if this is a virtual function. Heuristic is that real function addresses are higher than some value, and vtable offsets are lower
						const uint64 MaxVTableAddressOffset = 32768;
						if (DumpTimerLogResolveVirtualFunctions && VtableAddr && ProgramCounter > 0 && ProgramCounter < MaxVTableAddressOffset)
						{
							// If the ProgramCounter is just an offset to the vtable (virtual member function) then resolve the actual ProgramCounter here.
							ProgramCounter = (uint64)VtableAddr[ProgramCounter / sizeof(void*)];
						}
#endif // PLATFORM_COMPILER_CLANG

						FunctionNameStr += FString::Printf(TEXT(" func: 0x%llx"), ProgramCounter);

						if (DumpTimerLogSymbolNames)
						{
							// Try to resolve the function address to a symbol
							FProgramCounterSymbolInfo SymbolInfo;
							SymbolInfo.FunctionName[0] = 0;
							SymbolInfo.Filename[0] = 0;
							SymbolInfo.LineNumber = 0;
							FPlatformStackWalk::ProgramCounterToSymbolInfo(ProgramCounter, SymbolInfo);
							FunctionNameStr += FString::Printf(TEXT(" %s [%s:%d]"), ANSI_TO_TCHAR(SymbolInfo.FunctionName), ANSI_TO_TCHAR(SymbolInfo.Filename), SymbolInfo.LineNumber);
						}
					}
					else
					{
						FunctionNameStr = TEXT(" 0x0");
					}
				}

				const UObject* const Object = FuncDelegate.GetUObject();
				return FString::Printf(TEXT("DELEGATE,%s,%s"), Object == nullptr ? TEXT("NO OBJ") : *Object->GetPathName(), *FunctionNameStr);
			}
			return TEXT("UNBOUND DELEGATE");
		}
	case FTimerDelegateVariant::IndexOfType<FTimerDynamicDelegate>():
		{
			const FTimerDynamicDelegate& FuncDynDelegate = VariantDelegate.Get<FTimerDynamicDelegate>();
			if (FuncDynDelegate.IsBound())
			{
				const UObject* Object = FuncDynDelegate.GetUObject();
				return FString::Printf(TEXT("DYN DELEGATE,%s,%s"), Object == nullptr ? TEXT("NO OBJ") : *Object->GetPathName(), *FuncDynDelegate.GetFunctionName().ToString());
			}
			return TEXT("UNBOUND DYN DELEGATE");
		}
	case FTimerDelegateVariant::IndexOfType<FTimerFunction>():
		{
			if (const FTimerFunction& TimerFunction = VariantDelegate.Get<FTimerFunction>())
			{
				QUICK_SCOPE_CYCLE_COUNTER(STAT_FTimerUnifiedDelegate_Execute);
				return TEXT("TFUNCTION");
			}
			return TEXT("UNBOUND TFUNCTION");
		}
	default:
		return TEXT("UNSET");
	}
}

// ---------------------------------
// Private members
// ---------------------------------

FTimerData& FTimerManager::GetTimer(FTimerHandle const& InHandle)
{
	int32 Index = InHandle.GetIndex();
	checkSlow(Index >= 0 && Index < Timers.GetMaxIndex() && Timers.IsAllocated(Index) && Timers[Index].Handle == InHandle);
	FTimerData& Timer = Timers[Index];
	return Timer;
}

FTimerData* FTimerManager::FindTimer(FTimerHandle const& InHandle)
{
	// not currently threadsafe
	check(IsInGameThread());

	if (!InHandle.IsValid())
	{
		return nullptr;
	}

	int32 Index = InHandle.GetIndex();
	if (Index < 0 || Index >= Timers.GetMaxIndex() || !Timers.IsAllocated(Index))
	{
		return nullptr;
	}

	FTimerData& Timer = Timers[Index];

	if (Timer.Handle != InHandle || Timer.Status == ETimerStatus::ActivePendingRemoval)
	{
		return nullptr;
	}

	return &Timer;
}

/** Finds a handle to a dynamic timer bound to a particular pointer and function name. */
FTimerHandle FTimerManager::K2_FindDynamicTimerHandle(FTimerDynamicDelegate InDynamicDelegate) const
{
	FTimerHandle Result;

	if (const void* Obj = InDynamicDelegate.GetUObject())
	{
		if (const TSet<FTimerHandle>* TimersForObject = ObjectToTimers.Find(Obj))
		{
			for (FTimerHandle Handle : *TimersForObject)
			{
				const FTimerData& Data = GetTimer(Handle);
				if (Data.Status == ETimerStatus::ActivePendingRemoval)
				{
					continue;
				}
				const FTimerDynamicDelegate* DynDelegate = Data.TimerDelegate.VariantDelegate.TryGet<FTimerDynamicDelegate>();
				if (DynDelegate && *DynDelegate == InDynamicDelegate)
				{
					Result = Handle;
					break;
				}
			}
		}
	}

	return Result;
}

void FTimerManager::InternalSetTimer(FTimerHandle& InOutHandle, FTimerUnifiedDelegate&& InDelegate, float InRate, bool bInLoop, float InFirstDelay)
{
	InternalSetTimer(InOutHandle, MoveTemp(InDelegate), InRate, FTimerManagerTimerParameters{ .bLoop = bInLoop, .FirstDelay = InFirstDelay });
}

void FTimerManager::InternalSetTimer(FTimerHandle& InOutHandle, FTimerUnifiedDelegate&& InDelegate, float InRate, const FTimerManagerTimerParameters& InTimerParameters)
{
	SCOPE_CYCLE_COUNTER(STAT_SetTimer);

	// not currently threadsafe
	check(IsInGameThread());

#if UE_WITH_REMOTE_OBJECT_HANDLE && UE_AUTORTFM
	ensureAlwaysMsgf(!InDelegate.VariantDelegate.IsType<FTimerFunction>(), TEXT("Non-UObject Delegates (TFunctions) are not safe with DSTM. Use FTimerDelegate::CreateUObject and don't capture raw pointers."));
#endif

	if (FindTimer(InOutHandle))
	{
		// if the timer is already set, just clear it and we'll re-add it, since 
		// there's no data to maintain.
		InternalClearTimer(InOutHandle);
	}

	if (InRate > 0.f)
	{
		// set up the new timer
		FTimerData NewTimerData;
		NewTimerData.TimerDelegate = MoveTemp(InDelegate);

		NewTimerData.Rate = InRate;
		NewTimerData.bLoop = InTimerParameters.bLoop;
		NewTimerData.bMaxOncePerFrame = InTimerParameters.bMaxOncePerFrame;
		NewTimerData.bRequiresDelegate = NewTimerData.TimerDelegate.IsBound();

		// Set level collection
		const UWorld* const OwningWorld = OwningGameInstance ? OwningGameInstance->GetWorld() : nullptr;
		if (OwningWorld && OwningWorld->GetActiveLevelCollection())
		{
			NewTimerData.LevelCollection = OwningWorld->GetActiveLevelCollection()->GetType();
		}

		const float FirstDelay = (InTimerParameters.FirstDelay >= 0.f) ? InTimerParameters.FirstDelay : InRate;

		FTimerHandle NewTimerHandle;
		if (HasBeenTickedThisFrame())
		{
			NewTimerData.ExpireTime = InternalTime + FirstDelay;
			NewTimerData.Status = ETimerStatus::Active;
			NewTimerHandle = AddTimer(MoveTemp(NewTimerData));
			PushToActiveTimerHeap(NewTimerHandle);
		}
		else
		{
			// Store time remaining in ExpireTime while pending
			NewTimerData.ExpireTime = FirstDelay;
			NewTimerData.Status = ETimerStatus::Pending;
			NewTimerHandle = AddTimer(MoveTemp(NewTimerData));
			AddToPendingTimerSet(NewTimerHandle);
		}

		InOutHandle = NewTimerHandle;
	}
	else
	{
		InOutHandle.Invalidate();
	}
}

FTimerHandle FTimerManager::InternalSetTimerForNextTick(FTimerUnifiedDelegate&& InDelegate)
{
	SCOPE_CYCLE_COUNTER(STAT_SetTimerForNextTick);

	// not currently threadsafe
	check(IsInGameThread());

	FTimerData NewTimerData;
	NewTimerData.Rate = 0.f;
	NewTimerData.bLoop = false;
	NewTimerData.bRequiresDelegate = true;
	NewTimerData.TimerDelegate = MoveTemp(InDelegate);
	NewTimerData.ExpireTime = InternalTime;

	// Set level collection
	const UWorld* const OwningWorld = OwningGameInstance ? OwningGameInstance->GetWorld() : nullptr;
	if (OwningWorld && OwningWorld->GetActiveLevelCollection())
	{
		NewTimerData.LevelCollection = OwningWorld->GetActiveLevelCollection()->GetType();
	}

	// Add to pending timer heap to guarantee it happens next frame if we want to delay
	const bool bQueueForCurrentFrame = (GuaranteeEngineTickDelay == 0) || HasBeenTickedThisFrame();
	
	FTimerHandle NewTimerHandle;
	if (bQueueForCurrentFrame)
	{
		NewTimerData.Status = ETimerStatus::Active;
		NewTimerHandle = AddTimer(MoveTemp(NewTimerData));
		PushToActiveTimerHeap(NewTimerHandle);
	}
	else
	{
		NewTimerData.Status = ETimerStatus::Pending;
		NewTimerData.ExpireTime = 0.0;	// Pending timers' ExpireTime means time remaining. It will be converted upon activation.
		NewTimerHandle = AddTimer(MoveTemp(NewTimerData));
		AddToPendingTimerSet(NewTimerHandle);
	}

	return NewTimerHandle;
}

void FTimerManager::InternalClearTimer(FTimerHandle InHandle)
{
	SCOPE_CYCLE_COUNTER(STAT_ClearTimer);

	// not currently threadsafe
	check(IsInGameThread());

	FTimerData& Data = GetTimer(InHandle);
	switch (Data.Status)
	{
		case ETimerStatus::Pending:
			RemoveFromPendingTimerSet(InHandle);
			RemoveTimer(InHandle);
			break;

		case ETimerStatus::Active:
			SetTimerStatus(Data, ETimerStatus::ActivePendingRemoval);
			break;

		case ETimerStatus::ActivePendingRemoval:
			// Already removed
			break;

		case ETimerStatus::Paused:
			RemoveFromPausedTimerSet(InHandle);
			RemoveTimer(InHandle);
			break;

		case ETimerStatus::Executing:
			check(CurrentlyExecutingTimer == InHandle);

			// Edge case. We're currently handling this timer when it got cleared.  Clear it to prevent it firing again
			// in case it was scheduled to fire multiple times.
			InvalidateCurrentlyExecutingTimer();
			RemoveTimer(InHandle);
			break;

		default:
			check(false);
	}
}

void FTimerManager::InternalClearAllTimers(void const* Object)
{
	SCOPE_CYCLE_COUNTER(STAT_ClearAllTimers);

	if (!Object)
	{
		return;
	}

	TSet<FTimerHandle>* TimersToRemove = ObjectToTimers.Find(Object);
	if (!TimersToRemove)
	{
		return;
	}

	TSet<FTimerHandle> LocalTimersToRemove = *TimersToRemove;
	for (FTimerHandle TimerToRemove : LocalTimersToRemove)
	{
		InternalClearTimer(TimerToRemove);
	}
}

float FTimerManager::InternalGetTimerRemaining(FTimerData const* const TimerData) const
{
	if (TimerData)
	{
		switch (TimerData->Status)
		{
			case ETimerStatus::Active:
				return TimerData->ExpireTime - InternalTime;

			case ETimerStatus::Executing:
				return 0.0f;

			default:
				// ExpireTime is time remaining for paused timers
				return TimerData->ExpireTime;
		}
	}

	return -1.f;
}

float FTimerManager::InternalGetTimerElapsed(FTimerData const* const TimerData) const
{
	if (TimerData)
	{
		switch (TimerData->Status)
		{
			case ETimerStatus::Active:
			case ETimerStatus::Executing:
				return (TimerData->Rate - (TimerData->ExpireTime - InternalTime));

			default:
				// ExpireTime is time remaining for paused timers
				return (TimerData->Rate - TimerData->ExpireTime);
		}
	}

	return -1.f;
}

float FTimerManager::InternalGetTimerRate(FTimerData const* const TimerData) const
{
	if (TimerData)
	{
		return TimerData->Rate;
	}
	return -1.f;
}

void FTimerManager::PauseTimer(FTimerHandle InHandle)
{
	// not currently threadsafe
	check(IsInGameThread());

	FTimerData* TimerToPause = FindTimer(InHandle);
	if (!TimerToPause || TimerToPause->Status == ETimerStatus::Paused)
	{
		return;
	}

	ETimerStatus PreviousStatus = TimerToPause->Status;

	// Remove from previous TArray
	switch( PreviousStatus )
	{
		case ETimerStatus::ActivePendingRemoval:
			break;

		case ETimerStatus::Active:
			RemoveFromActiveTimerHeap(InHandle);
			break;

		case ETimerStatus::Pending:
			RemoveFromPendingTimerSet(InHandle);
			break;

		case ETimerStatus::Executing:
			check(CurrentlyExecutingTimer == InHandle);

			InvalidateCurrentlyExecutingTimer();
			break;

		default:
			check(false);
	}

	// Don't pause the timer if it's currently executing and isn't going to loop
	if( PreviousStatus == ETimerStatus::Executing && !TimerToPause->bLoop )
	{
		RemoveTimer(InHandle);
	}
	else
	{
		// Add to Paused list
		AddToPausedTimerSet(InHandle);

		if (PreviousStatus == ETimerStatus::Pending)
		{
			// Set new status
			SetTimerStatus(*TimerToPause, ETimerStatus::Paused);
		}
		else
		{
			// Store time remaining in ExpireTime while paused.
			// Don't do this if the timer is in the pending list.
			const double NewExpireTime = TimerToPause->ExpireTime - InternalTime;
			// Set new status and expire time
			SetTimerStatusAndExpireTime(*TimerToPause, ETimerStatus::Paused, NewExpireTime);
		}
	}
}

void FTimerManager::UnPauseTimer(FTimerHandle InHandle)
{
	// not currently threadsafe
	check(IsInGameThread());

	FTimerData* TimerToUnPause = FindTimer(InHandle);
	if (!TimerToUnPause || TimerToUnPause->Status != ETimerStatus::Paused)
	{
		return;
	}

	// Move it out of paused list and into proper TArray
	if( HasBeenTickedThisFrame() )
	{
		// Convert from time remaining back to a valid ExpireTime
		const double NewExpireTime = TimerToUnPause->ExpireTime + InternalTime;
		SetTimerStatusAndExpireTime(*TimerToUnPause, ETimerStatus::Active, NewExpireTime);
		PushToActiveTimerHeap(InHandle);
	}
	else
	{
		SetTimerStatus(*TimerToUnPause, ETimerStatus::Pending);
		AddToPendingTimerSet(InHandle);
	}

	// remove from paused list
	RemoveFromPausedTimerSet(InHandle);
}

FTimerData::FTimerData()
	: bLoop(false)
	, bMaxOncePerFrame(false)
	, bRequiresDelegate(false)
	, Status(ETimerStatus::Active)
	, LevelCollection(ELevelCollectionType::DynamicSourceLevels)
	, Rate(0)
	, ExpireTime(0)
{}

// ---------------------------------
// Public members
// ---------------------------------

DECLARE_DWORD_COUNTER_STAT(TEXT("TimerManager Heap Size"),STAT_NumHeapEntries,STATGROUP_Game);

void FTimerManager::Tick(float DeltaTime)
{
	AutoRTFM::UnreachableIfClosed("FTimerManager::Tick() cannot be called from the closed");

	SCOPED_NAMED_EVENT(FTimerManager_Tick, FColor::Orange);
	CSV_SCOPED_TIMING_STAT_EXCLUSIVE(TimerManager);

#if DO_TIMEGUARD && 0
	TArray<FTimerUnifiedDelegate> RunTimerDelegates;
	FTimerNameDelegate NameFunction = FTimerNameDelegate::CreateLambda([&] {
			FString ActiveDelegates;
			for ( const FTimerUnifiedDelegate& Descriptor : RunTimerDelegates )
			{
				ActiveDelegates += FString::Printf(TEXT("Delegate %s, "), *Descriptor.ToString() );
			}
			return FString::Printf(TEXT("UWorld::Tick - TimerManager, %s"), *ActiveDelegates);
		});


	// no delegate should take longer then 5ms to run 
	SCOPE_TIME_GUARD_DELEGATE_MS(NameFunction, 5);
#endif	

	// @todo, might need to handle long-running case
	// (e.g. every X seconds, renormalize to InternalTime = 0)

	INC_DWORD_STAT_BY(STAT_NumHeapEntries, ActiveTimerHeap.Num());

	if (HasBeenTickedThisFrame())
	{
		return;
	}

#if UE_ENABLE_TRACKING_TIMER_SOURCES
	if ((TimerSourceList == nullptr) != (GBuildTimerSourceList == 0))
	{
		if (TimerSourceList == nullptr)
		{
			TimerSourceList.Reset(new FTimerSourceList);
			TimerSourceList->OwningGameInstance = OwningGameInstance;
		}
		else
		{
			TimerSourceList.Reset();
		}
	}
#endif

	const double StartTime = FPlatformTime::Seconds();
	bool bDumpTimerLogsThresholdExceeded = false;
	int32 NbExpiredTimers = 0;

	InternalTime += DeltaTime;

	UWorld* const OwningWorld = OwningGameInstance ? OwningGameInstance->GetWorld() : nullptr;

#if UE_ENABLE_DUMPALLTIMERLOGSTHRESHOLD
	// Dump timer info to logs if we have way too many timers active.
	UE_SUPPRESS(LogEngine, Warning,
	{
		if (DumpAllTimerLogsThreshold > 0 && ActiveTimerHeap.Num() > DumpAllTimerLogsThreshold)
		{
			static bool bAlreadyLogged = false;
			if(!bAlreadyLogged)
			{
				bAlreadyLogged = true;
			
				UE_LOG(LogEngine, Warning, TEXT("Number of active Timers (%d) has exceeded DumpAllTimerLogsThreshold (%d)!  Dumping all timer info to log:"), ActiveTimerHeap.Num(), DumpAllTimerLogsThreshold);

				TArray<const FTimerData*> ValidActiveTimers;
				ValidActiveTimers.Reserve(ActiveTimerHeap.Num());
				for (FTimerHandle Handle : ActiveTimerHeap)
				{
					if (const FTimerData* Data = FindTimer(Handle))
					{
						ValidActiveTimers.Add(Data);
					}
				}

				for (const FTimerData* Data : ValidActiveTimers)
				{
					DescribeFTimerDataSafely(*GLog, *Data);
				}
			}
		}
	});
#endif // #if UE_ENABLE_DUMPALLTIMERLOGSTHRESHOLD

	while (ActiveTimerHeap.Num() > 0)
	{
		FTimerHandle TopHandle = ActiveTimerHeap.HeapTop();

		// Test for expired timers
		int32 TopIndex = TopHandle.GetIndex();
		FTimerData* Top = &Timers[TopIndex];

		if (Top->Status == ETimerStatus::ActivePendingRemoval)
		{
			ActiveTimerHeap.HeapPop(TopHandle, FTimerHeapOrder(Timers), EAllowShrinking::No);
			RemoveTimer(TopHandle);
			continue;
		}

		if (InternalTime > Top->ExpireTime)
		{
			// Timer has expired! Fire the delegate, then handle potential looping.

			if (bDumpTimerLogsThresholdExceeded)
			{
				++NbExpiredTimers;
				if (NbExpiredTimers <= MaxExpiredTimersToLog)
				{
					DescribeFTimerDataSafely(*GLog, *Top);
				}
			}

			// Set the relevant level context for this timer
			const int32 LevelCollectionIndex = OwningWorld ? OwningWorld->FindCollectionIndexByType(Top->LevelCollection) : INDEX_NONE;
			
			FScopedLevelCollectionContextSwitch LevelContext(LevelCollectionIndex, OwningWorld);

			// Remove it from the heap and store it while we're executing
			ActiveTimerHeap.HeapPop(CurrentlyExecutingTimer, FTimerHeapOrder(Timers), EAllowShrinking::No);
			Top->Status = ETimerStatus::Executing;

			// Determine how many times the timer may have elapsed (e.g. for large DeltaTime on a short looping timer)
			int32 const CallCount = Top->bLoop ? 
				FMath::TruncToInt( (InternalTime - Top->ExpireTime) / Top->Rate ) + 1
				: 1;

#if UE_ENABLE_TRACKING_TIMER_SOURCES
			if (TimerSourceList.IsValid())
			{
				//@TODO: The actual call count may be less, e.g., if the delegate clears itself during the loop below
				TimerSourceList->AddEntry(*Top, CallCount);
			}
#endif

			// Now call the function
			for (int32 CallIdx=0; CallIdx<CallCount; ++CallIdx)
			{ 
#if DO_TIMEGUARD && 0
				FTimerNameDelegate NameFunction = FTimerNameDelegate::CreateLambda([&] { 
						return FString::Printf(TEXT("FTimerManager slowtick from delegate %s "), *Top->TimerDelegate.ToString());
					});
				// no delegate should take longer then 2ms to run 
				SCOPE_TIME_GUARD_DELEGATE_MS(NameFunction, 2);
#endif
#if DO_TIMEGUARD && 0
				RunTimerDelegates.Add(Top->TimerDelegate);
#endif

				checkf(!WillRemoveTimerAssert(CurrentlyExecutingTimer), TEXT("RemoveTimer(CurrentlyExecutingTimer) - due to fail before Execute()"));
				Top->TimerDelegate.Execute();

				// Update Top pointer, in case it has been invalidated by the Execute call
				Top = FindTimer(CurrentlyExecutingTimer);
				checkf(!Top || !WillRemoveTimerAssert(CurrentlyExecutingTimer), TEXT("RemoveTimer(CurrentlyExecutingTimer) - due to fail after Execute()"));
				if (!Top || Top->Status != ETimerStatus::Executing || Top->bMaxOncePerFrame)
				{
					break;
				}
			}

			if (DumpTimerLogsThreshold > 0.f && !bDumpTimerLogsThresholdExceeded)
			{
				// help us hunt down outliers that cause our timer manager times to spike.  Recommended that users set meaningful DumpTimerLogsThresholds in appropriate ini files if they are seeing spikes in the timer manager.
				const double DeltaT = (FPlatformTime::Seconds() - StartTime) * 1000.f;
				if (DeltaT >= DumpTimerLogsThreshold)
				{
					bDumpTimerLogsThresholdExceeded = true;
                    ++NbExpiredTimers;
					UE_LOG(LogEngine, Log, TEXT("TimerManager's time threshold of %.2fms exceeded with a deltaT of %.4f, dumping current timer data."), DumpTimerLogsThreshold, DeltaT);

					if (Top)
					{
						DescribeFTimerDataSafely(*GLog, *Top);
					}
					else
					{
						UE_LOG(LogEngine, Log, TEXT("There was no timer data for the first timer after exceeding the time threshold!"));
					}
				}
			}

			// test to ensure it didn't get cleared during execution
			if (Top)
			{
				#if UE_WITH_REMOTE_OBJECT_HANDLE
				// IsBound can cause a migration (and we are not inside a transaction).
				// If the Delegate's Target is non-Resident, then we should reschedule and only do IsBound() when it's Resident.
				const bool bForceLoopingTimerReschedule = !IsTimerTargetResident(Top->TimerDelegate);
				#else
				constexpr bool bForceLoopingTimerReschedule = false;
				#endif

				// if timer requires a delegate, make sure it's still validly bound (i.e. the delegate's object didn't get deleted or something)
				if (Top->bLoop && (bForceLoopingTimerReschedule || !Top->bRequiresDelegate || Top->TimerDelegate.IsBound()))
				{
					// Put this timer back on the heap
					Top->ExpireTime += CallCount * Top->Rate;
					Top->Status = ETimerStatus::Active;
					ActiveTimerHeap.HeapPush(CurrentlyExecutingTimer, FTimerHeapOrder(Timers));
				}
				else
				{
					RemoveTimer(CurrentlyExecutingTimer);
				}

				CurrentlyExecutingTimer.Invalidate();
			}
		}
		else
		{
			// no need to go further down the heap, we can be finished
			break;
		}
	}

	if (NbExpiredTimers > MaxExpiredTimersToLog)
	{
		UE_LOG(LogEngine, Log, TEXT("TimerManager's caught %d Timers exceeding the time threshold. Only the first %d were logged."), NbExpiredTimers, MaxExpiredTimersToLog);
	}

	// Timer has been ticked.
	LastTickedFrame = GFrameCounter;

	// If we have any Pending Timers, add them to the Active Queue.
	if( PendingTimerSet.Num() > 0 )
	{
		for (FTimerHandle Handle : PendingTimerSet)
		{
			FTimerData& TimerToActivate = GetTimer(Handle);

			// Convert from time remaining back to a valid ExpireTime
			TimerToActivate.ExpireTime += InternalTime;
			TimerToActivate.Status = ETimerStatus::Active;
			ActiveTimerHeap.HeapPush( Handle, FTimerHeapOrder(Timers) );
		}
		PendingTimerSet.Reset();
	}
}

TStatId FTimerManager::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(FTimerManager, STATGROUP_Tickables);
}

void FTimerManager::SetGameInstance(UGameInstance* InGameInstance)
{
	OwningGameInstance = InGameInstance;

#if UE_ENABLE_TRACKING_TIMER_SOURCES
	if (TimerSourceList.IsValid())
	{
		TimerSourceList->OwningGameInstance = OwningGameInstance;
	}
#endif
}

void FTimerManager::ListTimers() const
{
	// not currently threadsafe
	check(IsInGameThread());

	TArray<const FTimerData*> ValidActiveTimers;
	ValidActiveTimers.Reserve(ActiveTimerHeap.Num());
	for (FTimerHandle Handle : ActiveTimerHeap)
	{
		if (const FTimerData* Data = FindTimer(Handle))
		{
			ValidActiveTimers.Add(Data);
		}
	}

	UE_LOG(LogEngine, Log, TEXT("------- %d Active Timers -------"), ValidActiveTimers.Num());
	for (const FTimerData* Data : ValidActiveTimers)
	{
		check(Data);
		DescribeFTimerDataSafely(*GLog, *Data);
	}

	UE_LOG(LogEngine, Log, TEXT("------- %d Paused Timers -------"), PausedTimerSet.Num());
	for (FTimerHandle Handle : PausedTimerSet)
	{
		const FTimerData& Data = GetTimer(Handle);
		DescribeFTimerDataSafely(*GLog, Data);
	}

	UE_LOG(LogEngine, Log, TEXT("------- %d Pending Timers -------"), PendingTimerSet.Num());
	for (FTimerHandle Handle : PendingTimerSet)
	{
		const FTimerData& Data = GetTimer(Handle);
		DescribeFTimerDataSafely(*GLog, Data);
	}

	UE_LOG(LogEngine, Log, TEXT("------- %d Total Timers -------"), PendingTimerSet.Num() + PausedTimerSet.Num() + ValidActiveTimers.Num());
}

FTimerHandle FTimerManager::AddTimer(FTimerData&& TimerData)
{
	const ETimerStatus Status = TimerData.Status;

	FTimerHandle Handle = TimerData.Handle;

	UE_AUTORTFM_OPEN
	{
		const void* TimerIndicesByObjectKey = TimerData.TimerDelegate.GetBoundObject();
		TimerData.TimerIndicesByObjectKey = TimerIndicesByObjectKey;

		if (Handle.IsValid())
		{
			check(Timers[Handle.GetIndex()].Handle == Handle);
			Timers.EmplaceAt(Handle.GetIndex(), MoveTemp(TimerData));
		}
		else
		{
			int32 Index = Timers.Add(MoveTemp(TimerData));
			Handle = GenerateHandle(Index);
			Timers[Handle.GetIndex()].Handle = Handle;
		}

		if (TimerIndicesByObjectKey)
		{
			TSet<FTimerHandle>& HandleSet = ObjectToTimers.FindOrAdd(TimerIndicesByObjectKey);

			bool bAlreadyExists = false;
			HandleSet.Add(Handle, &bAlreadyExists);
			checkf(!bAlreadyExists, TEXT("A timer with this handle and object has already been added! (%s)"), *GetFTimerDataSafely(TimerData));
		}
	};

	UE_AUTORTFM_ONABORT(this, Handle, Status)
	{
		RemoveTimer(Handle);
	};

	return Handle;
}

void FTimerManager::RemoveTimer(FTimerHandle Handle)
{
	FTimerData Data = MoveTemp(GetTimer(Handle));
	check(Data.Handle == Handle);

	UE_AUTORTFM_OPEN
	{
		// Remove TimerIndicesByObject entry if necessary
		if (const void* TimerIndicesByObjectKey = Data.TimerIndicesByObjectKey)
		{
			TSet<FTimerHandle>* TimersForObject = ObjectToTimers.Find(TimerIndicesByObjectKey);
			checkf(TimersForObject, TEXT("Removed timer was bound to an object which is not tracked by ObjectToTimers! (%s)"), *GetFTimerDataSafely(Data));

			int32 NumRemoved = TimersForObject->Remove(Handle);
			checkf(NumRemoved == 1, TEXT("Removed timer was bound to an object which is not tracked by ObjectToTimers! (%s)"), *GetFTimerDataSafely(Data));

			if (TimersForObject->Num() == 0)
			{
				ObjectToTimers.Remove(TimerIndicesByObjectKey);
			}
		}
	};

	// When in the closed, postpone removal of the timer until the transaction
	// commits. We do this to ensure that the array index is not reused within
	// the transaction.
	// This is done immediately when not transactional.
	UE_AUTORTFM_ONCOMMIT(this, Handle)
	{
		Timers.RemoveAt(Handle.GetIndex());
	};

	// We cannot move the FTimerData into the on-abort handler as
	// AutoRTFM::TTask requires copy-construction due to complexities around
	// closed -> open interop, so as a workaround we need to wrap it with a
	// shared pointer. Not ideal, but only affects the code when used under
	// transactions.
	UE_AUTORTFM_ONABORT(this, Data = MakeShared<FTimerData>(MoveTemp(Data)))
	{
		AddTimer(MoveTemp(Data.Get()));
	};
}

bool FTimerManager::WillRemoveTimerAssert(FTimerHandle Handle) const
{
	const FTimerData& Data = GetTimer(Handle);

	// Remove TimerIndicesByObject entry if necessary
	if (const void* TimerIndicesByObjectKey = Data.TimerIndicesByObjectKey)
	{
		const TSet<FTimerHandle>* TimersForObject = ObjectToTimers.Find(TimerIndicesByObjectKey);
		if (!TimersForObject)
		{
			return true;
		}

		const FTimerHandle* Found = TimersForObject->Find(Handle);
		if (!Found)
		{
			return true;
		}
	}

	return false;
}

FTimerHandle FTimerManager::GenerateHandle(int32 Index)
{
	uint64 NewSerialNumber = ++LastAssignedSerialNumber;
	if (!ensureMsgf(NewSerialNumber != FTimerHandle::MaxSerialNumber, TEXT("Timer serial number has wrapped around!")))
	{
		NewSerialNumber = (uint64)1;
	}

	FTimerHandle Result;
	Result.SetIndexAndSerialNumber(Index, NewSerialNumber);
	return Result;
}

void FTimerManager::PushToActiveTimerHeap(FTimerHandle Handle)
{
	UE_AUTORTFM_ONABORT(this, Handle)
	{
		RemoveFromActiveTimerHeap(Handle);
	};
	UE_AUTORTFM_OPEN
	{
		ActiveTimerHeap.HeapPush(Handle, FTimerHeapOrder(Timers));
	};
}

void FTimerManager::RemoveFromActiveTimerHeap(FTimerHandle Handle)
{
	UE_AUTORTFM_ONABORT(this, Handle)
	{
		PushToActiveTimerHeap(Handle);
	};
	UE_AUTORTFM_OPEN
	{
		int32 IndexIndex = ActiveTimerHeap.Find(Handle);
		check(IndexIndex != INDEX_NONE);
		ActiveTimerHeap.HeapRemoveAt(IndexIndex, FTimerHeapOrder(Timers), EAllowShrinking::No);
	};
}

void FTimerManager::AddToPendingTimerSet(FTimerHandle Handle)
{
	UE_AUTORTFM_ONABORT(this, Handle)
	{
		RemoveFromPendingTimerSet(Handle);
	};
	UE_AUTORTFM_OPEN
	{
		PendingTimerSet.Add(Handle);
	};
}

void FTimerManager::RemoveFromPendingTimerSet(FTimerHandle Handle)
{
	UE_AUTORTFM_ONABORT(this, Handle)
	{
		AddToPendingTimerSet(Handle);
	};
	UE_AUTORTFM_OPEN
	{
		int32 NumRemoved = PendingTimerSet.Remove(Handle);
		check(NumRemoved == 1);
	};
}

void FTimerManager::AddToPausedTimerSet(FTimerHandle Handle)
{
	UE_AUTORTFM_ONABORT(this, Handle)
	{
		RemoveFromPausedTimerSet(Handle);
	};
	UE_AUTORTFM_OPEN
	{
		PausedTimerSet.Add(Handle);
	};
}

void FTimerManager::RemoveFromPausedTimerSet(FTimerHandle Handle)
{
	UE_AUTORTFM_ONABORT(this, Handle)
	{
		AddToPausedTimerSet(Handle);
	};
	UE_AUTORTFM_OPEN
	{
		int32 NumRemoved = PausedTimerSet.Remove(Handle);
		check(NumRemoved == 1);
	};
}

void FTimerManager::SetTimerStatus(FTimerData& Timer, ETimerStatus NewStatus)
{
	UE_AUTORTFM_ONABORT(this, Handle = Timer.Handle, OldStatus = Timer.Status)
	{
		GetTimer(Handle).Status = OldStatus;
	};
	UE_AUTORTFM_OPEN
	{
		Timer.Status = NewStatus;
	};
}

void FTimerManager::SetTimerStatusAndExpireTime(FTimerData& Timer, ETimerStatus NewStatus, double NewExpireTime)
{
	UE_AUTORTFM_ONABORT(this, Handle = Timer.Handle, OldStatus = Timer.Status, OldExpireTime = Timer.ExpireTime)
	{
		FTimerData& Timer = GetTimer(Handle);
		Timer.Status = OldStatus;
		Timer.ExpireTime = OldExpireTime;
	};
	UE_AUTORTFM_OPEN
	{
		Timer.Status = NewStatus;
		Timer.ExpireTime = NewExpireTime;
	};
}

void FTimerManager::InvalidateCurrentlyExecutingTimer()
{
	UE_AUTORTFM_ONABORT(this, Handle = CurrentlyExecutingTimer)
	{
		CurrentlyExecutingTimer = Handle;
	};
	UE_AUTORTFM_OPEN
	{
		CurrentlyExecutingTimer.Invalidate();
	};
}

// Handler for ListTimers console command
static void OnListTimers(UWorld* World)
{
	if(World != nullptr)
	{
		World->GetTimerManager().ListTimers();
	}
}

// Register ListTimers console command, needs a World context
FAutoConsoleCommandWithWorld ListTimersConsoleCommand(
	TEXT("ListTimers"),
	TEXT(""),
	FConsoleCommandWithWorldDelegate::CreateStatic(OnListTimers)
	);
