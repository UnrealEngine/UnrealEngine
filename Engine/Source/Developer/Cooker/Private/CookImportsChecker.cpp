// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cooker/CookImportsChecker.h"

#include "Algo/BinarySearch.h"
#include "Algo/Sort.h"
#include "Algo/StableSort.h"
#include "Containers/BitArray.h"
#include "Containers/StringView.h"
#include "Cooker/CookEvents.h"
#include "Cooker/CookHost.h"
#include "Cooker/CookPackageData.h"
#include "Cooker/CookPlatformManager.h"
#include "Cooker/CookTypes.h"
#include "Cooker/PackageTracker.h"
#include "CookOnTheSide/CookLog.h"
#include "CookOnTheSide/CookOnTheFlyServer.h"
#include "HAL/LowLevelMemTracker.h"
#include "Logging/LogVerbosity.h"
#include "Logging/StructuredLog.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "Misc/StringBuilder.h"
#include "ProfilingDebugging/ScopedTimers.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinarySerialization.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Tasks/Pipe.h"
#include "Tasks/Task.h"
#include "Templates/Greater.h"
#include "Templates/TypeHash.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectHash.h"

LLM_DEFINE_TAG(EDLCookChecker);

FEDLCookChecker::FEDLNodeHash::FEDLNodeHash()
	: ObjectTypeData { nullptr }
	, NodeHashType(ENodeHashType::Object)
	, ObjectEvent(EObjectEvent::Create)
{
}

FEDLCookChecker::FEDLNodeHash::FEDLNodeHash(const FEDLNodeHash& Other)
	: ObjectTypeData{ nullptr }
	, NodeHashType(ENodeHashType::Object)
	, ObjectEvent(EObjectEvent::Create)
{
	*this = Other;
}

FEDLCookChecker::FEDLNodeHash::FEDLNodeHash(const TArray<FEDLNodeData>* InNodes, FEDLNodeID InNodeID,
	EObjectEvent InObjectEvent)
	: NodeTypeData { InNodes, InNodeID }
	, NodeHashType(ENodeHashType::Node)
	, ObjectEvent(InObjectEvent)
{
}

FEDLCookChecker::FEDLNodeHash::FEDLNodeHash(const TArray<FEDLNodeData>* InNodes, FEDLNodeID InParentNodeID,
	FName InObjectName, EObjectEvent InObjectEvent)
	: NameTypeData{ InObjectName, InNodes, InParentNodeID }
	, NodeHashType(ENodeHashType::NameAndParentNode)
	, ObjectEvent(InObjectEvent)
{
}

FEDLCookChecker::FEDLNodeHash::FEDLNodeHash(TObjectPtr<UObject> InObject, EObjectEvent InObjectEvent)
	: ObjectTypeData{ InObject }
	, NodeHashType(ENodeHashType::Object)
	, ObjectEvent(InObjectEvent)
{
}

bool FEDLCookChecker::FEDLNodeHash::operator==(const FEDLNodeHash& Other) const
{
	if (ObjectEvent != Other.ObjectEvent)
	{
		return false;
	}

	if (GetName() != Other.GetName())
	{
		return false;
	}
	FEDLCookChecker::FEDLNodeHash CurrentThis;
	FEDLCookChecker::FEDLNodeHash CurrentOther;
	bool bCurrentThisValid = TryGetParent(CurrentThis);
	bool bOtherThisValid = Other.TryGetParent(CurrentOther);

	while (bCurrentThisValid && bOtherThisValid)
	{
		if (CurrentThis.GetName() != CurrentOther.GetName())
		{
			return false;
		}
		bCurrentThisValid = CurrentThis.TryGetParent(CurrentThis);
		bOtherThisValid = CurrentOther.TryGetParent(CurrentOther);
	}
	return bCurrentThisValid == bOtherThisValid;
}

FEDLCookChecker::FEDLNodeHash& FEDLCookChecker::FEDLNodeHash::operator=(const FEDLNodeHash& Other)
{
	NodeHashType = Other.NodeHashType;
	switch (NodeHashType)
	{
	case ENodeHashType::Node:
		NodeTypeData.Nodes = Other.NodeTypeData.Nodes;
		NodeTypeData.NodeID = Other.NodeTypeData.NodeID;
		break;
	case ENodeHashType::Object:
		ObjectTypeData.Object = Other.ObjectTypeData.Object;
		break;
	case ENodeHashType::NameAndParentNode:
		NameTypeData.ObjectName = Other.NameTypeData.ObjectName;
		NameTypeData.Nodes = Other.NameTypeData.Nodes;
		NameTypeData.ParentID = Other.NameTypeData.ParentID;
		break;
	default:
		checkNoEntry();
		break;
	}
	ObjectEvent = Other.ObjectEvent;

	return *this;
}

uint32 GetTypeHash(const FEDLCookChecker::FEDLNodeHash& A)
{
	return FEDLCookChecker::FEDLNodeHash::GetTypeHashInternal(A);
}

uint32 FEDLCookChecker::FEDLNodeHash::GetTypeHashInternal(const FEDLCookChecker::FEDLNodeHash& A)
{
	auto GetTypeHashFromNodeOuterChain =
		[](uint32 Hash, const TArray<FEDLCookChecker::FEDLNodeData>& Nodes, FEDLCookChecker::FEDLNodeID ParentNodeID,
			FName ObjectName)
		{
			Hash = HashCombine(Hash, GetTypeHash(ObjectName));
			while (ParentNodeID != NodeIDInvalid)
			{
				const FEDLCookChecker::FEDLNodeData& ParentNode = Nodes[ParentNodeID];
				Hash = HashCombine(Hash, GetTypeHash(ParentNode.Name));
				ParentNodeID = ParentNode.ParentID;
			}
			return Hash;
		};

	uint32 Hash = 0;
	switch (A.NodeHashType)
	{
	case ENodeHashType::Node:
	{
		const TArray<FEDLCookChecker::FEDLNodeData>& Nodes = *A.NodeTypeData.Nodes;
		const FEDLCookChecker::FEDLNodeData& Node = Nodes[A.NodeTypeData.NodeID];
		Hash = GetTypeHashFromNodeOuterChain(Hash, Nodes, Node.ParentID, Node.Name);
		break;
	}
	case ENodeHashType::Object:
	{
		TObjectPtr<const UObject> Object = A.ObjectTypeData.Object;
		while (Object)
		{
			Hash = HashCombine(Hash, GetTypeHash(Object.GetFName()));
			Object = Object.GetOuter();
		}
		break;
	}
	case ENodeHashType::NameAndParentNode:
	{
		const TArray<FEDLCookChecker::FEDLNodeData>& Nodes = *A.NameTypeData.Nodes;
		Hash = GetTypeHashFromNodeOuterChain(Hash, Nodes, A.NameTypeData.ParentID, A.NameTypeData.ObjectName);
		break;
	}
	default:
		checkNoEntry();
		break;
	}

	return (Hash << 1) | (uint32)A.ObjectEvent;
}

FName FEDLCookChecker::FEDLNodeHash::GetName() const
{
	switch (NodeHashType)
	{
	case ENodeHashType::Node:
		return (*NodeTypeData.Nodes)[NodeTypeData.NodeID].Name;
	case ENodeHashType::Object:
		return ObjectTypeData.Object.GetFName();
	case ENodeHashType::NameAndParentNode:
		return NameTypeData.ObjectName;
	default:
		checkNoEntry();
		return NAME_None;
	}
}

bool FEDLCookChecker::FEDLNodeHash::TryGetParent(FEDLCookChecker::FEDLNodeHash& Parent) const
{
	EObjectEvent ParentObjectEvent = EObjectEvent::Create; // For purposes of parents, which is used only to get the ObjectPath, we always use the Create version of the node as the parent
	switch (NodeHashType)
	{
	case ENodeHashType::Node:
	{
		FEDLNodeID ParentID = (*NodeTypeData.Nodes)[NodeTypeData.NodeID].ParentID;
		if (ParentID != NodeIDInvalid)
		{
			Parent = FEDLNodeHash(NodeTypeData.Nodes, ParentID, ParentObjectEvent);
			return true;
		}
		return false;
	}
	case ENodeHashType::Object:
	{
		TObjectPtr<UObject> ParentObject = ObjectTypeData.Object.GetOuter();
		if (ParentObject)
		{
			Parent = FEDLNodeHash(ParentObject, ParentObjectEvent);
			return true;
		}
		return false;
	}
	case ENodeHashType::NameAndParentNode:
		if (NameTypeData.ParentID != NodeIDInvalid)
		{
			Parent = FEDLNodeHash(NameTypeData.Nodes, NameTypeData.ParentID, ParentObjectEvent);
			return true;
		}
		return false;
	default:
		checkNoEntry();
		return false;
	}
}

FEDLCookChecker::EObjectEvent FEDLCookChecker::FEDLNodeHash::GetObjectEvent() const
{
	return ObjectEvent;
}

FEDLCookChecker::FEDLNodeData::FEDLNodeData(FEDLNodeID InID, FEDLNodeID InParentID, FName InName, EObjectEvent InObjectEvent)
	: Name(InName)
	, ID(InID)
	, ParentID(InParentID)
	, ObjectEvent(InObjectEvent)
	, bIsExport(false)
{
}

FEDLCookChecker::FEDLNodeData::FEDLNodeData(FEDLNodeID InID, FEDLNodeID InParentID, FName InName, FEDLNodeData&& Other)
	: Name(InName)
	, ID(InID)
	, ImportingPackagesSorted(MoveTemp(Other.ImportingPackagesSorted))
	, ParentID(InParentID)
	, ObjectEvent(Other.ObjectEvent)
	, bIsExport(Other.bIsExport)
{
	// Note that Other Name and ParentID must be unmodified, since they might still be needed to compare the paths of
	// its children
	Other.ImportingPackagesSorted.Empty();
}

FEDLCookChecker::FEDLNodeHash FEDLCookChecker::FEDLNodeData::GetNodeHash(const FEDLCookChecker& Owner) const
{
	return FEDLNodeHash(&Owner.Nodes, ID, ObjectEvent);
}

