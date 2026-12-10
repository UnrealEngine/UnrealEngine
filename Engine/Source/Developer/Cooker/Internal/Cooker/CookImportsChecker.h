// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/ChunkedArray.h"
#include "Containers/HashTable.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/StringFwd.h"
#include "HAL/CriticalSection.h"
#include "HAL/ThreadSingleton.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/SoftObjectPath.h"

class FCbFieldView;
class FCbWriter;
class ITargetPlatform;
namespace UE { class FLogRecord; }
namespace UE::Cook { class FCookDirector; }
namespace UE::Cook { struct FCookImportsChecker; }
namespace UE::Cook { struct FCookImportsCheckerThreadState; }
namespace UE::SavePackageUtilities { struct FPreloadDependency; }
namespace UE::SavePackageUtilities { struct FSavePackageImport; }

namespace UE::Cook
{

/**
 * Data describing an object's name in its outer hierarchy. Used so that we can persistently represent all the names in
 * a tree of object outers in a list that does not duplicate the string data between an object and
 * its outer.
 */
struct FImportExportNode
{
public:
	FName ObjectName;
	int32 ParentId = -1;

	void Save(FCbWriter& Writer) const;
	bool TryLoad(const FCbFieldView& Field);
private:
	friend FCbWriter& operator<<(FCbWriter& Writer, const FImportExportNode& Node)
	{
		Node.Save(Writer);
		return Writer;
	}
	friend bool LoadFromCompactBinary(const FCbFieldView& Field, FImportExportNode& Node)
	{
		return Node.TryLoad(Field);
	}
};

/**
 * Data about imports and exports from a package that can be stored in the oplog for incremental cooks for replay into
 * the CookImportsChecker when a package is skipped.
 */
struct FImportsCheckerData
{
public:
	TArray<FImportExportNode> Exports;
	TArray<FImportExportNode> Imports;
	TArray<FImportExportNode> SoftImports;

	bool IsEmpty() const;
	void Save(FCbWriter& Writer) const;
	bool TryLoad(const FCbFieldView& Field);
	void Reset();

	static FImportsCheckerData FromObjectLists(TConstArrayView<UObject*> Exports,
		TConstArrayView<UE::SavePackageUtilities::FSavePackageImport> Imports, FName OwnerPackageName);

private:
	/**
	 * Convert a list of Objects into a list of ImportExportNodes, creating parents as necessary. The resultant list
	 * holds all input objects and any required parents.
	 *
	 * @param OutObjectNodeIndices For each element of Objects, the index of its node in the resultant list, or -1 if
	 *                             the element is null.
	 */
	static TArray<FImportExportNode> ObjectListToNodeList(TConstArrayView<UObject*> Objects,
		TArray<int32>& OutObjectNodeIndices);
	/**
	 * Convert a list of SoftObjectPaths into a list of ImportExportNodes, creating parents as necessary. Ignores nodes
	 * that are not valid for FImportsCheckerData such as objects in script packages. The resultant list holds all input
	 * objects and any required parents.
	 * 
	 * @param OwnerPackageName The name of the package holding the SoftObjectPaths. SoftObjectPaths to this package
	 *                         will be ignored since self-references are irrelevant.
	 */
	static TArray<FImportExportNode> SoftObjectListToNodeList(TConstArrayView<FSoftObjectPath> Objects,
		FName OwnerPackageName);
	/**
	 * Modify the InOutList to remove any nodes that are already present in ParentList, unless those nodes are required
	 * as parent nodes for other nodes in InOutList that are not present in ParentList.
	 */
	static void RemoveUnneededDuplicates(TConstArrayView<FImportExportNode> ParentList,
		TArray<FImportExportNode>& InOutList);

	friend FCbWriter& operator<<(FCbWriter& Writer, const FImportsCheckerData& Data)
	{
		Data.Save(Writer);
		return Writer;
	}
	friend bool LoadFromCompactBinary(const FCbFieldView& Field, FImportsCheckerData& Data)
	{
		return Data.TryLoad(Field);
	}
	friend FCookImportsChecker;
};

/** Where a process sends the data it records for the CookImportsChecker. */
enum class ECookImportsRecordDestination : uint8
{
	/** This process's checker, which verifies it. */
	ThisProcess,
	/** The CookCoordinator, which receives each package's data with the package's results. */
	CookCoordinator,
};

/**
 * Collects import/export data during cooking to validate objects requested for import were cook-saved as exports,
 * and do other validations related to import/export relationships.
 */
struct FCookImportsChecker
{
	void SetTargetPlatform(const ITargetPlatform* InTargetPlatform);

	void Reset();

	bool HasTargetPlatform(const ITargetPlatform* InTargetPlatform) const;

