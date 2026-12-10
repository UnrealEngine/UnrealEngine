// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "HAL/PlatformMath.h"
#include "HAL/PlatformMemory.h"
#include "Misc/CommandLine.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/Parse.h"
#include "Templates/Function.h"
#include "UObject/CookEnums.h"
#include "UObject/NameTypes.h"

#define UE_API COOKER_API

inline constexpr uint32 ExpectedMaxNumPlatforms = 32;

#define REMAPPED_PLUGINS TEXTVIEW("RemappedPlugins")

namespace UE::Cook
{
	struct FPackageData;

	/** A function that is called when a requested package finishes cooking (when successful, failed, or skipped) */
	typedef TUniqueFunction<void(FPackageData*)> FCompletionCallback;

	class FPackageDataSet : public TSet<FPackageData*>
	{
		using TSet<FPackageData*>::TSet;
	};
	template <typename ValueType>
	class TPackageDataMap : public TMap<FPackageData*, ValueType>
	{
		using TMap<FPackageData*, ValueType>::TMap;
	};

	/**
	 * External Requests to the cooker can either by cook requests for a specific file, or arbitrary callbacks that
	 * need to execute within the Scheduler's lock.
	 */
	enum class EExternalRequestType
	{
		None,
		Callback,
		Cook
	};

	/** Return type for functions called reentrantly that can succeed,fail,or be incomplete */
	enum class EPollStatus : uint8
	{
		Success,
		Error,
		Incomplete,
	};

	/** The reasons that a FPackageData can change its state, used for diagnostics and some control flow. */
	enum class EStateChangeReason : uint8
	{
		Completed,
		DoneForNow,
		SaveError,
		RecreateObjectCache,
		CookerShutdown,
		ReassignAbortedPackages,
		Retraction,
		Discovered,
		Requested,
		RequestCluster,
		CoordinatorRequest,
		Loaded,
		Saved,
		CookSuppressed,
		GarbageCollected,
		GeneratorPreGarbageCollected,
		ForceRecook,
		UrgencyUpdated,
	};
	UE_API bool IsTerminalStateChange(EStateChangeReason Reason);
	UE_API const TCHAR* LexToString(EStateChangeReason Reason);

	enum class ESuppressCookReason : uint8
	{
		Invalid, // Used by containers for values not in container, not used in cases for passing between containers
		NotSuppressed,
		AlreadyCooked,
		NeverCook,
		DoesNotExistInWorkspaceDomain,
		ScriptPackage,
		NotInCurrentPlugin,
		Redirected,
		OrphanedGenerated,
		LoadError,
		ValidationError,
		SaveError,
		NotReachableOnTarget,
		CookCanceled,
		MultiprocessAssignmentError,
		RetractedByCoordinator,
		CookFilter,
		NotYetReadyForRequest,
		GeneratedPackageNeedsRequestUpdate,
		AssetManagerRejectedBeforeLoad,
		Count,
		BitCount = FPlatformMath::ConstExprCeilLogTwo(Count),
	};
	UE_API const TCHAR* LexToString(ESuppressCookReason Reason);
	UE_API EStateChangeReason ConvertToStateChangeReason(ESuppressCookReason Reason);

	/** The type of callback for External Requests that needs to be executed within the Scheduler's lock. */
	typedef TUniqueFunction<void()> FSchedulerCallback;

	/** Which phase of cooking a Package is in.  */
	enum class EPackageState : uint8
	{
		/**
		 * The Package is not being operated on by the cooker, and is not in any queues. This is the state both for
		 * packages that have never been requested and for packages that have finished cooking.
		 */
		Idle = 0,
		/**
		 * The Package is in the RequestQueue; it is requested for cooking but has not had any operations performed
		 * on it.
		*/
		Request,
		/**
		 * The Package is in the AssignedToWorkerSet; it has been sent a remote CookWorker for cooking and has not
		 * had any operations performed on it locally.
		 */
		AssignedToWorker,
		/** The Package is in the LoadQueue, in one of multiple substates that handle loading and preloading. */
		Load,
		/** The Package is in the SaveQueue; it has been fully loaded and some target data may have been calculated. */
		SaveActive,
		/**
		 * The Package is in the SaveStalled Set. It might have Saving data, but it has been retracted by the CookCoordinator
		 * and has not yet completed save elsewhere. It will stay in this stalled state until the CookCoordinator reassigns
		 * it back to this worker or reports that its save was completed elsewhere.
		 */
		SaveStalledRetracted,
		/**
		 * The Package is in the SaveStalled Set. We are on the CookCoordinator and the package was previously assigned
		 * locally for saving on the Coordinator, but we retracted it from saving locally and assigned it to a remote
		 * CookWorker. It will stay in this stalled state until the CookCoordinator reassigns it back for local saving or a
		 * worker reports that it finished saving.
		 */
		SaveStalledAssignedToWorker,