FString FEDLCookChecker::FEDLNodeData::ToString(const FEDLCookChecker& Owner) const
{
	TStringBuilder<NAME_SIZE> Result;
	switch (ObjectEvent)
	{
	case EObjectEvent::Create:
		Result << TEXT("Create:");
		break;
	case EObjectEvent::Serialize:
		Result << TEXT("Serialize:");
		break;
	default:
		check(false);
		break;
	}
	AppendPathName(Owner, Result);
	return FString(Result);
}

void FEDLCookChecker::FEDLNodeData::AppendPathName(const FEDLCookChecker& Owner, FStringBuilderBase& Result) const
{
	if (ParentID != NodeIDInvalid)
	{
		const FEDLNodeData& ParentNode = Owner.Nodes[ParentID];
		ParentNode.AppendPathName(Owner, Result);
		bool bParentIsOutermost = ParentNode.ParentID == NodeIDInvalid;
		Result << (bParentIsOutermost ? TEXT(".") : SUBOBJECT_DELIMITER);
	}
	Name.AppendString(Result);
}

const FEDLCookChecker::FEDLNodeData* FEDLCookChecker::FEDLNodeData::GetPackageNode(const FEDLCookChecker& Owner) const
{
	if (ParentID != NodeIDInvalid)
	{
		// @todo ExternalPackages: We need to store ExternalPackage pointers on the Node and return that
		return Owner.Nodes[ParentID].GetPackageNode(Owner);
	}
	return this;
}

void FEDLCookChecker::FEDLNodeData::Merge(FEDLCookChecker::FEDLNodeData&& Other)
{
	check(ObjectEvent == Other.ObjectEvent);
	bIsExport = bIsExport || Other.bIsExport;

	ImportingPackagesSorted.Append(Other.ImportingPackagesSorted);
	Algo::SortBy(ImportingPackagesSorted,
		[](const FEDLNodeImportData& ImportData) { return ImportData.PackageName; }, FNameFastLess());
	// Coalesce neighboring FEDLNodeImportData with duplicate packagenames.
	int32 NumWritten = 0;
	for (int32 Index = 0; Index < ImportingPackagesSorted.Num(); ++Index)
	{
		const FEDLNodeImportData& ImportData = ImportingPackagesSorted[Index];
		FEDLNodeImportData* Previous = NumWritten > 0 ? &ImportingPackagesSorted[NumWritten - 1] : nullptr;
		if (Previous && Previous->PackageName == ImportData.PackageName)
		{
			Previous->bHard = Previous->bHard || ImportData.bHard;
		}
		else
		{
			ImportingPackagesSorted[NumWritten++] = ImportData;
		}
	}
	ImportingPackagesSorted.SetNum(NumWritten, EAllowShrinking::Yes);
}

FEDLCookCheckerThreadState::FEDLCookCheckerThreadState()
{
	FScopeLock CookCheckerInstanceLock(&FEDLCookChecker::CookCheckerInstanceCritical);
	Checker.SetActiveIfNeeded(FEDLCookChecker::GlobalTargetPlatform);
	FEDLCookChecker::CookCheckerInstances.Add(&Checker);
}

/**
 * Adds FImportsCheckerData to a checker of its own on a task thread, in the order given. The checker is one of
 * CookCheckerInstances, so AccumulateAndClear merges it with the per-thread checkers.
 * Add and Flush are safe to call from any thread, but an Add that races a Flush can be added after the Flush returns.
 */
class FEDLCookChecker::FAsyncAddQueue
{
public:
	FAsyncAddQueue();

	void Add(const ITargetPlatform* InTargetPlatform, UE::Cook::FImportsCheckerData&& ImportsCheckerData,
		FName PackageName);
	/**
	 * Wait until everything given to Add is in the checker. The tasks lock CookCheckerInstanceCritical, so the caller
	 * must not hold it.
	 */
	void Flush();

private:
	struct FPendingAdd
	{
		const ITargetPlatform* TargetPlatform = nullptr;
		FName PackageName;
		UE::Cook::FImportsCheckerData ImportsCheckerData;
	};

	/** Caller must hold PendingCritical. */
	void LaunchPending();

	/** Packages are added in batches so that the cost of a task is shared by many packages. */
	static constexpr int32 BatchSize = 256;

	/** Guards Pending and LastLaunched. Never held together with CookCheckerInstanceCritical. */
	FCriticalSection PendingCritical;
	TArray<FPendingAdd> Pending;
	UE::Tasks::FPipe Pipe;
	/** The pipe runs its tasks in launch order, so this one completes last. */
	UE::Tasks::FTask LastLaunched;
	/**
	 * Accessed under CookCheckerInstanceCritical, by the tasks of Pipe and by the functions that visit
	 * CookCheckerInstances.
	 */
	FEDLCookChecker Checker;
};

FEDLCookChecker::FAsyncAddQueue::FAsyncAddQueue()
	: Pipe(TEXT("EDLCookCheckerAsyncAdd"))
{
	FScopeLock CookCheckerInstanceLock(&CookCheckerInstanceCritical);
	Checker.SetActiveIfNeeded(GlobalTargetPlatform);
	CookCheckerInstances.Add(&Checker);
}

void FEDLCookChecker::FAsyncAddQueue::Add(const ITargetPlatform* InTargetPlatform,
	UE::Cook::FImportsCheckerData&& ImportsCheckerData, FName PackageName)
{
	FScopeLock PendingLock(&PendingCritical);
	Pending.Add(FPendingAdd{ InTargetPlatform, PackageName, MoveTemp(ImportsCheckerData) });
	if (Pending.Num() >= BatchSize)
	{
		LaunchPending();
	}
}

void FEDLCookChecker::FAsyncAddQueue::Flush()
{
	UE::Tasks::FTask LastTask;
	{
		FScopeLock PendingLock(&PendingCritical);
		LaunchPending();
		LastTask = LastLaunched;
	}
	LastTask.Wait();
}

void FEDLCookChecker::FAsyncAddQueue::LaunchPending()
{
	if (Pending.IsEmpty())
	{
		return;
	}
	LastLaunched = Pipe.Launch(TEXT("EDLCookCheckerAsyncAdd"), [this, Batch = MoveTemp(Pending)]()
		{
			FScopeLock CookCheckerInstanceLock(&CookCheckerInstanceCritical);
			for (const FPendingAdd& PendingAdd : Batch)
			{
				Checker.Add(PendingAdd.TargetPlatform, PendingAdd.ImportsCheckerData, PendingAdd.PackageName);
			}
		});
	Pending.Reset(BatchSize);
}

void FEDLCookChecker::FlushAsyncAdds()
{
	if (AsyncAddQueue)
	{
		AsyncAddQueue->Flush();
	}
}

void FEDLCookCheckerThreadState::AddAsync(const ITargetPlatform* InTargetPlatform,
	UE::Cook::FImportsCheckerData&& ImportsCheckerData, FName PackageName)
{
	// The test FEDLCookChecker::Add makes, so that data it would ignore is not queued.
	if (!Checker.bIsActive || !Checker.HasTargetPlatform(InTargetPlatform) || ImportsCheckerData.IsEmpty())
	{
		return;
	}
	// A checker is only active after StartSavingEDLCookInfoForVerification set a platform, which creates the queue.
	check(FEDLCookChecker::AsyncAddQueue);
	FEDLCookChecker::AsyncAddQueue->Add(InTargetPlatform, MoveTemp(ImportsCheckerData), PackageName);
}

void FEDLCookChecker::SetActiveIfNeeded(const ITargetPlatform* InTargetPlatform)
{
	TargetPlatform = InTargetPlatform;
	bIsActive = TargetPlatform != nullptr;
}

void FEDLCookChecker::Reset()
{
	check(!UE::IsSavingPackage());

	Nodes.Reset();
	NodeLookup.Empty();
	Edges.Empty();
	PackagesWithUnknownExports.Reset();
	bIsActive = false;
	TargetPlatform = nullptr;
}

void FEDLCookChecker::RecordImportFromPackage(FEDLNodeID NodeId, FName ImportingPackageName, bool bHard)
{
	FEDLNodeData& NodeData = Nodes[NodeId];
	TArray<FEDLNodeImportData>& Sorted = NodeData.ImportingPackagesSorted;
	int32 InsertionIndex = Algo::LowerBoundBy(Sorted, ImportingPackageName,
		[](const FEDLNodeImportData& ImportData) { return ImportData.PackageName; }, FNameFastLess());
	if (InsertionIndex == Sorted.Num() || Sorted[InsertionIndex].PackageName != ImportingPackageName)
	{
		Sorted.Insert(FEDLNodeImportData{ ImportingPackageName, bHard }, InsertionIndex);
	}
	else
	{
		// The package already references this node; the recorded reference is the union of all of its references,
		// so a hard reference from any of them makes the recorded reference hard.
		FEDLNodeImportData& ImportData = Sorted[InsertionIndex];
		ImportData.bHard = ImportData.bHard || bHard;
	}
}

template <typename AddNodeType>
void FEDLCookChecker::AddImportExportNodeList(TConstArrayView<UE::Cook::FImportExportNode> NodeList, AddNodeType&& AddNode)
{
	// See the comment in FImportsCheckerData::ObjectListToNodeList, this is the same algorithm. Recursively
	// calculate and cache EDLNodes for parent nodes.
	TArray<int32, TInlineAllocator<10>> Stack;
	TArray<FEDLNodeID> NodeIDForExternalIndex;
	NodeIDForExternalIndex.SetNumUninitialized(NodeList.Num());
	for (FEDLNodeID& NodeID : NodeIDForExternalIndex)
	{
		NodeID = NodeIDInvalid;
	}
	for (int32 ExternalIndex = 0; ExternalIndex < NodeList.Num(); ++ExternalIndex)
	{
		check(Stack.IsEmpty());
		FEDLNodeID ParentNodeID = NodeIDInvalid;
		int32 CurrentExternalIndex = ExternalIndex;
		while (CurrentExternalIndex != -1)
		{
			FEDLNodeID& CurrentNodeID = NodeIDForExternalIndex[CurrentExternalIndex];
			if (CurrentNodeID == NodeIDInvalid)
			{
				const UE::Cook::FImportExportNode& Node = NodeList[CurrentExternalIndex];
				if (Node.ParentId != -1 && ParentNodeID == NodeIDInvalid)
				{
					Stack.Push(CurrentExternalIndex);
					CurrentExternalIndex = Node.ParentId;
					continue;
				}

				CurrentNodeID = FindOrAddNode(FEDLNodeHash(&Nodes, ParentNodeID,
					Node.ObjectName, EObjectEvent::Serialize));
				AddNode(Node, CurrentNodeID, ParentNodeID);
			}

			check(CurrentNodeID != NodeIDInvalid);
			ParentNodeID = CurrentNodeID;
			CurrentExternalIndex = !Stack.IsEmpty() ? Stack.Pop(EAllowShrinking::No) : -1;
		}
	}
}

