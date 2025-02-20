// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ChaosVDRecording.h"
#include "ChaosVisualDebugger/ChaosVDMemWriterReader.h"
#include "Containers/Array.h"
#include "Containers/Queue.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"
#include "TraceServices/Model/AnalysisSession.h"

class FChaosVDDataProcessorBase;

namespace Chaos::VisualDebugger
{
	class FChaosVDSerializableNameTable;
}

class FChaosVDEngine;
class IChaosVDDataProcessor;

/** Set of flags that control how a solver stage is accessed */
enum class EChaosVDSolverStageAccessorFlags : uint8
{
	None = 0,
	/* If the solver frame has valid stage data but the last stage is closed, create a new stage which will be labeled as non-staged data */
	CreateNewIfClosed = 1 << 0,
	/* If the solver frame does not have any solver stage data, create a new stage which will be labeled as non-staged data */
	CreateNewIfEmpty = 1 << 1 
};
ENUM_CLASS_FLAGS(EChaosVDSolverStageAccessorFlags);

/** Provider class for Chaos VD trace recordings.
 * It stores and handles rebuilt recorded frame data from Trace events
 * dispatched by the Chaos VD Trace analyzer
 */
class FChaosVDTraceProvider : public TraceServices::IProvider, public TraceServices::IEditableProvider, public TSharedFromThis<FChaosVDTraceProvider>
{
public:
	
	static FName ProviderName;

	CHAOSVD_API FChaosVDTraceProvider(TraceServices::IAnalysisSession& InSession);

	/** Creates a CVD recording instances where all the data loaded from the Trace Analisis session will be stored
	 * @param InSessionName Trace session name
	 */
	void CreateRecordingInstanceForSession(const FString& InSessionName);

	void SetExternalRecordingInstanceForSession(const TSharedRef<FChaosVDRecording>& InExternalCVDRecording);

	/** Opens a solver frame entry into the active CVD recording structure
	 * @param InSolverGUID ID of the solver
	 * @param FrameData Solver frame data
	 */
	void StartSolverFrame(const int32 InSolverGUID, FChaosVDSolverFrameData&& FrameData);

	/** Opens a game thread frame entry into the active CVD recording structure
	 * @param InFrameData Solver frame data
	 */
	void StartGameFrame(const TSharedPtr<FChaosVDGameFrameData>& InFrameData);

	/** Returns the current solver frame instance that is open and accepting data
	 * @param InSolverGUID ID of the solver
	 */
	CHAOSVD_API FChaosVDSolverFrameData* GetCurrentSolverFrame(const int32 InSolverGUID);

	/** Returns the game thread frame instance that is open and accepting data */
	CHAOSVD_API TWeakPtr<FChaosVDGameFrameData> GetCurrentGameFrame();

	/** Returns the active CVD recording instance */
	CHAOSVD_API TSharedPtr<FChaosVDRecording> GetRecordingForSession() const;

	/** Registers a CVD data processors. These are used to process raw serialized data from CVD's or custom user extensions
	 * @param InDataProcessor Shared ptr to the CVD Data processor we want to register
	 */
	CHAOSVD_API void RegisterDataProcessor(TSharedPtr<FChaosVDDataProcessorBase> InDataProcessor);

	/** Returns the current open solver stage data for the provided solver ID
	 * @param SolverID ID of the solver
	 * @param Flags Indicating what to do if no solver stage is available
	 */
	CHAOSVD_API FChaosVDFrameStageData* GetCurrentSolverStageDataForCurrentFrame(int32 SolverID, EChaosVDSolverStageAccessorFlags Flags);

private:

	struct FBinaryDataContainer
	{
		explicit FBinaryDataContainer(const int32 InDataID)
			: DataID(InDataID)
		{
		}

		int32 DataID;
		bool bIsReady = false;
		bool bIsCompressed = false;
		uint32 UncompressedSize = 0;
		FString TypeName;
		TArray<uint8> RawData;
	};
	
	TMap<int32,int32>& GetCurrentTickOffsetsBySolverID()
	{
		return CurrentNetworkTickOffsets;
	}
	
	void HandleAnalysisComplete();
	
	FBinaryDataContainer& FindOrAddUnprocessedData(const int32 DataID);
	void RemoveUnprocessedData(const int32 DataID);

	bool ProcessBinaryData(const int32 DataID);

	void DeleteRecordingInstanceForSession();

	void RegisterDefaultDataProcessorsIfNeeded();

	void EnqueueGameFrameForProcessing(const TSharedPtr<FChaosVDGameFrameData>& FrameData);
	void DeQueueGameFrameForProcessing(TSharedPtr<FChaosVDGameFrameData>& OutFrameData);
	
	void CommitProcessedGameFramesToRecording();

	/** Gathers any solver id from solver data that is not fully processed yet but that will be valid for the provided game frame data later on */
	void GetAvailablePendingSolverIDsAtGameFrame(const TSharedRef<FChaosVDGameFrameData>& InProcessedGameFrameData, TArray<int32, TInlineAllocator<16>>& OutSolverIDs);

	FString GenerateFormattedStringListFromSet(const TSet<FString>& StringsSet);

	int32 RemapSolverID(int32 SolverID);

public:
	virtual void BeginEdit() const override{};
	virtual void EndEdit() const override{};
	virtual void EditAccessCheck() const override{};
	
	int32 CHAOSVD_API GetRemappedSolverID(int32 SolverID);
	int32 CHAOSVD_API GetRemappedSolverID_AssumesLocked(int32 SolverID);

	bool DoesOwnRecordingInstance() const
	{
		return !bHasRecordingOverride;
	}

private:
	
	int32 GetCurrentGameThreadTrackID() const
	{
		return RemappedGameThreadTrackID;
	}
	
	void SetCurrentGameThreadTrackID(int32 NewID)
	{
		RemappedGameThreadTrackID = NewID;
	}

	TraceServices::IAnalysisSession& Session;

	TSharedPtr<FChaosVDRecording> InternalRecording;

	TMap<int32, TSharedPtr<FBinaryDataContainer>> UnprocessedDataByID;

	TMap<FStringView, TSharedPtr<FChaosVDDataProcessorBase>> RegisteredDataProcessors;

	TMap<int32, FChaosVDSolverFrameData> CurrentSolverFramesByID;

	TQueue<TSharedPtr<FChaosVDGameFrameData>> CurrentGameFrameQueue;

	TWeakPtr<FChaosVDGameFrameData> CurrentGameFrame = nullptr;

	Chaos::VisualDebugger::FChaosVDArchiveHeader DefaultHeaderData;

	int32 CurrentGameFrameQueueSize = 0;

	bool bDefaultDataProcessorsRegistered = false;

	double StartLastCommitedFrameTimeSeconds = 0.0;

	bool bHasRecordingOverride = false;

	TMap<int32, int32> CurrentNetworkTickOffsets;
	TSortedMap<int32, int32> RemappedSolversIDs;

	int32 RemappedGameThreadTrackID = INDEX_NONE;

	TSet<FString> MissingDataProcessors;
	TSet<FString> TypesFailedToSerialize;

	friend class FChaosVDTraceAnalyzer;
};