		Min = Idle,
		Max = SaveStalledAssignedToWorker,
		/** Number of values in this enum, not a valid value for any EPackageState variable. */
		Count = Max + 1,
		/** Number of bits required to store a valid EPackageState */
		BitCount = FPlatformMath::ConstExprCeilLogTwo(Count),
	};
	UE_API const TCHAR* LexToString(EPackageState State);

	enum class EPackageStateProperty // Bitfield
	{
		None		= 0,
		/** The package is being worked on by the cooker. */
		InProgress	= 0x1,
		/** The package is in one of the loading states and has preload data. */
		Loading		= 0x2,
		/**
		 * The package is in one of the saving states and has access to saving-only data. The UPackage pointer on
		 * the FPackageData is non-null.
		 */
		Saving		= 0x4,
		/** The package is assigned to a remote worker, and here on the coordinator it is in a stalled state. */
		AssignedToWorkerProperty = 0x8,

		Min = InProgress,
		Max = AssignedToWorkerProperty,
	};
	ENUM_CLASS_FLAGS(EPackageStateProperty);

	/**
	 * A substate of EPackageState::Load; it describes the state of the PackagePreloader in PumpLoads.
	 * This state is on the PackagePreloader and not the PackageData, and might be active even while the package
	 * is not in the load state.
	 */
	enum class EPreloaderState : uint8
	{
		Inactive,
		PendingKick,
		ActivePreload,
		ReadyForLoad,
		Count,
	};
	UE_API const TCHAR* LexToString(EPreloaderState State);

	/** SubState when in a Saving state. */
	enum class ESaveSubState : uint8
	{
		StartSave = 0,
		FirstCookedPlatformData_CreateObjectCache,
		FirstCookedPlatformData_CallingBegin,
		FirstCookedPlatformData_CheckForGenerator,
		FirstCookedPlatformData_CheckForGeneratorAfterWaitingForIsLoaded,
		Generation_TryReportGenerationManifest,
		Generation_QueueGeneratedPackages,

		CheckForIsGenerated,

		Generation_PreMoveCookedPlatformData_WaitingForIsLoaded,
		Generation_CallObjectsToMove,
		Generation_BeginCacheObjectsToMove,
		Generation_FinishCacheObjectsToMove,
		Generation_CallPreSave,
		Generation_CallGetPostMoveObjects,

		LastCookedPlatformData_CallingBegin,
		LastCookedPlatformData_WaitingForIsLoaded,

		ReadyForSave,
		Last = ReadyForSave,
		Count = Last + 1,
		/** Number of bits required to store a valid ESaveSubState */
		BitCount = FPlatformMath::ConstExprCeilLogTwo(Count),
	};
	UE_API const TCHAR* LexToString(ESaveSubState State);

	/**
	 * Which of the cooker's two runtime dependency searches a discovered package is an edge of. Every
	 * QueueDiscoveredPackage caller states this explicitly to guarantee that we avoid adding packages to staged
	 * packages in a TargetPlatform cook when the dependency is just a guessed dependency from e.g. an unsolicited
	 * package load. The edgetype is only used when the cooker is running in RequiredReachability mode TargetPlatform;
	 * the other modes use the same edges for both what should be cooked and what should be staged.
	 */
	enum class EDiscoveredEdgeType : uint8
	{
		/**
		 * The package is referenced by the cooked output of its referencer, or is otherwise required by the runtime.
		 * It is queued, and so enters the TargetStaged search and the referenced set.
		 */
		Staged,
		/**
		 * The package may need to be cooked, but the report is not evidence that anything references it at runtime:
		 * a load event, an editor-side list, or a builddependency. ERequiredReachability::TargetPlatform ignore edges
		 * of this type in both the cooked and staged graph search. It ignores them even in the cooked graph search,
		 * because it stops executing the cooked graph search after the initial kick-off cluster that gives it a
		 * big enough batch of work to do. After that seeding cluster it only wants to bother cooking packages that it
		 * plans to stage.
		 */
		Cooked,
	};

