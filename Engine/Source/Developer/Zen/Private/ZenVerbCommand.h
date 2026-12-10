// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Logging/LogMacros.h"
#include "Misc/Optional.h"
#include "Misc/StringBuilder.h"
#include "Serialization/CompactBinary.h"
#include "Templates/Function.h"

namespace UE::Zen
{

DECLARE_LOG_CATEGORY_EXTERN(LogZenServiceInstance, Log, All);

// Disable crashpad for queries to avoid startup cost; launches retain crash diagnostics.
enum class EZenCrashHandler
{
	Disabled,
	Enabled
};

// Global options precede the verb; options after -- belong to zenserver, not zen.
class FZenVerbCommand
{
public:
	// Require an explicit crash-reporting policy per verb.
	FZenVerbCommand(FStringView InVerb, EZenCrashHandler CrashHandler)
	{
		if (CrashHandler == EZenCrashHandler::Disabled)
		{
			Line << TEXTVIEW("--no-sentry ");
		}
		Line << InVerb;
	}

	FZenVerbCommand& Flag(FStringView Name)
	{
		Line << TEXTVIEW(" ") << Name;
		return *this;
	}

	FZenVerbCommand& Option(FStringView Name, FStringView Value)
	{
		Line << TEXTVIEW(" ") << Name << TEXTVIEW(" ") << Value;
		return *this;
	}

	FZenVerbCommand& Option(FStringView Name, int32 Value)
	{
		Line << TEXTVIEW(" ") << Name << TEXTVIEW(" ") << Value;
		return *this;
	}

	// Signed formatting would make high PIDs negative.
	FZenVerbCommand& Option(FStringView Name, uint32 Value)
	{
		Line << TEXTVIEW(" ") << Name << TEXTVIEW(" ") << Value;
		return *this;
	}

	// Embedded quotes would split a path into arguments; record the first so the run helpers refuse the command.
	FZenVerbCommand& PathOption(FStringView Name, FStringView Value)
	{
		int32 QuoteIndex = INDEX_NONE;
		if (InvalidPath.IsEmpty() && Value.FindChar(TEXT('"'), QuoteIndex))
		{
			InvalidPath = FString(Value);
		}
		Line << TEXTVIEW(" ") << Name << TEXTVIEW(" ");
		AppendQuotedPath(Line, Value);
		return *this;
	}

	// Run helpers refuse commands with an unsafe path.
	const FString& GetInvalidPath() const { return InvalidPath; }

	// Append so independently assembled passthrough fragments are retained.
	FZenVerbCommand& Passthrough(FStringView Args)
	{
		if (!Args.IsEmpty())
		{
			if (!PassthroughArgs.IsEmpty())
			{
				PassthroughArgs.AppendChar(TEXT(' '));
			}
			PassthroughArgs.Append(Args);
		}
		return *this;
	}

	FZenVerbCommand& PassthroughPathOption(FStringView Name, FStringView Value)
	{
		int32 QuoteIndex = INDEX_NONE;
		if (InvalidPath.IsEmpty() && Value.FindChar(TEXT('"'), QuoteIndex))
		{
			InvalidPath = FString(Value);
		}
		TStringBuilder<512> Arg;
		Arg << Name << TEXTVIEW(" ");
		AppendQuotedPath(Arg, Value);
		return Passthrough(Arg);
	}

	// Outlast the verb's own timeout; aborting zen can leave its work unobserved.
	FZenVerbCommand& SetBudgetSeconds(double InBudgetSeconds)
	{
		BudgetSeconds = InBudgetSeconds;
		return *this;
	}

	double GetBudgetSeconds() const { return BudgetSeconds; }

	// Lifecycle locks stay held while a mutation completes: no abandon at engine exit. The budget still
	// bounds the wait; a mutation outliving it runs on outside the locks.
	FZenVerbCommand& KeepWaitingAtEngineExit()
	{
		bWaitThroughEngineExit = true;
		return *this;
	}

	bool WaitsThroughEngineExit() const { return bWaitThroughEngineExit; }

	// Polling logs stay Verbose; state-changing actions remain diagnosable at Display.
	FZenVerbCommand& SetQuietLogging()
	{
		bQuietLogging = true;
		return *this;
	}

	bool IsQuietLogging() const { return bQuietLogging; }

