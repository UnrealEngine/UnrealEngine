// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/BitArray.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Containers/ContainersFwd.h"
#include "Containers/Set.h"
#include "Containers/StringFwd.h"
#include "Containers/UnrealString.h"
#include "HAL/Event.h"
#include "HAL/Platform.h"
#include "HAL/PlatformCrt.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/MpscQueue.h"
#include "Containers/RingBuffer.h"
#include "Cooker/CookPackageArtifacts.h"
#include "Cooker/CookTypes.h"
#include "Cooker/TypedBlockAllocator.h"
#include "HAL/CriticalSection.h"
#include "Templates/UniquePtr.h"
#include "UObject/ICookInfo.h"
#include "UObject/NameTypes.h"

#include <atomic>

class FAssetPackageData;
class IAssetRegistry;
class ICookedPackageWriter;
class ITargetPlatform;
namespace UE::Cook { class FCookDirector; }
namespace UE::Cook { class FPackageArtifacts; }
namespace UE::Cook { class FRequestQueue; }
namespace UE::Cook { enum class EIncrementallyModifiedReason : uint8; }
namespace UE::Cook { enum class EReachability : uint8; }
namespace UE::Cook { struct FDiscoveryQueueElement; }
namespace UE::Cook { struct FFilePlatformRequest; }
namespace UE::Cook { struct FIncrementallyModifiedContext; }
namespace UE::Cook { struct FPackageData; }
namespace UE::Cook { struct FPackageDatas; }
namespace UE::Cook { struct FPackagePlatformData; }
namespace UE::Cook { struct FPackageTracker; }

namespace UE::Cook
{

/**
 * A group of external requests sent to CookDirector's tick loop. Transitive dependencies are found and all of the
 * requested or dependent packagenames are added as requests together to the cooking state machine.
 */
class FRequestCluster
{
public:
	~FRequestCluster();
	FRequestCluster(FCookDirector& Cooker, TArray<FFilePlatformRequest>&& InRequests);
	FRequestCluster(FCookDirector& Cooker, TPackageDataMap<ESuppressCookReason>&& InRequests, EReachability InExploreReachability);
	FRequestCluster(FCookDirector& Cooker, TRingBuffer<FDiscoveryQueueElement>& DiscoveryQueue);
	enum ETargetStagedQueueConstructorType
	{
		TargetStagedQueue
	};
	FRequestCluster(FCookDirector& Cooker, ETargetStagedQueueConstructorType,
		TRingBuffer<FDiscoveryQueueElement>& DiscoveryQueue);
	enum EBuildDependencyQueueConstructorType
	{
		BuildDependencyQueue
	};
	FRequestCluster(FCookDirector& Cooker, EBuildDependencyQueueConstructorType,
		TRingBuffer<FPackageData*>& BuildDependencyDiscoveryQueue);
	FRequestCluster(FRequestCluster&&) = delete; // Has internal pointers, would have to write manually
	FRequestCluster(const FRequestCluster&) = delete;

	/**
	 * Calculate the information needed to create a PackageData, and transitive search dependencies for all requests.
	 * Called repeatedly (due to timeslicing) until bOutComplete is set to true.
	 */
	void Process(const FCookerTimer& CookerTimer, bool& bOutComplete);

	/** Return whether the cluster found work to do after construction and needs to be processed. */
	bool NeedsProcessing() const;

	/** PackageData container interface: return the number of PackageDatas owned by this container. */
	int32 NumPackageDatas() const;
	/** PackageData container interface: remove the PackageData from this container. */
	void RemovePackageData(FPackageData* PackageData);
	void OnNewReachablePlatforms(FPackageData* PackageData);
	void OnBeforePlatformAddedToSession(const ITargetPlatform* TargetPlatform);
	void OnRemoveSessionPlatform(const ITargetPlatform* TargetPlatform);
	void RemapTargetPlatforms(TMap<ITargetPlatform*, ITargetPlatform*>& Remap);

	/** PackageData container interface: whether the PackageData is owned by this container. */
	bool Contains(FPackageData* PackageData) const;
	/**
	 * Remove all PackageDatas owned by this container and return them.
	 * OutRequestsToLoad is the set of PackageDatas sorted by leaf to root load order.
	 * OutRequestToDemote is the set of Packages that are uncookable or have already been cooked.
	 * If called before Process sets bOutComplete=true, all packages are put in OutRequestToLoad and are unsorted.
	 */
	void ClearAndDetachOwnedPackageDatas(TArray<FPackageData*>& OutRequestsToLoad,
		TArray<TPair<FPackageData*, ESuppressCookReason>>& OutRequestsToDemote,
		TMap<FPackageData*, TArray<FPackageData*>>& OutRequestGraph);
	/**
	 * Report packages that are in request state and assigned to this Cluster, but that should not be counted as in
	 * progress for progress displays because this cluster has marked them as already cooked or as to be demoted.
	 */
	int32 GetPackagesToMarkNotInProgress() const;