	/** How quickly we should push a PackageData through the cook, compared to other PackageDatas. */
	enum class EUrgency : uint8
	{
		Normal = 0,
		High,
		Blocking,

		Min = Normal,
		Max = Blocking,
		Count = Max + 1,
		BitCount = FPlatformMath::ConstExprCeilLogTwo(Count),
	};
	UE_API const TCHAR* LexToString(EUrgency Urgency);

	/**
	 * Which phase the cook is in. CookPhases change the rules for how the Cooker follows dependencies and what steps
	 * it takes to commit packages. CookPhase is different from CookMode: CookMode is constant for the entire process,
	 * while CookPhase can change throughout a single CookSession.
	 */
	enum class ECookPhase : uint8
	{
		/**
		 * Packages are Saved into the TargetPlatform, and the runtime and build dependencies they report are
		 * transitively followed, respectively, to add other packages to the cook or to add CookDependencies to the
		 * oplog. The Saved packages and their Cook Metadata is Committed into the Oplog. Only Cooked (aka
		 * runtime-referenced) packages are committed during this phase.
		 */
		Cook,
		/**
		 * Packages are Loaded but not Saved. The build dependencies they report are transitively followed to add
		 * CookDependencies to the oplog. The Cook Metadata of each package is Committed into the Oplog. Only
		 * non-Cooked packages that are needed as transitive build dependencies of Cooked packages are Committed during
		 * this phase.
		 */
		BuildDependencies,
		Count,
	};
	UE_API const TCHAR* LexToString(ECookPhase Phase);

	/**
	 * Parses RequiredReachability from string and returns whether it succeeded.
	 * Does not modify OutRequiredReachability if parse fails.
	 */
	UE_API bool TryParseRequiredReachability(FStringView Text, ERequiredReachability& OutRequiredReachability);
	UE_API const TCHAR* LexToString(ERequiredReachability RequiredReachability);
	UE_API const TCHAR* GetRequiredReachabilityValidValuesDisplayText();

	/** Used as a helper to timeslice cooker functions. */
	struct FCookerTimer
	{
	public:
		enum EForever
		{
			Forever
		};
		enum ENoWait
		{
			NoWait
		};

		UE_API FCookerTimer(float InTimeSlice);
		UE_API FCookerTimer(EForever);
		UE_API FCookerTimer(ENoWait);

		UE_API float GetTickTimeSlice() const;
		UE_API double GetTickEndTimeSeconds() const;
		UE_API bool IsTickTimeUp() const;
		UE_API bool IsTickTimeUp(double CurrentTimeSeconds) const;
		UE_API double GetTickTimeRemain() const;
		UE_API double GetTickTimeTillNow() const;

		UE_API float GetActionTimeSlice() const;
		UE_API void SetActionTimeSlice(float InTimeSlice);
		UE_API void SetActionStartTime();
		UE_API void SetActionStartTime(double CurrentTimeSeconds);
		UE_API double GetActionEndTimeSeconds() const;
		UE_API bool IsActionTimeUp() const;
		UE_API bool IsActionTimeUp(double CurrentTimeSeconds) const;
		UE_API double GetActionTimeRemain() const;
		UE_API double GetActionTimeTillNow() const;

	public:
		const double TickStartTime;
		double ActionStartTime;
		const float TickTimeSlice;
		float ActionTimeSlice;
	};

