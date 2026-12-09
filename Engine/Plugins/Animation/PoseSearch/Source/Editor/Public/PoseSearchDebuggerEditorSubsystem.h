// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Animation/TrajectoryTypes.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "EditorSubsystem.h"
#include "Math/Quat.h"
#include "Math/Vector.h"
#include "PoseSearch/PoseSearchLibrary.h"
#include "Templates/UniquePtr.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "ToolsetCore/ToolsetRegistration.h"
#include "UObject/NameTypes.h"
#include "PoseSearchDebuggerEditorSubsystem.generated.h"

#define UE_API POSESEARCHEDITOR_API

/**
 * A reason GetSearchCandidates could not return all the details of the candidates of a database. A database with no gaps has the details of
 * every candidate; calling GetSearchCandidates without bIncludeDetails is not a gap.
 */
UENUM(BlueprintType)
enum class EPoseSearchDebuggerDetailsGap : uint8
{
	/** The database could not be loaded, so its candidates have no details. */
	DatabaseNotLoaded,

	/** The search index of the database is still building, so its candidates have no details. Its build is requested; call again once it is built. */
	IndexBuilding,

	/** The search index of the database failed to build, so its candidates have no details. */
	IndexFailed,

	/** The schema of the database changed after the recording, so every channel cost and PCA cost of its candidates is zero. */
	SchemaChanged,

	/**
	 * The pose of at least one candidate is no longer in the database. Its CandidateAssetData entry has the default values, with an AssetIndex
	 * of INDEX_NONE, and its ChannelCosts are empty.
	 */
	PoseNotInDatabase,
};

/** Summary of one Pose Search track of an anim instance: every search with this SearchId recorded in the current Rewind Debugger session. */
USTRUCT(BlueprintType)
struct FPoseSearchDebuggerSearchSummary
{
	GENERATED_BODY()

	/** Identifies the track within its anim instance. Pass it as SearchId to the other functions of the subsystem. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	int32 SearchId = INDEX_NONE;

	/** The name the Rewind Debugger shows for the track: the searched databases, and the roles of a multi-character search. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	FString Name;

	/** Trace time of the first recorded result, in seconds. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	double StartTime = 0.0;

	/** Trace time of the last recorded result, in seconds. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	double EndTime = 0.0;

	/** Number of search results recorded for the track. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	int32 NumResults = 0;
};

/** An anim instance, or another anim context, that recorded motion matching searches. */
USTRUCT(BlueprintType)
struct FPoseSearchDebuggerObject
{
	GENERATED_BODY()

	/** The Rewind Debugger object id. Pass it as AnimInstanceId; it is also the ObjectId of the Rewind Debugger tools. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	int64 AnimInstanceId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	FString ClassName;

	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	FString PathName;

	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	TArray<FPoseSearchDebuggerSearchSummary> Searches;
};

/** The result of one recorded motion matching search. */
USTRUCT(BlueprintType)
struct FPoseSearchDebuggerSearchResult
{
	GENERATED_BODY()

	/** The Rewind Debugger object id of the anim instance that ran the search. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	int64 AnimInstanceId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	int32 SearchId = INDEX_NONE;

	/** Trace time of the search, in seconds. Time parameters of this subsystem use this axis. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	double TraceTime = 0.0;

	/** Recording time of the search: seconds since the recording started. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	float RecordingTime = 0.f;

	/** Cost of the selected pose. MAX_flt when the search found no valid pose, or when the update did not search (ElapsedPoseSearchTime is then above zero). */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	float SearchBestCost = 0.f;