	static void StartSavingCookImportsInfoForVerification(const ITargetPlatform* InTargetPlatform,
		ECookImportsRecordDestination Destination);
	static void Shutdown();

	/**
	 * Merge the data from every per-thread FCookImportsChecker, clear data, and return the merge. Caller should call
	 * per-platform reporting functions on the returned instance.
	 */
	static FCookImportsChecker AccumulateAndClear();

	/** Get a list of every package that will be reported as referenced by hard or soft import but uncooked. */
	TSet<FName> GetReferencedUncookedPackages(FCookDirector& Cooker,
		const ITargetPlatform* InTargetPlatform) const;
	/**
	 * Report ImportPackageName -> MissingPackageName pairs for every Importer package that was cooked but has
	 * SoftObjectPaths to target packages that were omitted from the cook.
	 */
	TMultiMap<FName, FName> GetReferencesOfUncookedPackages(FCookDirector& Cooker,
		const ITargetPlatform* InTargetPlatform) const;
	void Verify(FCookDirector& Cooker, const ITargetPlatform* InTargetPlatform, bool bFullReferencesExpected);
	/**
	 * On a CookWorker, remove the data recorded for PackageName and write it to Writer. Returns false, and writes
	 * nothing, if no data was recorded for the package.
	 */
	static bool TryMovePackageRecordToCompactBinary(FName PackageName, FCbWriter& Writer);
	/** On a CookWorker, remove the data recorded for PackageName, if any, without sending it. */
	static void DiscardPackageRecord(FName PackageName);
	/** On the CookCoordinator, add the data that a CookWorker recorded for PackageName. */
	static void AddPackageRecordFromCompactBinary(const ITargetPlatform* InTargetPlatform, FName PackageName,
		FCbFieldView Field);

private:
	typedef uint32 FNodeID;
	static const FNodeID NodeIDInvalid = static_cast<FNodeID>(-1);

	struct FNodeData;
public: // FNodeHash is public only so that GetTypeHash can be defined
	enum class EObjectEvent : uint8
	{
		Create,
		Serialize,
		Max = Serialize,
	};

	/**
	 * Wrapper around an FNodeData (or around a name and parent node when searching for the FNodeData of an object that
	 * might not have one yet) that provides the hash-by-objectpath to lookup the FNodeData for an objectpath.
	 */
	struct FNodeHash
	{
		FNodeHash(); // creates an uninitialized node; only use this to provide as an out parameter
		FNodeHash(const TArray<FNodeData>* InNodes, FNodeID InNodeID, EObjectEvent InObjectEvent);
		FNodeHash(const TArray<FNodeData>* InNodes, FNodeID InParentNodeID, FName InObjectName, EObjectEvent InObjectEvent);
		FNodeHash(const FNodeHash& Other);
		bool operator==(const FNodeHash& Other) const;
		FNodeHash& operator=(const FNodeHash& Other);
		friend uint32 GetTypeHash(const FNodeHash& A);

		FName GetName() const;
		bool TryGetParent(FNodeHash& Parent) const;
		EObjectEvent GetObjectEvent() const;

	private:
		static uint32 GetTypeHashInternal(const FNodeHash& A);

		struct FNodeTypeData
		{
			/**
			 * The array of nodes from the FCookImportsChecker; this is how we lookup the node for the NodeID.
			 * Because the FNodeData are elements in an array which can resize and therefore reallocate the nodes, we cannot store the pointer to the node.
			 */
			const TArray<FNodeData>* Nodes;
			/** The identifier for the FNodeData this hash is wrapping. */
			FNodeID NodeID;
		};
		struct FNameTypeData
		{
			FName ObjectName;
			/** The array of nodes from the FCookImportsChecker, the same as used in FNodeTypeData. */
			const TArray<FNodeData>* Nodes;
			FNodeID ParentID;
		};
		enum class ENodeHashType : uint8
		{
			Node,
			NameAndParentNode,
		};
		union
		{
			FNodeTypeData NodeTypeData;
			FNameTypeData NameTypeData;
		};
		ENodeHashType NodeHashType;
		EObjectEvent ObjectEvent;
	};

private:

	/**
	 * Information about an importer of an FNodeData. Contains the importer's packagename and data about the type
	 * of import. We only need to know which package is doing the import, not each object within the package, so we
	 * track by package name instead of node id.
	 */
	struct FNodeImportData
	{
		FName PackageName;
		bool bHard : 1 = false;
	};