	static TConstArrayView<FName> GetLocalizationReferences(FName PackageName, FCookDirector& InCooker);
	static TArray<FName> GetAssetManagerReferences(FName PackageName, FCookDirector& InCooker);
	static void IsRequestCookable(const ITargetPlatform* TargetPlatform, const FPackageData& PackageData,
		FCookDirector& Cooker, ESuppressCookReason& OutReason, bool& bOutCookable, bool& bOutExplorable);

	/**
	 * Returns the host's ShouldCookForPlatformBeforeLoad for the package's AssetRegistry package flags. Returns
	 * true for packages without AssetRegistry data. Callers must not pass generated packages.
	 */
	static bool ShouldCookForPlatformBeforeLoad(FName PackageName, const ITargetPlatform* TargetPlatform,
		FCookDirector& InCooker);

private:
	struct FGraphSearch;

	/** GraphSearch cached data for a packagename that has already been visited. */
	struct FVisitStatus
	{
		FPackageData* PackageData = nullptr;
		bool bVisited = false;
	};

	/** Status for where a vertex is on the journey through having its CookDependency information fetched from DDC. */
	enum class EAsyncQueryStatus : uint8
	{
		NotRequested,
		SchedulerRequested,
		AsyncRequested,
		Complete,
	};

	/** Per-platform data in an active query for a vertex's dependencies/previous incremental results. */
	struct FQueryPlatformData
	{
		EAsyncQueryStatus GetAsyncQueryStatus();
		bool CompareExchangeAsyncQueryStatus(EAsyncQueryStatus& Expected, EAsyncQueryStatus Desired);

	public:
		// All fields other than CookAttachments and AsyncQueryStatus are read/write on Scheduler thread only
		/**
		 * Data looked up about the package's dependencies from the PackageWriter's previous cook of the package.
		 * Thread synchronization: this field is write-once from the async thread and is not readable until
		 * bSchedulerThreadFetchCompleted.
		 */
		FIncrementalCookAttachments CookAttachments;
		bool bSchedulerThreadFetchCompleted = false;
		bool bExploreRequested = false;
		/**
		 * The EReachability bits Explore has been run for. A vertex explored for TargetCooked still needs
		 * exploring if it later becomes TargetStaged. Value initialized to {} (aka 0 aka EReachability::None)
		 * because EReachability is only forward-declared.
		 */
		EReachability ExploreCompleteForReachability = {};
		bool bIncrementallyUnmodifiedRequested = false;
		bool bTransitiveBuildDependenciesResolvedAsNotModified = false;
		bool bIncrementallyModifiedInstigated = false;
	private:
		std::atomic<EAsyncQueryStatus> AsyncQueryStatus;
	};

	/**
	 * Extra data about a package owned or referenced by the cluster that is needed for the lifetime of the cluster.
	 * FVertexDatas are never deallocated while async operations are active, they can only be deallocated after all
	 * async operations are complete, and all FVertexDatas are deallocated together.
	 * Destructors run concurrently on task threads; a destructor must not touch other vertices or scheduler-thread
	 * state.
	 */
	struct FVertexData
	{
	public:
		// Constructor and initialization that occurs before async work on the vertex is possible
		FVertexData(FName InPackageName, FPackageData* InPackageData, int32 NumFetchPlatforms);


		// Interface that is readonly once async work on the vertex is possible and is therefore readable from any thread


		FName GetPackageName() const;


		// Interface that is callable only by the current owner thread, which switches from process thread to
		// async thread during fetch


		/** Settings and Results for each of the GraphSearch's FetchPlatforms. Element n corresponds to FetchPlatform n. */
		TArrayView<FQueryPlatformData> GetPlatformData();


		// Interface that is callable from the process thread only


		FPackageData* GetPackageData() const;
		TArray<FVertexData*>& GetIncrementallyModifiedListeners();
		TSet<FVertexData*> GetUnreadyDependencies();

