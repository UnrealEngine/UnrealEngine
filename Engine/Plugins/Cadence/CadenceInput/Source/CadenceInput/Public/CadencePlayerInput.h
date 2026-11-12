// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CadenceInputActionInstance.h"
#include "CadencePerfCounters.h"
#include "EnhancedInputComponent.h"
#include "EnhancedPlayerInput.h"
#include "InputAction.h"
#include "InputTriggers.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "CadencePlayerInput.generated.h"

#define UE_API CADENCEINPUT_API

class UInputComponent;
class UWorld;

/**
 * A record of one executed action event delegate.
 */
USTRUCT()
struct FCadenceInputEventRecord
{
	GENERATED_BODY()

	/**
	 * A snapshot of the action instance state at execution time. This is the state that the
	 * listener observed. 
	 */
	UPROPERTY(Transient)
	FCadenceInputActionInstance ActionInstance;

	/** The action of the executed binding. */
	UPROPERTY(Transient)
	TObjectPtr<const UInputAction> Action = nullptr;

	/** The trigger event that caused the binding to execute. */
	ETriggerEvent TriggerEvent = ETriggerEvent::None;

	/**
	 * The handle of the executed binding (FInputBindingHandle::GetHandle). Clone keeps the
	 * handle. 
	 * 
	 * Use this to validate on resim if a binding still exists, and skip if it does not.
	 */
	uint32 BindingHandle = 0;

	/** The input component that held the binding at execution time. */
	TWeakObjectPtr<const UInputComponent> InputComponent;

	/**
	 * A clone of the executed binding, kept for replay. The clone holds the delegate as a weak
	 * reference. If the listener object is destroyed, a replay of this clone does nothing. It
	 * does not access freed memory.
	 */
	TSharedPtr<const FEnhancedInputActionEventBinding> Binding;
};

/** All action event delegates that executed on one Cadence simulation frame, in execution order. */
USTRUCT()
struct FCadenceInputFrameRecord
{
	GENERATED_BODY()

	/** The Cadence simulation frame on which these delegates executed. */
	uint64 CadenceFrame = 0;

	/** The executed delegates, in the order in which the firing pass dispatched them. */
	UPROPERTY(Transient)
	TArray<FCadenceInputEventRecord> Events;
};

class UCadencePlayerInput;

/** Fired around each recorded input dispatch, with the frame being recorded; never during a resimulation. */
DECLARE_MULTICAST_DELEGATE_TwoParams(FCadenceInputDispatchDelegate, const UCadencePlayerInput& /*PlayerInput*/, uint64 /*CadenceFrame*/);

/** Resolves the frame that keys a world's new records; unbound, the world's simulation frame keys them. */
DECLARE_DELEGATE_RetVal_OneParam(uint64, FCadenceInputFrameKeyDelegate, const UWorld* /*World*/);

/**
 * A UEnhancedPlayerInput subclass for network resimulation and rollback. It records each enhanced
 * input action event delegate that executes while it processes input. It groups the records by
 * Cadence simulation frame. It can execute the recorded delegates again, in order.
 *
 * There are two ways to adopt this class. Both need no other code:
 * - For the full project: set the DefaultPlayerInputClass of the project (UInputSettings) to this
 *   class, or derive the input class of the game from it. The input of each player is then recorded.
 * - For one player controller: set APlayerController::OverridePlayerInputClass to this class.
 *
 * The resimulation driver (Cadence) makes these calls:
 * - BeginResimulation.
 * - ResimulateFrame for each replayed frame, or ResimulateFramesFrom for a batch.
 * - EndResimulation.
 * 
 * The class does not record during a resimulation.
 *
 * Limits of version 0 (V0):
 * - The class does not track the binding lifetime. A replay dispatches the recorded clone also
 *   when the listener removed the binding after the recorded frame. A replay does not include a
 *   binding that was added after the recorded frame. Each record keeps BindingHandle for the
 *   version 2 (V2) solution.
 * - The class only records enhanced action event delegates. It does not record legacy action or
 *   axis bindings, action value bindings (polled values), or debug key bindings.
 */