void FEDLCookChecker::Add(const ITargetPlatform* InTargetPlatform,
	const UE::Cook::FImportsCheckerData& ImportsCheckerData, FName PackageName)
{
	if (!bIsActive || InTargetPlatform != TargetPlatform)
	{
		return;
	}
	LLM_SCOPE_BYTAG(EDLCookChecker);

	AddImportExportNodeList(ImportsCheckerData.Exports,
		[this](const UE::Cook::FImportExportNode& ExportNode, FEDLNodeID SerializeID, FEDLNodeID ParentNodeID)
		{
			// AddImportExportNodeList added the Serialize node for us, we also need to add the Create node
			FEDLNodeID CreateID = FindOrAddNode(FEDLNodeHash(&Nodes, ParentNodeID,
				ExportNode.ObjectName, EObjectEvent::Create));

			Nodes[SerializeID].bIsExport = true;
			Nodes[CreateID].bIsExport = true;

			// every export must be created before it can be serialized...
			// these arcs are implicit and not listed in any table.
			AddDependency(SerializeID, CreateID);
		});

	AddImportExportNodeList(ImportsCheckerData.Imports,
		[PackageName, this]
		(const UE::Cook::FImportExportNode& ImportNode, FEDLNodeID NodeID, FEDLNodeID ParentNodeID)
		{
			RecordImportFromPackage(NodeID, PackageName, true /* bHard */);
		});

	AddImportExportNodeList(ImportsCheckerData.SoftImports,
		[PackageName, this]
		(const UE::Cook::FImportExportNode& ImportNode, FEDLNodeID NodeID, FEDLNodeID ParentNodeID)
		{
			RecordImportFromPackage(NodeID, PackageName, false /* bHard */);
		});
}

void FEDLCookChecker::AddArc(const ITargetPlatform* InTargetPlatform, UObject* DepObject, bool bDepIsSerialize,
	UObject* Export, bool bExportIsSerialize)
{
	if (!bIsActive || InTargetPlatform != TargetPlatform)
	{
		return;
	}

	LLM_SCOPE_BYTAG(EDLCookChecker);
	FEDLNodeID ExportID = FindOrAddNode(FEDLNodeHash(Export, bExportIsSerialize ? EObjectEvent::Serialize : EObjectEvent::Create));
	FEDLNodeID DepID = FindOrAddNode(FEDLNodeHash(DepObject, bDepIsSerialize ? EObjectEvent::Serialize : EObjectEvent::Create));
	AddDependency(ExportID, DepID);
}

void FEDLCookChecker::AddPackageWithUnknownExports(const ITargetPlatform* InTargetPlatform, FName LongPackageName)
{
	if (!bIsActive || InTargetPlatform != TargetPlatform)
	{
		return;
	}

	LLM_SCOPE_BYTAG(EDLCookChecker);
	PackagesWithUnknownExports.Add(LongPackageName);
}

bool FEDLCookChecker::HasTargetPlatform(const ITargetPlatform* InTargetPlatform) const
{
	return InTargetPlatform == TargetPlatform;
}

void FEDLCookChecker::AddDependency(FEDLNodeID SourceID, FEDLNodeID TargetID)
{
	// Add the edge; to save time don't check for uniqueness. BuildEdgeLists removes duplicates.
	// TChunkedArray counts its elements and chunks in int32 without checking for overflow.
	checkf(Edges.Num() < MAX_int32 - static_cast<int32>(EdgesChunkBytes / sizeof(FEDLEdge)),
		TEXT("FEDLCookChecker has too many edges."));
	Edges.AddElement(FEDLEdge{ SourceID, TargetID });
}

void FEDLCookChecker::StartSavingEDLCookInfoForVerification(const ITargetPlatform* InTargetPlatform)
{
	LLM_SCOPE_BYTAG(EDLCookChecker);

	bool bGlobalIsActive = !FParse::Param(FCommandLine::Get(), TEXT("DisableEDLCookChecker"));
	if (!bGlobalIsActive)
	{
		InTargetPlatform = nullptr;
	}

	FlushAsyncAdds();
	if (InTargetPlatform && !AsyncAddQueue)
	{
		// Never destroyed: its checker stays in CookCheckerInstances, and a process can exit with tasks in its pipe.
		AsyncAddQueue = new FAsyncAddQueue();
	}

	FScopeLock CookCheckerInstanceLock(&CookCheckerInstanceCritical);
	GlobalTargetPlatform = InTargetPlatform;
	for (FEDLCookChecker* Checker : CookCheckerInstances)
	{
		Checker->Reset();
		Checker->SetActiveIfNeeded(GlobalTargetPlatform);
	}
}

void FEDLCookChecker::Shutdown()
{
	FlushAsyncAdds();
	FScopeLock CookCheckerInstanceLock(&CookCheckerInstanceCritical);
	for (FEDLCookChecker* Checker : CookCheckerInstances)
	{
		Checker->Reset();
	}
	GlobalTargetPlatform = nullptr;
}

TConstArrayView<FEDLCookChecker::FEDLNodeID> FEDLCookChecker::FEDLEdgeLists::GetTargets(FEDLNodeID SourceID) const
{
	const uint32 Begin = Offsets[SourceID];
	return TConstArrayView<FEDLNodeID>(Targets.GetData() + Begin, static_cast<int32>(Offsets[SourceID + 1] - Begin));
}

FEDLCookChecker::FEDLEdgeLists FEDLCookChecker::BuildEdgeLists() const
{
	FEDLEdgeLists Result;
	const int32 NumNodes = Nodes.Num();

	// Counting sort of the edges by source.
	Result.Offsets.SetNumZeroed(NumNodes + 1);
	for (const FEDLEdge& Edge : Edges)
	{
		++Result.Offsets[Edge.Source + 1];
	}
	for (int32 NodeIndex = 0; NodeIndex < NumNodes; ++NodeIndex)
	{
		Result.Offsets[NodeIndex + 1] += Result.Offsets[NodeIndex];
	}
	Result.Targets.SetNumUninitialized(Edges.Num());
	{
		TArray<uint32> WriteOffsets(Result.Offsets);
		for (const FEDLEdge& Edge : Edges)
		{
			Result.Targets[WriteOffsets[Edge.Source]++] = Edge.Target;
		}
	}

	// Sort the targets of each source and remove duplicates, moving the lists down over the removed elements.
	uint32 ReadBegin = 0;
	uint32 WriteIndex = 0;
	for (int32 NodeIndex = 0; NodeIndex < NumNodes; ++NodeIndex)
	{
		const uint32 ReadEnd = Result.Offsets[NodeIndex + 1];
		Algo::Sort(MakeArrayView(Result.Targets.GetData() + ReadBegin, static_cast<int32>(ReadEnd - ReadBegin)));
		Result.Offsets[NodeIndex] = WriteIndex;
		for (uint32 ReadIndex = ReadBegin; ReadIndex < ReadEnd; ++ReadIndex)
		{
			const FEDLNodeID Target = Result.Targets[ReadIndex];
			if (ReadIndex == ReadBegin || Target != Result.Targets[WriteIndex - 1])
			{
				Result.Targets[WriteIndex++] = Target;
			}
		}
		ReadBegin = ReadEnd;
	}
	Result.Offsets[NumNodes] = WriteIndex;
	Result.Targets.SetNum(static_cast<int32>(WriteIndex), EAllowShrinking::No);
	return Result;
}

bool FEDLCookChecker::CheckForCyclesInner(const FEDLEdgeLists& EdgeLists, TSet<FEDLNodeID>& Visited,
	TSet<FEDLNodeID>& Stack, const FEDLNodeID& Visit, FEDLNodeID& FailNode)
{
	bool bResult = false;
	if (Stack.Contains(Visit))
	{
		FailNode = Visit;
		bResult = true;
	}
	else
	{
		bool bWasAlreadyTested = false;
		Visited.Add(Visit, &bWasAlreadyTested);
		if (!bWasAlreadyTested)
		{
			Stack.Add(Visit);
			TConstArrayView<FEDLNodeID> EdgeList = EdgeLists.GetTargets(Visit);
			for (int32 EdgeListIndex = 0; !bResult && EdgeListIndex < EdgeList.Num(); ++EdgeListIndex)
			{
				bResult = CheckForCyclesInner(EdgeLists, Visited, Stack, EdgeList[EdgeListIndex], FailNode);
			}
			Stack.Remove(Visit);
		}
	}
	UE_CLOGF(bResult && Stack.Contains(FailNode), LogSavePackage, Error, "Cycle Node %ls", *Nodes[Visit].ToString(*this));
	return bResult;
}

template <typename PredicateType>
FEDLCookChecker::FEDLNodeID FEDLCookChecker::FEDLNodeLookup::FindByHash(uint32 TypeHash, PredicateType&& IsMatch) const
{
	for (uint32 NodeID = Table.First(TypeHash); Table.IsValid(NodeID); NodeID = Table.Next(NodeID))
	{
		if (Hashes[NodeID] == TypeHash && IsMatch(NodeID))
		{
			return NodeID;
		}
	}
	return NodeIDInvalid;
}

uint32 FEDLCookChecker::FEDLNodeLookup::GetHash(FEDLNodeID NodeID) const
{
	return Hashes[NodeID];
}

int32 FEDLCookChecker::FEDLNodeLookup::Num() const
{
	return Hashes.Num();
}

void FEDLCookChecker::FEDLNodeLookup::Reserve(int32 NumNodes)
{
	Hashes.Reserve(NumNodes);
}

void FEDLCookChecker::FEDLNodeLookup::FreeTable()
{
	Table.Free();
}