		/**
		 * Whether the package is owned by this cluster and the cluster should decide its next state.
		 * BuildDependency packages are the example where this is not true; they are tracked by the cluster to decide
		 * skippability of other packages but are not in the cluster and might be idle or in another state.
		 */
		bool IsOwnedByCluster() const;
		void SetOwnedByCluster(bool bOwned);

		/**
		 * Whether the package has already been pulled into the cluster once. If there is access from multiple
		 * clusters this can be true even if GetOwnedByCluster is false.
		 */
		bool HasBeenPulledIntoCluster() const;

		/** The package's SuppressCookReason, either NotSuppressed or a reason it was suppressed. */
		ESuppressCookReason GetSuppressReason() const;
		void SetSuppressReason(ESuppressCookReason Value);

		/** Whether the package has been marked cookable by any platform. */
		bool IsAnyCookable() const;
		void SetAnyCookable(bool bInCookable);

		/**
		 * Whether the vertex has already checked its dependencies once for skippability, but found some dependencies
		 * that need to be evaluated before it can decide, and is now waiting for their evaluation to complete.
		 */
		bool IsWaitingOnUnreadyDependencies() const;
		void SetWaitingOnUnreadyDependencies(bool bWaiting);

		/** Whether the package was marked as committed for any platform by this cluster. */
		bool WasMarkedSkipped() const;
		void SetWasMarkedSkipped(bool bValue);

		/**
		 * Whether this package is owned by the cluster and therefore in progress, but should be subtracted from the
		 * inprogress count because it will be removed from inprogress when the cluster completes.
		 * Used by Cooker when displaying number of PackageDatas in each state.
		 */
		bool IsOwnedButNotInProgress() const;

		/** Position of the vertex in the order that the cluster's packages are sorted into once exploration is done. */
		int32 GetSortOrder() const;
		void SetSortOrder(int32 InSortOrder);

	private:
		// Data that is readonly once async work on the vertex is possible and is therefore readable from any thread

		FName PackageName;

		// Data that is read/write only by the current owner thread, which switches from process thread to
		// async thread during fetch

		TArray<FQueryPlatformData> PlatformData;

		// Data that is read/write from the process thread only

		TArray<FVertexData*> IncrementallyModifiedListeners;
		TSet<FVertexData*> UnreadyDependencies;
		FPackageData* PackageData = nullptr;
		int32 SortOrder = MAX_int32;
		ESuppressCookReason SuppressCookReason = ESuppressCookReason::NotSuppressed;
		bool bOwnedByCluster = false;
		bool bHasBeenPulledIntoCluster = false;
		bool bAnyCookable = true;
		bool bWaitingOnUnreadyDependencies = false;
		bool bWasMarkedSkipped = false;
	};

	/**
	 * Each FVertexData includes has-been-cooked existence and dependency information that is looked up
	 * from PackageWriter storage of previous cooks. The lookup can have significant latency and per-query
	 * costs. We therefore do the lookups for vertices asynchronously and in batches. An FQueryVertexBatch
	 * is a collection of FVertexData that are sent in a single lookup batch. The batch is destroyed
	 * once the results for all requested vertices are received.
	 */
	struct FQueryVertexBatch
	{
		FQueryVertexBatch(FGraphSearch& InGraphSearch);
		void Reset();
		void Send();

		void RecordCacheResults(FName PackageName, int32 PlatformIndex,
			FIncrementalCookAttachments&& CookAttachments);

		struct FPlatformData
		{
			TArray<FPackageIncrementalCookId> PackageIds;
		};

		TArray<FPlatformData> PlatformDatas;
		/**
		 * Map of the requested vertices by name. The map is created during Send and is
		 * read-only afterwards (so the map is multithread-readable). The Vertices pointed to have their own
		 * rules for what is accessible from the async work threads.
		 * */
		TMap<FName, FVertexData*> Vertices;
		/** Accessor for the GraphSearch; only thread-safe functions and variables should be accessed. */
		FGraphSearch& ThreadSafeOnlyVars;
		/** Number of vertex*platform requests that still await results. Batch is done when NumPendingRequests == 0. */
		std::atomic<uint32> NumPendingRequests;
	};

	/** Platform information that is constant (usually, some events can change it) during the cluster's lifetime. */
	struct FFetchPlatformData
	{
		const ITargetPlatform* Platform = nullptr;
		ICookedPackageWriter* Writer = nullptr;
		bool bIsPlatformAgnosticPlatform = false;
		bool bIsCookerLoadingPlatform = false;
	};
	// Platforms are listed in various arrays, always in the same order. Some special case entries exist and are added
	// at specified indices in the arrays.
	static constexpr int32 PlatformAgnosticPlatformIndex = 0;
	static constexpr int32 CookerLoadingPlatformIndex = 1;
	static constexpr int32 FirstSessionPlatformIndex = 2;