UCLASS(MinimalAPI, config = Input, transient)
class UCadencePlayerInput : public UEnhancedPlayerInput
{
	GENERATED_BODY()

public:

	//~ Begin UPlayerInput interface
	UE_API virtual void ProcessInputStack(const TArray<UInputComponent*>& InputComponentStack, const float DeltaTime, const bool bGamePaused) override;
	//~ End UPlayerInput interface

	/** Returns the Cadence simulation frame that receives new records. */
	UE_API uint64 GetCurrentCadenceFrame() const;

	/** The resimulation driver sets this while it runs and clears it when it stops. Clearing it drops the record. With CadenceInput.RecordOnlyWhileActive, nothing is recorded while it is clear. */
	UE_API void SetRecordingActive(bool bActive);

	/** True when the input stack records its frames (CadenceInput.EnableRecording, and the driver is running or CadenceInput.RecordOnlyWhileActive is off). */
	UE_API bool IsRecordingEnabled() const;

	/** Broadcast before a recorded dispatch executes any delegate, so a listener can snapshot what they are about to change. */
	static UE_API FCadenceInputDispatchDelegate& OnBeginInputDispatch();

	/** Broadcast after a recorded dispatch, while the frame's writes are still pending, so a listener can see what the executed delegates changed. */
	static UE_API FCadenceInputDispatchDelegate& OnEndInputDispatch();

	/** The frame key source a resimulation driver binds when its slot numbering is not the world's simulation frame. */
	static UE_API FCadenceInputFrameKeyDelegate& OnResolveFrameKey();

	/** Default of CadenceInput.MaxRecordedFrames; Cadence checks at compile time that it covers its own history depth. */
	static constexpr int32 DefaultMaxRecordedFrames = 256;

	/** The record buffer depth in force (CadenceInput.MaxRecordedFrames, at least 1). */
	static UE_API int32 GetMaxRecordedFrames();

	/** The counters the Record phase times into while Owner lives; the Cadence driver sets them. */
	UE_API void SetPerfCounters(const UObject* Owner, UE::Cadence::FCadencePerfCounters* Counters);

	/** Adds the bytes the record buffer holds. */
	UE_API void GetMemoryFootprint(UE::Cadence::FCadenceMemoryFootprint& OutFootprint) const;

	/**
	 * Starts a resimulation pass. The class does not record until EndResimulation. Call this
	 * before the rewind. Then call ResimulateFrame for each replayed frame.
	 */
	UE_API void BeginResimulation();

	/**
	 * Executes each recorded delegate of the given frame again, in the original execution order.
	 * You can call this in a BeginResimulation and EndResimulation pass, or alone. In both cases,
	 * the call stops the record function for its own scope.
	 *
	 * @return true if the frame is in the buffer. An idle frame with zero events also returns
	 *         true: the record exists and shows that no delegate executed. Returns false if the
	 *         frame was not recorded, or if a trim removed it.
	 */
	UE_API bool ResimulateFrame(uint64 CadenceFrame);

	/** ResimulateFrame that executes only the recorded delegates Filter accepts, e.g. those bound on the controller's own input components. */
	UE_API bool ResimulateFrame(uint64 CadenceFrame, TFunctionRef<bool(const FCadenceInputEventRecord&)> Filter);

	/**
	 * Executes the recorded delegates of FirstFrame..LastFrame as one dispatch, each binding once, as a server frame spanning those
	 * frames would have fired them: every edge (Started, Completed, Canceled) the frames hold with its recorded value, a level
	 * (Triggered, Ongoing) with the mean value of the recorded frames weighted by FrameWeights (a frame's dt, zero included; a frame
	 * without a record is left out, a recorded frame without the binding's event weighs as zero level, a frame's repeated level event
	 * counts once with its last value), an amount IsCumulative accepts summed, a button held whole. Bindings fire in the order they
	 * were first recorded.
	 * The caller keeps a press or a release at the first frame of a range. Returns true when any frame of the range is in the buffer.
	 */
	UE_API bool ResimulateFrames(uint64 FirstFrame, uint64 LastFrame, TConstArrayView<double> FrameWeights, TFunctionRef<bool(const FCadenceInputEventRecord&)> Filter, TFunctionRef<bool(const UInputAction*)> IsCumulative);