	// Keep the result-path option transient so retries do not accumulate it.
	FString ToString(FStringView ExtraPathOptionName = FStringView(), FStringView ExtraPathOptionValue = FStringView()) const
	{
		TStringBuilder<512> Complete;
		Complete << Line;
		if (!ExtraPathOptionName.IsEmpty())
		{
			Complete << TEXTVIEW(" ") << ExtraPathOptionName << TEXTVIEW(" ");
			AppendQuotedPath(Complete, ExtraPathOptionValue);
		}
		if (!PassthroughArgs.IsEmpty())
		{
			Complete << TEXTVIEW(" -- ") << PassthroughArgs;
		}
		return FString(Complete);
	}

private:
	// Windows parsing treats a trailing backslash as an escape for the closing quote.
	static void AppendQuotedPath(TStringBuilder<512>& Out, FStringView Value)
	{
#if !PLATFORM_WINDOWS
		// Unix/Mac launchers treat backslashes as filename characters, not escapes.
		Out << TEXTVIEW("\"") << Value << TEXTVIEW("\"");
#else
		// C: names the drive's current directory; retain the root separator.
		while (Value.Len() > 1 && (Value[Value.Len() - 1] == TEXT('\\') || Value[Value.Len() - 1] == TEXT('/'))
			   && Value[Value.Len() - 2] != TEXT(':'))
		{
			Value.LeftChopInline(1);
		}
		Out << TEXTVIEW("\"") << Value;
		// Double the root's trailing backslash so it cannot escape the closing quote.
		if (!Value.IsEmpty() && Value[Value.Len() - 1] == TEXT('\\'))
		{
			Out << TEXTVIEW("\\");
		}
		Out << TEXTVIEW("\"");
#endif
	}

	TStringBuilder<512> Line;
	FString				PassthroughArgs;
	double				BudgetSeconds = 0.0;
	bool				bWaitThroughEngineExit = false;
	bool				bQuietLogging = false;
	FString				InvalidPath;
};

/**
 * Values follow zen's zenserverexitcode.h and docs/lifecycle.md; unknown codes are failures.
 * InTransition from up means a live starting holder: retry without killing it.
 * From down it means graceful stop timed out; escalation remains the caller's decision.
 */
enum class EZenExitCode : int
{
	Success		 = 0,
	GenericError = 1,
	BadInput	 = 2,	// unparseable flags, contradictory options, an unwritable --output-path
	OutOfMemory	 = 16,
	OutOfDisk	 = 17,
	InTransition = 42,
	AssertFailed = 70,

	// Contention may clear before a fresh launch.
	HttpServerFailed	   = 97,	// listener would not start; a bound port is the usual cause
	InstanceAlreadyRunning = 98,
	LockContention		   = 99,

	// These startup refusals are not resolved by retry.
	SponsorGone		  = 100,
	SponsorRefused	  = 101,
	LockWriteFailed	  = 102,	// Excludes out-of-space failures.
	MutexCreateFailed = 103,

	StateMarkerLost			= 104,
	StateRegistrationFailed = 105,

	Terminated = 111,	// Reported by the watcher, not the terminated server.
};

constexpr int ToZenExitCode(EZenExitCode Code)
{
	return static_cast<int>(Code);
}

// Prefer the result's bRetryable; use exit codes only when no result exists.
constexpr bool IsZenContentionExitCode(int ExitCode)
{
	return ExitCode == ToZenExitCode(EZenExitCode::HttpServerFailed) || ExitCode == ToZenExitCode(EZenExitCode::InstanceAlreadyRunning)
		|| ExitCode == ToZenExitCode(EZenExitCode::LockContention);
}

// Exit status and result availability are independent.
struct FZenVerbOutcome
{
	bool	  bCompleted = false;	// zen ran to completion and its exit code was read
	bool	  bAbandoned = false;	// !bCompleted subset: zen (and anything it spawned) may still be alive
	int		  ReturnCode = -1;
	FCbObject Result;

	// Preserve console diagnostics that structured fields may omit.
	FString ConsoleOutput;

	bool Succeeded() const { return bCompleted && ReturnCode == 0; }

	bool IsInTransition() const { return bCompleted && ReturnCode == ToZenExitCode(EZenExitCode::InTransition); }