	/** How much traversal the GraphSearch should do based on settings for the entire cook. */
	enum class ETraversalTier
	{
		/**
		 * Do not fetch any edgedata, do not evaluate skippability. Mark each input vertex as should-be-cooked.
		 * Used on CookWorkers when saving runtime packages.
		 */
		MarkForCooking,
		/**
		 * Do not fetch any edgedata, do not evaluate skippability. Mark each input vertex as should-be-committed.
		 * Used on CookWorkers when committing build dependencies without saving them.
		 */
		MarkForBuildDependency,
		/**
		 * Mark vertices as skippable if they have uptodate dependencies, even without a saveresult.
		 * Explore dependencies necessary for evaluating modification status, otherwise do not explore dependencies.
		 */
		BuildDependencies,
		/**
		 * Mark vertices as skippable only if they have uptodate dependencies and a saveresult.
		 * Explore dependencies necessary for evaluating modification status, otherwise do not explore dependencies.
		 * Used when traversing packages to cooksave, with debug cooking flag such as -cooksinglepackagenorefs.
		 */
		CookingVisitVertices,
		/**
		 * Mark vertices as skippable only if they have uptodate dependencies and a saveresult. Explore declared
		 * runtime dependencies and add them to the cluster. Used when traversing packages to save on the cookcoordinator.
		 */
		CookingFollowDependencies,
		/**
		 * Mark vertices as skippable only if they have uptodate dependencies and a saveresult. Explore exact
		 * TargetPlatform-specific dependencies from savepackage and add them to the cluster. Mark packages as
		 * stageable. Used when traversing packages to save on the cookcoordinator, after the initial kickoff cluster.
		 * Only used when FCookDirector::RequiredReachability is ERequiredReachability::TargetPlatform.
		 */
		StagingFollowDependencies,
	};

	/**
	 * Variables and functions that are only used during PumpExploration. PumpExploration executes a graph search
	 * over the graph of packages (vertices) and their hard/soft dependencies upon other packages (edges). 
	 * Finding the dependencies for each package uses previous cook results and is executed asynchronously.
	 * After the graph is searched, packages are sorted topologically from leaf to root, so that packages are
	 * loaded/saved by the cook before the packages that need them to be in memory to load.
	 */
	struct FGraphSearch
	{
	public:
		FGraphSearch(FRequestCluster& InCluster);
		void Initialize();
		~FGraphSearch();
		void Reset();
		bool IsInitialized() const;

		// All public functions are callable only from the process thread
		/** Skip the entire GraphSearch and just visit the Cluster's current ClusterPackages. */
		void VisitWithoutFetching();
		/** Start a search from the Cluster's current ClusterPackages. */
		void StartSearch();
		bool IsStarted() const;
		void OnNewReachablePlatforms(FPackageData* PackageData);

		/**
		 * Visit newly reachable PackageDatas, queue a fetch of their dependencies, harvest new reachable PackageDatas
		 * from the results of the fetch.
		 */
		void TickExploration(bool& bOutDone);
		/** Sleep (with timeout) until work is available in TickExploration */
		void WaitForAsyncQueue(double WaitTimeSeconds);

		/**
		 * Edges in the dependency graph found during graph search.
		 * Only includes PackageDatas that are part of this cluster
		 */
		TMap<FPackageData*, TArray<FPackageData*>>& GetGraphEdges();

	private:
		// Scratch data structures used to avoid dynamic allocations; lifetime of each use is only on the stack
		struct FScratchPlatformDependencyBits
		{
			TBitArray<> HasRuntimePlatformByIndex;
			TBitArray<> HasBuildPlatformByIndex;
			TBitArray<> ForceExplorableByIndex;
			EInstigator InstigatorType = EInstigator::InvalidCategory;
			EInstigator BuildInstigatorType = EInstigator::InvalidCategory;
		};
		struct FExploreEdgesContext
		{
		public:
			FExploreEdgesContext(FRequestCluster& InCluster, FGraphSearch& InGraphSearch);

			/**
			 * Process the results from async edges fetch and queue the found dependencies-for-visiting. Only does
			 * portions of the work for each FQueryPlatformData that were requested by the flags on the PlatformData.
			 */
			void Explore(FVertexData& InVertex);

