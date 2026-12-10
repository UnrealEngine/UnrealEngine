// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM/Defines.h"
#include "Containers/Array.h"
#include "Containers/StringFwd.h"
#include "Containers/UnrealString.h"
#include "CoreDelegates.h"
#include "CoreGlobals.h"
#include "CoreTypes.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformCrt.h"
#include "HAL/PlatformTime.h"
#include "Internationalization/Text.h"
#include "Misc/OutputDevice.h"
#include "Misc/ScopeLock.h"
#include "Misc/SlowTask.h"
#include "Misc/SlowTaskStack.h"
#include "Misc/Guid.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"

#include <atomic>

class FContextSupplier;
class SBuildProgressWidget;
struct FSlowTask;

namespace UE { class FFeedbackContextRouter; }
namespace UE::Core::Private { struct FFeedbackContextRouterState; }

/** A context for displaying modal warning messages. */
class FFeedbackContext
	: public FOutputDevice
{
public:
	CORE_API virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override;
	CORE_API virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category, double Time) override;
	CORE_API virtual void SerializeRecord(const UE::FLogRecord& Record) override;

	/** Ask the user a binary question, returning their answer */
	CORE_API virtual bool YesNof( const FText& Question );
	
	/**
	 * Whether or not the user has canceled out of the progress dialog
	 * (i.e. the ongoing slow task or the last one that ran).
	 * The user cancel flag is reset when starting a new root slow task.
	 */
	virtual bool ReceivedUserCancel() { return false; }
	
	/** Public const access to the current state of the scope stack */
	CORE_API const FSlowTaskStack& GetScopeStack() const;

	DECLARE_EVENT_OneParam(FFeedbackContext, FOnStartSlowTask, const FText& TaskName );
	FOnStartSlowTask& OnStartSlowTask() { return GetState().StartSlowTaskEvent; }

	DECLARE_EVENT_TwoParams(FFeedbackContext, FOnFinalizeSlowTask, const FText& TaskName, double DurationInSeconds);
	FOnFinalizeSlowTask& OnFinalizeSlowTask() { return GetState().FinalizeSlowTaskEvent; }

	DECLARE_EVENT_TwoParams(FFeedbackContext, FOnStartSlowTaskWithGuid, FGuid Guid, const FText& TaskName);
	FOnStartSlowTaskWithGuid& OnStartSlowTaskWithGuid() { return GetState().StartSlowTaskWithGuidEvent; }

	DECLARE_EVENT_TwoParams(FFeedbackContext, FOnFinalizeSlowTaskWithGuid, FGuid Guid, const FText& TaskName);
	FOnFinalizeSlowTaskWithGuid& OnFinalizeSlowTaskWithGuid() { return GetState().FinalizeSlowTaskWithGuidEvent; }

	/**** Legacy API - not deprecated as it's still in heavy use, but superceded by FScopedSlowTask ****/
	CORE_API void BeginSlowTask( const FText& Task, bool ShowProgressDialog, bool bShowCancelButton=false );
	CORE_API void UpdateProgress( int32 Numerator, int32 Denominator );
	CORE_API void StatusUpdate( int32 Numerator, int32 Denominator, const FText& StatusText );
	CORE_API void StatusForceUpdate( int32 Numerator, int32 Denominator, const FText& StatusText );
	CORE_API void EndSlowTask();
	/**** end legacy API ****/

protected:

	/** Called to create a slow task */
	CORE_API virtual void StartSlowTask(const FText& Task, bool bShowCancelButton=false);

	/**  Called to destroy a slow task */
	CORE_API virtual void FinalizeSlowTask();

	/**
	 * Called when some progress has occurred
	 * @param	TotalProgressInterp		[0..1] Value indicating the total progress of the slow task
	 * @param	DisplayMessage			The message to display on the slow task
	 */
	CORE_API virtual void ProgressReported( const float TotalProgressInterp, FText DisplayMessage );

	/** Called to check whether we are playing in editor when starting a slow task */
	CORE_API virtual bool IsPlayingInEditor() const;

	CORE_API ELogVerbosity::Type ResolveVerbosity(ELogVerbosity::Type Verbosity) const;

	CORE_API void FormatLine(FStringBuilderBase& Out, const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category, double Time, ELogVerbosity::Type* OutVerbosity = nullptr) const;
	CORE_API void FormatRecordLine(FStringBuilderBase& Out, const UE::FLogRecord& Record, ELogVerbosity::Type* OutVerbosity = nullptr) const;