	/**
	 * Node representing either the Create event or Serialize event of a UObject in the graph of runtime dependencies between UObjects.
	 */
	struct FNodeData
	{
		// Note that order of the variables is important to reduce alignment waste in the size of FNodeData.
		/** Name of the UObject represented by this node; full objectpath name is obtainable by traversing parent. */
		FName Name;
		/**
		 * Index of this node in the FCookImportsChecker's Nodes array. This index is used to provide a small-memory-usage
		 * identifier for the node.
		 */
		FNodeID ID;
		/**
		 * Tracks references to this node's UObjects from other packages (which is the reverse of the references
		 * from each node that we track in Edges.) Sorted by PackageName and unique; an importing package
		 * appears at most once and its FNodeImportData is the union of all of its references to this node.
		 */
		TArray<FNodeImportData> ImportingPackagesSorted;
		/**
		 * ID of the node representing the UObject parent of this node's UObject. NodeIDInvalid if the UObject has no parent.
		 * The ParentID always refers to the node for the Create event of the parent UObject.
		 */
		uint32 ParentID;
		/** True if this node represents the Serialize event on the UObject, false if it represents the Create event. */
		EObjectEvent ObjectEvent;
		/**
		 * True if the UObject represented by this node has been exported by a SavePackage call; used to verify that
		 * the imports requested by packages are present somewhere in the cook.
		 */
		bool bIsExport;

		FNodeData() { /* Fields are uninitialized */ }
		FNodeData(FNodeID InID, FNodeID InParentID, FName InName, EObjectEvent InObjectEvent);
		FNodeData(FNodeID InID, FNodeID InParentID, FName InName, FNodeData&& Other);
		FNodeHash GetNodeHash(const FCookImportsChecker& Owner) const;

		FString ToString(const FCookImportsChecker& Owner) const;
		void AppendPathName(const FCookImportsChecker& Owner, FStringBuilderBase& Result) const;
		const FNodeData* GetPackageNode(const FCookImportsChecker& Owner) const;
		void Merge(FNodeData&& Other);
	};

	/**
	 * Hash table of the nodes in Nodes by the hash of their FNodeHash. Size of the graph can be very large on
	 * large projects (20 million vertices, 100 million edges), so this stores an index and a hash per node instead
	 * of a map element per node.
	 */
	class FNodeLookup
	{
	public:
		/** Return the node with the given hash for which IsMatch(NodeID) is true, or NodeIDInvalid if there is none. */
		template <typename PredicateType>
		FNodeID FindByHash(uint32 TypeHash, PredicateType&& IsMatch) const;
		/** Add the node with the given id. Nodes must be added in the order of their ids. */
		void Add(uint32 TypeHash, FNodeID NodeID);
		/** The hash that the node was added with. */
		uint32 GetHash(FNodeID NodeID) const;
		int32 Num() const;
		void Reserve(int32 NumNodes);
		void Empty();
		/** Free the table and keep the hashes: FindByHash finds nothing, GetHash still works. */
		void FreeTable();

	private:
		FHashTable Table;
		/** For each node, its hash. Growing Table relinks every node from these without hashing object paths again. */
		TArray<uint32> Hashes;
	};

	/** A dependency of the Source node on the Target node. */
	struct FEdge
	{
		FNodeID Source = NodeIDInvalid;
		FNodeID Target = NodeIDInvalid;
	};

	FNodeID FindOrAddNode(const FNodeHash& NodeHash);
	FNodeID FindOrAddNode(FNodeData&& NodeData, const FCookImportsChecker& OldOwnerOfNode, FNodeID ParentIDInThis, bool& bNew);
	FNodeID FindNodeByHash(uint32 TypeHash, const FNodeHash& NodeHash) const;
	/** Find or add the Serialize node of each element of NodeList, and return their ids in the order of NodeList. */
	template <typename AddNodeType>
	TArray<FNodeID> AddImportExportNodeList(TConstArrayView<FImportExportNode> NodeList, AddNodeType&& AddNode);
	void RecordImportFromPackage(FNodeID NodeId, FName ImportingPackageName, bool bHard);
	void Merge(FCookImportsChecker&& Other);

	struct FPackageRecord;
	class FPackageRecordStore;

	void Add(const ITargetPlatform* InTargetPlatform, const FPackageRecord& Record, FName PackageName);

	/** The edges of Edges grouped by source node; the targets of each source are sorted and unique. */
	struct FEdgeLists
	{
		TConstArrayView<FNodeID> GetTargets(FNodeID SourceID) const;

		/** The targets of node N are Targets[Offsets[N], Offsets[N + 1]). */
		TArray<uint32> Offsets;
		TArray<FNodeID> Targets;
	};

	class FAsyncAddQueue;