		private:
			void Initialize(FVertexData& InVertex);
			void CalculatePlatformsToProcess();
			bool TryCalculateIncrementallyUnmodified();
			void CalculateDeclaredDependenciesPlatformAgnostic();
			void CalculateDependenciesAndIncrementallySkippable();
			void QueueVisitsOfDependencies();
			void MarkExploreComplete();

			void AddPlatformDependency(FName DependencyName, int32 PlatformIndex, EInstigator InstigatorType);
			void AddPlatformDependencyRange(TConstArrayView<FName> Range, int32 PlatformIndex, EInstigator InstigatorType);
			void ProcessPlatformDiscoveredDependencies(int32 PlatformIndex, const ITargetPlatform* TargetPlatform);
			void DecideWhetherToSkip(int32 PlatformIndex,
				const ITargetPlatform* TargetPlatform, FFetchPlatformData& FetchPlatformData,
				FPackagePlatformData& PackagePlatformData, bool& bOutWasSkipped);
			enum class ETryProcessOplogResult
			{
				FailedRead,
				ReadableButSkipped,
				ReadableAndAdded,
			};
			ETryProcessOplogResult TryProcessOplogDependencies(int32 PlatformIndex, const ITargetPlatform* TargetPlatform,
				FPackagePlatformData& PackagePlatformData, FIncrementalCookAttachments& PlatformAttachments,
				bool bWasSkipped, bool bLogRuntimeDependencyCache);
			void ProcessBuildDependencies(int32 PlatformIndex, const ITargetPlatform* TargetPlatform,
				FPackagePlatformData& PackagePlatformData, FIncrementalCookAttachments& PlatformAttachments,
				bool bWasSkipped);

			void SetIncrementallyUnmodified(int32 PlatformIndex, FPackagePlatformData& PackagePlatformData);
			void SetIncrementallyModified(int32 PlatformIndex, FPackagePlatformData& PackagePlatformData,
				bool bPreviouslyCooked, EIncrementallyModifiedReason Reason,
				FIncrementallyModifiedContext& Context);

		private:
			FRequestCluster& Cluster;
			FGraphSearch& GraphSearch;
			FVertexData* Vertex = nullptr;
			FPackageData* PackageData = nullptr;
			TArray<FName>* DiscoveredDependencies = nullptr;
			TArray<FName> HardGameDependencies;
			TArray<FName> HardEditorDependencies;
			TArray<FName> SoftGameDependencies;
			TArray<FName> CookerLoadingDependencies;
			TArray<int32, TInlineAllocator<10>> PlatformsToProcess;
			TArray<int32, TInlineAllocator<10>> PlatformsToExplore;
			TMap<FName, FScratchPlatformDependencyBits> PlatformDependencyMap;
			TSet<FName> HardDependenciesSet;
			TSet<FName> SkippedPackages;
			/**
			 * AssetRegistry SoftGameDependencies removed by the startup SoftObjectPath exclusions. Also removed from
			 * the RuntimeDependencies replayed from the oplog, except at TargetPlatform reachability.
			 */
			TSet<FName> ExcludedSoftGameDependencies;
			TArray<FVertexData*> UnreadyTransitiveBuildVertices;
			FName PackageName;
			int32 LocalNumFetchPlatforms = 0;
			bool bFetchAnyTargetPlatform = false;
		};
		friend struct FQueryVertexBatch;
		friend struct FVertexData;
		
		// Functions callable only from the Process thread
		/** Log diagnostic information about the search, e.g. timeout warnings. */
		void UpdateDisplay();

		/** Asynchronously fetch the dependencies and previous incremental results for a vertex */
		void QueueEdgesFetch(FVertexData& Vertex, TConstArrayView<int32> PlatformIndexes);
		/** Calculate and store the vertex's PackageData's cookability for each reachable platform. Kick off edges fetch. */
		void VisitVertex(FVertexData& Vertex);
		/** Calculate and store the vertex's PackageData's cookability for the platform. */
		void VisitVertexForPlatform(FVertexData& Vertex, const ITargetPlatform* Platform,
			EReachability ClusterReachability, FPackagePlatformData& PlatformData,
			ESuppressCookReason& OutSuppressCookReason);
		/**
		 * Allow the external generators of a cookable package (FCookDirector::ExternalGeneratorsForPackages) into
		 * the cook, make them reachable on the platforms where the package is reachable and queue them for visiting.
		 */
		void VisitExternalGenerators(FPackageData& PackageData);
		void ResolveTransitiveBuildDependencyCycle();

		/** Queue a vertex for visiting and dependency traversal */
		void AddToVisitVertexQueue(FVertexData& Vertex);