	/** Cost of the best pose an exhaustive search finds, to compare with SearchBestCost. MAX_flt when no exhaustive search ran. Zero unless the game was an editor build with ENABLE_ANIM_DEBUG. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	float SearchBruteForceCost = 0.f;

	/** Position of the best pose in the search structure that ran, to compare a KD-tree or VP-tree search with an exhaustive search. Its meaning depends on the search mode of the database. Zero unless the game was an editor build with ENABLE_ANIM_DEBUG. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	int32 SearchBestPosePos = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	EPoseSearchInterruptMode InterruptMode = EPoseSearchInterruptMode::DoNotInterrupt;

	/** Time since the last search, in seconds. Zero when this update searched; it increases while the search throttle time skips searches. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	float ElapsedPoseSearchTime = 0.f;

	/** Asset time of the selected search result: the time in its animation asset, in seconds, or normalized from 0 to 1 for a blend space. It can differ from the sample time of the selected pose. Zero when the update did not search. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	float AssetPlayerTime = 0.f;

	/** Length of the update that ran the search, in seconds. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	float DeltaTime = 0.f;

	/** Play rate the search wanted for the selected animation asset, as a multiplier: 1 is normal speed. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	float Playrate = 0.f;

	/** Speed of the simulated character, in centimeters per second, averaged over the roles of a multi-character search. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	float SimLinearVelocity = 0.f;

	/** Angular speed of the simulated character, in degrees per second, averaged over the roles of a multi-character search. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	float SimAngularVelocity = 0.f;

	/** Speed of the root motion, in centimeters per second. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	float AnimLinearVelocity = 0.f;

	/** Angular speed of the root motion, in degrees per second. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	float AnimAngularVelocity = 0.f;

	/** Like AnimLinearVelocity, at a play rate of 1, in centimeters per second. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	float AnimLinearVelocityNoTimescale = 0.f;

	/** Like AnimAngularVelocity, at a play rate of 1, in degrees per second. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	float AnimAngularVelocityNoTimescale = 0.f;
};

/** The cost of one feature channel of the schema, part of a candidate cost. */
USTRUCT(BlueprintType)
struct FPoseSearchDebuggerChannelCost
{
	GENERATED_BODY()

	/** The label the Rewind Debugger shows for the channel, for example "Traj" or, for a sub-channel, "Traj_Pos_xy 0.33". */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	FString Channel;

	/** The part of the feature comparison cost that comes from the channel. Lower is better. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	float Cost = 0.f;
};

/** The cost the trace recorded for one candidate of a database in the search, identified by its PoseIndex: the cost, the parts of that cost, and why the search could or could not select the candidate. */
USTRUCT(BlueprintType)
struct FPoseSearchDebuggerSearchCost
{
	GENERATED_BODY()

	/** Index of the pose in its database search index. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	int32 PoseIndex = INDEX_NONE;

	/** Total cost: the feature comparison plus the four cost addends. Lower is better. MAX_flt when the pose was not evaluated. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	float Cost = 0.f;

	/** The part of Cost that comes from the pose's own cost bias in the database: the base cost bias, a ModifyCost notify state, and the looping cost bias. Zero when the game was not an editor build. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	float NotifyCostAddend = 0.f;

	/** The part of Cost that comes from the continuing pose bias. Zero when the game was not an editor build. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	float ContinuingPoseCostAddend = 0.f;

	/** The part of Cost that comes from the continuing interaction bias of a multi-character search. Zero when the game was not an editor build. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	float ContinuingInteractionCostAddend = 0.f;

	/** The part of Cost that comes from the continuing context interaction bias of a multi-character search. Zero when the game was not an editor build. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	float ContinuingContextInteractionCostAddend = 0.f;

	/** Names of the set EPoseCandidateFlags: Valid_* for a pose the search could select, DiscardedBy_* for the reason it could not. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	TArray<FString> PoseCandidateFlags;

	/**
	 * The feature comparison cost of the pose for each channel of the database schema. It is calculated from the traced query and the database
	 * asset as it is now, so it can differ from the cost the game calculated. Empty when GetSearchCandidates is called without bIncludeDetails,
	 * and when the DetailsGaps of the database explain why. Every cost is zero when DetailsGaps contains SchemaChanged.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	TArray<FPoseSearchDebuggerChannelCost> ChannelCosts;
};

/**
 * Data about the animation asset of a candidate in the searched database. The trace does not record this data; it is read from the database
 * asset as it is now, so it can differ from the recording if the database changed after the recording.
 */
USTRUCT(BlueprintType)
struct FPoseSearchDebuggerCandidateAssetData
{
	GENERATED_BODY()