FEDLCookChecker::FEDLNodeID FEDLCookChecker::FindNodeByHash(uint32 TypeHash, const FEDLNodeHash& NodeHash) const
{
	return NodeLookup.FindByHash(TypeHash, [this, &NodeHash](FEDLNodeID NodeID)
		{
			return Nodes[NodeID].GetNodeHash(*this) == NodeHash;
		});
}

void FEDLCookChecker::FEDLNodeLookup::Add(uint32 TypeHash, FEDLNodeID NodeID)
{
	check(NodeID == static_cast<FEDLNodeID>(Hashes.Num()));
	Hashes.Add(TypeHash);

	// FHashTable computes the byte sizes of its hash and index in uint32.
	constexpr uint32 MinHashSize = 1024;
	constexpr uint32 MaxHashSize = 1u << 29;
	constexpr uint32 MaxNumNodes = 1u << 30;
	const uint32 NumNodes = static_cast<uint32>(Hashes.Num());
	checkf(NumNodes <= MaxNumNodes, TEXT("FEDLCookChecker has too many nodes."));
	const uint32 HashSize = FMath::Clamp(FMath::RoundUpToPowerOfTwo(NumNodes), MinHashSize, MaxHashSize);
	// FHashTable::Add may only grow the index of an allocated table: growing an unallocated one truncates its hash
	// mask to 16 bits.
	if (Table.GetIndexSize() != 0 && Table.GetHashSize() == HashSize)
	{
		Table.Add(TypeHash, NodeID);
		return;
	}

	// FHashTable grows its index but not its hash, so allocate both at the new size and relink every node; the
	// stored hashes make this a linear pass.
	Table.Clear(HashSize, FMath::Max(HashSize, NumNodes));
	for (FEDLNodeID ExistingID = 0; ExistingID < NumNodes; ++ExistingID)
	{
		Table.Add(Hashes[ExistingID], ExistingID);
	}
}

void FEDLCookChecker::FEDLNodeLookup::Empty()
{
	Table.Free();
	Hashes.Empty();
}

FEDLCookChecker::FEDLNodeID FEDLCookChecker::FindOrAddNode(const FEDLNodeHash& NodeHash)
{
	uint32 TypeHash = GetTypeHash(NodeHash);
	FEDLNodeID ExistingID = FindNodeByHash(TypeHash, NodeHash);
	if (ExistingID != NodeIDInvalid)
	{
		return ExistingID;
	}

	FName Name = NodeHash.GetName();
	FEDLNodeHash ParentHash;
	FEDLNodeID ParentID = NodeHash.TryGetParent(ParentHash) ? FindOrAddNode(ParentHash) : NodeIDInvalid;
	FEDLNodeID NodeID = Nodes.Num();
	Nodes.Emplace(NodeID, ParentID, Name, NodeHash.GetObjectEvent());
	NodeLookup.Add(TypeHash, NodeID);
	return NodeID;
}

FEDLCookChecker::FEDLNodeID FEDLCookChecker::FindOrAddNode(FEDLNodeData&& NodeData, const FEDLCookChecker& OldOwnerOfNode, FEDLNodeID ParentIDInThis, bool& bNew)
{
	// Note that NodeData's Name and ParentID must be unmodified, since they might still be needed to compare the paths
	// of its children

	FEDLNodeHash NodeHash = NodeData.GetNodeHash(OldOwnerOfNode);
	// The hash depends only on the object path and event, so the hash stored by the old owner is valid in this.
	uint32 TypeHash = OldOwnerOfNode.NodeLookup.GetHash(NodeData.ID);
	checkSlow(TypeHash == GetTypeHash(NodeHash));
	FEDLNodeID ExistingID = FindNodeByHash(TypeHash, NodeHash);
	if (ExistingID != NodeIDInvalid)
	{
		bNew = false;
		return ExistingID;
	}

	FEDLNodeID NodeID = Nodes.Num();
	Nodes.Emplace(NodeID, ParentIDInThis, NodeData.Name, MoveTemp(NodeData));
	NodeLookup.Add(TypeHash, NodeID);
	bNew = true;
	return NodeID;
}

void FEDLCookChecker::Merge(FEDLCookChecker&& Other)
{
	if (Nodes.Num() == 0)
	{
		Swap(Nodes, Other.Nodes);
		Swap(NodeLookup, Other.NodeLookup);
		Swap(Edges, Other.Edges);
	}
	else
	{
		// We will be invalidating the nodes that Other's lookup refers to in the Other.Nodes loop, so free its table
		// now to avoid using it by accident. FindOrAddNode still reads the hashes of Other's nodes.
		Other.NodeLookup.FreeTable();
		check(Other.NodeLookup.Num() == Other.Nodes.Num());

		TArray<FEDLNodeID> RemapIDs;
		RemapIDs.Reserve(Other.Nodes.Num());
		for (FEDLNodeData& NodeData : Other.Nodes)
		{
			FEDLNodeID ParentID;
			if (NodeData.ParentID == NodeIDInvalid)
			{
				ParentID = NodeIDInvalid;
			}
			else
			{
				// Parents should be earlier in the nodes list than children, since we always FindOrAdd the parent (and hence add it to the nodelist) when creating the child.
				// Since the parent is earlier in the nodes list, we have already transferred it, and its ID in this->Nodes is therefore RemapIDs[Other.ParentID]
				check(NodeData.ParentID < NodeData.ID);
				ParentID = RemapIDs[NodeData.ParentID];
			}

			bool bNew;
			FEDLNodeID NodeID = FindOrAddNode(MoveTemp(NodeData), Other, ParentID, bNew);
			if (!bNew)
			{
				Nodes[NodeID].Merge(MoveTemp(NodeData));
			}
			RemapIDs.Add(NodeID);
		}

		for (const FEDLEdge& Edge : Other.Edges)
		{
			AddDependency(RemapIDs[Edge.Source], RemapIDs[Edge.Target]);
		}

		Other.Edges.Empty();
		Other.NodeLookup.Empty();
		Other.Nodes.Empty();
	}

	if (PackagesWithUnknownExports.Num() == 0)
	{
		Swap(PackagesWithUnknownExports, Other.PackagesWithUnknownExports);
	}
	else
	{
		PackagesWithUnknownExports.Reserve(Other.PackagesWithUnknownExports.Num());
		for (FName PackageName : Other.PackagesWithUnknownExports)
		{
			PackagesWithUnknownExports.Add(PackageName);
		}
		Other.PackagesWithUnknownExports.Empty();
	}
}

FEDLCookChecker FEDLCookChecker::AccumulateAndClear()
{
	FlushAsyncAdds();

	FEDLCookChecker Accumulator;

	FScopeLock CookCheckerInstanceLock(&CookCheckerInstanceCritical);
	// Merging into an empty checker takes the other checker's nodes as they are, and every later merge takes time for
	// each node it merges, so start with the checker that has the most nodes.
	TArray<FEDLCookChecker*> LargestFirst = CookCheckerInstances;
	Algo::StableSortBy(LargestFirst, [](const FEDLCookChecker* Checker) { return Checker->Nodes.Num(); },
		TGreater<>());
	for (FEDLCookChecker* Checker : LargestFirst)
	{
		if (Checker->bIsActive)
		{
			if (!Accumulator.bIsActive)
			{
				Accumulator.TargetPlatform = GlobalTargetPlatform;
				Accumulator.bIsActive = true;
			}
			Accumulator.Merge(MoveTemp(*Checker));
			Checker->Reset();
			Checker->SetActiveIfNeeded(GlobalTargetPlatform);
		}
	}
	return Accumulator;
}

namespace
{

bool IsAvailableAtRuntimeFromAnotherCook(UE::Cook::EWhereCooked WhereCooked)
{
	using namespace UE::Cook;
	static_assert((int32)EWhereCooked::Count == 4, "Need to update this function for the new value");
	switch (WhereCooked)
	{
	case EWhereCooked::ThisSession:
		return false;
	case EWhereCooked::BaseGame:
		return true;
	case EWhereCooked::ExtraReleaseVersionAssets:
		return true;
	case EWhereCooked::PluginDependency:
		return true;
	default:
		checkNoEntry();
		return false;
	}
}

} // anonymous namespace

bool FEDLCookChecker::IsPackageAvailableAtRuntimeFromAnotherCook(UCookOnTheFlyServer& COTFS, FName PackageName) const
{
	using namespace UE::Cook;

	if (PackagesWithUnknownExports.Contains(PackageName))
	{
		// e.g. Package was skipped by LegacyIterative in the current cook.
		return true;
	}

	const FPackageData* PackageData = COTFS.PackageDatas->FindPackageDataByPackageName(PackageName);
	const FPackagePlatformData* PackagePlatformData =
		PackageData ? PackageData->FindPlatformData(TargetPlatform) : nullptr;
	if (PackagePlatformData && IsAvailableAtRuntimeFromAnotherCook(PackagePlatformData->GetWhereCooked()))
	{
		// The node is in a package that was cooked in another cook, e.g. the base game or a plugin dependency;
		// this is another source of packages with unknown exports. We know the package will be available at
		// runtime, and we make the assumption that the export within it was cooked and will be available at runtime.
		return true;
	}
	return false;
}

bool FEDLCookChecker::IsPackageStaged(UCookOnTheFlyServer& COTFS, FName PackageName) const
{
	using namespace UE::Cook;

	if (COTFS.RequiredReachability != ERequiredReachability::TargetPlatform)
	{
		// The other reachabilities stage every package they cook.
		return true;
	}

	const FPackageData* PackageData = COTFS.PackageDatas->FindPackageDataByPackageName(PackageName);
	const FPackagePlatformData* PackagePlatformData =
		PackageData ? PackageData->FindPlatformData(TargetPlatform) : nullptr;
	if (!PackagePlatformData)
	{
		// We have no record of the package, so we cannot tell; assume it ships. For an importing package that
		// reports rather than silently dropping the check, and for a target package it avoids inventing a
		// missing-content report about a package we know nothing about.
		return true;
	}
	return PackagePlatformData->IsReachable(EReachability::TargetStaged);
}

bool FEDLCookChecker::IsImportedByAnyStagedPackage(UCookOnTheFlyServer& COTFS, const FEDLNodeData& NodeData) const
{
	for (const FEDLNodeImportData& ImportData : NodeData.ImportingPackagesSorted)
	{
		if (IsPackageStaged(COTFS, ImportData.PackageName))
		{
			return true;
		}
	}
	return false;
}