		class FIncrementalKeyPrecompute;
		/**
		 * Compute the incremental-cook keys for a batch of fetched-and-ready vertices in parallel, and look up the
		 * file names of their dependencies for KnownPackageFileNames.
		 */
		void ComputeIncrementalKeysParallel(TConstArrayView<FVertexData*> ReadyVertices);

		// Functions that must be called only within the Lock
		/** Allocate memory for a new batch; returned batch is not yet constructed. */
		FQueryVertexBatch* AllocateBatch();
		/** Free an allocated batch. */ 
		void FreeBatch(FQueryVertexBatch* Batch);
		/** Pop vertices from VerticesToRead into batches, if there are enough of them. */
		void CreateAvailableBatches(bool bAllowIncompleteBatch);
		/** Pop a single batch vertices from VerticesToRead. */
		FQueryVertexBatch* CreateBatchOfPoppedVertices(int32 BatchSize);

		// Functions that are safe to call from any thread
		/** Notify process thread of batch completion and deallocate it. */
		void OnBatchCompleted(FQueryVertexBatch* Batch);
		/** Notify process thread of vertex completion. */
		void KickVertex(FVertexData* Vertex);

		TArrayView<FQueryPlatformData> GetPlatformDataArray(FVertexData& Vertex);

	private:
		// Variables that are read-only during multithreading
		TArray<FFetchPlatformData> FetchPlatforms;
		/**
		 * Index in FetchPlatforms of the first session platform. FetchPlatforms is sorted by pointer, so this is not
		 * necessarily FirstSessionPlatformIndex. Per-cook stats and diagnostics that are recorded for one platform use it.
		 */
		int32 PrimarySessionPlatformIndex = FirstSessionPlatformIndex;
		FRequestCluster& Cluster;

		// Variables that are accessible only from the Process thread
		/** A set of stack and scratch variables used when calculating and exploring the edges of a vertex. */
		FExploreEdgesContext ExploreEdgesContext;
		TMap<FPackageData*, TArray<FPackageData*>> GraphEdges;
		/** Reusable scratch list of vertices drained from AsyncQueueResults during one TickExploration drain pass. */
		TArray<FVertexData*> ReadyVerticesScratch;
		/** Packages known to have a digest in the digest cache, so that later waves do not look them up again. */
		TSet<FName> PackagesWithCachedDigest;
		TSet<FVertexData*> VisitVertexQueue;
		TSet<FVertexData*> PendingTransitiveBuildDependencyVertices;
		/** Vertices queued for async processing that are not yet numerous enough to fill a batch. */
		TRingBuffer<FVertexData*> PreAsyncQueue;
		/** Time-tracker for timeout warnings in Poll */
		double LastActivityTime = 0.;
		int32 RunAwayTickLoopCount = 0;
		bool bInitialized = false;
		bool bStarted = false;

		// Variables that are accessible from multiple threads, guarded by Lock
		FCriticalSection Lock;
		TTypedBlockAllocatorResetList<FQueryVertexBatch> BatchAllocator;
		TSet<FQueryVertexBatch*> AsyncQueueBatches;