public:
	virtual FContextSupplier* GetContext() const { return nullptr; }
	virtual void SetContext(FContextSupplier* InContext) {}

	/** Shows/Closes Special Build Progress dialogs */
	virtual TWeakPtr<class SBuildProgressWidget> ShowBuildProgressWindow() {return TWeakPtr<class SBuildProgressWidget>();}
	virtual void CloseBuildProgressWindow() {}

	/** Promote any logged warnings so that they act as errors */
	bool TreatWarningsAsErrors = false;
	/** Demote any logged errors so that they act as warnings; takes priority over TreatWarningsAsErrors */
	bool TreatErrorsAsWarnings = false;

	CORE_API FFeedbackContext();
	CORE_API virtual ~FFeedbackContext();

	/** Gets warnings history */
	void GetWarnings(TArray<FString>& OutWarnings) const
	{
		FState& State = GetState();
		FScopeLock WarningsAndErrorsLock(&State.WarningsAndErrorsCritical);
		OutWarnings = State.Warnings;
	}
	int32 GetNumWarnings() const
	{
		return GetState().Warnings.Num();
	}

	/** Gets errors history */
	void GetErrors(TArray<FString>& OutErrors) const
	{
		FState& State = GetState();
		FScopeLock WarningsAndErrorsLock(&State.WarningsAndErrorsCritical);
		OutErrors = State.Errors;
	}
	int32 GetNumErrors() const
	{
		return GetState().Errors.Num();
	}

	/** Gets all errors and warnings and clears the history */
	void GetErrorsAndWarningsAndEmpty(TArray<FString>& OutWarningsAndErrors)
	{
		FState& State = GetState();
		FScopeLock WarningsAndErrorsLock(&State.WarningsAndErrorsCritical);
		OutWarningsAndErrors = MoveTemp(State.Errors);
		OutWarningsAndErrors += MoveTemp(State.Warnings);
	}
	/** Clears all history */
	void ClearWarningsAndErrors()
	{
		FState& State = GetState();
		FScopeLock WarningsAndErrorsLock(&State.WarningsAndErrorsCritical);
		State.Errors.Empty();
		State.Warnings.Empty();
	}

private:
	CORE_API void AddToHistory(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category, double Time);
	CORE_API void AddRecordToHistory(const UE::FLogRecord& Record);

	CORE_API FFeedbackContext(const FFeedbackContext&);
	CORE_API FFeedbackContext& operator=(const FFeedbackContext&);

	friend UE::FFeedbackContextRouter;
	friend UE::Core::Private::FFeedbackContextRouterState;

	/**
	 * The slow tasks, history and events of a context.
	 *
	 * A context in use through GWarn uses the state of GWarn in place of its own,
	 * to keep them the same when the context in use is replaced.
	 */
	struct FState
	{
		explicit FState(FFeedbackContext& InOwner)
			: Owner(InOwner)
		{
		}

		/** The context this is the own state of, which is the one that shows its slow tasks */
		FFeedbackContext& Owner;

		/** Warnings history */
		TArray<FString> Warnings;
		/** Errors history */
		TArray<FString> Errors;
		/** Guard for the errors and warnings history */
		FCriticalSection WarningsAndErrorsCritical;

		/** The name of any task we are running */
		FText TaskName;
		double TaskStartTime = 0.0;
		FGuid TaskGuid;

		FOnStartSlowTask StartSlowTaskEvent;
		FOnFinalizeSlowTask FinalizeSlowTaskEvent;
		FOnStartSlowTaskWithGuid StartSlowTaskWithGuidEvent;
		FOnFinalizeSlowTaskWithGuid FinalizeSlowTaskWithGuidEvent;

		/**
		 * Stack of pointers to open feedback scopes. Never null, and shared because the window which shows
		 * the tasks holds on to it and may do so for longer than the context exists.
		 */
		TSharedPtr<FSlowTaskStack> ScopeStack;

		/** The tasks of BeginSlowTask which EndSlowTask has not been called for */
		TArray<TUniquePtr<FSlowTask>> LegacyAPIScopes;
	};

	/**
	 * The state this context uses: the one of GWarn while this is in use through it, or its own.
	 *
	 * Read without the lock which guards replacement. Both states exist for as long as this does, so a thread which
	 * reads this while the context is put in use, or taken out, uses one or the other, and no order is needed.
	 */
	FState& GetState() const
	{
		return *CurrentState.load(std::memory_order_relaxed);
	}

	/** The stack of slow tasks of the own state. Never null. */
	const TSharedPtr<FSlowTaskStack>& GetOwnScopeStack() const
	{
		return OwnState.ScopeStack;
	}

	/** Ends the slow tasks of the own state which are still open, which takes them out of the stack */
	void EndOpenSlowTasks();

	FState OwnState{*this};

	/** Written with the lock which guards replacement held exclusively. See GetState(). */
	std::atomic<FState*> CurrentState = &OwnState;

	/**
	 * Set for good once this has been assigned to GWarn: code which saved the pointer may use this while it is not the
	 * context in use, and expects the state it had. Guarded by the lock which guards replacement.
	 */
	bool bAssignedToGWarn = false;

	/** Whether a FFeedbackContextScope has put this in use. Guarded by the lock which guards replacement. */
	bool bInUseByScope = false;