	/** Name of the animation asset that holds the pose. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	FString AssetName;

	/** Object path of the animation asset that holds the pose. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	FString AssetPath;

	/** Index of the animation asset in the database. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	int32 AssetIndex = INDEX_NONE;

	/** Frame of the pose in the animation asset, at the default animation frame rate. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	int32 Frame = 0;

	/** Time of the pose in the animation asset, in seconds, or normalized from 0 to 1 for a blend space. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	float Time = 0.f;

	/** Time of the pose as a fraction of the play length of the animation asset, from 0 to 1. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	float Percentage = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	bool bMirrored = false;

	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	bool bLooping = false;

	/** Blend space parameters of the pose. Zero for an asset that is not a blend space. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	FVector BlendParameters = FVector::ZeroVector;

	/**
	 * Cost of the pose in the principal component space of the database. Zero unless the database uses the PCA KD-tree search mode, and zero when
	 * the DetailsGaps of the database contain SchemaChanged.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	float PCACost = 0.f;
};

/** The candidates the trace recorded for one search in one database. */
USTRUCT(BlueprintType)
struct FPoseSearchDebuggerDatabaseCandidate
{
	GENERATED_BODY()

	/** The Rewind Debugger object id of the database. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	int64 DatabaseId = 0;

	/** Empty when the trace did not record the database object. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	FString DatabaseName;

	/** Object path of the database. Empty when the trace did not record the database object. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	FString DatabasePath;

	/** Sorted by Cost, lowest first. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	TArray<FPoseSearchDebuggerSearchCost> CandidateCosts;

	/**
	 * The asset data of each candidate, in the order of CandidateCosts. Empty when GetSearchCandidates is called without bIncludeDetails, and when
	 * DetailsGaps contains DatabaseNotLoaded, IndexBuilding or IndexFailed. With PoseNotInDatabase, some entries have the default values.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	TArray<FPoseSearchDebuggerCandidateAssetData> CandidateAssetData;

	/** Why some details of the candidates are missing or zero. Empty when every candidate has its details, and when GetSearchCandidates is called without bIncludeDetails. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	TArray<EPoseSearchDebuggerDetailsGap> DetailsGaps;
};

/** A character that took part in a search, and the skeletal mesh component that animates it. */
USTRUCT(BlueprintType)
struct FPoseSearchDebuggerRole
{
	GENERATED_BODY()

	/** The role of the character in a multi-character search. None for a single-character search. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	FName Role;

	/** The Rewind Debugger object id of the skeletal mesh component. Zero when the trace did not record a component for the role. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	int64 SkeletalMeshComponentId = 0;

	/** Empty when the trace did not record the component object. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	FString SkeletalMeshComponentName;

	/** Empty when the trace did not record the component object. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	FString SkeletalMeshComponentPath;
};

/** One recorded pose of a pose history. */
USTRUCT(BlueprintType)
struct FPoseSearchDebuggerPoseHistoryEntry
{
	GENERATED_BODY()

	/** Time of the pose relative to the search, in seconds. Zero is the time of the search, negative is earlier, and positive is a predicted future pose. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	float Time = 0.f;

	/** Component space bone positions, in centimeters, indexed by transform index. Empty when GetPoseHistory is called without bIncludeBones. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	TArray<FVector> Positions;

	/** Component space bone rotations, indexed by transform index. Empty when GetPoseHistory is called without bIncludeBones. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	TArray<FQuat> Rotations;

	/** Component space bone scales, indexed by transform index. Empty when the pose history does not store scales, or when GetPoseHistory is called without bIncludeBones. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	TArray<FVector> Scales;

	/** Curve values, indexed like CurveNames of the pose history. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	TArray<float> CurveValues;
};

/** The pose history and trajectory one role of a search used. */
USTRUCT(BlueprintType)
struct FPoseSearchDebuggerPoseHistory
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	FPoseSearchDebuggerRole Role;