		// Variables that are accessible from multiple threads, internally threadsafe
		TMpscQueue<FVertexData*> AsyncQueueResults;
		FEventRef AsyncResultsReadyEvent;
	};

private:
	FRequestCluster(FCookDirector& Cooker, EReachability ExploreReachability);
	void EmptyClusterPackages();
	void ReserveInitialRequests(int32 RequestNum);
	void PullDiscoveryQueue(TRingBuffer<FDiscoveryQueueElement>& DiscoveryQueue);
	/**
	 * Track the cluster's count of vertices that depend on the vertex's state. Delta indicates whether the
	 * vertex is being added or removed from the counts.
	 */
	void AddVertexCounts(FVertexData& Vertex, int32 Delta);
	/** Add Vertex to the cluster if not already in it, and optionally change its PackageData state to match. */
	void AddToCluster(FVertexData& Vertex, bool bNeedsStateChange = true);
	/** Remove the vertex from the cluster; caller handles any necessary PackageData state changes. */
	void RemoveFromCluster(FVertexData& Vertex);
	void SetSuppressReason(FVertexData& Vertex, ESuppressCookReason Reason);
	void SetWasMarkedSkipped(FVertexData& Vertex, bool bWasMarkedSkipped);
	/**
	 * Called for Clusters created from ExternalPackageNames; reentrantly creates/finds the PackageData
	 * for each PackageName and marks them as input packages of the cook, automatically StagedReachable.
	 */
	void CreateExternalRequestPackageDatas(const FCookerTimer& CookerTimer, bool& bOutComplete);
	void PumpExploration(const FCookerTimer& CookerTimer, bool& bOutComplete);
	void StartAsync(const FCookerTimer& CookerTimer, bool& bOutComplete);
	bool IsIncrementalCook() const;
	void IsRequestCookable(const ITargetPlatform* TargetPlatform, const FPackageData& PackageData,
		ESuppressCookReason& OutReason, bool& bOutCookable, bool& bOutExplorable);
	static void IsRequestCookable(const ITargetPlatform* TargetPlatform, const FPackageData& PackageData,
		FCookDirector& InCooker, FStringView InDLCPath, ESuppressCookReason& OutReason, bool& bOutCookable,
		bool& bOutExplorable);
	/** The reachability bit this cluster was created to traverse: Build, TargetCooked, or TargetStaged. */
	EReachability GetClusterReachability() const;
	/** The reachability a referencer propagates to its dependencies for the given platform in this cluster. */
	EReachability GetPropagatingReachability(const FPackagePlatformData& ReferencerPlatformData) const;
	/** TraversalTier property: explore runtime dependencies of vertices and add their targets to the cluster. */
	bool TraversalExploreRuntimeDependencies() const;
	/** TraversalTier property: the runtime dependencies include DeclaredDependencies from the AssetRegistry. */
	bool TraversalExploreDeclaredDependencies() const;
	/** TraversalTier property: Test packages for incrementally skippable, mark them already cooked if skippable. */
	bool TraversalExploreIncremental() const;
	/**
	 * TraversalTier property: True if we are marking packages as should-be-saved for runtime, false if
	 * we are committing packages just to record CookDependencies instead of saving them for runtime.
	 */
	bool TraversalMarkCookable() const;

	/** Total number of platforms known to the cluster, including the special cases. */
	int32 GetNumFetchPlatforms() const;
	/** Total number of non-special-case platforms known to the cluster.Identical to Cooker's session platforms */
	int32 GetNumSessionPlatforms() const;

	/** The results of FPackageDatas::LookupFileNameOnDisk for a package that exists on disk. */
	struct FKnownPackageFileName
	{
		FName FileName;
		FName CorrectCasePackageName;
	};

	/** Find or add a Vertex for PackageName. If PackageData is provided, use it, otherwise look it up. */
	FVertexData& FindOrAddVertex(FName PackageName, FGenerationHelper* ParentGenerationHelper = nullptr);
	FVertexData& FindOrAddVertex(FPackageData& PackageData);
	/** Batched allocation for vertices. */
	FVertexData* AllocateVertex(FName PackageName, FPackageData* PackageData);