protected:

	friend FSlowTask;

	/** The stack of slow tasks that this context uses. Never null. */
	const TSharedPtr<FSlowTaskStack>& GetScopeStackSharedPtr() const
	{
		return GetState().Owner.GetOwnScopeStack();
	}

	/** Ask that the UI be updated as a result of the scope stack changing */
	CORE_API void RequestUpdateUI(bool bForceUpdate = false);

	/** Update the UI as a result of the scope stack changing */
	CORE_API void UpdateUI();

	/**
	 * Adds a new warning message to warnings history.
	 * @param InWarning Warning message
	 */
	void AddWarning(const FString& InWarning)
	{
		FState& State = GetState();
		FScopeLock WarningsAndErrorsLock(&State.WarningsAndErrorsCritical);
		State.Warnings.Add(InWarning);
	}
	void AddWarning(FString&& InWarning)
	{
		FState& State = GetState();
		FScopeLock WarningsAndErrorsLock(&State.WarningsAndErrorsCritical);
		State.Warnings.Add(MoveTemp(InWarning));
	}

	/**
	* Adds a new error message to errors history.
	* @param InWarning Error message
	*/
	void AddError(const FString& InError)
	{
		FState& State = GetState();
		FScopeLock WarningsAndErrorsLock(&State.WarningsAndErrorsCritical);
		State.Errors.Add(InError);
	}
	void AddError(FString&& InError)
	{
		FState& State = GetState();
		FScopeLock WarningsAndErrorsLock(&State.WarningsAndErrorsCritical);
		State.Errors.Add(MoveTemp(InError));
	}
};

namespace UE
{

/**
 * A feedback context that routes to other feedback contexts.
 *
 * The context in use is either the global one assigned to GWarn, or the one of the innermost FFeedbackContextScope,
 * from the calling thread if it has one, otherwise for every thread.
 */
class FFeedbackContextRouter final : public FFeedbackContext
{
	struct FPrivateToken { explicit FPrivateToken() = default; };

public:
	explicit FFeedbackContextRouter(FPrivateToken) {}

	FFeedbackContextRouter(const FFeedbackContextRouter&) = delete;
	FFeedbackContextRouter& operator=(const FFeedbackContextRouter&) = delete;

	// FOutputDevice
	CORE_API virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override;
	CORE_API virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category, double Time) override;
	CORE_API virtual void SerializeRecord(const UE::FLogRecord& Record) override;
	CORE_API virtual void Flush() override;
	virtual bool CanBeUsedOnAnyThread() const override { return true; }
	virtual bool CanBeUsedOnMultipleThreads() const override { return true; }