	// Gate parsing: absent fields otherwise resemble valid default-valued answers.
	bool HasResult() const { return bHasResult; }

private:
	bool bHasResult = false;
	friend FZenVerbOutcome RunZenVerbForResult(const FString& UtilityPath, const FZenVerbCommand& Command);
};

// Full status schema: zen's docs/lifecycle.md.
struct FZenInstance
{
	uint32		Pid	   = 0;
	uint16		Port   = 0;	 // Effective port; usable only when bReady.
	bool		bReady = false;
	FString		DataPath;	 // Empty for a server without a data directory or an entry.
	FCbObjectId SessionId;	 // Null when unavailable.
};

// Observable states all return exit 0; callers must inspect these fields.
struct FZenStatusReport
{
	TArray<FZenInstance> Instances;
	int32				 Inaccessible = 0;	// --executable matches whose identity could not be verified
	FString				 LockError;			// a live process holds the directory behind an unreadable lock
	FString				 StateError;		// the state table or an --executable scan could not be probed
};

enum class EZenPortQuery : uint8
{
	Found,
	Absent,
	QueryFailed
};

// One `zen down` slice. Alive is exit 42: the holder is still there after the graceful budget.
enum class EZenStopOutcome : uint8
{
	Stopped,
	StillRunning,
	Failed
};

// When a stop may terminate its holder. A holder still starting may be in post-crash maintenance,
// the slowest legitimate phase, so it gets the longer budget before it is treated as hung.
enum class EZenTerminatePolicy : uint8
{
	AfterStopBudget,
	AfterStartupBudget,
	Abandon	 // The holder cannot be re-addressed safely; stop requesting and leave it running.
};

// The holder's phase as its lock file records it; Unknown for a lock written by an older server.
enum class EZenHolderPhase : uint8
{
	Unknown,
	Initializing,
	Running,
	ShuttingDown
};
EZenHolderPhase ParseZenHolderPhase(FUtf8StringView State);

EZenPortQuery InterpretZenPortQuery(const FZenStatusReport& Report, bool bQuerySucceeded, FZenInstance& OutInstance);

// bRunning excludes pending starts/stops; bStarting distinguishes a pending start.
struct FZenServiceStatusResult
{
	bool	bInstalled = false;
	bool	bRunning   = false;
	bool	bStarting  = false;
	uint16	Port	   = 0;
	FString Executable;
	FString CommandLine;
};

// Missing data means unknown identity, not a different directory; check bHasDataPath.
struct FZenUpResult
{
	FString Outcome;	// started | already-running | starting | failed
	bool	bSponsored	 = false;
	bool	bHasDataPath = false;
	bool	bRetryable	 = false;  // the contention group; branch on this, not on the exit code
	uint32	Pid			 = 0;
	uint16	Port		 = 0;  // 0 in every `starting` result
	FString DataPath;
	FCbObjectId SessionId;	// Null in a reconstructed or failed result.
	FString ExitReason;
	// Unset means the service manager could not be queried, not that no service exists.
	TOptional<FZenServiceStatusResult> Service;
	FString							   ServiceError;
	bool							   bServiceStarted = false;	 // the service manager accepted this call's start request
	// A server serving another directory holds the registered service port, so the registration cannot
	// bind it however long it is waited for. Set by the service wait, which never stops it itself.
	TOptional<FZenInstance> ServicePortHolder;

	bool bWaitAbandoned = false;