TSet<FName> FEDLCookChecker::GetReferencedUncookedPackages(UCookOnTheFlyServer& COTFS,
	const ITargetPlatform* InTargetPlatform) const
{
	using namespace UE::Cook;

	LLM_SCOPE_BYTAG(EDLCookChecker);

	TSet<FName> Result;
	if (!bIsActive || InTargetPlatform != TargetPlatform)
	{
		return Result;
	}

	for (const FEDLNodeData& NodeData : Nodes)
	{
		// If nothing is importing the node then we do not have a reference to an uncooked package.
		if (NodeData.ImportingPackagesSorted.IsEmpty())
		{
			continue;
		}

		const FEDLNodeData* NodeDataOfExportPackage = NodeData.GetPackageNode(*this);
		FName TargetPackageName = NodeDataOfExportPackage->Name;
		bool bTargetPackageStaged = IsPackageStaged(COTFS, TargetPackageName);

		if (NodeData.bIsExport && bTargetPackageStaged)
		{
			// The node was cooked and staged; references to it are valid
			continue;
		}

		if (IsPackageAvailableAtRuntimeFromAnotherCook(COTFS, TargetPackageName))
		{
			// The node is in a package that was cooked elsewhere, e.g. in the base game. We know the package will be
			// available at runtime, and we make the assumption that the export within it will be as well.
			continue;
		}

		if (NodeDataOfExportPackage->bIsExport && bTargetPackageStaged)
		{
			// The package was cooked and staged and only the object inside it is missing. Do not report
			// this as an uncooked package.
			continue;
		}

		if (!IsImportedByAnyStagedPackage(COTFS, NodeData))
		{
			// Every package importing the node was cooked but not staged, so nothing that ships refers to it.
			continue;
		}

		Result.Add(TargetPackageName);
	}

	return Result;
}

TMultiMap<FName, FName> FEDLCookChecker::GetReferencesOfUncookedPackages(UCookOnTheFlyServer& COTFS,
	const ITargetPlatform* InTargetPlatform) const
{
	LLM_SCOPE_BYTAG(EDLCookChecker);

	TMultiMap<FName, FName> Result;
	if (!bIsActive || InTargetPlatform != TargetPlatform)
	{
		return Result;
	}

	for (const FEDLNodeData& NodeData : Nodes)
	{
		// If nothing is importing the node then we do not have a reference to an uncooked package.
		if (NodeData.ImportingPackagesSorted.IsEmpty())
		{
			continue;
		}

		const FEDLNodeData* NodeDataOfExportPackage = NodeData.GetPackageNode(*this);
		FName TargetPackageName = NodeDataOfExportPackage->Name;
		bool bTargetPackageStaged = IsPackageStaged(COTFS, TargetPackageName);

		if (NodeData.bIsExport && bTargetPackageStaged)
		{
			// The node was cooked and staged; references to it are valid
			continue;
		}

		if (IsPackageAvailableAtRuntimeFromAnotherCook(COTFS, TargetPackageName))
		{
			// The node is in a package that was cooked elsewhere, e.g. in the base game. We know the package will be
			// available at runtime, and we make the assumption that the export within it will be as well.
			continue;
		}

		if (NodeDataOfExportPackage->bIsExport && bTargetPackageStaged)
		{
			// The package was cooked and staged and only the object inside it is missing. Currently we only
			// record SoftObject imports of packages, so this can only be reached from a hard import, which we do not
			// report here.
			continue;
		}

		// Reference of uncooked confirmed: something has an import of the node and we have no record of its export,
		// and we have no excuse why not. This is an error (if hard) and a state we need to report (if soft).

		for (const FEDLNodeImportData& ImportData : NodeData.ImportingPackagesSorted)
		{
			if (ImportData.bHard)
			{
				// Hard references to uncooked packages are cook errors rather than known-missing references;
				// Verify reports them and we do not record them in the artifact.
				continue;
			}
			if (!IsPackageStaged(COTFS, ImportData.PackageName))
			{
				// The referencing package was cooked but not staged, so this is not a reference that ships.
				continue;
			}
			// Multiple nodes (e.g. the Create and Serialize events of the same object) can map onto the same
			// (TargetPackage, SourcePackage) pair, so deduplicate.
			Result.AddUnique(ImportData.PackageName, TargetPackageName);
		}
	}

	return Result;
}