	/**
	 * The skeleton bone index of each recorded bone, by transform index: element N is the bone of Positions[N], Rotations[N] and Scales[N] of every entry.
	 * Empty when the pose history recorded every bone of the skeleton: then the transform index of a bone is its skeleton bone index.
	 * Also empty when GetPoseHistory is called without bIncludeBones.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	TArray<int32> SkeletonBoneIndices;

	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	TArray<FString> CurveNames;

	/** Sorted by Time, earliest first. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	TArray<FPoseSearchDebuggerPoseHistoryEntry> Entries;

	/** World space trajectory. A sample with a negative time is history, zero is the time of the search, and a positive time is prediction. */
	UPROPERTY(BlueprintReadOnly, Category = "PoseSearch|Debugger")
	TArray<FTransformTrajectorySample> Trajectory;
};

/**
 * Reads the motion matching (Pose Search) searches recorded in the current Rewind Debugger session, live or loaded from a trace file.
 *
 * A track is one motion matching query of an anim instance, identified by its SearchId, as a Pose Search track of the Rewind Debugger shows it.
 * The trace records a search result for each update of the track. Usually the update runs a search; when the search throttle time skips it,
 * the result has no selected pose and a SearchBestCost of MAX_flt. Workflow:
 * - ListPoseSearchObjects to find the anim instances that searched and their tracks.
 * - GetSearchResults to find the searches over a time range, for example the searches with a high cost.
 * - GetSearchResult for the search of one track in the game frame at a specific time.
 * - GetSearchCandidates for the candidates the trace recorded for that search.
 * - GetPoseHistory for the poses and trajectory that search compared the candidates against.
 *
 * Time parameters and TraceTime results are trace times in seconds, the time axis of the Rewind Debugger trace range.
 * RecordingTime results are recording times: seconds since the recording started. Pass one to RewindDebuggerToolset's SetScrubTime to show that moment.
 *
 * A function raises a script error prefixed "[Code:Argument]" on invalid input, when no Rewind Debugger session is active,
 * or when the session has no Pose Search data, so Python gets an exception and AI tools get an error result.
 *
 * Every function is both PythonCallable and an MCP tool (AICallable), registered with the toolset registry when it is loaded.
 */
UCLASS(MinimalAPI)
class UPoseSearchDebuggerEditorSubsystem : public UEditorSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

public:
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;

	virtual bool UsesInstanceDispatch() const override
	{
		return true;
	}
	UE_API virtual UObject* ResolveToolDispatchTarget() const override;