	TArray<FFilePlatformRequest> FilePlatformRequests;
	TMap<FName, FVertexData*> ClusterPackages;
	/**
	 * File names that FPackageDatas::LookupFileNameOnDisk returned for packages that had no FPackageData, looked up
	 * ahead of the Explore of the current wave of vertices.
	 */
	TMap<FName, FKnownPackageFileName> KnownPackageFileNames;
	TMap<FPackageData*, TArray<FPackageData*>> RequestGraph;
	TTypedBlockAllocatorFreeList<FVertexData> VertexAllocator;
	FString DLCPath;
	FGraphSearch GraphSearch;
	FCookDirector& Cooker;
	FPackageDatas& PackageDatas;
	IAssetRegistry& AssetRegistry;
	FPackageTracker& PackageTracker;
	FBuildDefinitions& BuildDefinitions;
	ETraversalTier TraversalTier = ETraversalTier::CookingFollowDependencies;
	int32 NumOwned = 0;
	int32 NumOwnedButNotInProgress = 0;
	int32 NumFetchPlatforms = 0;
	bool bAllowHardDependencies = true;
	bool bAllowSoftDependencies = true;
	bool bCreateExternalPackageDatasComplete = false;
	bool bDependenciesComplete = false;
	bool bStartAsyncComplete = false;
	bool bAllowIncrementalResults = false;
	bool bPreQueueBuildDefinitions = true;
};


///////////////////////////////////////////////////////
// Inline implementations
///////////////////////////////////////////////////////

inline FName FRequestCluster::FVertexData::GetPackageName() const
{
	return PackageName;
}

inline TArrayView<FRequestCluster::FQueryPlatformData> FRequestCluster::FVertexData::GetPlatformData()
{
	return PlatformData;
}

inline FPackageData* FRequestCluster::FVertexData::GetPackageData() const
{
	return PackageData;
}

inline TArray<FRequestCluster::FVertexData*>& FRequestCluster::FVertexData::GetIncrementallyModifiedListeners()
{
	return IncrementallyModifiedListeners;
}

inline TSet<FRequestCluster::FVertexData*> FRequestCluster::FVertexData::GetUnreadyDependencies()
{
	return UnreadyDependencies;
}

inline bool FRequestCluster::FVertexData::IsOwnedByCluster() const
{
	return bOwnedByCluster;
}

inline void FRequestCluster::FVertexData::SetOwnedByCluster(bool bOwned)
{
	bOwnedByCluster = bOwned;
	bHasBeenPulledIntoCluster |= bOwned;
}

inline bool FRequestCluster::FVertexData::HasBeenPulledIntoCluster() const
{
	return bHasBeenPulledIntoCluster;
}

inline ESuppressCookReason FRequestCluster::FVertexData::GetSuppressReason() const
{
	return SuppressCookReason;
}

inline void FRequestCluster::FVertexData::SetSuppressReason(ESuppressCookReason Value)
{
	SuppressCookReason = Value;
}

inline bool FRequestCluster::FVertexData::IsAnyCookable() const
{
	return bAnyCookable;
}

inline void FRequestCluster::FVertexData::SetAnyCookable(bool bInCookable)
{
	bAnyCookable = bInCookable;
}

inline bool FRequestCluster::FVertexData::IsWaitingOnUnreadyDependencies() const
{
	return bWaitingOnUnreadyDependencies;
}

inline void FRequestCluster::FVertexData::SetWaitingOnUnreadyDependencies(bool bWaiting)
{
	bWaitingOnUnreadyDependencies = bWaiting;
}

inline bool FRequestCluster::FVertexData::WasMarkedSkipped() const
{
	return bWasMarkedSkipped;
}

inline int32 FRequestCluster::FVertexData::GetSortOrder() const
{
	return SortOrder;
}

inline void FRequestCluster::FVertexData::SetSortOrder(int32 InSortOrder)
{
	SortOrder = InSortOrder;
}

inline void FRequestCluster::FVertexData::SetWasMarkedSkipped(bool bValue)
{
	bWasMarkedSkipped = bValue;
}

inline bool FRequestCluster::FVertexData::IsOwnedButNotInProgress() const
{
	return bOwnedByCluster &
		((SuppressCookReason != ESuppressCookReason::NotSuppressed) | bWasMarkedSkipped);
}

inline bool FRequestCluster::FGraphSearch::IsInitialized() const
{
	return bInitialized;
}

inline bool FRequestCluster::FGraphSearch::IsStarted() const
{
	return bStarted;
}

inline TArrayView<FRequestCluster::FQueryPlatformData> FRequestCluster::FGraphSearch::GetPlatformDataArray(
	FVertexData& Vertex)
{
	return Vertex.GetPlatformData();
}

inline FRequestCluster::EAsyncQueryStatus FRequestCluster::FQueryPlatformData::GetAsyncQueryStatus()
{
	return AsyncQueryStatus.load(std::memory_order_acquire);
}

inline bool FRequestCluster::FQueryPlatformData::CompareExchangeAsyncQueryStatus(EAsyncQueryStatus& Expected,
	EAsyncQueryStatus Desired)
{
	return AsyncQueryStatus.compare_exchange_strong(Expected, Desired,
		// For the read operation to see whether we should set it, we need only relaxed memory order;
		// we don't care about the values of other related variables that depend on it when deciding whether
		// it is our turn to set it.
		// For the write operation if we decide to set it, we need release memory order to guard reads of
		// the variables that depend on it (e.g. CookAttachments).
		std::memory_order_release /* success memory order */,
		std::memory_order_relaxed /* failure memory order */
	);
}

inline bool FRequestCluster::NeedsProcessing() const
{
	return !ClusterPackages.IsEmpty() || !FilePlatformRequests.IsEmpty();
}

inline int32 FRequestCluster::NumPackageDatas() const
{
	return NumOwned;
}

inline int32 FRequestCluster::GetPackagesToMarkNotInProgress() const
{
	return NumOwnedButNotInProgress;
}

inline int32 FRequestCluster::GetNumFetchPlatforms() const
{
	return NumFetchPlatforms;
}

inline int32 FRequestCluster::GetNumSessionPlatforms() const
{
	return NumFetchPlatforms - 2;
}

}