void FEDLCookChecker::Verify(UCookOnTheFlyServer& COTFS, const ITargetPlatform* InTargetPlatform, bool bFullReferencesExpected)
{
	using namespace UE::Cook;

	LLM_SCOPE_BYTAG(EDLCookChecker);

	FString SeverityStr;
	FString SoftSeverityStr;
	GConfig->GetString(TEXT("CookSettings"), TEXT("CookContentMissingSeverity"), SeverityStr, GEditorIni);
	GConfig->GetString(TEXT("CookSettings"), TEXT("CookSoftContentMissingSeverity"), SoftSeverityStr, GEditorIni);
	ELogVerbosity::Type MissingContentSeverity = ParseLogVerbosityFromString(SeverityStr);
	ELogVerbosity::Type MissingSoftContentSeverity = ELogVerbosity::NoLogging;
	if (!SoftSeverityStr.IsEmpty())
	{
		MissingSoftContentSeverity = ParseLogVerbosityFromString(SoftSeverityStr);
	}

	if (!bIsActive || InTargetPlatform != TargetPlatform)
	{
		return;
	}

	TSet<FName>* PlatformSpecificNeverCook = COTFS.PackageTracker->PlatformSpecificNeverCookPackages.Find(TargetPlatform);

	double StartTime = FPlatformTime::Seconds();
#if !NO_LOGGING
	if (bFullReferencesExpected)
	{
		double LoadDuration = 0.0;
		double LoadDurationSinceGC = 0.0;
		constexpr double LoadDurationMax = 60.;
		constexpr double LoadDurationBeforeGC = 20.;
		TSet<FName> NeedsCookCheckedPackages;
		TSet<FTopLevelAssetPath> NeedsCookReportedClasses;

		// imports to things that are not exports...
		for (const FEDLNodeData& NodeData : Nodes)
		{
			// If nothing is importing the node then we do not have an error.
			if (NodeData.ImportingPackagesSorted.IsEmpty())
			{
				continue;
			}

			const FEDLNodeData* NodeDataOfExportPackage = NodeData.GetPackageNode(*this);
			FName TargetPackageName = NodeDataOfExportPackage->Name;
			bool bTargetPackageStaged = IsPackageStaged(COTFS, TargetPackageName);

			if (NodeData.bIsExport && bTargetPackageStaged)
			{
				// The node was cooked and staged; imports of it are valid
				continue;
			}

			if (IsPackageAvailableAtRuntimeFromAnotherCook(COTFS, TargetPackageName))
			{
				// The node is in a package that was cooked elsewhere, e.g. in the base game. We know the package will be
				// available at runtime, and we make the assumption that the export within it will be as well.
				continue;
			}

			// Only imports from packages that will ship need to be satisfied; see IsPackageStaged.
			bool bHasHardImport = false;
			bool bHasStagedImport = false;
			for (const FEDLNodeImportData& ImportData : NodeData.ImportingPackagesSorted)
			{
				if (!IsPackageStaged(COTFS, ImportData.PackageName))
				{
					continue;
				}
				bHasStagedImport = true;
				if (ImportData.bHard)
				{
					bHasHardImport = true;
					break;
				}
			}
			if (!bHasStagedImport)
			{
				// Every package importing the node was cooked but not staged, so this is not a case of content missing
				// from (staged) cook.
				continue;
			}
			if (!bHasHardImport && MissingSoftContentSeverity == ELogVerbosity::NoLogging)
			{
				continue;
			}

			// Error confirmed: something has an import of the node and we have no record of its export,
			// and we have no excuse why not.

			FString TargetPackageNameStr = TargetPackageName.ToString();
			UPackage* TargetPackage = nullptr;

			auto TryLoadTargetPackageForDiagnostics =
				[&TargetPackage, TargetPackageName, &LoadDurationSinceGC, &LoadDuration]()
				{
					bool bAllowedToLoadTargetPackage = LoadDuration < LoadDurationMax;
					if (bAllowedToLoadTargetPackage)
					{
						if (LoadDurationSinceGC > LoadDurationBeforeGC)
						{
							CollectGarbage(RF_NoFlags);
							LoadDurationSinceGC = 0.;
						}

						double PackageLoadTime = 0.0;
						{
							FScopedDurationTimer Timer(PackageLoadTime);
							TargetPackage = LoadPackage(nullptr,
								FPackagePath::FromPackageNameChecked(TargetPackageName), LOAD_Quiet);
						}
						LoadDurationSinceGC += PackageLoadTime;
						LoadDuration += PackageLoadTime;
					}
					return TargetPackage != nullptr;
				};

			bool bCouldBeDueToMissingDeclarationOfRequiresInstanceData = true;
			const TCHAR* UnknownReasonForNotCookedMessage = TEXT("the target package was not cooked");
			const TCHAR* ReasonExportIsMissing = TEXT("");
			if (NodeDataOfExportPackage->bIsExport)
			{
				ReasonExportIsMissing = bTargetPackageStaged
					? TEXT("the object was stripped out of the target package when saved")
					: TEXT("the target package was cooked but was not staged for the target platform");
				// Currently we only record SoftObject imports of package.
				bCouldBeDueToMissingDeclarationOfRequiresInstanceData = false;
			}
			else
			{
				FPackagePath TargetPackagePath;
				FPackageData* TargetPackageData = COTFS.PackageDatas->FindPackageDataByPackageName(
					TargetPackageName);
				if (TargetPackageData && TargetPackageData->GetCookResults(TargetPlatform) == ECookResult::Failed)
				{
					ReasonExportIsMissing = TEXT("the target package failed to cook or contained only types that are not cookable for the target platform");
				}
				else if (COTFS.PackageTracker->NeverCookPackageList.Contains(TargetPackageName))
				{
					ReasonExportIsMissing = TEXT("the target package was marked NeverCook");
				}
				else if (PlatformSpecificNeverCook && PlatformSpecificNeverCook->Contains(TargetPackageName))
				{
					ReasonExportIsMissing = TEXT("the target package was marked NeverCook for the target platform");
				}
				else if (!FPackagePath::TryFromMountedName(TargetPackageNameStr, TargetPackagePath))
				{
					ReasonExportIsMissing = TEXT("the target package is not in a mounted path on disk");
					// Diagnostics only are available on loadable packages
					bCouldBeDueToMissingDeclarationOfRequiresInstanceData = false;
				}
				else if (!FPackageName::DoesPackageExist(TargetPackageNameStr))
				{
					ReasonExportIsMissing = TEXT("the target package does not exist on disk");
					// Diagnostics only are available on loadable packages
					bCouldBeDueToMissingDeclarationOfRequiresInstanceData = false;
				}
				// Only hard imports try to get extended diagnostics that require a PackageLoad, soft imports, or hard imports
				// where the PackageLoad is unavailable, stop here with the generic message.
				else if (!bHasHardImport || !TryLoadTargetPackageForDiagnostics())
				{
					ReasonExportIsMissing = UnknownReasonForNotCookedMessage;
				}
				else if (!COTFS.Host.ShouldCookForPlatform(TargetPackage, TargetPlatform))
				{
					ReasonExportIsMissing = TEXT("UAssetManager.ShouldCookForPlatform returns false for the target package");
				}
				else
				{
					ReasonExportIsMissing = UnknownReasonForNotCookedMessage;
				}
			}

			constexpr const UTF8CHAR* HardReferenceFormat =
				UTF8TEXT("Content is missing from cook. Source package referenced an object in target package but {Reason}.")
				UTF8TEXT("\n\tSource package: {Source}")
				UTF8TEXT("\n\tTarget package: {Target}")
				UTF8TEXT("\n\tReferenced object: {ReferencedObject}")
				UTF8TEXT("\n\tSourceInstigator: {SourceInstigator}");
			constexpr const UTF8CHAR* SoftReferenceFormat =
				UTF8TEXT("Content is missing from cook (SOFT REFERENCE). Source package has a soft reference to an object in target package but {Reason}.")
				UTF8TEXT("\n\tSource package: {Source}")
				UTF8TEXT("\n\tTarget package: {Target}")
				UTF8TEXT("\n\tReferenced object: {ReferencedObject}")
				UTF8TEXT("\n\tSourceInstigator: {SourceInstigator}");

			for (const FEDLNodeImportData& ImportData : NodeData.ImportingPackagesSorted)
			{
				ELogVerbosity::Type Verbosity = ImportData.bHard ? MissingContentSeverity : MissingSoftContentSeverity;
				if (Verbosity == ELogVerbosity::NoLogging)
				{
					continue;
				}
				if (!IsPackageStaged(COTFS, ImportData.PackageName))
				{
					continue;
				}
				FName ReferencerPackageName = ImportData.PackageName;
				FString SourceInstigator = InstigatorChainToString(
					COTFS.GetInstigatorChain(ReferencerPackageName), ReferencerPackageName.ToString());

				UE::FLogRecord Record;
				Record.SetCategoryName(LogCook.GetCategoryName());
				Record.SetVerbosity(Verbosity);
				Record.SetTime(UE::FLogTime::Now());
				Record.SetFormat(ImportData.bHard ? HardReferenceFormat : SoftReferenceFormat);
				{
					FCbWriter Writer;
					Writer.BeginObject();
					Writer << "Reason" << ReasonExportIsMissing;
					Writer << "Source" << WriteToUtf8String<256>(ReferencerPackageName);
					Writer << "Target" << WriteToUtf8String<256>(NodeDataOfExportPackage->Name);
					{
						TStringBuilder<256> ReferencedObjectStr;
						NodeData.AppendPathName(*this, ReferencedObjectStr);
						Writer << "ReferencedObject" << ReferencedObjectStr;
					}
					Writer << "SourceInstigator" << SourceInstigator;
					Writer.EndObject();
					Record.SetFields(Writer.Save().AsObject());
				}
				Record.SetFile(__FILE__);
				Record.SetLine(__LINE__);

				UE::DispatchDynamicLogRecord(Record);
			}

			// Missing content can be caused by a class whose NeedsCook decision is instance-specific, but it doesn't tell
			// that to SavePackage and SavePackage decides based on the CDO for an unloaded SoftObjectPath.
			// Detect and report those classes so they can be fixed. For each object in the loaded target package,
			// if its class does not declare that it needs instance data yet its per-instance verdict differs from
			// the CDO verdict, report a cook error.
			if (!bHasHardImport && bCouldBeDueToMissingDeclarationOfRequiresInstanceData &&
				(MissingSoftContentSeverity < ELogVerbosity::Verbose
					&& MissingSoftContentSeverity != ELogVerbosity::NoLogging) &&
				!NeedsCookCheckedPackages.Contains(TargetPackageName))
			{
				NeedsCookCheckedPackages.Add(TargetPackageName);
				if (TryLoadTargetPackageForDiagnostics())
				{
					TArray<UObject*> ObjectsInPackage;
					GetObjectsWithPackage(TargetPackage, ObjectsInPackage, EGetObjectsFlags::IncludeNestedObjects,
						RF_ClassDefaultObject /* Exclusion Flags */);
					for (UObject* Object : ObjectsInPackage)
					{
						UClass* ClosestNativeClass = Object->GetClass();
						while (!ClosestNativeClass->HasAnyClassFlags(CLASS_Native))
						{
							ClosestNativeClass = ClosestNativeClass->GetSuperClass();
						}

						FTopLevelAssetPath ClassPath = ClosestNativeClass->GetClassPathName();
						if (NeedsCookReportedClasses.Contains(ClassPath))
						{
							continue;
						}
						// If the class claims its cook-need is uniform across instances (it does not report
						// ENeedsCook::NeedsInstanceData without a target object) but the verdict actually differs between
						// this instance and the class, a soft reference to an unloaded instance of it is misclassified.
						if (UE::Cook::Private::DoesNeedsCookVaryForInstance(ClosestNativeClass, Object, TargetPlatform))
						{
							NeedsCookReportedClasses.Add(ClassPath);
							UE::FLogRecord Record;
							Record.SetCategoryName(LogCook.GetCategoryName());
							Record.SetVerbosity(MissingSoftContentSeverity);
							Record.SetTime(UE::FLogTime::Now());
							Record.SetFormat(
								UTF8TEXT("Class '{ClassPath}' has instance-specific NeedsCook functions (IsEditorOnly, NeedsLoadForTargetPlatform, others) ")
								UTF8TEXT("but it does not report that from OnCookEvent. Override OnCookEvent in this class to call ")
								UTF8TEXT("SetNeedsCook(ENeedsCook::NeedsInstanceData) for ECookEvent::NeedsCook when GetTargetObject() is null. ")
								UTF8TEXT("See ECookEvent::NeedsCook in CookEvents.h. ")
								UTF8TEXT("Object that differs: {ObjectPath}"));
							{
								FCbWriter Writer;
								Writer.BeginObject();
								Writer << "ClassPath" << ClosestNativeClass->GetPathName();
								Writer << "ObjectPath" << Object->GetPathName();
								Writer.EndObject();
								Record.SetFields(Writer.Save().AsObject());
							}
							Record.SetFile(__FILE__);
							Record.SetLine(__LINE__);

							UE::DispatchDynamicLogRecord(Record);
						}
					}
				}
			}
		}
		UE_LOGF(LogCook, Display,
			"ContentIsMissingFromCook.Diagnostics.LoadDuration == %.2lfs.", LoadDuration);
		UE_LOGF(LogCook, Display,
			"ContentIsMissingFromCook.Diagnostics.LoadDurationMax == %.2lfs.", LoadDurationMax);
	}
#endif // !NO_LOGGING

	// cycles in the dep graph
	TSet<FEDLNodeID> Visited;
	TSet<FEDLNodeID> Stack;
	bool bHadCycle = false;
	const FEDLEdgeLists EdgeLists = BuildEdgeLists();
	for (const FEDLNodeData& NodeData : Nodes)
	{
		if (!NodeData.bIsExport)
		{
			continue;
		}
		FEDLNodeID FailNode;
		if (CheckForCyclesInner(EdgeLists, Visited, Stack, NodeData.ID, FailNode))
		{
			UE_LOGF(LogSavePackage, Error, "----- %ls contained a cycle (listed above).", *Nodes[FailNode].ToString(*this));
			bHadCycle = true;
		}
	}
	if (bHadCycle)
	{
		UE_LOGF(LogSavePackage, Fatal, "EDL dep graph contained a cycle (see errors, above). This is fatal at runtime so it is fatal at cook time.");
	}
	UE_LOGF(LogSavePackage, Display, "Took %fs to verify the EDL loading graph.", float(FPlatformTime::Seconds() - StartTime));
}

void FEDLCookChecker::MoveToCompactBinaryAndClear(FCbWriter& Writer, bool& bOutHasData)
{
	LLM_SCOPE_BYTAG(EDLCookChecker);

	bOutHasData = false;
	FEDLCookChecker Accumulator = AccumulateAndClear();
	if (!Accumulator.bIsActive)
	{
		return;
	}
	if (Accumulator.Nodes.IsEmpty() && Accumulator.Edges.IsEmpty() && Accumulator.PackagesWithUnknownExports.IsEmpty())
	{
		return;
	}
	bOutHasData = true;

	Accumulator.WriteToCompactBinary(Writer);
}

bool FEDLCookChecker::AppendFromCompactBinary(FCbFieldView Field)
{
	LLM_SCOPE_BYTAG(EDLCookChecker);
	FEDLCookChecker Instance;
	if (!Instance.ReadFromCompactBinary(Field))
	{
		return false;
	}
	if (!Instance.Nodes.IsEmpty()
		|| !Instance.Edges.IsEmpty()
		|| !Instance.PackagesWithUnknownExports.IsEmpty())
	{
		FEDLCookChecker& CurrentChecker = FEDLCookCheckerThreadState::Get().Checker;
		CurrentChecker.Merge(MoveTemp(Instance));
	}

	return true;
}

