// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once


#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_8
#include "TraceServices/Model/Frames.h"
#include "UObject/NameTypes.h"
#endif // UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_8

#include "Internationalization/Text.h"
#include "Misc/EnumClassFlags.h"
#include "RewindDebuggerTypes.h"
#include "IRewindDebugger.generated.h"

REWINDDEBUGGERINTERFACE_API DECLARE_LOG_CATEGORY_EXTERN(LogRewindDebugger, Log, All);

namespace TraceServices
{
	class IAnalysisSession;
}

namespace UE::TraceBasedDebuggers
{
	struct FSessionInfo;
}

namespace RewindDebugger
{
	class FRewindDebuggerTrack;
	class FPropertiesTrack;
}
class IGameplayProvider;
struct FObjectInfo;

struct FDebugObjectInfo
{
	FDebugObjectInfo() = default;
	FDebugObjectInfo(const RewindDebugger::FObjectId& Id, const FString& Name)
		: Id(Id)
		, ObjectName(Name)
		, bExpanded(true)
	{
	}

	/** @return Part of the Id representing the UObject */
	uint64 GetUObjectId() const
	{
		return Id.GetMainId();
	}

	RewindDebugger::FObjectId Id;
	FString ObjectName;
	TArray<TSharedPtr<FDebugObjectInfo>> Children;
	bool bExpanded = false;

#if WITH_EDITORONLY_DATA
	UE_DEPRECATED(5.7, "Use ObjectIdentifier instead")
	uint64 ObjectId = 0;
#endif
};

struct FScrubTimeInformation
{
	/** Elapsed simulation/world time */
	double ElapsedTime = 0;
	/** Profiling/Tracing time */
	double ProfileTime = 0;
	/** Scrub Frame Index */
	int64 FrameIndex = 0;
};

UCLASS(MinimalAPI)
class URewindDebuggerTrackContextMenuContext : public UObject
{
	GENERATED_BODY()
public:
	TSharedPtr<FDebugObjectInfo> SelectedObject;
	TArray<FName> TypeHierarchy;
	TSharedPtr<RewindDebugger::FRewindDebuggerTrack> SelectedTrack;
};

class UE_DEPRECATED(5.7, "Use URewindDebuggerTrackContextMenuContext instead") UComponentContextMenuContext : public URewindDebuggerTrackContextMenuContext
{
};

/**
 * Inputs the Rewind Debugger tracks derive their content from,
 * selectable as flags by RewindDebugger::FRewindDebuggerRebuildGate.
 */
enum class ERewindDebuggerInputs : uint8
{
	None = 0,
	/** The trace time tracks show details for. */
	ScrubTime = 1 << 0,
	/** The visible time range of the timeline. */
	ViewRange = 1 << 1,
	/**
	 * The recorded data: the recording grew, analysis completed,
	 * or an extension made new data readable through IRewindDebugger::RequestTracksRefresh.
	 */
	RecordingData = 1 << 2,
	All = ScrubTime | ViewRange | RecordingData,
};
ENUM_CLASS_FLAGS(ERewindDebuggerInputs);

/**
 * Version of each track input, advancing when that input moves.
 * A version left at zero means the implementation does not track that input, so a consumer treats it as moved on every call.
 */
struct FRewindDebuggerInputVersions
{
	uint32 ScrubTime = 0;
	uint32 ViewRange = 0;
	uint32 RecordingData = 0;
};

/**
 * IRewindDebugger
 * Public interface to rewind debugger
 */
class IRewindDebugger
{
public:
	REWINDDEBUGGERINTERFACE_API IRewindDebugger();

	REWINDDEBUGGERINTERFACE_API virtual ~IRewindDebugger();

	/**
	 * Whether a recording can start now.
	 * False while a start request is still connecting, since the recording controls ignore a second start until it reports back,
	 * and while another debugger or editor instance records the session, since a start would replace that recording.
	 */
	virtual bool CanStartRecording() const = 0;

	/** Returns a reason when the local recording has no usable trace transport. Other refusals return empty text. */
	virtual FText GetUnsupportedRecordingTransportReason() const
	{
		return FText::GetEmpty();
	}

