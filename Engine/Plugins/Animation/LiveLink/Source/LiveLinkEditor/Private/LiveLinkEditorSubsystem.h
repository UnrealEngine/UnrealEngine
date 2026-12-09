// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "Containers/Ticker.h"
#include "EditorSubsystem.h"
#include "ILiveLinkClient.h"
#include "LiveLinkMessageBusFinder.h"
#include "LiveLinkTypes.h"
#include "Misc/QualifiedFrameTime.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/SubclassOf.h"

#include "LiveLinkEditorSubsystem.generated.h"

class FLiveLinkClient;
class ULiveLinkPreset;
class ULiveLinkRole;
class ULiveLinkSourceFactory;
class ULiveLinkSourceSettings;
class ULiveLinkVirtualSubject;

/**
 * Snapshot of what the Live Link panel's Sources list shows for one source. Text fields hold the displayed string, not
 * FText, so the snapshot prints as what the panel shows.
 */
USTRUCT(meta=(PythonType))
struct FLiveLinkSourceInfo
{
	GENERATED_BODY()

	/** Source GUID; the key used by every other source function on ULiveLinkEditorSubsystem. */
	UPROPERTY(meta=(PythonReadOnly))
	FGuid Guid;

	/** Source type as shown in the Sources list (e.g. "Message Bus Source"). */
	UPROPERTY(meta=(PythonReadOnly))
	FString Type;

	/** Machine the source is connected to, as shown in the Sources list. */
	UPROPERTY(meta=(PythonReadOnly))
	FString MachineName;

	/** Status text as shown in the Sources list (e.g. "Active", "Timed out"). */
	UPROPERTY(meta=(PythonReadOnly))
	FString Status;

	/** Tooltip text as shown in the Sources list. */
	UPROPERTY(meta=(PythonReadOnly))
	FString ToolTip;

	/** False once the source has been asked to shut down or has timed out. */
	UPROPERTY(meta=(PythonReadOnly))
	bool bIsValid = false;

	/** True for the virtual-subject source. */
	UPROPERTY(meta=(PythonReadOnly))
	bool bIsVirtualSource = false;

	/** The factory that created the source; null for sources not created through a factory. */
	UPROPERTY(meta=(PythonReadOnly))
	TSubclassOf<ULiveLinkSourceFactory> FactoryClass;

	/** The connection string the factory needs to recreate this source (what a preset stores). */
	UPROPERTY(meta=(PythonReadOnly))
	FString ConnectionString;
};

/** Snapshot of what the Live Link panel's Subjects list shows for one subject. Text fields hold the displayed string. */
USTRUCT(meta=(PythonType))
struct FLiveLinkSubjectInfo
{
	GENERATED_BODY()

	UPROPERTY(meta=(PythonReadOnly))
	FLiveLinkSubjectKey Key;

	/** Role the subject is received as. */
	UPROPERTY(meta=(PythonReadOnly))
	TSubclassOf<ULiveLinkRole> Role;

	/** Role the subject is translated to by its translators; null when none applies. */
	UPROPERTY(meta=(PythonReadOnly))
	TSubclassOf<ULiveLinkRole> TranslatedRole;

	/** Whether frames are arriving, as the panel's status column shows: Connected, or Unresponsive once they stop. */
	UPROPERTY(meta=(PythonReadOnly))
	ELiveLinkSubjectState State = ELiveLinkSubjectState::Unknown;

	UPROPERTY(meta=(PythonReadOnly))
	bool bEnabled = false;

	UPROPERTY(meta=(PythonReadOnly))
	bool bIsVirtualSubject = false;

	UPROPERTY(meta=(PythonReadOnly))
	bool bIsTimeSynchronized = false;

	/** Display name as shown in the Subjects list (may differ from Key.SubjectName when a source overrides it). */
	UPROPERTY(meta=(PythonReadOnly))
	FString DisplayName;

	/** Source name as shown in the Subjects list for this subject. */
	UPROPERTY(meta=(PythonReadOnly))
	FString SourceName;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnLiveLinkEditorSourceChanged, FGuid, SourceGuid);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnLiveLinkEditorSubjectChanged, FLiveLinkSubjectKey, SubjectKey);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnLiveLinkEditorSubjectStateChanged, FLiveLinkSubjectKey, SubjectKey, ELiveLinkSubjectState, NewState);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnLiveLinkEditorSubjectEnabledChanged, FLiveLinkSubjectKey, SubjectKey, bool, bEnabled);