void FEDLCookChecker::WriteToCompactBinary(FCbWriter& Writer)
{
	Writer.BeginObject();
	{
		Writer.BeginArray("Nodes");
		for (const FEDLNodeData& Node : Nodes)
		{
			Writer << Node.Name;
			// Transmit the importing packages as a flat array of (PackageName, bHard) pairs
			Writer.BeginArray();
			for (const FEDLNodeImportData& ImportData : Node.ImportingPackagesSorted)
			{
				Writer << ImportData.PackageName;
				Writer << static_cast<bool>(ImportData.bHard);
			}
			Writer.EndArray();
			Writer << Node.ParentID;
			Writer << static_cast<uint8>(Node.ObjectEvent);
			Writer << Node.bIsExport;
		}
		Writer.EndArray();
		Writer.BeginArray("NodePrereqs");
		const FEDLEdgeLists EdgeLists = BuildEdgeLists();
		const FEDLNodeID NumNodes = static_cast<FEDLNodeID>(Nodes.Num());
		uint32 NumSources = 0;
		for (FEDLNodeID SourceID = 0; SourceID < NumNodes; ++SourceID)
		{
			NumSources += EdgeLists.GetTargets(SourceID).IsEmpty() ? 0 : 1;
		}
		// NumSources is part of the message format; the reader does not use it.
		Writer << NumSources;
		// Transmit the edgelist as (Source, NumEdgeList, EdgeListElements). Use a flat list of concatenated
		// objects to reduce transmission size.
		for (FEDLNodeID SourceID = 0; SourceID < NumNodes; ++SourceID)
		{
			TConstArrayView<FEDLNodeID> EdgeList = EdgeLists.GetTargets(SourceID);
			if (EdgeList.IsEmpty())
			{
				continue;
			}
			Writer << static_cast<uint32>(SourceID);
			uint32 NumDests = static_cast<uint32>(EdgeList.Num());
			Writer << NumDests;
			for (FEDLNodeID Dest : EdgeList)
			{
				Writer << static_cast<uint32>(Dest);
			}
		}
		Writer.EndArray();
		Writer.BeginArray("PackagesWithUnknownExports");
		for (FName PackageName : PackagesWithUnknownExports)
		{
			Writer << PackageName;
		}
		Writer.EndArray();
	}
	Writer.EndObject();
}

bool FEDLCookChecker::ReadFromCompactBinary(FCbFieldView Field)
{
	Reset();

	bool bSuccess = false;
	ON_SCOPE_EXIT
	{
		if (!bSuccess)
		{
			Reset();
		}
	};

	FCbFieldView NodesField = Field["Nodes"];
	const uint64 NumNodes = NodesField.AsArrayView().Num() / 5;
	if (NumNodes > MAX_int32)
	{
		return false;
	}
	Nodes.Reserve(static_cast<int32>(NumNodes));
	if (NodesField.HasError())
	{
		return false;
	}
	FCbFieldViewIterator NodeIter = NodesField.CreateViewIterator();
	while (NodeIter)
	{
		FEDLNodeID NodeID = Nodes.Num();
		FEDLNodeData& Node = Nodes.Emplace_GetRef();
		Node.ID = NodeID;
		if (!LoadFromCompactBinary(NodeIter, Node.Name)) { return false; }
		++NodeIter;
		{
			FCbArrayView ImportsArrayView = (*NodeIter).AsArrayView();
			const uint64 NumImports = ImportsArrayView.Num() / 2;
			if (NumImports > MAX_int32) { return false; }
			Node.ImportingPackagesSorted.Reserve(static_cast<int32>(NumImports));
			for (FCbFieldViewIterator ImportIter = ImportsArrayView.CreateViewIterator(); ImportIter;)
			{
				FEDLNodeImportData& ImportData = Node.ImportingPackagesSorted.Emplace_GetRef();
				if (!LoadFromCompactBinary(ImportIter, ImportData.PackageName)) { return false; }
				++ImportIter;
				bool bHard;
				if (!LoadFromCompactBinary(ImportIter, bHard)) { return false; }
				ImportData.bHard = bHard;
				++ImportIter;
			}
		}
		++NodeIter;
		if (!LoadFromCompactBinary(NodeIter, Node.ParentID)) { return false; }
		++NodeIter;
		uint8 LocalObjectEvent;
		if (!LoadFromCompactBinary(NodeIter, LocalObjectEvent)) { return false; }
		if (LocalObjectEvent > static_cast<uint8>(EObjectEvent::Max)) { return false; }
		Node.ObjectEvent = static_cast<EObjectEvent>(LocalObjectEvent);
		++NodeIter;
		if (!LoadFromCompactBinary(NodeIter, Node.bIsExport)) { return false; }
		++NodeIter;
	}

	FCbFieldView PrereqsField = Field["NodePrereqs"];
	FCbFieldViewIterator PrereqsIter = PrereqsField.CreateViewIterator();
	uint32 NumSources = 0;
	if (!LoadFromCompactBinary(PrereqsIter++, NumSources)) { return false; }
	const uint32 NumReadNodes = static_cast<uint32>(Nodes.Num());
	while (PrereqsIter)
	{
		uint32 SourceAsInt;
		if (!LoadFromCompactBinary(PrereqsIter++, SourceAsInt)) { return false; }
		uint32 NumDests;
		if (!LoadFromCompactBinary(PrereqsIter++, NumDests)) { return false; }
		for (uint32 DestIndex = 0; DestIndex < NumDests; ++DestIndex)
		{
			uint32 DestAsInt;
			if (!LoadFromCompactBinary(PrereqsIter++, DestAsInt)) { return false; }
			// Edges are stored and merged by index, so an edge to a node that was not sent is a malformed message.
			if (SourceAsInt >= NumReadNodes || DestAsInt >= NumReadNodes)
			{
				UE_LOGF(LogCook, Error,
					"FEDLCookChecker: discarding a message with an edge %u -> %u between nodes it did not send; it sent %u nodes.",
					SourceAsInt, DestAsInt, NumReadNodes);
				return false;
			}
			AddDependency(static_cast<FEDLNodeID>(SourceAsInt), static_cast<FEDLNodeID>(DestAsInt));
		}
	}

	FCbFieldView PackagesWithUnknownExportsField = Field["PackagesWithUnknownExports"];
	const int64 NumPackagesWithUnknownExports = PackagesWithUnknownExportsField.AsArrayView().Num();
	if (NumPackagesWithUnknownExports > MAX_int32)
	{
		return false;
	}
	PackagesWithUnknownExports.Reserve(static_cast<int32>(NumPackagesWithUnknownExports));
	if (PackagesWithUnknownExportsField.HasError())
	{
		return false;
	}
	for (FCbFieldView PackageNameField : PackagesWithUnknownExportsField)
	{
		FName PackageName;
		if (!LoadFromCompactBinary(PackageNameField, PackageName))
		{
			return false;
		}
		PackagesWithUnknownExports.Add(PackageName);
	}

	NodeLookup.Reserve(Nodes.Num());
	for (const FEDLNodeData& Node : Nodes)
	{
		NodeLookup.Add(GetTypeHash(Node.GetNodeHash(*this)), Node.ID);
	}

	bSuccess = true;
	return true;
}

FCriticalSection FEDLCookChecker::CookCheckerInstanceCritical;
TArray<FEDLCookChecker*> FEDLCookChecker::CookCheckerInstances;
const ITargetPlatform* FEDLCookChecker::GlobalTargetPlatform = nullptr;
FEDLCookChecker::FAsyncAddQueue* FEDLCookChecker::AsyncAddQueue = nullptr;

