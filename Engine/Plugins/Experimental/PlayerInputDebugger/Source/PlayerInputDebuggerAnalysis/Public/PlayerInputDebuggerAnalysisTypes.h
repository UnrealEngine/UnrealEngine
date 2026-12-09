// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "InputCoreTypes.h"
#include "PlayerInputDebuggerRecords.h"
#include "UObject/ObjectMacros.h"

#include "PlayerInputDebuggerAnalysisTypes.generated.h"

/** How an event filter treats FInputDebugEventRecord::bReplyHandled. */
UENUM(BlueprintType)
enum class EPlayerInputDebuggerHandledFilter : uint8
{
	Any,
	Handled,
	Unhandled,
};

/**
 * Criteria for FilterEventLog and FilterEventRecords. A record must match
 * every criterion that is set; the defaults match every record. Text criteria
 * are case-insensitive substrings.
 */
USTRUCT(BlueprintType)
struct FPlayerInputDebuggerEventFilter
{
	GENERATED_BODY()

	/** Empty matches every source. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	TArray<EInputDebugEventSource> Sources;

	/** Invalid matches any key. Enhanced Input action records carry no key, so a valid key excludes them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	FKey Key;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	FString ActionName;

	/** Matches HandlerWidgetType or UserWidgetName. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	FString HandlerWidget;

	/** Matches InputComponentName or OwnerName. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	FString InputComponent;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	EPlayerInputDebuggerHandledFilter Handled = EPlayerInputDebuggerHandledFilter::Any;

	/** Inclusive frame number bounds; 0 leaves that end open. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	int64 MinFrameNumber = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	int64 MaxFrameNumber = 0;

	/**
	 * Event log sequence numbers, as used by GetEventLogSince: MinSequence is
	 * inclusive, MaxSequence exclusive, 0 leaves that end open. For
	 * FilterEventRecords they are indices into the given array.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	int64 MinSequence = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	int64 MaxSequence = 0;

	/** Keeps only the newest MaxCount matches; 0 keeps all of them. Older matches are skipped, not deferred to the next poll. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	int32 MaxCount = 0;
};

/** Records matched by FilterEventLog or FilterEventRecords. */
USTRUCT(BlueprintType)
struct FPlayerInputDebuggerEventQueryResult
{
	GENERATED_BODY()

	/** Oldest first. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	TArray<FInputDebugEventRecord> Records;

	/** Sequence number (or array index, for FilterEventRecords) of each entry of Records. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	TArray<int64> Sequences;

	/** Matches before MaxCount was applied. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 TotalMatchCount = 0;

	/**
	 * Sequence past the last record searched; pass it as MinSequence to search
	 * only newer records next time. For FilterEventLog, a MinSequence past the
	 * end of the log (a cursor from an earlier session) searches from the start;
	 * FilterEventRecords matches nothing.
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int64 EndSequence = 0;

	/** Records in the requested sequence range that the log had already trimmed or cleared, so were not searched. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 DroppedCount = 0;
};

/** One action-to-key mapping for UE::PlayerInputDebugger::Analysis::MakeEnhancedInputSnapshot. */
USTRUCT(BlueprintType)
struct FPlayerInputDebuggerActionMapping
{
	GENERATED_BODY()

	/** Matches FInputDebugEventRecord::ActionName of the Player records, e.g. "IA_Jump". */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	FString ActionName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	FKey Key;
};

/** Where a key press ended up, as decided by UE::PlayerInputDebugger::Analysis::TraceKeyRouting. */
UENUM(BlueprintType)
enum class EPlayerInputDebuggerRoutingVerdict : uint8
{
	/** A Slate input pre-processor (IInputProcessor) consumed the press before any widget saw it. */
	ConsumedByPreprocessor,
	/** A widget outside the game viewport handled the press. */
	HandledByWidget,
	/**
	 * A delegate bound to an Enhanced Input action attributed to the key ran.
	 * Records do not carry the trigger event, so this includes Started,
	 * Ongoing and Canceled bindings, not only Triggered.
	 */
	TriggeredAction,
	/** The game viewport handled the press (the key is bound), but no action attributed to the key fired, e.g. its triggers did not complete or it is a legacy binding. */
	ReachedGameNoAction,
	/**
	 * No widget reported handling the press and no attributed action fired. The
	 * game viewport reports unbound keys as unhandled, so this includes keys that
	 * reached the game with no binding as well as keys that reached nothing.
	 */
	Unhandled,
};

/** The records of one frame's press of a key, and where the press ended up. */
USTRUCT(BlueprintType)
struct FPlayerInputDebuggerRoutingChain
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FKey Key;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int64 FrameNumber = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	EPlayerInputDebuggerRoutingVerdict Verdict = EPlayerInputDebuggerRoutingVerdict::Unhandled;

	/** Verdict with the widget, pre-processor or actions involved, e.g. "handled by Slate widget SButton in WBP_Menu (KeyDown)". */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString VerdictText;

	/**
	 * Log order within each group: the key's pre-processor and Slate records and
	 * the focus / navigation / mouse capture records of the same frame, then the
	 * Player records attributed to the key.
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	TArray<FInputDebugEventRecord> Steps;

	/** Sequence number (or array index, for records passed in) of each entry of Steps. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	TArray<int64> StepSequences;

	/** Reasons the chain may have joined the wrong records; empty when the attribution is unambiguous. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	TArray<FString> Ambiguities;
};

USTRUCT(BlueprintType)
struct FPlayerInputDebuggerActionSummary
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString ActionName;

	/** Player records for the action. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 Count = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int64 FirstFrameNumber = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int64 LastFrameNumber = 0;
};

USTRUCT(BlueprintType)
struct FPlayerInputDebuggerKeySummary
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FKey Key;

	/** Routing chains of the key's presses, by verdict. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	TMap<EPlayerInputDebuggerRoutingVerdict, int32> VerdictCounts;
};

/** Counts over a set of event records, see UE::PlayerInputDebugger::Analysis::SummarizeEventRecords. */
USTRUCT(BlueprintType)
struct FPlayerInputDebuggerEventSummary
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 RecordCount = 0;

	/** Zero when RecordCount is zero. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int64 FirstFrameNumber = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int64 LastFrameNumber = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	TMap<EInputDebugEventSource, int32> SourceCounts;

	/** Sorted by action name. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	TArray<FPlayerInputDebuggerActionSummary> Actions;

	/** Handled Slate records outside the game viewport, by "{HandlerWidgetType} in {UserWidgetName}" (or the type alone). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	TMap<FString, int32> HandlerWidgetCounts;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	TMap<FString, int32> PreprocessorCounts;

	/** Player records, by input component. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	TMap<FString, int32> InputComponentCounts;

	/** Every key with a Slate press, sorted by name. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	TArray<FPlayerInputDebuggerKeySummary> Keys;

	/** Keys none of whose presses triggered an action or was handled by the game viewport, sorted by name. Includes unbound keys (see EPlayerInputDebuggerRoutingVerdict::Unhandled). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	TArray<FKey> KeysNeverReachedGame;
};
