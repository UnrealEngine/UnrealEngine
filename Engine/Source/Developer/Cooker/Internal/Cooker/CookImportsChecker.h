// Copyright Epic Games, Inc. All Rights Reserved.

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
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/SoftObjectPath.h"

class FCbFieldView;
class FCbWriter;
class ITargetPlatform;
class UCookOnTheFlyServer;
namespace UE { class FLogRecord; }
namespace UE::SavePackageUtilities { struct FSavePackageImport; }
struct FEDLCookCheckerThreadState;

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
	 */
	static TArray<FImportExportNode> ObjectListToNodeList(TConstArrayView<UObject*> Objects);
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
};

} // namespace UE::Cook

/**
 * Helper struct used during cooking to validate EDL dependencies
 */
struct FEDLCookChecker
{
	void SetActiveIfNeeded(const ITargetPlatform* InTargetPlatform);

	void Reset();

	void Add(const ITargetPlatform* InTargetPlatform, const UE::Cook::FImportsCheckerData& ImportsCheckerData,
		FName PackageName);
	void AddArc(const ITargetPlatform* InTargetPlatform, UObject* DepObject, bool bDepIsSerialize,
		UObject* Export, bool bExportIsSerialize);
	void AddPackageWithUnknownExports(const ITargetPlatform* InTargetPlatform, FName LongPackageName);
	bool HasTargetPlatform(const ITargetPlatform* InTargetPlatform) const;

	static void StartSavingEDLCookInfoForVerification(const ITargetPlatform* InTargetPlatform);
	static void Shutdown();

	/**
	 * Merge the data from every per-thread FEDLCookChecker, clear data, and return the merge. Caller should call
	 * per-platform reporting functions on the returned instance.
	 */
	static FEDLCookChecker AccumulateAndClear();

	/** Get a list of every package that will be reported as referenced by hard or soft import but uncooked. */
	TSet<FName> GetReferencedUncookedPackages(UCookOnTheFlyServer& COTFS,
		const ITargetPlatform* InTargetPlatform) const;
	/**
	 * Report ImportPackageName -> MissingPackageName pairs for every Importer package that was cooked but has
	 * SoftObjectPaths to target packages that were omitted from the cook.
	 */
	TMultiMap<FName, FName> GetReferencesOfUncookedPackages(UCookOnTheFlyServer& COTFS,
		const ITargetPlatform* InTargetPlatform) const;
	void Verify(UCookOnTheFlyServer& COTFS, const ITargetPlatform* InTargetPlatform, bool bFullReferencesExpected);
	static void MoveToCompactBinaryAndClear(FCbWriter& Writer, bool& bOutHasData);
	static bool AppendFromCompactBinary(FCbFieldView Field);

private:
	void WriteToCompactBinary(FCbWriter& Writer);
	bool ReadFromCompactBinary(FCbFieldView Field);

	typedef uint32 FEDLNodeID;
	static const FEDLNodeID NodeIDInvalid = static_cast<FEDLNodeID>(-1);

	struct FEDLNodeData;
public: // FEDLNodeHash is public only so that GetTypeHash can be defined
	enum class EObjectEvent : uint8
	{
		Create,
		Serialize,
		Max = Serialize,
	};

	/**
	 * Wrapper around an FEDLNodeData (or around a UObject when searching for an FEDLNodeData corresponding to the UObject)
	 * that provides the hash-by-objectpath to lookup the FEDLNodeData for an objectpath.
	 */
	struct FEDLNodeHash
	{
		FEDLNodeHash(); // creates an uninitialized node; only use this to provide as an out parameter
		FEDLNodeHash(const TArray<FEDLNodeData>* InNodes, FEDLNodeID InNodeID, EObjectEvent InObjectEvent);
		FEDLNodeHash(const TArray<FEDLNodeData>* InNodes, FEDLNodeID InParentNodeID, FName InObjectName, EObjectEvent InObjectEvent);
		FEDLNodeHash(TObjectPtr<UObject> InObject, EObjectEvent InObjectEvent);
		FEDLNodeHash(const FEDLNodeHash& Other);
		bool operator==(const FEDLNodeHash& Other) const;
		FEDLNodeHash& operator=(const FEDLNodeHash& Other);
		friend uint32 GetTypeHash(const FEDLNodeHash& A);

		FName GetName() const;
		bool TryGetParent(FEDLNodeHash& Parent) const;
		EObjectEvent GetObjectEvent() const;

	private:
		static uint32 GetTypeHashInternal(const FEDLNodeHash& A);