	// FFeedbackContext
	CORE_API virtual bool YesNof(const FText& Question) override;
	CORE_API virtual bool ReceivedUserCancel() override;
	CORE_API virtual FContextSupplier* GetContext() const override;
	CORE_API virtual void SetContext(FContextSupplier* InContext) override;
	CORE_API virtual TWeakPtr<class SBuildProgressWidget> ShowBuildProgressWindow() override;
	CORE_API virtual void CloseBuildProgressWindow() override;

protected:
	CORE_API virtual void StartSlowTask(const FText& Task, bool bShowCancelButton = false) override;
	CORE_API virtual void FinalizeSlowTask() override;
	CORE_API virtual void ProgressReported(const float TotalProgressInterp, FText DisplayMessage) override;
	CORE_API virtual bool IsPlayingInEditor() const override;

private:
	friend Core::Private::FFeedbackContextRouterState;
};

/**
 * Output device which writes to what is beneath a feedback context.
 *
 * Routes to the context that would be in use if the provided context and later contexts had not been pushed,
 * and to GLog if there is context beneath the provided context.
 */
class FOutputDeviceBeneathFeedbackContext final : public FOutputDevice
{
public:
	explicit FOutputDeviceBeneathFeedbackContext(const FFeedbackContext& InContext)
		: Context(&InContext)
	{
	}

	CORE_API virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override;
	CORE_API virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category, double Time) override;
	CORE_API virtual void SerializeRecord(const UE::FLogRecord& Record) override;
	CORE_API virtual void Flush() override;
	virtual bool CanBeUsedOnAnyThread() const override { return true; }
	virtual bool CanBeUsedOnMultipleThreads() const override { return true; }

private:
	const FFeedbackContext* Context;
};

/** Threads on which to apply a FFeedbackContextScope. */
enum class EFeedbackContextThreads : uint8
{
	/** Calling thread only. Takes precedence over the scopes of every thread, whenever they were made. */
	Calling,
	/** Every thread which has no scope of its own. */
	All,
};

/** What a FFeedbackContextScope replaces */
enum class EFeedbackContextReplace : uint8
{
	/** Where lines are written. */
	Output,
	/** Where lines are written, and what asks the questions and shows slow tasks. */
	OutputAndInteraction,
};

/**
 * Replaces the context in use for as long as the scope exists, for the calling thread or for every thread.
 *
 * Scopes nest, and may be destroyed in any order and, when for every thread, on any thread.
 * Destroying a scope which is not the innermost takes it out from under the ones made after it.
 * A context which passes lines on writes them to a FOutputDeviceBeneathFeedbackContext.
 *
 * Creating and destroying a scope waits for the lines being written through GWarn, on every thread,
 * to allow the context to be destroyed once its scope has been.
 * Declare the scope as the last member of a context which puts itself in use.
 *
 * Context is a FFeedbackContext, although only its FOutputDevice functions are used unless it replaces interaction,
 * for as long as code which assigns GWarn directly has to be able to read it back.
 */
class FFeedbackContextScope
{
public:
	/**
	 * @param Context The context to use, which may be null for none. It is in use by one scope at a time.
	 * @param Threads The threads to use it on. Lines logged by other threads, such as the tasks of the calling thread,
	 *                only go to the context of a scope for every thread.
	 * @param Replace Whether the context only takes the lines, or interaction too.
	 */
	AUTORTFM_OPEN CORE_API FFeedbackContextScope(FFeedbackContext* Context, EFeedbackContextThreads Threads,
		EFeedbackContextReplace Replace);

	FFeedbackContextScope(const FFeedbackContextScope&) = delete;
	FFeedbackContextScope& operator=(const FFeedbackContextScope&) = delete;

	/** A scope for the calling thread is destroyed by the thread which created it. */
	AUTORTFM_OPEN CORE_API ~FFeedbackContextScope();

private:
	friend Core::Private::FFeedbackContextRouterState;

	/** The context this scope installed, to detect that GWarn was assigned meanwhile and not restored. */
	FFeedbackContext* Installed = nullptr;
	/** The context in use before this scope; or null for the outermost scope of a thread. */
	FFeedbackContext* Replaced = nullptr;
	FFeedbackContextScope* Outer = nullptr;
	FFeedbackContextScope* Inner = nullptr;
	uint32 ThreadId = 0;
	EFeedbackContextThreads Threads = EFeedbackContextThreads::Calling;
	EFeedbackContextReplace Replace = EFeedbackContextReplace::Output;
};

} // namespace UE