/**
 * Scripting surface for the in-editor Live Link client: what the Live Link panel can do, reachable from Python.
 *
 * Sources are keyed by FGuid and subjects by FLiveLinkSubjectKey, matching ILiveLinkClient. Every function raises a
 * script error (a Python exception) on failure instead of returning a sentinel; the only booleans returned are genuine
 * answers (e.g. "was there a frame to evaluate").
 *
 * Lives in the LiveLinkEditor module so it is available to the editor and to Live Link Hub without shipping in game
 * targets. Functions are PythonCallable only; the Blueprint surface is unchanged.
 */
UCLASS(MinimalAPI)
class ULiveLinkEditorSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin USubsystem interface
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	//~ End USubsystem interface

	// --- Sources ---------------------------------------------------------------------------------------------------

	/** GUIDs of the connected sources, in client order. Virtual-subject sources are excluded unless requested. */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	TArray<FGuid> GetSources(bool bIncludeVirtualSources = false) const;

	/** Everything the Sources list shows for one source. Raises if the GUID is not a connected source. */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	FLiveLinkSourceInfo GetSourceInfo(const FGuid& SourceGuid) const;

	/** GetSourceInfo for every connected source, in client order: the whole Sources list in one call. */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	TArray<FLiveLinkSourceInfo> GetSourceInfos(bool bIncludeVirtualSources = false) const;

	/**
	 * Create and connect a source through its factory, as the panel's "+ Add Source" entries do, but without the
	 * creation dialog. The connection string is factory-specific and is what a Live Link preset stores for the source
	 * (read one back with GetSourceInfo on an existing source of that kind). Raises if the factory refuses the string.
	 */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	FGuid CreateSource(TSubclassOf<ULiveLinkSourceFactory> FactoryClass, const FString& ConnectionString);

	/** Request the source to shut down and remove it, with its subjects. Raises if the GUID is not a connected source. */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	void RemoveSource(const FGuid& SourceGuid);

	/** Remove every source (what "Remove All Sources" and LiveLink.Preset.Clear do). */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	void RemoveAllSources();

	/**
	 * The live settings object of a source (evaluation mode, buffer settings, sync subject...). Edit it with
	 * set_editor_property, then call NotifySourceSettingsChanged so the source picks the change up. Raises if the GUID
	 * is not a connected source.
	 */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	ULiveLinkSourceSettings* GetSourceSettings(const FGuid& SourceGuid) const;

	/**
	 * Tell a source its settings object changed, as the panel's details view does after an edit. PropertyName may be
	 * None to signal a generic change. Raises if the GUID is not a connected source.
	 */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	void NotifySourceSettingsChanged(const FGuid& SourceGuid, FName PropertyName = NAME_None);

	/**
	 * Poll the network for Live Link Message Bus providers (Maya, MotionBuilder, Live Link Face, another UE...).
	 * Completes after DurationSeconds with the providers that answered; await it from Python.
	 */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	UAsyncFunctionResult* FindMessageBusProviders(float DurationSeconds = 0.5f);

	/** Connect to a provider returned by FindMessageBusProviders. Returns the new source's GUID. */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	FGuid ConnectToMessageBusProvider(const FProviderPollResult& Provider);

	// --- Subjects --------------------------------------------------------------------------------------------------

	/**
	 * Everything the Subjects list shows for one subject; its State says whether frames are arriving. Raises if the key
	 * is not a current subject.
	 */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	FLiveLinkSubjectInfo GetSubjectInfo(const FLiveLinkSubjectKey& SubjectKey) const;

	/**
	 * GetSubjectInfo for every subject: the whole Subjects list in one call. Each entry's Key is what the other subject
	 * functions take.
	 */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	TArray<FLiveLinkSubjectInfo> GetSubjectInfos(bool bIncludeDisabledSubjects = false, bool bIncludeVirtualSubjects = true) const;

	/** Subjects that can be evaluated as the given role, directly or through a translator. */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	TArray<FLiveLinkSubjectKey> GetSubjectsSupportingRole(TSubclassOf<ULiveLinkRole> Role, bool bIncludeDisabledSubjects = false, bool bIncludeVirtualSubjects = true) const;

	/** Whether a subject can be evaluated as the given role, directly or through a translator. */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	bool DoesSubjectSupportRole(const FLiveLinkSubjectKey& SubjectKey, TSubclassOf<ULiveLinkRole> Role) const;

	/**
	 * The live settings object of a subject: a ULiveLinkSubjectSettings (pre-processors, interpolation, translators,
	 * remapper, rebroadcast) for a real subject, or the ULiveLinkVirtualSubject itself for a virtual one. Edit it with
	 * set_editor_property, then call NotifySubjectSettingsChanged. Raises if the key is not a current subject.
	 */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	UObject* GetSubjectSettings(const FLiveLinkSubjectKey& SubjectKey) const;

	/**
	 * Tell the client a subject's settings object changed, as the panel's details view does after an edit; virtual
	 * subjects are re-initialized. Raises if the key is not a current subject.
	 */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	void NotifySubjectSettingsChanged(const FLiveLinkSubjectKey& SubjectKey, FName PropertyName = NAME_None);

	/** Remove one subject (real or virtual) without removing its source. Raises if the key is not a current subject. */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	void RemoveSubject(const FLiveLinkSubjectKey& SubjectKey);

	/** Drop a subject's buffered frames so evaluation restarts from fresh data. Raises if the key is not a current subject. */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	void ClearSubjectFrames(const FLiveLinkSubjectKey& SubjectKey);

	/** Drop every subject's buffered frames. */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	void ClearAllSubjectFrames();

	/**
	 * Create a virtual subject under the client's virtual-subject source, as "+ Add Source > Add Virtual Subject" does.
	 * Configure it afterwards through GetSubjectSettings. Raises if the name is None or already a virtual subject, or
	 * if the class is abstract or null.
	 */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	FLiveLinkSubjectKey AddVirtualSubject(FName SubjectName, TSubclassOf<ULiveLinkVirtualSubject> VirtualSubjectClass);

	// --- Frame data ------------------------------------------------------------------------------------------------

	/**
	 * Evaluate the subject's current frame as the given role. Subjects are evaluated by name, as Live Link consumers do;
	 * the client picks the enabled subject when several sources share the name. Returns false when the subject has no
	 * frame to give yet (not an error); raises when the subject does not exist or cannot be evaluated as that role.
	 * From Python this follows the bool-plus-out-params convention: None when there is no frame, else the tuple
	 * (static_data, frame_data). Both are InstancedStructs holding the role's data types (e.g.
	 * LiveLinkTransformStaticData / LiveLinkTransformFrameData); call get_value() on one for the typed struct, e.g.
	 * frame_data.get_value().transform.
	 */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	bool EvaluateFrame(FName SubjectName, TSubclassOf<ULiveLinkRole> Role, FInstancedStruct& OutStaticData, FInstancedStruct& OutFrameData);

	/** As EvaluateFrame, at an engine world time (seconds) instead of the current one. */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	bool EvaluateFrameAtWorldTime(FName SubjectName, TSubclassOf<ULiveLinkRole> Role, double WorldTime, FInstancedStruct& OutStaticData, FInstancedStruct& OutFrameData);

	/** As EvaluateFrame, at a scene time (timecode) instead of the current one. */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	bool EvaluateFrameAtSceneTime(FName SubjectName, TSubclassOf<ULiveLinkRole> Role, const FQualifiedFrameTime& SceneTime, FInstancedStruct& OutStaticData, FInstancedStruct& OutFrameData);

	/**
	 * The subject's static data as received (property names, bone hierarchy...), as an InstancedStruct; call get_value()
	 * for the typed struct. An empty struct means no static data has arrived yet. Raises if the key is not a current
	 * subject.
	 */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	FInstancedStruct GetSubjectStaticData(const FLiveLinkSubjectKey& SubjectKey, bool bGetOverrideData = true) const;

	/** World and scene times of the frames currently buffered for a subject. Raises if the key is not a current subject. */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	TArray<FLiveLinkTime> GetSubjectFrameTimes(const FLiveLinkSubjectKey& SubjectKey) const;

	/** Tick the client now (process received frames) without waiting for the next engine tick; useful headless. */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	void ForceTick();

	/** Whether received frames are waiting to be processed by the next tick. */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	bool HasPendingSubjectFrames() const;

	// --- Presets ---------------------------------------------------------------------------------------------------

	/** The preset the panel's "Save Preset" overwrites and "Revert Changes" returns to; null when none was loaded or saved. */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	ULiveLinkPreset* GetLastSavedPreset() const;

	/** Make a preset the one the panel's "Save Preset" and "Revert Changes" act on. */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	void SetLastSavedPreset(ULiveLinkPreset* Preset);

	/**
	 * Fill a preset from part of the live client: only the given sources and subjects (what BuildFromClient does for
	 * everything). Subjects whose source is not in the list are still included. Raises on an unknown GUID or key.
	 */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	void BuildPresetFromSelection(ULiveLinkPreset* Preset, const TArray<FGuid>& SourceGuids, const TArray<FLiveLinkSubjectKey>& SubjectKeys) const;

	/**
	 * Replace the client's sources and subjects with a preset's and complete once every source reports connected (or
	 * the client gives up). The result's value is true on success. Await it from Python.
	 */
	UFUNCTION(meta=(PythonCallable), Category="LiveLink")
	UAsyncFunctionResult* ApplyPreset(ULiveLinkPreset* Preset);

	// --- Events ----------------------------------------------------------------------------------------------------

	UPROPERTY(BlueprintAssignable, Category="LiveLink")
	FOnLiveLinkEditorSourceChanged OnSourceAdded;

	UPROPERTY(BlueprintAssignable, Category="LiveLink")
	FOnLiveLinkEditorSourceChanged OnSourceRemoved;

	UPROPERTY(BlueprintAssignable, Category="LiveLink")
	FOnLiveLinkEditorSubjectChanged OnSubjectAdded;

	UPROPERTY(BlueprintAssignable, Category="LiveLink")
	FOnLiveLinkEditorSubjectChanged OnSubjectRemoved;

	UPROPERTY(BlueprintAssignable, Category="LiveLink")
	FOnLiveLinkEditorSubjectStateChanged OnSubjectStateChanged;

	UPROPERTY(BlueprintAssignable, Category="LiveLink")
	FOnLiveLinkEditorSubjectEnabledChanged OnSubjectEnabledChanged;