	/**
	 * Category for in which session a package was cooked. When cooking a project normally, every cooked package will be
	 * cooked (or incrementally skipped) in the current session. But for DLC packages some packages may have been
	 * previously cooked in the basegame or other DLCs. Whether a package was incrementally skipped does not affect this
	 * category. If not cooked for a different basegame or plugin, incrementally skipped packages are still marked as
	 * cooked in the current session.
	 */
	enum class EWhereCooked : uint8
	{
		/** Cooked in the current session, the default. */
		ThisSession,
		/** Current session is a DLC cook based on a basegame cook, and the package was cooked in the basegame. */
		BaseGame,
		/**
		 * We were instructed by commandline argument to treat these packages as already cooked, without being told
		 * in which other session they were cooked.
		 */
		ExtraReleaseVersionAssets,
		/**
		 * Current session is a DLC plugin-only cook, and the package is in a plugin that the DLC plugin depends on.
		 * The package is expected to be cooked by the cook of that other plugin.
		 */
		PluginDependency,

		Count,
		NumBits = FPlatformMath::ConstExprCeilLogTwo(EWhereCooked::Count),
	};

	/**
	 * Data identifiying a package for fetching Metadata about the package recorded in an earlier cook
	 * (e.g. FIncrementalCookAttachments).
	 */
	struct FPackageIncrementalCookId
	{
		FName PackageName;
		EWhereCooked WhereCooked;
	};

	/* Thread Local Storage access to identify which thread is the SchedulerThread for cooking. */
	UE_API void InitializeTls();
	UE_API bool IsSchedulerThread();
	UE_API void SetIsSchedulerThread(bool bValue);

	/** Report whether commandline/config has disabled use of timeouts throughout the cooker, useful for debugging. */
	UE_API bool IsCookIgnoreTimeouts();

	UE_API TConstArrayView<const TCHAR*> GetCommandLineDelimiterStrs();
	UE_API TConstArrayView<TCHAR> GetCommandLineDelimiterChars();

	constexpr FStringView MPCookTransferRootRelPath(TEXTVIEW("MPCookTransfer"));
	
	/**
		* Parses commandline for -Param or -Param=<1|0|true|false|on|off>.
		* If -Param=<CoercableToBoolValue> is found, bInOutValue is set to the value.
		* Else If -Param is found, bInOutValue is set to true.
		* If multiple occurrences of -Param= are found, the first value is used.
		* If neither -Param nor -Param= is found, bInOutValue is unchanged.
		* OutExists if provided is set to true if either form is present, set to false otherwise.
		*/
	UE_API void ParseBoolParamOrValue(const TCHAR* CommandLine, const TCHAR* ParamNameNoDashOrEquals, bool& bInOutValue,
		bool* bOutExists = nullptr);

	/**
	 * Interprets Token as a bool if it is an integer or one of true|false|on|off|t|f|yes|no (case-insensitive).
	 * Returns false and leaves bOutValue unchanged if Token is not a bool.
	 */
	UE_API bool TryParseBool(FStringView Token, bool& bOutValue);

	template<typename T>
	struct FOneTimeCommandlineReader
	{
		T Value;
		FOneTimeCommandlineReader(const TCHAR* Match)
		{
			FParse::Value(FCommandLine::Get(), Match, Value);
		}
	};
} // namespace UE::Cook

UE_API bool LexTryParseString(FPlatformMemoryStats::EMemoryPressureStatus& OutValue, FStringView Text);
UE_API FString LexToString(FPlatformMemoryStats::EMemoryPressureStatus Value);
UE_API const TCHAR* LexToString(UE::Cook::ECookResult CookResult);

/**
 * Scoped struct to run a function when leaving the scope. The same purpose as ON_SCOPE_EXIT, 
 * but it can also be triggered early.
 */
struct FOnScopeExit
{
public:
	explicit FOnScopeExit(TUniqueFunction<void()>&& InExitFunction)
		:ExitFunction(MoveTemp(InExitFunction))
	{
	}
	~FOnScopeExit()
	{
		ExitEarly();
	}
	void ExitEarly()
	{
		if (ExitFunction)
		{
			ExitFunction();
			ExitFunction.Reset();
		}
	}
	void Abandon()
	{
		ExitFunction.Reset();
	}
private:
	TUniqueFunction<void()> ExitFunction;
};

#undef UE_API