	/** Start traces recording if not already started. */
	virtual void StartRecording() const = 0;

	/** Whether a recording that this debugger started can be stopped. */
	virtual bool CanStopRecording() const
	{
		return false;
	}

	/** Stops the recording that this debugger started, if one is running. */
	virtual void StopRecording() const
	{
	}

	/**
	 * Whether a trace file can be opened now.
	 * False during a local recording, while the selected remote session is recording, or while a local or remote start is still connecting.
	 */
	virtual bool CanOpenTrace() const
	{
		return false;
	}

	/**
	 * @param FilePath Full path of the trace file.
	 * @return true when the file opened as the new analysis session. A call refused by CanOpenTrace leaves the current analysis untouched; otherwise it is cleared even when the file fails to open.
	 * Poll the analysis session for completion.
	 */
	virtual bool OpenTrace(const FString& FilePath)
	{
		return false;
	}

	/** Whether there is an analysis session to close or track data to clear. False while the selected analysis session is recording. */
	virtual bool CanClearAnalysis() const
	{
		return false;
	}

	/** Closes the selected analysis session and clears the debugger and track data. */
	virtual void ClearAnalysis()
	{
	}

	/** @return the time the debugger is scrubbed to, in seconds since the capture started (or the recording duration while the game is running) */
	virtual double CurrentTraceTime() const = 0;

	/** @return the time the debugger is scrubbed to, in seconds since the recording started */
	virtual double GetScrubTime() const = 0;

	/** Moves the scrub cursor to Time (seconds since the recording started), clamping to the recording range and disabling auto-scroll-with-recording. */
	virtual void SetScrubTime(double Time) = 0;

	/** Re-centers the visible view range on Time, preserving the current view width. Independent of the scrub cursor. */
	virtual void CenterViewOnTime(double Time) = 0;

	/** @return the current visible range in trace/profiler units (same units as CurrentTraceTime) */
	virtual const TRange<double>& GetCurrentTraceRange() const = 0;

	/** @return the current visible range in Rewind Debugger recording time units */
	virtual const TRange<double>& GetCurrentViewRange() const = 0;

	/**
	 * Returns shared pointer to the selected debug session (PIE or remote).
	 * @return the currently selected debug session
	 */
	virtual TSharedPtr<UE::TraceBasedDebuggers::FSessionInfo> GetSelectedDebugSessionInfo() const = 0;

	/**
	 * Returns pointer to the current analysis sessions for immediate access.
	 * If the goal is to store in a variable for later access then GetAnalysisSessionAsShared should be used instead.
	 * @return the current analysis session
	 * @see GetAnalysisSessionAsShared
	 */
	virtual const TraceServices::IAnalysisSession* GetAnalysisSession() const = 0;

	/**
	 * Returns shared pointer to the current analysis sessions.
	 * @return the current analysis session
	 */
	virtual TSharedPtr<const TraceServices::IAnalysisSession> GetAnalysisSessionAsShared() const = 0;

	/** Whether the selected analysis session was opened from a trace file. */
	virtual bool IsAnalyzingTraceFile() const
	{
		return false;
	}

	/** @return insights id for the root object currently debugged */
	virtual uint64 GetRootObjectId() const = 0;

	UE_DEPRECATED(5.7, "Use GetRootObjectId instead")
	virtual uint64 GetTargetActorId() const final
	{
		return 0; //GetDebuggedObjectId();
	}

	/** @return list of all objects associated to the active tracks */
	virtual TArray<TSharedPtr<FDebugObjectInfo>>& GetDebuggedObjects() = 0;

	UE_DEPRECATED(5.7, "Use GetDebuggedObjects instead")
	virtual TArray<TSharedPtr<FDebugObjectInfo>>& GetDebugComponents() final
	{
		return GetDebuggedObjects();
	}

	/**
	 * Sets the object to display tracks for.
	 * Method will do nothing uf the specified object is already part of the current object hierarchy.
	 * @param ObjectId The Id of the object to debug
	 */
	virtual void SetObjectToDebug(RewindDebugger::FObjectId ObjectId) = 0;

	/** @return Whether the given object id is one of the object currently debugged, or one of its children. */
	virtual bool IsObjectCurrentlyDebugged(uint64 InObjectId) const = 0;