private:
	/** The client, or null (with a script error raised) when the Live Link modular feature is unavailable. */
	FLiveLinkClient* GetClient(const TCHAR* Caller) const;

	/** The client if SourceGuid is a connected source, else null with a script error raised. */
	FLiveLinkClient* GetClientForSource(const TCHAR* Caller, const FGuid& SourceGuid) const;

	/** The client if SubjectKey is a current subject, else null with a script error raised. */
	FLiveLinkClient* GetClientForSubject(const TCHAR* Caller, const FLiveLinkSubjectKey& SubjectKey) const;

	bool EvaluateFrameImpl(const TCHAR* Caller, FName SubjectName, TSubclassOf<ULiveLinkRole> Role, TFunctionRef<bool(FLiveLinkClient&, FLiveLinkSubjectFrameData&)> Evaluate, FInstancedStruct& OutStaticData, FInstancedStruct& OutFrameData);

	void HandleSourceAdded(FGuid SourceGuid);
	void HandleSourceRemoved(FGuid SourceGuid);
	void HandleSubjectAdded(FLiveLinkSubjectKey SubjectKey);
	void HandleSubjectRemoved(FLiveLinkSubjectKey SubjectKey);
	void HandleSubjectStateChanged(FLiveLinkSubjectKey SubjectKey, ELiveLinkSubjectState NewState);
	void HandleSubjectEnabledChanged(FLiveLinkSubjectKey SubjectKey, bool bEnabled);

	FDelegateHandle SourceAddedHandle;
	FDelegateHandle SourceRemovedHandle;
	FDelegateHandle SubjectAddedHandle;
	FDelegateHandle SubjectRemovedHandle;
	FDelegateHandle SubjectStateChangedHandle;
	FDelegateHandle SubjectEnabledChangedHandle;
};

/** Result of ULiveLinkEditorSubsystem::FindMessageBusProviders. */
UCLASS(MinimalAPI, meta=(PythonType))
class ULiveLinkMessageBusProvidersResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	/** Providers that answered the poll. */
	UPROPERTY(meta=(PythonReadOnly))
	TArray<FProviderPollResult> Value;

	bool SetValue(TArray<FProviderPollResult>&& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
	}

	/** Keeps the finder alive for the duration of the poll. */
	UPROPERTY(Transient)
	TObjectPtr<ULiveLinkMessageBusFinder> Finder;

	FTSTicker::FDelegateHandle TickerHandle;
};