	/**
	 * Returns the anim instances that recorded motion matching searches, with a summary of each of their tracks.
	 * The tracks of each anim instance are sorted by SearchId.
	 * @param AnimInstanceId	The Rewind Debugger object id of one anim instance to return, or 0 for every anim instance that recorded searches.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "PoseSearchDebuggerToolset")
	UE_EXPERIMENTAL(6.0, "The Pose Search debugger scripting API is experimental and can change.")
	UE_API TArray<FPoseSearchDebuggerObject> ListPoseSearchObjects(int64 AnimInstanceId = 0) const;

	/**
	 * Returns the recorded search results of an anim instance within [StartTime, EndTime], sorted by TraceTime.
	 * @param AnimInstanceId	An AnimInstanceId from ListPoseSearchObjects.
	 * @param SearchId			A SearchId from ListPoseSearchObjects, or -1 for every track of the anim instance.
	 * @param StartTime			Trace time in seconds. Negative means the start of the session.
	 * @param EndTime			Trace time in seconds. Negative means the end of the session.
	 * @param MinBestCost		Must not be NaN. Results with a SearchBestCost below this are left out. The default, the lowest float, keeps every result.
	 * @param MaxBestCost		Must not be NaN or below MinBestCost. Results with a SearchBestCost above this are left out. The default, MAX_flt, keeps every result.
	 * @param MaxResults		Must be positive. When more results match, the earliest MaxResults results are returned.
	 *							Use NumResults from ListPoseSearchObjects to know the maximum number of results without filtering.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "PoseSearchDebuggerToolset")
	UE_EXPERIMENTAL(6.0, "The Pose Search debugger scripting API is experimental and can change.")
	UE_API TArray<FPoseSearchDebuggerSearchResult> GetSearchResults(
		int64 AnimInstanceId,
		int32 SearchId = -1,
		double StartTime = -1.0,
		double EndTime = -1.0,
		float MinBestCost = -3.402823466e+38f,
		float MaxBestCost = 3.402823466e+38f,
		int32 MaxResults = 200) const;

	/**
	 * Returns the search result of a track of an anim instance in the game frame that contains Time.
	 * Raises a [NotFound:Time] error when the track did not search in that frame. When it searched more than once, the first search is used.
	 * @param AnimInstanceId	An AnimInstanceId from ListPoseSearchObjects.
	 * @param SearchId			A SearchId from ListPoseSearchObjects. Must not be -1.
	 * @param Time				Trace time in seconds. Negative means the current Rewind Debugger scrub time.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "PoseSearchDebuggerToolset")
	UE_EXPERIMENTAL(6.0, "The Pose Search debugger scripting API is experimental and can change.")
	UE_API FPoseSearchDebuggerSearchResult GetSearchResult(int64 AnimInstanceId, int32 SearchId, double Time = -1.0) const;

	/**
	 * Returns the candidates the search of a track of an anim instance considered in the game frame that contains Time, one entry for each database the search requested, in search order.
	 * The trace records, for each database, the Valid_CurrentPose and Valid_ContinuingPose candidates and at most 256 other candidates with the lowest cost,
	 * so a search that compared more poses has fewer candidates here.
	 * A database the search did not evaluate has no candidates. The candidates include the poses the search rejected; their PoseCandidateFlags give the reason.
	 * Raises a [NotFound:Time] error when the track did not search in that frame. When it searched more than once, the first search is used.
	 * @param AnimInstanceId	An AnimInstanceId from ListPoseSearchObjects.
	 * @param SearchId			A SearchId from ListPoseSearchObjects. Must not be -1.
	 * @param Time				Trace time in seconds. Negative means the current Rewind Debugger scrub time.
	 * @param MaxCandidates		Must not be negative. Each database returns at most this many candidates, the lowest cost first, and also its Valid_CurrentPose and Valid_ContinuingPose candidates. Zero returns every recorded candidate.
	 * @param bIncludeDetails	Also return the CandidateAssetData of each database and the ChannelCosts of each candidate: the animation asset and time of each candidate, and its cost for each channel.
	 *							The details are read from the database assets, which are loaded when necessary, so the first call can be slow. The DetailsGaps
	 *							of each database say which details are missing and why; for IndexBuilding, call again once the index is built.
	 * @param bIncludeSubChannelCosts	Also return the cost of each sub-channel in ChannelCosts, for example of each trajectory sample. Used only with bIncludeDetails.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "PoseSearchDebuggerToolset")
	UE_EXPERIMENTAL(6.0, "The Pose Search debugger scripting API is experimental and can change.")
	UE_API TArray<FPoseSearchDebuggerDatabaseCandidate> GetSearchCandidates(
		int64 AnimInstanceId,
		int32 SearchId,
		double Time = -1.0,
		int32 MaxCandidates = 50,
		bool bIncludeDetails = false,
		bool bIncludeSubChannelCosts = false) const;

	/**
	 * Returns the pose histories that the search of a track of an anim instance used in the game frame that contains Time, one for each role.
	 * Raises a [NotFound:Time] error when the track did not search in that frame. When it searched more than once, the first search is used.
	 * @param AnimInstanceId	An AnimInstanceId from ListPoseSearchObjects.
	 * @param SearchId			A SearchId from ListPoseSearchObjects. Must not be -1.
	 * @param Time				Trace time in seconds. Negative means the current Rewind Debugger scrub time.
	 * @param Role				The role to return. None returns every role; a single-character search has only the None role.
	 * @param MaxEntries		Must not be negative. Only the latest MaxEntries entries are returned. Zero returns every entry.
	 * @param bIncludeBones		Return the bone transforms and SkeletonBoneIndices. Without them, the result has only the curves and the trajectory.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "PoseSearchDebuggerToolset")
	UE_EXPERIMENTAL(6.0, "The Pose Search debugger scripting API is experimental and can change.")
	UE_API TArray<FPoseSearchDebuggerPoseHistory> GetPoseHistory(
		int64 AnimInstanceId,
		int32 SearchId,
		double Time = -1.0,
		FName Role = NAME_None,
		int32 MaxEntries = 0,
		bool bIncludeBones = true) const;

private:
	TUniquePtr<UE::Toolset::FToolsetRegistration> ToolsetRegistration;
};

#undef UE_API