	UE_DEPRECATED(5.7, "Use IsObjectCurrentlyDebugged instead")
	virtual bool IsContainedByDebugComponent(uint64 InObjectId) const final
	{
		return IsObjectCurrentlyDebugged(InObjectId);
	}

	/** @return the currently selected debug object */
	virtual TSharedPtr<FDebugObjectInfo> GetSelectedObject() const = 0;

	/** @return the currently selected track */
	virtual TSharedPtr<RewindDebugger::FRewindDebuggerTrack> GetSelectedTrack() const = 0;

	/** Try selecting the track associated to a given object */
	virtual void SelectTrack(RewindDebugger::FObjectId ObjectId) = 0;

	/** @return position of the root object being debugged (returns true if position is valid) */
	virtual bool GetRootObjectPosition(FVector& OutPosition) const = 0;

	/** Stores position of the root object being debugged */
	virtual void SetRootObjectPosition(const TOptional<FVector>& InPosition) = 0;

	UE_DEPRECATED(5.7, "Use GetRootObjectPosition instead")
	virtual bool GetTargetActorPosition(FVector& OutPosition) const final
	{
		return GetRootObjectPosition(OutPosition);
	}

	/** @return the world that the debugger is replaying in */
	virtual UWorld* GetWorldToVisualize() const = 0;

	/** @return whether the recording is active */
	virtual bool IsRecording() const = 0;

	/** @return Whether the local recording start is still connecting. */
	virtual bool IsStartingRecording() const
	{
		return false;
	}

	/** @return whether a trace file is loaded from disk */
	UE_DEPRECATED(5.8, "Method is no longer used and will be removed.")
	virtual bool IsTraceFileLoaded() const final
	{
		return false;
	}

	/** @return PIE is running and not paused */
	virtual bool IsPIESimulating() const = 0;

	/** @return the length of the current recording */
	virtual double GetRecordingDuration() const = 0;

	/** Refreshes the recording duration from the analysis session for synchronous callers. */
	virtual void RefreshRecordingDuration()
	{
	}

	/**
	 * @return the current version of each track input, which RewindDebugger::FRewindDebuggerRebuildGate
	 * compares to skip rebuilds while a track's inputs hold still.
	 * The default reports no versions, so tracks driven by another implementation of this interface treat every input as moved.
	 */
	virtual FRewindDebuggerInputVersions GetInputVersions() const
	{
		return FRewindDebuggerInputVersions();
	}

	/**
	 * Advances the RecordingData input version so tracks gated on it rebuild on their next update or paint.
	 * For code that makes new debug data readable without the recording growing,
	 * such as an extension resolving assets after analysis completed.
	 * Game thread only.
	 */
	virtual void RequestTracksRefresh()
	{
	}

	/** Opens the Rewind Debugger details panel tab */
	virtual void OpenDetailsPanel() = 0;

	/** @return the object information of the first object inheriting from the specified type in the outer chain of ObjectId */
	template <typename T>
	const FObjectInfo* FindTypedOuterInfo(TNotNull<const IGameplayProvider*> GameplayProvider, uint64 ObjectId) const
	{
		return FindTypedOuterInfo(T::StaticClass(), GameplayProvider, ObjectId);
	}

	/** @return the object information of the first object inheriting from the specified type in the outer chain of ObjectId */
	virtual const FObjectInfo* FindTypedOuterInfo(TNotNull<const UStruct*> Type, TNotNull<const IGameplayProvider*> GameplayProvider, uint64 ObjectId) const = 0;

	UE_DEPRECATED(5.7, "Use FindTypedOuterInfo instead")
	virtual const FObjectInfo* FindOwningActorInfo(const IGameplayProvider* GameplayProvider, uint64 ObjectId) const final
	{
		return nullptr;
	}

	virtual bool ShouldDisplayWorld(uint64 WorldId) = 0;

	/** @return the current IRewindDebugger instance */
	static REWINDDEBUGGERINTERFACE_API IRewindDebugger* Instance();

protected:
	static REWINDDEBUGGERINTERFACE_API IRewindDebugger* InternalInstance;
};