namespace UE::Cook
{

void FImportExportNode::Save(FCbWriter& Writer) const
{
	Writer.BeginArray();
	Writer << ObjectName;
	Writer << ParentId;
	Writer.EndArray();
}

bool FImportExportNode::TryLoad(const FCbFieldView& Field)
{
	FCbFieldViewIterator ElementView(Field.CreateViewIterator());
	if (!LoadFromCompactBinary(ElementView++, ObjectName))
	{
		return false;
	}
	if (!LoadFromCompactBinary(ElementView++, ParentId))
	{
		return false;
	}
	return true;
}

void FImportsCheckerData::Save(FCbWriter& Writer) const
{
	Writer.BeginObject();
	Writer << "Exports" << Exports;
	Writer << "Imports" << Imports;
	Writer << "SoftImports" << SoftImports;
	Writer.EndObject();
}

bool FImportsCheckerData::TryLoad(const FCbFieldView& Field)
{
	bool bExports = false;
	bool bImports = false;
	for (FCbFieldViewIterator ElementView(Field.CreateViewIterator()); ElementView; )
	{
		const FCbFieldViewIterator Last = ElementView;
		if (ElementView.GetName().Equals(UTF8TEXTVIEW("Exports")))
		{
			bExports = true;
			if (!LoadFromCompactBinary(ElementView++, Exports))
			{
				return false;
			}
		}
		if (ElementView.GetName().Equals(UTF8TEXTVIEW("Imports")))
		{
			bImports = true;
			if (!LoadFromCompactBinary(ElementView++, Imports))
			{
				return false;
			}
		}
		if (ElementView.GetName().Equals(UTF8TEXTVIEW("SoftImports")))
		{
			if (!LoadFromCompactBinary(ElementView++, SoftImports))
			{
				return false;
			}
		}
		if (ElementView == Last)
		{
			++ElementView;
		}
	}
	return bImports && bExports;
}

void FImportsCheckerData::Reset()
{
	Exports.Reset();
	Imports.Reset();
	SoftImports.Reset();
}

FImportsCheckerData FImportsCheckerData::FromObjectLists(TConstArrayView<UObject*> Exports,
	TConstArrayView<UE::SavePackageUtilities::FSavePackageImport> Imports,
	FName OwnerPackageName)
{
	using namespace UE::SavePackageUtilities;

	FImportsCheckerData Result;
	TArray<FSoftObjectPath> HardImports;
	TArray<FSoftObjectPath> SoftImports;
	HardImports.Reserve(Imports.Num());
	SoftImports.Reserve(Imports.Num());
	for (const FSavePackageImport& Import : Imports)
	{
		if (!EnumHasAnyFlags(Import.Flags, EImportedObjectFlags::IsScriptPackage))
		{
			if (EnumHasAnyFlags(Import.Flags, EImportedObjectFlags::HardReference))
			{
				HardImports.Add(Import.Path);
			}
			else
			{
				if (EnumHasAnyFlags(Import.Flags, EImportedObjectFlags::ReportToCookImportChecker))
				{
					SoftImports.Add(Import.Path);
				}
			}
		}
	}
	// Sorted: collection order depends on harvest and load order.
	Algo::Sort(HardImports, FSoftObjectPathLexicalLess());
	Algo::Sort(SoftImports, FSoftObjectPathLexicalLess());

	TArray<TPair<FString, UObject*>> ExportsByPath;
	ExportsByPath.Reserve(Exports.Num());
	for (UObject* Export : Exports)
	{
		ExportsByPath.Emplace(Export->GetPathName(), Export);
	}
	Algo::Sort(ExportsByPath, [](const TPair<FString, UObject*>& A, const TPair<FString, UObject*>& B)
		{
			return A.Key.Compare(B.Key, ESearchCase::CaseSensitive) < 0;
		});
	TArray<UObject*> SortedExports;
	SortedExports.Reserve(ExportsByPath.Num());
	for (TPair<FString, UObject*>& Pair : ExportsByPath)
	{
		SortedExports.Add(MoveTemp(Pair.Value));
	}

	Result.Exports = ObjectListToNodeList(SortedExports);
	Result.Imports = SoftObjectListToNodeList(HardImports, OwnerPackageName);
	Result.SoftImports = SoftObjectListToNodeList(SoftImports, OwnerPackageName);
	RemoveUnneededDuplicates(Result.Imports, Result.SoftImports);
	return Result;
}

TArray<FImportExportNode> FImportsCheckerData::ObjectListToNodeList(TConstArrayView<UObject*> Objects)
{
	TArray<FImportExportNode> Result;

	// Iterate each LeafObject in the array of Objects, and walk up the outer chain of each Object recursively adding
	// a node for each outer in the outer chain, and then add a node for the object as a child of the outer's node. If
	// any Outer (or even the LeafObject itself) has already been given a node, use the index of that node from the map
	// and stop walking up the stack. When walking up the outer chain we keep a stack of objects we are working on
	// beneath the current object in the outer chain, and when we reach the outermost or an already handled node, we
	// keep a parentindex variable which we set in previous loop iteration on the outer and use that as the recursive
	// result for the outer.
	TArray<UObject*, TInlineAllocator<10>> Stack;
	TMap<UObject*, int32> Map;
	Map.Reserve(Objects.Num());
	for (UObject* LeafObject : Objects)
	{
		check(Stack.IsEmpty());
		int32 ParentIndex = -1;
		UObject* Current = LeafObject;
		while (Current)
		{
			int32 CurrentIndex = -1;
			int32* CurrentIndexPtr = Map.Find(Current);
			if (CurrentIndexPtr)
			{
				CurrentIndex = *CurrentIndexPtr;
			}
			else
			{
				UObject* Outer = Current->GetOuter();
				if (Outer && ParentIndex == -1)
				{
					Stack.Push(Current);
					Current = Outer;
					continue;
				}

				CurrentIndex = Result.Num();
				FImportExportNode& CurrentNode = Result.Emplace_GetRef();
				check(Current); // Workaround StaticAnalyzer bug: spurious warning C28182: Dereferencing NULL pointer
				CurrentNode.ObjectName = Current->GetFName();
				CurrentNode.ParentId = ParentIndex;
				Map.Add(Current, CurrentIndex);
			}

			check(0 <= CurrentIndex && CurrentIndex < Result.Num());
			ParentIndex = CurrentIndex;
			Current = !Stack.IsEmpty() ? Stack.Pop(EAllowShrinking::No) : nullptr;
		}
	}

	return Result;
}

TArray<FImportExportNode> FImportsCheckerData::SoftObjectListToNodeList(TConstArrayView<FSoftObjectPath> Objects,
	FName OwnerPackageName)
{
	TArray<FImportExportNode> Result;

	// We do not need a stack as we do in ObjectListToNodeList because we have all the parent names already in each
	// SoftObjectPath and can iterate from Parent to Child. Nodes are shared between paths that have a common prefix
	// by looking up (ParentId, ObjectName) in a map.
	TMap<TPair<int32, FName>, int32> NodeIndices;
	NodeIndices.Reserve(Objects.Num());
	auto FindOrAddNode = [&Result, &NodeIndices](int32 ParentIndex, FName ObjectName)
		{
			TPair<int32, FName> Key(ParentIndex, ObjectName);
			if (int32* ExistingIndex = NodeIndices.Find(Key))
			{
				return *ExistingIndex;
			}

			int32 NodeIndex = Result.Num();
			FImportExportNode& Node = Result.Emplace_GetRef();
			Node.ObjectName = ObjectName;
			Node.ParentId = ParentIndex;
			NodeIndices.Add(Key, NodeIndex);
			return NodeIndex;
		};

	TStringBuilder<256> PackageNameStr;
	for (const FSoftObjectPath& Path : Objects)
	{
		FName PackageName = Path.GetLongPackageFName();
		if (PackageName.IsNone() // Ignore null SoftObjectPaths
			|| PackageName == OwnerPackageName) // Ignore self-references
		{
			continue;
		}
		PackageNameStr.Reset();
		PackageNameStr << PackageName;
		if (FPackageName::IsScriptPackage(PackageNameStr) // Ignore ScriptPackages
			|| !FPackageName::IsValidTextForLongPackageName(PackageNameStr)) // Ignore invalid PackageNames
		{
			continue;
		}

		int32 ParentIndex = FindOrAddNode(-1, PackageName);
		FName AssetName = Path.GetAssetFName();
		if (!AssetName.IsNone())
		{
			ParentIndex = FindOrAddNode(ParentIndex, AssetName);

			// Add a node for each subobject in the subpath. Subobjects are delimited from each other by '.', but
			// also accept ':' in case the path uses the subobject delimiter for more than just the asset.
			const FUtf8String& SubPath = Path.GetSubPathUtf8String();
			int32 SegmentStart = 0;
			auto AddSegment = [&ParentIndex, &FindOrAddNode, &SubPath, &SegmentStart](int32 SegmentEnd)
				{
					if (SegmentEnd > SegmentStart)
					{
						ParentIndex = FindOrAddNode(ParentIndex,
							FName(FUtf8StringView(*SubPath + SegmentStart, SegmentEnd - SegmentStart)));
					}
				};
			for (int32 CharIndex = 0; CharIndex < SubPath.Len(); ++CharIndex)
			{
				if (SubPath[CharIndex] == UTF8CHAR('.') || SubPath[CharIndex] == UTF8CHAR(':'))
				{
					AddSegment(CharIndex);
					SegmentStart = CharIndex + 1;
				}
			}
			AddSegment(SubPath.Len());
		}
	}

	return Result;
}

void FImportsCheckerData::RemoveUnneededDuplicates(TConstArrayView<FImportExportNode> ParentList,
	TArray<FImportExportNode>& InOutList)
{
	if (ParentList.IsEmpty() || InOutList.IsEmpty())
	{
		return;
	}

	// Map each node in ParentList by (ParentId, ObjectName) so that we can test whether a node from InOutList has the
	// same objectpath as a node in ParentList without having to build the path strings.
	TMap<TPair<int32, FName>, int32> ParentListIndices;
	ParentListIndices.Reserve(ParentList.Num());
	for (int32 Index = 0; Index < ParentList.Num(); ++Index)
	{
		const FImportExportNode& Node = ParentList[Index];
		ParentListIndices.Add(TPair<int32, FName>(Node.ParentId, Node.ObjectName), Index);
	}

	// In both lists a node always comes after its parent, so a single forward pass can map each node in InOutList onto
	// the node with the same objectpath in ParentList: a node exists in ParentList only if its parent does, and its
	// parent's index in ParentList has already been calculated by the time we reach the node.
	TArray<int32> IndexInParentList;
	IndexInParentList.SetNumUninitialized(InOutList.Num());
	TBitArray<> NodesToKeep(false, InOutList.Num());
	for (int32 Index = 0; Index < InOutList.Num(); ++Index)
	{
		const FImportExportNode& Node = InOutList[Index];
		int32 ParentIndexInParentList = INDEX_NONE;
		bool bParentIsInParentList = true;
		if (Node.ParentId != -1)
		{
			check(Node.ParentId < Index);
			ParentIndexInParentList = IndexInParentList[Node.ParentId];
			bParentIsInParentList = ParentIndexInParentList != INDEX_NONE;
		}
		int32* FoundIndex = bParentIsInParentList ?
			ParentListIndices.Find(TPair<int32, FName>(ParentIndexInParentList, Node.ObjectName)) : nullptr;
		IndexInParentList[Index] = FoundIndex ? *FoundIndex : INDEX_NONE;
		// Keep the node if it is not a duplicate. The loop below adds back the duplicates that are still needed.
		NodesToKeep[Index] = FoundIndex == nullptr;
	}

	// Keep any duplicate that is still needed as a parent of a node we are keeping. Children always come after their
	// parents, so iterating in reverse propagates the requirement up the entire outer chain.
	int32 NumToKeep = 0;
	for (int32 Index = InOutList.Num() - 1; Index >= 0; --Index)
	{
		if (!NodesToKeep[Index])
		{
			continue;
		}
		++NumToKeep;
		int32 ParentId = InOutList[Index].ParentId;
		if (ParentId != -1)
		{
			NodesToKeep[ParentId] = true;
		}
	}
	if (NumToKeep == InOutList.Num())
	{
		return;
	}

	// Compact the kept nodes into the front of the list, remapping the ParentIds onto their new indices. A kept node's
	// parent is always kept, and always has a lower index, so its new index is already known when we reach the child.
	TArray<int32> RemappedIndices;
	RemappedIndices.SetNumUninitialized(InOutList.Num());
	int32 NextIndex = 0;
	for (int32 Index = 0; Index < InOutList.Num(); ++Index)
	{
		if (!NodesToKeep[Index])
		{
			RemappedIndices[Index] = INDEX_NONE;
			continue;
		}

		FImportExportNode Node = InOutList[Index];
		if (Node.ParentId != -1)
		{
			Node.ParentId = RemappedIndices[Node.ParentId];
			check(Node.ParentId != INDEX_NONE);
		}
		RemappedIndices[Index] = NextIndex;
		InOutList[NextIndex++] = Node;
	}
	check(NextIndex == NumToKeep);
	InOutList.SetNum(NumToKeep);
}

}