		struct FNodeTypeData
		{
			/**
			 * The array of nodes from the FEDLCookChecker; this is how we lookup the node for the NodeID.
			 * Because the FEDLNodeData are elements in an array which can resize and therefore reallocate the nodes, we cannot store the pointer to the node.
			 */
			const TArray<FEDLNodeData>* Nodes;
			/** The identifier for the FEDLNodeData this hash is wrapping. */
			FEDLNodeID NodeID;
		};
		struct FNameTypeData
		{
			FName ObjectName;
			/** The array of nodes from the FEDLCookChecker, the same as used in FNodeTypeData. */
			const TArray<FEDLNodeData>* Nodes;
			FEDLNodeID ParentID;
		};
		struct FObjectTypeData
		{
			TObjectPtr<const UObject> Object;
		};
		enum class ENodeHashType : uint8
		{
			Node,
			Object,
			NameAndParentNode,
		};
		union
		{
			FNodeTypeData NodeTypeData;
			FObjectTypeData ObjectTypeData;
			FNameTypeData NameTypeData;
		};
		ENodeHashType NodeHashType;
		EObjectEvent ObjectEvent;
	};

private:

	/**
	 * Information about an importer of an FEDLNodeData. Contains the importer's packagename and data about the type
	 * of import. We only need to know which package is doing the import, not each object within the package, so we
	 * track by package name instead of node id.
	 */
	struct FEDLNodeImportData
	{
		FName PackageName;
		bool bHard : 1 = false;
	};

	/**
	 * Node representing either the Create event or Serialize event of a UObject in the graph of runtime dependencies between UObjects.
	 */
	struct FEDLNodeData
	{
		// Note that order of the variables is important to reduce alignment waste in the size of FEDLNodeData.
		/** Name of the UObject represented by this node; full objectpath name is obtainable by traversing parent. */
		FName Name;
		/**
		 * Index of this node in the FEDLCookChecker's Nodes array. This index is used to provide a small-memory-usage
		 * identifier for the node.
		 */
		FEDLNodeID ID;
		/**
		 * Tracks references to this node's UObjects from other packages (which is the reverse of the references
		 * from each node that we track in Edges.) Sorted by PackageName and unique; an importing package
		 * appears at most once and its FEDLNodeImportData is the union of all of its references to this node.
		 */
		TArray<FEDLNodeImportData> ImportingPackagesSorted;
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

		FEDLNodeData() { /* Fields are uninitialized */ }
		FEDLNodeData(FEDLNodeID InID, FEDLNodeID InParentID, FName InName, EObjectEvent InObjectEvent);
		FEDLNodeData(FEDLNodeID InID, FEDLNodeID InParentID, FName InName, FEDLNodeData&& Other);
		FEDLNodeHash GetNodeHash(const FEDLCookChecker& Owner) const;

		FString ToString(const FEDLCookChecker& Owner) const;
		void AppendPathName(const FEDLCookChecker& Owner, FStringBuilderBase& Result) const;
		const FEDLNodeData* GetPackageNode(const FEDLCookChecker& Owner) const;
		void Merge(FEDLNodeData&& Other);
	};

	/**
	 * Hash table of the nodes in Nodes by the hash of their FEDLNodeHash. Size of the graph can be very large on
	 * large projects (20 million vertices, 100 million edges), so this stores an index and a hash per node instead
	 * of a map element per node.
	 */
	class FEDLNodeLookup
	{
	public:
		/** Return the node with the given hash for which IsMatch(NodeID) is true, or NodeIDInvalid if there is none. */
		template <typename PredicateType>
		FEDLNodeID FindByHash(uint32 TypeHash, PredicateType&& IsMatch) const;
		/** Add the node with the given id. Nodes must be added in the order of their ids. */
		void Add(uint32 TypeHash, FEDLNodeID NodeID);
		/** The hash that the node was added with. */
		uint32 GetHash(FEDLNodeID NodeID) const;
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
	struct FEDLEdge
	{
		FEDLNodeID Source = NodeIDInvalid;
		FEDLNodeID Target = NodeIDInvalid;
	};

	FEDLNodeID FindOrAddNode(const FEDLNodeHash& NodeHash);
	FEDLNodeID FindOrAddNode(FEDLNodeData&& NodeData, const FEDLCookChecker& OldOwnerOfNode, FEDLNodeID ParentIDInThis, bool& bNew);
	FEDLNodeID FindNodeByHash(uint32 TypeHash, const FEDLNodeHash& NodeHash) const;
	template <typename AddNodeType>
	void AddImportExportNodeList(TConstArrayView<UE::Cook::FImportExportNode> NodeList, AddNodeType&& AddNode);
	void RecordImportFromPackage(FEDLNodeID NodeId, FName ImportingPackageName, bool bHard);
	void Merge(FEDLCookChecker&& Other);

	/** The edges of Edges grouped by source node; the targets of each source are sorted and unique. */
	struct FEDLEdgeLists
	{
		TConstArrayView<FEDLNodeID> GetTargets(FEDLNodeID SourceID) const;

		/** The targets of node N are Targets[Offsets[N], Offsets[N + 1]). */
		TArray<uint32> Offsets;
		TArray<FEDLNodeID> Targets;
	};

	class FAsyncAddQueue;