	/**
	 * Replays each buffered frame with CadenceFrame >= FirstCadenceFrame, with the oldest frame
	 * first. Use this when a resimulation runs all frames from the rewind point to the present.
	 *
	 * @return the number of replayed frames.
	 */
	UE_API int32 ResimulateFramesFrom(uint64 FirstCadenceFrame);

	/** Ends a resimulation pass. The class records again after this call. */
	UE_API void EndResimulation();

	/** Returns true during a resimulation pass or during a standalone ResimulateFrame call. */
	bool IsResimulating() const
	{
		return bIsResimulating;
	}

	/** Gets the inclusive frame range of the buffer. @return false if the buffer is empty. */
	UE_API bool GetRecordedFrameRange(uint64& OutOldestFrame, uint64& OutNewestFrame) const;

	/** Returns a read-only view of the buffered frames, with the oldest frame first. */
	const TArray<FCadenceInputFrameRecord>& GetRecordedFrames() const
	{
		return RecordedFrames;
	}

	/** Removes each buffered frame that is older than the given frame. Cadence calls this when its rewind window moves forward. */
	UE_API void TrimRecordedFramesBefore(uint64 CadenceFrame);

	/** Removes all buffered frames. Use this when the frame timeline restarts, for example for a new match. */
	UE_API void ResetRecordedFrames();

	/** Makes the frame's level events (Triggered, Ongoing) of Action match TriggerEventMask and replay Value, as an authority applied them; edges stay as recorded, values included; a missing level event is copied from the newest earlier frame that has one, in firing order; returns true if the frame changed. */
	UE_API bool PatchRecordedFrame(uint64 CadenceFrame, const UInputAction* Action, const FInputActionValue& Value, ETriggerEvent TriggerEventMask);

protected:

	//~ Begin UEnhancedPlayerInput interface
	UE_API virtual void OnActionEventDelegateExecuted(UInputComponent* InputComponent, const FEnhancedInputActionEventBinding& Binding, const FInputActionInstance& ActionData) override;
	//~ End UEnhancedPlayerInput interface

private:

	/** Opens the record for the given frame, or enters it again. Resets the buffer if the timeline moved backwards. */
	void BeginFrameRecord(uint64 CadenceFrame);

	/** Closes the current frame record and applies the buffer limit. */
	void EndFrameRecord();

	const FCadenceInputFrameRecord* FindFrameRecord(uint64 CadenceFrame) const;

	void ReplayFrameRecord(const FCadenceInputFrameRecord& FrameRecord, TFunctionRef<bool(const FCadenceInputEventRecord&)> Filter);

	/** The buffered frames, with the oldest frame first. CadenceInput.MaxRecordedFrames limits the count. */
	UPROPERTY(Transient)
	TArray<FCadenceInputFrameRecord> RecordedFrames;

	/** True between BeginFrameRecord and EndFrameRecord, while the class must record executed delegates. */
	bool bIsRecordingFrame = false;

	/** True during a resimulation pass. The class does not record then, so a replay cannot add records. */
	bool bIsResimulating = false;

	/** True while a resimulation driver runs (SetRecordingActive). */
	bool bRecordingActive = false;

	/** See SetPerfCounters; the pointer is only read while the owner lives. */
	TWeakObjectPtr<const UObject> PerfCountersOwner;
	UE::Cadence::FCadencePerfCounters* PerfCounters = nullptr;

	UE::Cadence::FCadencePerfCounters* ActivePerfCounters() const
	{
		return PerfCountersOwner.IsValid() ? PerfCounters : nullptr;
	}
};

#undef UE_API