	bool IsStarting() const { return Outcome == TEXTVIEW("starting"); }
	bool WasReused() const { return Outcome == TEXTVIEW("already-running"); }
	bool WasStarted() const { return Outcome == TEXTVIEW("started"); }
	bool IsUp() const { return WasStarted() || WasReused(); }
};

// Zero keeps the default budget; explicit budgets must outlast the verb's own wait.
// bOutAbandoned distinguishes waits that may leave zen alive from launch/exit-code failures.
// Elevation waits cannot be diagnosed by dumping the unprivileged wrapper; disable bStallDump.
bool RunZenUtility(const FString& UtilityPath,
	const FString&				 CommandLine,
	FString&					 Output,
	int&						 ReturnCode,
	double						 MaxWaitSecondsOverride = 0.0,
	bool*						 bOutAbandoned = nullptr,
	bool						 bQuietLaunchLog = false,
	bool						 bStallDump = true,
	bool						 bWaitThroughEngineExit = false);

bool RunZenUtilityElevated(const FString& UtilityPath, const FString& CommandLine, FString& Output, int& ReturnCode, const FString& PassthroughArgs = TEXT(""), bool* bOutAbandoned = nullptr);

// Custom launch paths must perform the same unsafe-path check as the run helpers.
bool RefuseInvalidPath(const FZenVerbCommand& Command);

FZenVerbOutcome RunZenVerbForExitCode(const FString& UtilityPath, const FZenVerbCommand& Command);

// attach has no result file; down writes one for --data-dir only.
FZenVerbOutcome RunZenVerbForResult(const FString& UtilityPath, const FZenVerbCommand& Command);

FString ZenResultString(FCbFieldView Field);

FZenStatusReport ParseZenStatusReport(const FCbObject& Result);

// Missing installed means query failure; do not interpret it as no registration.
TOptional<FZenServiceStatusResult> ParseZenServiceStatusResult(FCbObjectView Result);

FZenUpResult ParseZenUpResult(const FCbObject& Result);

bool IsSameServiceCommandLine(const FString& RunningCommandLine, const FString& DesiredCommandLine);

enum class ELifecycleLockOutcome : uint8
{
	Acquired,
	EngineExit,
	CallerGaveUp,
	UserCancelled,
	WaitExpired
};

#if WITH_LOW_LEVEL_TESTS
void SetLifecycleLockBudgetForTesting(TOptional<double> BudgetSeconds);
ELifecycleLockOutcome AcquireLifecycleLockForTesting(const TCHAR* Name, double BudgetSeconds,
	TFunctionRef<bool()> ShouldExit, TFunctionRef<bool()> ShouldAbandon);
#endif

struct FLocalServiceStatus
{
	bool   bDataDirInUse = false;
	bool   bReady		 = false;
	bool   bStarting	 = false;
	// Failed queries imply occupancy conservatively, not a known wedged holder.
	bool   bQueryFailed	 = false;
	// Unreadable held locks provide no PID for targeted shutdown.
	bool   bLockUnreadable = false;
	uint32 Pid			 = 0;
	uint16 Port			 = 0;
};
enum class EZenIdentityVerdict : uint8;
EZenIdentityVerdict InterpretZenDataDirIdentity(const FLocalServiceStatus& Holder, uint16 EndpointPort);
FZenUpResult InterpretZenUpServiceOutcome(const FZenVerbOutcome& Outcome);

enum class EDataPathAccess : uint8
{
	Ready,
	Missing,	// The service creates it under its own account.
	NeedsGrant,
	Error
};

// Set/clear hooks only while no initializer is running; empty removes the hook.
#if WITH_LOW_LEVEL_TESTS
// Filters run after real service calls; they do not mock privileged operations.
void SetServiceUpResultFilterForTesting(TFunction<void(FZenUpResult&)> Filter);
// Runs on every successful process-mode `zen up` result after the launch itself happened.
void SetZenUpResultFilterForTesting(TFunction<void(FZenUpResult&)> Filter);
void SetServiceUpInvocationForTesting(TFunction<FZenUpResult(const FZenVerbCommand&)> Invocation,
	double WaitSeconds = 70.0, double CycleSeconds = 5.0);
FZenUpResult RunZenUpServiceForTesting(bool bAllowElevation, TFunctionRef<bool()> ShouldAbandon);
// Answers the service wait's `zen status -p` queries for the registered port.
void SetServicePortQueryForTesting(TFunction<EZenPortQuery(uint16, FZenInstance&)> Query);
bool IsCurrentRegistrationStartingForTesting(const FZenUpResult& Up, bool bVersionOutOfDate,
	bool bSecurityConfigChanged, const FString& DesiredCommandLine);
void SetDataPathAccessFilterForTesting(TFunction<void(EDataPathAccess&)> Filter);
// Runs before each data directory grant, while only the service preparation lock is held.
void SetDataPathGrantHookForTesting(TFunction<void()> Hook);
// Unset restores the program's migration eligibility; tests can reset process-wide state.
void ResetSystemServiceMigrationStateForTesting(TOptional<bool> bEligible);
bool IsSystemServiceMigrationPendingForTesting();
// Keeps HostAuth and the generated key in Section instead of the user's own stored values.
void SetStoredValueSectionForTesting(const FString& Section);
// Unset restores the shipping slice length and force ceiling.
void SetShutdownBudgetsForTesting(TOptional<double> SliceSeconds, TOptional<double> ForceAfterSeconds);
// Replaces each `zen down` slice; every slice's result is read, the first one pins the identity.
void SetZenDownSliceForTesting(TFunction<EZenStopOutcome(const FZenVerbCommand&, FCbObject&)> Slice);
// Stands in for an elevated utility run when it returns a value; unset values run the real utility.
void SetElevatedUtilityFilterForTesting(TFunction<TOptional<bool>(const FString& CommandLine, int& ReturnCode, bool& bAbandoned)> Filter);
#endif

}