	FEDLEdgeLists BuildEdgeLists() const;
	bool CheckForCyclesInner(const FEDLEdgeLists& EdgeLists, TSet<FEDLNodeID>& Visited, TSet<FEDLNodeID>& Stack,
		const FEDLNodeID& Visit, FEDLNodeID& FailNode);
	void AddDependency(FEDLNodeID SourceID, FEDLNodeID TargetID);
	bool IsPackageAvailableAtRuntimeFromAnotherCook(UCookOnTheFlyServer& COTFS, FName PackageName) const;
	/**
	 * Whether the given package will be present at runtime. At ERequiredReachability::TargetPlatform a package can
	 * be cooked without being staged: an unsatisfied import reported by a package that does not ship is not a
	 * problem, and an export in a package that does not ship does not satisfy anyone else's import. Always true at
	 * the other reachabilities, which stage everything they cook.
	 */
	bool IsPackageStaged(UCookOnTheFlyServer& COTFS, FName PackageName) const;
	/** Whether any of the packages importing the node is staged; @see IsPackageStaged. */
	bool IsImportedByAnyStagedPackage(UCookOnTheFlyServer& COTFS, const FEDLNodeData& NodeData) const;

	/**
	 * All the FEDLNodeDatas that have been created for this checker. These are allocated as elements of an array rather than pointers to reduce cputime and
	 * memory due to many small allocations, and to provide index-based identifiers. Nodes are not deleted until the checker is reset.
	 */
	TArray<FEDLNodeData> Nodes;
	/** The lookup of the node for a UObject or for the corresponding node in another thread's FEDLCookChecker. */
	FEDLNodeLookup NodeLookup;

	static constexpr uint32 EdgesChunkBytes = 65536;
	/**
	 * The graph of dependencies between nodes: every edge in the order added, not unique. This format is performant
	 * for our use case, which is a period of Source->Target writes with no reads followed by a read of every edge;
	 * readers group the edges with BuildEdgeLists.
	 */
	TChunkedArray<FEDLEdge, EdgesChunkBytes> Edges;
	/**
	 * Packages that were cooked with LegacyIterative and therefore have an unknown set of exports.
	 * We suppress warnings for exports missing from these packages.
	 */
	TSet<FName> PackagesWithUnknownExports;
	/** The TargetPlatform being monitored; we currently support only a single TargetPlatform. */
	const ITargetPlatform* TargetPlatform = nullptr;

	/** True if the EDLCookChecker should be active; it is turned off if the runtime will not be using EDL. */
	bool bIsActive = false;

	/** When cooking with concurrent saving, each thread has its own FEDLCookChecker, and these are merged after the cook is complete. */
	static FCriticalSection CookCheckerInstanceCritical;
	static TArray<FEDLCookChecker*> CookCheckerInstances;
	/**
	 * The TargetPlatform set from the cooker. Passed through to FEDLCookChecker.TargetPlatform for each thread.
	 * Note that this must match on CookWorkers and CookDirector, currently we rely on SessionPlatforms having the
	 * same order on Director and Workers.
	 */
	static const ITargetPlatform* GlobalTargetPlatform;
	/** The queue behind FEDLCookCheckerThreadState::AddAsync; null until a cook records a platform. */
	static FAsyncAddQueue* AsyncAddQueue;
	/** Wait until all data given to FEDLCookCheckerThreadState::AddAsync has been added. */
	static void FlushAsyncAdds();

	friend FEDLCookCheckerThreadState;
};

/** Per-thread accessor for writing EDL dependencies to global FEDLCookChecker storage. */
struct FEDLCookCheckerThreadState : public TThreadSingleton<FEDLCookCheckerThreadState>
{
	FEDLCookCheckerThreadState();

	void Add(const ITargetPlatform* InTargetPlatform, const UE::Cook::FImportsCheckerData& ImportsCheckerData, FName PackageName)
	{
		Checker.Add(InTargetPlatform, ImportsCheckerData, PackageName);
	}
	/**
	 * Add that returns before the data is recorded; AccumulateAndClear includes it. Takes ImportsCheckerData only
	 * when this checker records InTargetPlatform. Call from one thread at a time.
	 */
	void AddAsync(const ITargetPlatform* InTargetPlatform, UE::Cook::FImportsCheckerData&& ImportsCheckerData,
		FName PackageName);
	void AddArc(const ITargetPlatform* InTargetPlatform, UObject* DepObject, bool bDepIsSerialize, UObject* Export, bool bExportIsSerialize)
	{
		Checker.AddArc(InTargetPlatform, DepObject, bDepIsSerialize, Export, bExportIsSerialize);
	}
	void AddPackageWithUnknownExports(const ITargetPlatform* InTargetPlatform, FName LongPackageName)
	{
		Checker.AddPackageWithUnknownExports(InTargetPlatform, LongPackageName);
	}

private:
	FEDLCookChecker Checker;
	friend TThreadSingleton<FEDLCookCheckerThreadState>;
	friend FEDLCookChecker;
};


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