	FEdgeLists BuildEdgeLists() const;
	bool CheckForCyclesInner(const FEdgeLists& EdgeLists, TSet<FNodeID>& Visited, TSet<FNodeID>& Stack,
		const FNodeID& Visit, FNodeID& FailNode);
	void AddDependency(FNodeID SourceID, FNodeID TargetID);
	bool IsPackageAvailableAtRuntimeFromAnotherCook(FCookDirector& Cooker, FName PackageName) const;
	/**
	 * Whether the given package will be present at runtime. At ERequiredReachability::TargetPlatform a package can
	 * be cooked without being staged: an unsatisfied import reported by a package that does not ship is not a
	 * problem, and an export in a package that does not ship does not satisfy anyone else's import. Always true at
	 * the other reachabilities, which stage everything they cook.
	 */
	bool IsPackageStaged(FCookDirector& Cooker, FName PackageName) const;
	/** Whether any of the packages importing the node is staged; @see IsPackageStaged. */
	bool IsImportedByAnyStagedPackage(FCookDirector& Cooker, const FNodeData& NodeData) const;

	/**
	 * All the FNodeDatas that have been created for this checker. These are allocated as elements of an array rather than pointers to reduce cputime and
	 * memory due to many small allocations, and to provide index-based identifiers. Nodes are not deleted until the checker is reset.
	 */
	TArray<FNodeData> Nodes;
	/** The lookup of the node for a UObject or for the corresponding node in another thread's FCookImportsChecker. */
	FNodeLookup NodeLookup;

	static constexpr uint32 EdgesChunkBytes = 65536;
	/**
	 * The graph of dependencies between nodes: every edge in the order added, not unique. This format is performant
	 * for our use case, which is a period of Source->Target writes with no reads followed by a read of every edge;
	 * readers group the edges with BuildEdgeLists.
	 */
	TChunkedArray<FEdge, EdgesChunkBytes> Edges;
	/**
	 * The TargetPlatform being monitored; we currently support only a single TargetPlatform. Null when the checker
	 * is inactive and records nothing.
	 */
	const ITargetPlatform* TargetPlatform = nullptr;

	/** When cooking with concurrent saving, each thread has its own FCookImportsChecker, and these are merged after the cook is complete. */
	static FCriticalSection CookCheckerInstanceCritical;
	static TArray<FCookImportsChecker*> CookCheckerInstances;
	/**
	 * The TargetPlatform set from the cooker. Passed through to FCookImportsChecker.TargetPlatform for each thread.
	 * Note that this must match on CookWorkers and CookCoordinator, currently we rely on SessionPlatforms having the
	 * same order on Coordinator and Workers.
	 */
	static const ITargetPlatform* GlobalTargetPlatform;
	/** The queue behind FCookImportsCheckerThreadState::AddAsync; null until a cook records a platform. */
	static FAsyncAddQueue* AsyncAddQueue;
	/**
	 * Non-null only in a process that records for ECookImportsRecordDestination::CookCoordinator. Holds what that
	 * process records instead of the checkers, until it is sent to the CookCoordinator. Set and cleared only between
	 * cook sessions, when nothing is recording.
	 */
	static TUniquePtr<FPackageRecordStore> PackageRecordStore;
	/** Wait until all data given to FCookImportsCheckerThreadState::AddAsync has been added. */
	static void FlushAsyncAdds();

	friend FCookImportsCheckerThreadState;
};

/** Per-thread accessor for writing Imports and Exports and related data to global FCookImportsChecker storage. */
struct FCookImportsCheckerThreadState : public TThreadSingleton<FCookImportsCheckerThreadState>
{
	FCookImportsCheckerThreadState();

	/** Record the data from a cook-save of PackageName. */
	void AddSavedPackage(const ITargetPlatform* InTargetPlatform, FName PackageName,
		FImportsCheckerData&& ImportsCheckerData,
		TConstArrayView<UE::SavePackageUtilities::FPreloadDependency> PreloadDependencies);
	/**
	 * Add that returns before the data is recorded; AccumulateAndClear includes it. Call from one thread at a
	 * time. Must not be called on CookWorkers.
	 */
	void AddAsync(const ITargetPlatform* InTargetPlatform, FImportsCheckerData&& ImportsCheckerData,
		FName PackageName);

private:
	FCookImportsChecker Checker;
	friend TThreadSingleton<FCookImportsCheckerThreadState>;
	friend FCookImportsChecker;
};

} // namespace UE::Cook


///////////////////////////////////////////////////////
// Inline implementations
///////////////////////////////////////////////////////


namespace UE::Cook
{

inline bool FImportsCheckerData::IsEmpty() const
{
	return Exports.IsEmpty() && Imports.IsEmpty() && SoftImports.IsEmpty();
}

} // namespace UE::Cook
