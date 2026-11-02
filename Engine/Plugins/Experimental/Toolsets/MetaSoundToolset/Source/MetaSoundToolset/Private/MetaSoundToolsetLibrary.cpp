// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaSoundToolsetLibrary.h"

#include "Dom/JsonObject.h"
#include "EdGraph/EdGraph.h"
#include "Editor.h"
#include "IMetasoundEngineModule.h"
#include "MetasoundAssetSubsystem.h"
#include "Modules/ModuleManager.h"
#include "MetasoundAssetKey.h"
#include "MetasoundAssetManager.h"
#include "MetasoundEditorSubsystem.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendQuery.h"
#include "MetasoundFrontendSearchEngine.h"
#include "MetasoundLiteral.h"
#include "MetasoundSettings.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace UE::MetaSoundToolset::Private
{
	// Shortest form that reads back as the same value. Not LexToString: its fixed six decimals are
	// noisy ("0.500000") and lossy (anything under 1e-6 renders "0.000000"), and these strings
	// round-trip through the caller, so a narrowing comes back as a deliberate edit.
	static FString FormatFloatRoundTrip(float Value)
	{
		const FString Shortest = FString::Printf(TEXT("%.6g"), Value);
		if (FCString::Atof(*Shortest) == Value)
		{
			return Shortest;
		}
		return FString::Printf(TEXT("%.9g"), Value);
	}

	static const FMetasoundFrontendClass* FindClassForNode(const FMetasoundFrontendNode& Node,
		const TArray<FMetasoundFrontendClass>& Dependencies)
	{
		for (const FMetasoundFrontendClass& Dep : Dependencies)
		{
			if (Dep.ID == Node.ClassID)
			{
				return &Dep;
			}
		}
		return nullptr;
	}

	// Reads a page directly. Switch-and-restore would mutate state the editor shares and post two
	// transactions per read.
	static const FMetasoundFrontendGraph* FindPageGraph(const FMetaSoundFrontendDocumentBuilder& DocBuilder,
		const FGuid& PageId)
	{
		const FMetasoundFrontendDocument& Document = DocBuilder.GetConstDocumentChecked();
		return Document.RootGraph.FindConstGraph(PageId);
	}

	// Reads from the active build page rather than the literal Default page.
	// FMetasoundFrontendGraphClass::GetConstDefaultGraph resolves to DefaultPageID unconditionally,
	// so it returns Default-page topology even after the build page has been switched to Mobile.
	static const FMetasoundFrontendGraph* FindActivePageGraph(const FMetaSoundFrontendDocumentBuilder& DocBuilder)
	{
		return FindPageGraph(DocBuilder, DocBuilder.GetBuildPageID());
	}

	// Walk backward from output-typed nodes to assign each node a column by connection depth, flip
	// left-to-right, resolve row collisions, then write the positions back.
	// Adapted from MaterialEditingLibrary::LayoutMaterialExpressions.
	static bool LayoutGraphImpl(UMetaSoundBuilderBase* Builder, int32& OutNodesPositioned)
	{
		constexpr float ColumnWidth = 400.0f;
		constexpr float RowHeight = 200.0f;

		// SetNodeLocation writes to the build page, so read from it too.
		FMetaSoundFrontendDocumentBuilder& DocBuilder = Builder->GetBuilder();
		const FMetasoundFrontendDocument& Document = DocBuilder.GetConstDocumentChecked();
		const FMetasoundFrontendGraph* GraphPtr = FindActivePageGraph(DocBuilder);
		if (!GraphPtr)
		{
			return false;
		}
		const FMetasoundFrontendGraph& Graph = *GraphPtr;

		// Reverse adjacency, keeping the sink pin index so siblings are visited in pin order.
		// Without it a mixer's In 0 / In 1 / In 2 fan-in comes out shuffled.
		struct FSourceWithPin
		{
			FGuid SourceNodeID;
			int32 SinkPinIndex = INDEX_NONE;
		};

		TMap<FGuid, const FMetasoundFrontendNode*> NodeByID;
		NodeByID.Reserve(Graph.Nodes.Num());
		for (const FMetasoundFrontendNode& Node : Graph.Nodes)
		{
			NodeByID.Add(Node.GetID(), &Node);
		}

		TMap<FGuid, TArray<FSourceWithPin>> InputsOf;
		for (const FMetasoundFrontendEdge& Edge : Graph.Edges)
		{
			int32 SinkPinIndex = INDEX_NONE;
			if (const FMetasoundFrontendNode* const* SinkNodePtr = NodeByID.Find(Edge.ToNodeID))
			{
				SinkPinIndex = (*SinkNodePtr)->Interface.Inputs.IndexOfByPredicate(
					[&](const FMetasoundFrontendVertex& V) { return V.VertexID == Edge.ToVertexID; });
			}

			TArray<FSourceWithPin>& Sources = InputsOf.FindOrAdd(Edge.ToNodeID);
			if (FSourceWithPin* Existing = Sources.FindByPredicate(
				[&](const FSourceWithPin& S) { return S.SourceNodeID == Edge.FromNodeID; }))
			{
				// Same source feeding this sink via several pins: keep the lowest index.
				if (SinkPinIndex != INDEX_NONE &&
					(Existing->SinkPinIndex == INDEX_NONE || SinkPinIndex < Existing->SinkPinIndex))
				{
					Existing->SinkPinIndex = SinkPinIndex;
				}
			}
			else
			{
				Sources.Add({ Edge.FromNodeID, SinkPinIndex });
			}
		}

		// INDEX_NONE sorts last, so the source feeding the topmost pin is visited first.
		for (TPair<FGuid, TArray<FSourceWithPin>>& Pair : InputsOf)
		{
			Pair.Value.Sort([](const FSourceWithPin& A, const FSourceWithPin& B)
			{
				const int32 IdxA = A.SinkPinIndex == INDEX_NONE ? INT32_MAX : A.SinkPinIndex;
				const int32 IdxB = B.SinkPinIndex == INDEX_NONE ? INT32_MAX : B.SinkPinIndex;
				return IdxA < IdxB;
			});
		}

		struct FNodeLayoutInfo
		{
			int32 Column = -1; // -1 = unvisited
			int32 Row = 0;
		};
		TMap<FGuid, FNodeLayoutInfo> LayoutMap;
		TSet<FGuid> InProgress; // cycle guard

		TFunction<void(const FGuid&, int32, int32)> AssignDepth =
			[&](const FGuid& NodeID, int32 Row, int32 Depth)
		{
			if (InProgress.Contains(NodeID))
			{
				return;
			}

			FNodeLayoutInfo& Info = LayoutMap.FindOrAdd(NodeID);
			Info.Row = FMath::Max(Info.Row, Row);

			if (Info.Column >= Depth && Info.Column >= 0)
			{
				return;
			}
			Info.Column = FMath::Max(Info.Column, Depth);

			InProgress.Add(NodeID);
			if (const TArray<FSourceWithPin>* Sources = InputsOf.Find(NodeID))
			{
				// Offset by position in the pin-sorted list so siblings stack in pin order.
				for (int32 i = 0; i < Sources->Num(); ++i)
				{
					AssignDepth((*Sources)[i].SourceNodeID, Row + i, Depth + 1);
				}

				// Re-center on the span of placed sources so an N-to-1 fan-in sits between its
				// inputs. Downward only: moving above Row risks unrelated outputs seeded there.
				int32 MinChildRow = INT32_MAX;
				int32 MaxChildRow = INT32_MIN;
				for (const FSourceWithPin& Src : *Sources)
				{
					if (const FNodeLayoutInfo* ChildInfo = LayoutMap.Find(Src.SourceNodeID))
					{
						MinChildRow = FMath::Min(MinChildRow, ChildInfo->Row);
						MaxChildRow = FMath::Max(MaxChildRow, ChildInfo->Row);
					}
				}
				if (MinChildRow != INT32_MAX)
				{
					const int32 CenteredRow = (MinChildRow + MaxChildRow) / 2;
					// Re-lookup: nested AssignDepth calls may have reallocated LayoutMap.
					LayoutMap[NodeID].Row = FMath::Max(LayoutMap[NodeID].Row, CenteredRow);
				}
			}
			InProgress.Remove(NodeID);
		};

		// Seed the walk from Output-typed nodes (column 0 = rightmost after the flip).
		int32 OutputRow = 0;
		for (const FMetasoundFrontendNode& Node : Graph.Nodes)
		{
			const FMetasoundFrontendClass* NodeClass = FindClassForNode(Node, Document.Dependencies);
			if (NodeClass && NodeClass->Metadata.GetType() == EMetasoundFrontendClassType::Output)
			{
				AssignDepth(Node.GetID(), OutputRow++, 0);
			}
		}

		int32 MaxColumn = 0;
		for (const auto& Pair : LayoutMap)
		{
			MaxColumn = FMath::Max(MaxColumn, Pair.Value.Column);
		}

		// Align typed nodes: Input -> leftmost, Output -> rightmost (column 0). MaxColumn stays
		// frozen so every alignment decision uses the same value.
		for (const FMetasoundFrontendNode& Node : Graph.Nodes)
		{
			FNodeLayoutInfo& Info = LayoutMap.FindOrAdd(Node.GetID());
			const FMetasoundFrontendClass* NodeClass = FindClassForNode(Node, Document.Dependencies);
			if (NodeClass)
			{
				const EMetasoundFrontendClassType NodeType = NodeClass->Metadata.GetType();
				if (NodeType == EMetasoundFrontendClassType::Input)
				{
					Info.Column = MaxColumn;
				}
				else if (NodeType == EMetasoundFrontendClassType::Output)
				{
					Info.Column = 0;
				}
			}
		}

		// Place unvisited nodes near their producers. The backward walk follows incoming edges, so a
		// node whose outputs never appear in Graph.Edges — variable Set and mutator nodes, which
		// propagate through the variable system — keeps Column = -1.
		for (const FMetasoundFrontendNode& Node : Graph.Nodes)
		{
			FNodeLayoutInfo& Info = LayoutMap[Node.GetID()];
			if (Info.Column >= 0)
			{
				continue;
			}

			int32 DeepestProducerColumn = -1;
			if (const TArray<FSourceWithPin>* Sources = InputsOf.Find(Node.GetID()))
			{
				for (const FSourceWithPin& Src : *Sources)
				{
					if (const FNodeLayoutInfo* ProducerInfo = LayoutMap.Find(Src.SourceNodeID))
					{
						DeepestProducerColumn = FMath::Max(DeepestProducerColumn, ProducerInfo->Column);
					}
				}
			}

			if (DeepestProducerColumn >= 0)
			{
				// One column toward the output side of the producer, clamped at 0.
				Info.Column = FMath::Max(0, DeepestProducerColumn - 1);
			}
			else
			{
				// No incoming edges either: far-left fallback.
				Info.Column = MaxColumn + 1;
			}
		}

		for (const auto& Pair : LayoutMap)
		{
			MaxColumn = FMath::Max(MaxColumn, Pair.Value.Column);
		}

		// Sort for deterministic collision resolution.
		TArray<TPair<FGuid, FNodeLayoutInfo*>> SortedEntries;
		SortedEntries.Reserve(LayoutMap.Num());
		for (auto& Pair : LayoutMap)
		{
			SortedEntries.Emplace(Pair.Key, &Pair.Value);
		}
		SortedEntries.Sort([](const TPair<FGuid, FNodeLayoutInfo*>& A, const TPair<FGuid, FNodeLayoutInfo*>& B)
		{
			if (A.Value->Column != B.Value->Column)
			{
				return A.Value->Column < B.Value->Column;
			}
			return A.Value->Row < B.Value->Row;
		});

		// Grid rows are disjoint but rendered nodes are not: the editor draws one at roughly
		// HeaderPx + max(inputs, outputs) * PinPx, so a tall node overlaps the sibling below it
		// unless its span is counted here.
		constexpr int32 HeaderPx = 40;
		constexpr int32 PinPx = 30;
		TMap<FGuid, int32> RowSpanByNode;
		RowSpanByNode.Reserve(Graph.Nodes.Num());
		for (const FMetasoundFrontendNode& Node : Graph.Nodes)
		{
			const int32 PinCount = FMath::Max(Node.Interface.Inputs.Num(), Node.Interface.Outputs.Num());
			const int32 NodeHeightPx = HeaderPx + PinCount * PinPx;
			const int32 Span = FMath::Max(1, FMath::DivideAndRoundUp(NodeHeightPx, static_cast<int32>(RowHeight)));
			RowSpanByNode.Add(Node.GetID(), Span);
		}

		// Resolve row collisions per column, each node claiming as many consecutive rows as its span.
		TMap<int32, TSet<int32>> UsedRows;
		for (TPair<FGuid, FNodeLayoutInfo*>& Entry : SortedEntries)
		{
			FNodeLayoutInfo* Info = Entry.Value;
			const int32 FlippedCol = MaxColumn - Info->Column;
			TSet<int32>& ColRows = UsedRows.FindOrAdd(FlippedCol);
			const int32 Span = FMath::Max(1, RowSpanByNode.FindRef(Entry.Key));

			while (true)
			{
				bool bAnyOccupied = false;
				for (int32 r = 0; r < Span; ++r)
				{
					if (ColRows.Contains(Info->Row + r))
					{
						bAnyOccupied = true;
						break;
					}
				}
				if (!bAnyOccupied)
				{
					break;
				}
				Info->Row++;
			}

			for (int32 r = 0; r < Span; ++r)
			{
				ColRows.Add(Info->Row + r);
			}
		}

		// Reuse an existing LocationGuid so the builder updates that entry in place, preserving
		// editor sync if the asset is already open.
		for (const FMetasoundFrontendNode& Node : Graph.Nodes)
		{
			const FNodeLayoutInfo& Info = LayoutMap[Node.GetID()];
			const int32 FlippedCol = MaxColumn - Info.Column;
			const FVector2D Location(FlippedCol * ColumnWidth, Info.Row * RowHeight);

			if (!Node.Style.Display.Locations.IsEmpty())
			{
				const FGuid& LocationGuid = Node.Style.Display.Locations.CreateConstIterator()->Key;
				DocBuilder.SetNodeLocation(Node.GetID(), Location, &LocationGuid);
			}
			else
			{
				DocBuilder.SetNodeLocation(Node.GetID(), Location);
			}
		}

		// Every node on the page took a write, so the loop's extent is the count.
		OutNodesPositioned = Graph.Nodes.Num();
		return true;
	}

	// The accessors, not Metadata.Description: vertex text is private with Transient twins, and
	// GenerateClassMetadata switches natively defined classes to those twins, so a direct read
	// yields empty for exactly the engine C++ nodes.
	static FMetaSoundToolsetClassPin ProjectClassVertex(const FMetasoundFrontendClassVertex& Vertex)
	{
		FMetaSoundToolsetClassPin Pin;
		Pin.Name = Vertex.Name;
		Pin.TypeName = Vertex.TypeName;
		Pin.Description = Vertex.Metadata.GetDescription().ToString();
		Pin.AccessType = Vertex.AccessType;
		return Pin;
	}

	/**
	 * The default a class input declares. Empty when it declares none.
	 *
	 * Not page-scoped: paged defaults are only ever written onto a graph's own inputs, so a node
	 * class carries one, and a caller's page has no bearing on what a class declares anyway.
	 */
	static FString FindClassVertexDefault(const FMetasoundFrontendClassInput& Input)
	{
		const FMetasoundFrontendLiteral* Literal = Input.FindConstDefault(Metasound::Frontend::DefaultPageID);
		return Literal ? Library::GetLiteralValueString(*Literal) : FString();
	}

	/** Outputs declare no default. Overload so the projection template needs no branch on direction. */
	static FString FindClassVertexDefault(const FMetasoundFrontendClassOutput&)
	{
		return FString();
	}

	static FMetaSoundToolsetNodeInterface ProjectClassInterface(const FMetasoundFrontendClassInterface& Interface)
	{
		FMetaSoundToolsetNodeInterface Result;

		Result.Inputs.Reserve(Interface.Inputs.Num());
		for (const FMetasoundFrontendClassInput& Input : Interface.Inputs)
		{
			FMetaSoundToolsetClassPin Pin = ProjectClassVertex(Input);
			Pin.Default = FindClassVertexDefault(Input);
			Result.Inputs.Add(MoveTemp(Pin));
		}

		Result.Outputs.Reserve(Interface.Outputs.Num());
		for (const FMetasoundFrontendClassOutput& Output : Interface.Outputs)
		{
			Result.Outputs.Add(ProjectClassVertex(Output));
		}

		return Result;
	}

	/**
	 * Which vertices carry an edge, for the whole page in one pass.
	 *
	 * Keyed by node as well as vertex so projecting every node on a page costs one walk of the edges
	 * rather than one per node, which is what made reading an N-node graph O(N*E).
	 */
	struct FConnectedVertices
	{
		TSet<TPair<FGuid, FGuid>> Inputs;
		TSet<TPair<FGuid, FGuid>> Outputs;

		explicit FConnectedVertices(const FMetasoundFrontendGraph& Graph)
		{
			Inputs.Reserve(Graph.Edges.Num());
			Outputs.Reserve(Graph.Edges.Num());
			for (const FMetasoundFrontendEdge& Edge : Graph.Edges)
			{
				Inputs.Add({ Edge.ToNodeID, Edge.ToVertexID });
				Outputs.Add({ Edge.FromNodeID, Edge.FromVertexID });
			}
		}

		bool Contains(const FGuid& NodeId, const FGuid& VertexId, EMetaSoundToolsetPinDirection Direction) const
		{
			const TPair<FGuid, FGuid> Key{ NodeId, VertexId };
			return Direction == EMetaSoundToolsetPinDirection::Input
				? Inputs.Contains(Key)
				: Outputs.Contains(Key);
		}
	};

	/** What a node vertex needs beyond its own name and type: where to read values and edges from. */
	struct FNodeVertexContext
	{
		const FMetaSoundFrontendDocumentBuilder& DocBuilder;
		const FConnectedVertices& Connected;
		FGuid NodeId;
		FGuid PageId;
	};

	/** A node, the page graph holding it, and the interface it actually presents. */
	struct FNodeLookup
	{
		const FMetasoundFrontendNode* Node = nullptr;
		const FMetasoundFrontendGraph* Graph = nullptr;
		const FMetasoundFrontendClassInterface* ClassInterface = nullptr;
	};

	/** False when the node is not on PageId, which is indistinguishable from it having no pins. */
	static bool LookUpNode(const FMetaSoundFrontendDocumentBuilder& DocBuilder, const FGuid& NodeId,
		const FGuid& PageId, FNodeLookup& OutLookup)
	{
		OutLookup.Node = DocBuilder.FindNode(NodeId, &PageId);
		if (!OutLookup.Node)
		{
			return false;
		}

		OutLookup.Graph = FindPageGraph(DocBuilder, PageId);
		if (!OutLookup.Graph)
		{
			return false;
		}

		// GetInterfaceForNode rather than GetDefaultInterface: a node carrying a node configuration
		// presents a different interface than its class declares by default.
		const FMetasoundFrontendClass* NodeClass = FindClassForNode(*OutLookup.Node,
			DocBuilder.GetConstDocumentChecked().Dependencies);
		OutLookup.ClassInterface = NodeClass ? &NodeClass->GetInterfaceForNode(*OutLookup.Node) : nullptr;
		return true;
	}

	// A node's own interface carries name and type only. Access type lives on the class, matched by
	// vertex name; a vertex the class does not declare still reports its name and type. Description
	// and the class default are class facts and are read through DescribeNodeClass instead.
	template <typename ClassVertexType>
	static FMetaSoundToolsetInstancePin ProjectNodeVertex(const FMetasoundFrontendVertex& Vertex,
		const TArray<ClassVertexType>* ClassVertices, const FNodeVertexContext& Context,
		EMetaSoundToolsetPinDirection Direction)
	{
		FMetaSoundToolsetInstancePin Pin;
		Pin.Name = Vertex.Name;
		Pin.TypeName = Vertex.TypeName;

		if (ClassVertices)
		{
			const ClassVertexType* ClassVertex = ClassVertices->FindByPredicate(
				[&Vertex](const ClassVertexType& Candidate)
				{
					return Candidate.Name == Vertex.Name;
				});

			if (ClassVertex)
			{
				Pin.AccessType = ClassVertex->AccessType;
			}
		}

		// Outputs take no literal, so this only ever finds one for an input.
		if (const FMetasoundFrontendVertexLiteral* Literal = Context.DocBuilder.FindNodeInputDefault(
			Context.NodeId, Vertex.Name, &Context.PageId))
		{
			Pin.Value = Library::GetLiteralValueString(Literal->Value);
			Pin.ValueType = Library::GetLiteralType(Literal->Value);
		}

		Pin.bIsConnected = Context.Connected.Contains(Context.NodeId, Vertex.VertexID, Direction);
		return Pin;
	}

	// Highest minor of the requested major. FindClassesWithName documents that it sorts but not in
	// which direction, so the pick is explicit rather than an index into the result.
	/**
	 * The highest version among the candidates, or null when there are none.
	 *
	 * No version is asked for anywhere on this surface: the class listing reports only the highest of
	 * each class, so the newest is the only one a caller can have been told about, and it is the one
	 * to add. Pinning an older major would mean naming a version nothing can show you.
	 */
	static const FMetasoundFrontendClass* FindHighestClass(
		const TArray<FMetasoundFrontendClass>& Candidates)
	{
		const FMetasoundFrontendClass* Best = nullptr;
		for (const FMetasoundFrontendClass& Candidate : Candidates)
		{
			if (!Best || Best->Metadata.GetVersion() < Candidate.Metadata.GetVersion())
			{
				Best = &Candidate;
			}
		}

		return Best;
	}

	/**
	 * Loads and registers the asset behind an unregistered class. False when there is none.
	 *
	 * Keyed off the listing rather than the name: an asset key needs a version, and the listing is
	 * the only place pairing one with a name.
	 */
	static bool TryRegisterUnloadedAssetClass(const FMetasoundFrontendClassName& ClassName)
	{
		using namespace Metasound::Frontend;

		const TArray<FMetaSoundClassInfo> Listed = ISearchEngine::Get().FindAllClasses(
			ISearchEngine::EResultVersion::Highest, /*bIncludeUnloadedAssets*/ true);

		const FMetaSoundClassInfo* Match = Listed.FindByPredicate(
			[&ClassName](const FMetaSoundClassInfo& Info) { return Info.ClassName == ClassName; });
		if (!Match || !FMetaSoundAssetKey::IsValidType(Match->ClassType))
		{
			return false;
		}

		FMetasoundAssetBase* Asset = IMetaSoundAssetManager::GetChecked()
			.TryLoadAssetFromKey(FMetaSoundAssetKey(Match->ToRegistryKey()));
		if (!Asset)
		{
			return false;
		}

		UObject* OwningAsset = Asset->GetOwningAsset();
		UMetaSoundEditorSubsystem* EditorSubsystem = GEditor
			? GEditor->GetEditorSubsystem<UMetaSoundEditorSubsystem>() : nullptr;
		if (!OwningAsset || !EditorSubsystem)
		{
			return false;
		}

		EditorSubsystem->RegisterGraphWithFrontend(*OwningAsset);
		return true;
	}

	/** Registered classes of that name, loading an unloaded asset first. Only on the miss. */
	static TArray<FMetasoundFrontendClass> FindClassesRegisteringAsset(
		const FMetasoundFrontendClassName& ClassName)
	{
		using namespace Metasound::Frontend;

		TArray<FMetasoundFrontendClass> Matches = ISearchEngine::Get().FindClassesWithName(
			ClassName, /*bInSortByVersion*/ false);
		if (!Matches.IsEmpty() || !TryRegisterUnloadedAssetClass(ClassName))
		{
			return Matches;
		}

		return ISearchEngine::Get().FindClassesWithName(ClassName, /*bInSortByVersion*/ false);
	}
} // namespace UE::MetaSoundToolset::Private

// ---------------------------------------------------------------------------
// Registry lookups
// ---------------------------------------------------------------------------

TArray<Metasound::Frontend::FMetaSoundClassInfo> UE::MetaSoundToolset::Library::GetNodeClasses()
{
	using namespace Metasound::Frontend;

	// Passed through as the engine builds it: FMetaSoundClassInfo already carries the search text and
	// the pin lists in InterfaceInfo, so a second per-class registry lookup would recompute them.
	// Unloaded assets come from their tags, which carry the pin lists and access flags too, so the
	// filters here read the same either way.
	return ISearchEngine::Get().FindAllClasses(
		ISearchEngine::EResultVersion::Highest, /*bIncludeUnloadedAssets*/ true);
}

bool UE::MetaSoundToolset::Library::TryPrimeNodeClasses()
{
	using namespace Metasound::Engine;

	FModuleManager::GetModuleChecked<IMetasoundEngineModule>("MetasoundEngine").PrimeAssetManager();

	// The sweep defers while the scan runs, and loads assets whose tags predate serialization, so
	// neither being settled means the listing is short.
	const FMetaSoundAssetManager& AssetManager = FMetaSoundAssetManager::GetChecked();
	return AssetManager.IsInitialAssetScanComplete()
		&& AssetManager.GetActiveAsyncLoadRequestCount() == 0;
}

FTopLevelAssetPath UE::MetaSoundToolset::Library::FindAssetPathForClass(
	const FMetasoundFrontendClassMetadata& Metadata)
{
	if (!FMetaSoundAssetKey::IsValidType(Metadata.GetType()))
	{
		return FTopLevelAssetPath();
	}

	// GetChecked: no caller here exists without MetasoundEngine having installed the manager.
	return Metasound::Frontend::IMetaSoundAssetManager::GetChecked()
		.FindAssetPath(FMetaSoundAssetKey(Metadata));
}

FTopLevelAssetPath UE::MetaSoundToolset::Library::FindAssetPathForClass(
	const Metasound::Frontend::FMetaSoundClassInfo& ClassInfo)
{
	if (!FMetaSoundAssetKey::IsValidType(ClassInfo.ClassType))
	{
		return FTopLevelAssetPath();
	}

	return Metasound::Frontend::IMetaSoundAssetManager::GetChecked()
		.FindAssetPath(FMetaSoundAssetKey(ClassInfo.ToRegistryKey()));
}

FString UE::MetaSoundToolset::Library::GetClassDisplayName(
	const Metasound::Frontend::FMetaSoundClassInfo& ClassInfo)
{
	FString Declared = ClassInfo.InterfaceInfo.SearchInfo.ClassDisplayName.ToString();
	if (!Declared.IsEmpty())
	{
		return Declared;
	}

	// IsValid, not an empty test: GetAssetName on a null path renders "None".
	const FTopLevelAssetPath Path = FindAssetPathForClass(ClassInfo);
	return Path.IsValid() ? Path.GetAssetName().ToString() : FString();
}

TArray<FMetasoundFrontendVersion> UE::MetaSoundToolset::Library::GetInterfaces()
{
	using namespace Metasound::Frontend;
	return ISearchEngine::Get().FindAllInterfaceVersions(/*bInIncludeAllVersions*/ false);
}

TArray<UE::MetaSoundToolset::FMetaSoundToolsetDataTypeInfo> UE::MetaSoundToolset::Library::GetDataTypeInfos()
{
	using namespace Metasound::Frontend;

	TArray<FMetaSoundToolsetDataTypeInfo> Results;

	const IDataTypeRegistry& Registry = IDataTypeRegistry::Get();

	TArray<FName> TypeNames;
	Registry.GetRegisteredDataTypeNames(TypeNames);
	Results.Reserve(TypeNames.Num());

	for (const FName& TypeName : TypeNames)
	{
		const IDataTypeRegistryEntry* Entry = Registry.FindDataTypeRegistryEntry(TypeName);
		if (!Entry)
		{
			continue;
		}

		const FDataTypeRegistryInfo& EntryInfo = Entry->GetDataTypeInfo();

		FMetaSoundToolsetDataTypeInfo Info;
		Info.TypeName = EntryInfo.DataTypeName;
		Info.DisplayName = EntryInfo.DataTypeDisplayText.ToString();

		// GetDesiredLiteralType rather than EntryInfo.PreferredLiteralType directly: the two agree
		// for every registered type today, but this is the resolution the engine uses itself when
		// picking a class input's default literal, so it stays correct if a type is ever registered
		// with no designated preference.
		Info.LiteralHint = GetMetasoundFrontendLiteralType(Registry.GetDesiredLiteralType(TypeName));
		Results.Add(MoveTemp(Info));
	}

	return Results;
}

// ---------------------------------------------------------------------------
// Introspection
// ---------------------------------------------------------------------------

void UE::MetaSoundToolset::Library::GetNodeInstancePins(UMetaSoundBuilderBase* Builder,
	const FGuid& NodeId, const FGuid& PageId, TArray<FMetaSoundToolsetInstancePin>& OutInputs,
	TArray<FMetaSoundToolsetInstancePin>& OutOutputs)
{
	OutInputs.Reset();
	OutOutputs.Reset();
	if (!Builder || !NodeId.IsValid())
	{
		return;
	}

	const FMetaSoundFrontendDocumentBuilder& DocBuilder = Builder->GetConstBuilder();
	Private::FNodeLookup Lookup;
	if (!Private::LookUpNode(DocBuilder, NodeId, PageId, Lookup))
	{
		return;
	}

	const Private::FConnectedVertices Connected(*Lookup.Graph);
	const Private::FNodeVertexContext Context{ DocBuilder, Connected, NodeId, PageId };

	OutInputs.Reserve(Lookup.Node->Interface.Inputs.Num());
	for (const FMetasoundFrontendVertex& Vertex : Lookup.Node->Interface.Inputs)
	{
		OutInputs.Add(Private::ProjectNodeVertex(Vertex,
			Lookup.ClassInterface ? &Lookup.ClassInterface->Inputs : nullptr, Context,
			EMetaSoundToolsetPinDirection::Input));
	}

	OutOutputs.Reserve(Lookup.Node->Interface.Outputs.Num());
	for (const FMetasoundFrontendVertex& Vertex : Lookup.Node->Interface.Outputs)
	{
		OutOutputs.Add(Private::ProjectNodeVertex(Vertex,
			Lookup.ClassInterface ? &Lookup.ClassInterface->Outputs : nullptr, Context,
			EMetaSoundToolsetPinDirection::Output));
	}
}

UE::MetaSoundToolset::FMetaSoundToolsetNodeInstance UE::MetaSoundToolset::Library::GetNodeInstance(
	UMetaSoundBuilderBase* Builder, const FMetaSoundToolsetNode& Node, const FGuid& PageId)
{
	// Through the batch projection so there is one place a node becomes an instance record.
	const TArray<FMetaSoundToolsetNodeInstance> Instances = GetNodeInstances(Builder, PageId, { Node });
	return Instances.IsEmpty() ? FMetaSoundToolsetNodeInstance() : Instances[0];
}

TArray<UE::MetaSoundToolset::FMetaSoundToolsetNodeInstance> UE::MetaSoundToolset::Library::GetNodeInstances(
	UMetaSoundBuilderBase* Builder, const FGuid& PageId, const TArray<FMetaSoundToolsetNode>& Identities)
{
	TArray<FMetaSoundToolsetNodeInstance> Results;
	if (!Builder)
	{
		return Results;
	}

	const FMetaSoundFrontendDocumentBuilder& DocBuilder = Builder->GetConstBuilder();
	const FMetasoundFrontendGraph* GraphPtr = Private::FindPageGraph(DocBuilder, PageId);
	if (!GraphPtr)
	{
		return Results;
	}

	// Everything a single-node projection would rescan per node is gathered once here. Done per node
	// this was a dependency walk, an edge walk and a node walk each time, so reading an N-node graph
	// cost O(N*D + N*E + N^2).
	const TArray<FMetasoundFrontendClass>& Dependencies = DocBuilder.GetConstDocumentChecked().Dependencies;
	TMap<FGuid, const FMetasoundFrontendClass*> ClassById;
	ClassById.Reserve(Dependencies.Num());
	for (const FMetasoundFrontendClass& Dependency : Dependencies)
	{
		ClassById.Add(Dependency.ID, &Dependency);
	}

	TMap<FGuid, const FMetasoundFrontendNode*> NodeById;
	TMap<FGuid, FVector2D> LocationById;
	NodeById.Reserve(GraphPtr->Nodes.Num());
	for (const FMetasoundFrontendNode& Node : GraphPtr->Nodes)
	{
		NodeById.Add(Node.GetID(), &Node);
		if (!Node.Style.Display.Locations.IsEmpty())
		{
			LocationById.Add(Node.GetID(), Node.Style.Display.Locations.CreateConstIterator()->Value);
		}
	}

	const Private::FConnectedVertices Connected(*GraphPtr);

	Results.Reserve(Identities.Num());
	for (const FMetaSoundToolsetNode& Identity : Identities)
	{
		FMetaSoundToolsetNodeInstance Instance;
		static_cast<FMetaSoundToolsetNode&>(Instance) = Identity;

		if (const FVector2D* Location = LocationById.Find(Identity.NodeId))
		{
			Instance.Position = *Location;
			Instance.bHasPosition = true;
		}

		const FMetasoundFrontendNode* const* NodePtr = NodeById.Find(Identity.NodeId);
		if (!NodePtr)
		{
			Results.Add(MoveTemp(Instance));
			continue;
		}

		const FMetasoundFrontendNode& Node = **NodePtr;
		const FMetasoundFrontendClass* const* ClassPtr = ClassById.Find(Node.ClassID);
		const FMetasoundFrontendClassInterface* ClassInterface = ClassPtr
			? &(*ClassPtr)->GetInterfaceForNode(Node)
			: nullptr;

		const Private::FNodeVertexContext Context{ DocBuilder, Connected, Identity.NodeId, PageId };

		Instance.Inputs.Reserve(Node.Interface.Inputs.Num());
		for (const FMetasoundFrontendVertex& Vertex : Node.Interface.Inputs)
		{
			Instance.Inputs.Add(Private::ProjectNodeVertex(Vertex,
				ClassInterface ? &ClassInterface->Inputs : nullptr, Context,
				EMetaSoundToolsetPinDirection::Input));
		}

		Instance.Outputs.Reserve(Node.Interface.Outputs.Num());
		for (const FMetasoundFrontendVertex& Vertex : Node.Interface.Outputs)
		{
			Instance.Outputs.Add(Private::ProjectNodeVertex(Vertex,
				ClassInterface ? &ClassInterface->Outputs : nullptr, Context,
				EMetaSoundToolsetPinDirection::Output));
		}

		Results.Add(MoveTemp(Instance));
	}
	return Results;
}

UE::MetaSoundToolset::FMetaSoundToolsetNodeInterface UE::MetaSoundToolset::Library::GetClassInterfaceForNode(
	UMetaSoundBuilderBase* Builder, const FGuid& NodeId, const FGuid& PageId)
{
	FMetaSoundToolsetNodeInterface Result;
	if (!Builder || !NodeId.IsValid())
	{
		return Result;
	}

	Private::FNodeLookup Lookup;
	if (!Private::LookUpNode(Builder->GetConstBuilder(), NodeId, PageId, Lookup) || !Lookup.ClassInterface)
	{
		return Result;
	}
	return Private::ProjectClassInterface(*Lookup.ClassInterface);
}

UE::MetaSoundToolset::FMetaSoundToolsetNodeInterface UE::MetaSoundToolset::Library::GetNodeClassInterface(
	const FMetasoundFrontendClassName& ClassName, EMetaSoundBuilderResult& OutResult)
{
	using namespace Metasound::Frontend;

	OutResult = EMetaSoundBuilderResult::Failed;

	const TArray<FMetasoundFrontendClass> Matches = Private::FindClassesRegisteringAsset(ClassName);

	const FMetasoundFrontendClass* Match = Private::FindHighestClass(Matches);
	if (!Match)
	{
		return FMetaSoundToolsetNodeInterface();
	}

	OutResult = EMetaSoundBuilderResult::Succeeded;
	return Private::ProjectClassInterface(Match->GetDefaultInterface());
}

FMetasoundFrontendVersionNumber UE::MetaSoundToolset::Library::GetHighestClassVersion(
	const FMetasoundFrontendClassName& ClassName)
{
	using namespace Metasound::Frontend;

	const TArray<FMetasoundFrontendClass> Matches = Private::FindClassesRegisteringAsset(ClassName);

	const FMetasoundFrontendClass* Match = Private::FindHighestClass(Matches);
	return Match ? Match->Metadata.GetVersion() : FMetasoundFrontendVersionNumber();
}

TArray<UE::MetaSoundToolset::FMetaSoundToolsetGraphMember> UE::MetaSoundToolset::Library::GetGraphInputs(
	UMetaSoundBuilderBase* Builder)
{
	TArray<FMetaSoundToolsetGraphMember> Results;
	if (!Builder)
	{
		return Results;
	}

	EMetaSoundBuilderResult NamesResult = EMetaSoundBuilderResult::Failed;
	const TArray<FName> Names = Builder->GetGraphInputNames(NamesResult);
	if (NamesResult != EMetaSoundBuilderResult::Succeeded)
	{
		return Results;
	}

	Results.Reserve(Names.Num());
	for (const FName& Name : Names)
	{
		FName DataTypeName;
		FMetaSoundBuilderNodeOutputHandle OutputHandle;
		EMetaSoundBuilderResult FindResult = EMetaSoundBuilderResult::Failed;
		Builder->FindGraphInputNode(Name, DataTypeName, OutputHandle, FindResult);
		if (FindResult != EMetaSoundBuilderResult::Succeeded)
		{
			continue;
		}

		// A graph input node exposes the input to the graph as an output pin, so the constructor flag
		// is read from that side.
		FMetaSoundToolsetGraphMember Info;
		Info.Name = Name;
		Info.DataType = DataTypeName;
		Info.bIsConstructor = Builder->GetNodeOutputIsConstructorPin(OutputHandle);
		Results.Add(MoveTemp(Info));
	}
	return Results;
}

TArray<UE::MetaSoundToolset::FMetaSoundToolsetGraphMember> UE::MetaSoundToolset::Library::GetGraphOutputs(
	UMetaSoundBuilderBase* Builder)
{
	TArray<FMetaSoundToolsetGraphMember> Results;
	if (!Builder)
	{
		return Results;
	}

	EMetaSoundBuilderResult NamesResult = EMetaSoundBuilderResult::Failed;
	const TArray<FName> Names = Builder->GetGraphOutputNames(NamesResult);
	if (NamesResult != EMetaSoundBuilderResult::Succeeded)
	{
		return Results;
	}

	Results.Reserve(Names.Num());
	for (const FName& Name : Names)
	{
		FName DataTypeName;
		FMetaSoundBuilderNodeInputHandle InputHandle;
		EMetaSoundBuilderResult FindResult = EMetaSoundBuilderResult::Failed;
		Builder->FindGraphOutputNode(Name, DataTypeName, InputHandle, FindResult);
		if (FindResult != EMetaSoundBuilderResult::Succeeded)
		{
			continue;
		}

		// Mirror of GetGraphInputs: a graph output node takes the value on an input pin.
		FMetaSoundToolsetGraphMember Info;
		Info.Name = Name;
		Info.DataType = DataTypeName;
		Info.bIsConstructor = Builder->GetNodeInputIsConstructorPin(InputHandle);
		Results.Add(MoveTemp(Info));
	}
	return Results;
}

TArray<UE::MetaSoundToolset::FMetaSoundToolsetGraphMember> UE::MetaSoundToolset::Library::GetGraphVariables(
	UMetaSoundBuilderBase* Builder, const FGuid& PageId)
{
	TArray<FMetaSoundToolsetGraphMember> Results;
	if (!Builder)
	{
		return Results;
	}

	const FMetasoundFrontendGraph* GraphPtr = Private::FindPageGraph(Builder->GetConstBuilder(), PageId);
	if (!GraphPtr)
	{
		return Results;
	}

	Results.Reserve(GraphPtr->Variables.Num());
	for (const FMetasoundFrontendVariable& Variable : GraphPtr->Variables)
	{
		FMetaSoundToolsetGraphMember Info;
		Info.Name = Variable.Name;
		Info.DataType = Variable.TypeName;
		Info.Default = GetLiteralValueString(Variable.Literal);
		Results.Add(MoveTemp(Info));
	}
	return Results;
}

TMap<FGuid, UE::MetaSoundToolset::Library::FVariableNodeBinding>
	UE::MetaSoundToolset::Library::GetVariableNodeBindings(UMetaSoundBuilderBase* Builder, const FGuid& PageId)
{
	TMap<FGuid, FVariableNodeBinding> Results;
	if (!Builder)
	{
		return Results;
	}

	const FMetasoundFrontendGraph* GraphPtr = Private::FindPageGraph(Builder->GetConstBuilder(), PageId);
	if (!GraphPtr)
	{
		return Results;
	}

	for (const FMetasoundFrontendVariable& Variable : GraphPtr->Variables)
	{
		// Declaring a variable adds an InitVariable node holding its value. It performs no access, so
		// it gets a binding with no kind rather than being left unnamed.
		if (Variable.VariableNodeID.IsValid())
		{
			Results.Add(Variable.VariableNodeID, FVariableNodeBinding{ Variable.Name });
		}
		if (Variable.MutatorNodeID.IsValid())
		{
			Results.Add(Variable.MutatorNodeID,
				FVariableNodeBinding{ Variable.Name, EMetaSoundToolsetVariableNodeKind::Set });
		}
		for (const FGuid& NodeId : Variable.AccessorNodeIDs)
		{
			Results.Add(NodeId, FVariableNodeBinding{ Variable.Name, EMetaSoundToolsetVariableNodeKind::Get });
		}
		for (const FGuid& NodeId : Variable.DeferredAccessorNodeIDs)
		{
			Results.Add(NodeId,
				FVariableNodeBinding{ Variable.Name, EMetaSoundToolsetVariableNodeKind::GetDelayed });
		}
	}
	return Results;
}

TArray<FMetasoundFrontendVersion> UE::MetaSoundToolset::Library::GetBuilderInterfaces(
	UMetaSoundBuilderBase* Builder)
{
	if (!Builder)
	{
		return {};
	}
	const FMetasoundFrontendDocument& Doc = Builder->GetConstBuilder().GetConstDocumentChecked();
	return Doc.Interfaces.Array();
}

TArray<UE::MetaSoundToolset::FMetaSoundToolsetNode> UE::MetaSoundToolset::Library::GetAllNodes(
	UMetaSoundBuilderBase* Builder, const FGuid& PageId)
{
	TArray<FMetaSoundToolsetNode> Results;
	if (!Builder)
	{
		return Results;
	}

	const FMetaSoundFrontendDocumentBuilder& DocBuilder = Builder->GetConstBuilder();
	const FMetasoundFrontendDocument& Document = DocBuilder.GetConstDocumentChecked();
	const FMetasoundFrontendGraph* GraphPtr = Private::FindPageGraph(DocBuilder, PageId);
	if (!GraphPtr)
	{
		return Results;
	}

	Results.Reserve(GraphPtr->Nodes.Num());
	for (const FMetasoundFrontendNode& Node : GraphPtr->Nodes)
	{
		FMetaSoundToolsetNode Listing;
		Listing.NodeId = Node.GetID();

		if (const FMetasoundFrontendClass* NodeClass = Private::FindClassForNode(Node, Document.Dependencies))
		{
			Listing.ClassName = NodeClass->Metadata.GetClassName();
			Listing.Version = NodeClass->Metadata.GetVersion();

			// Accessor, not the field: native classes keep their text in the Transient twin, so the
			// field reads empty for engine C++ nodes.
			Listing.DisplayName = NodeClass->Metadata.GetDisplayName().ToString();
			// Empty for a null path: AppendString writes nothing.
			Listing.AssetPath = FindAssetPathForClass(NodeClass->Metadata).ToString();
		}

		Results.Add(MoveTemp(Listing));
	}

	return Results;
}

TArray<UE::MetaSoundToolset::FMetaSoundToolsetConnection> UE::MetaSoundToolset::Library::GetAllEdges(
	UMetaSoundBuilderBase* Builder, const FGuid& PageId)
{
	TArray<FMetaSoundToolsetConnection> Results;
	if (!Builder)
	{
		return Results;
	}

	const FMetaSoundFrontendDocumentBuilder& DocBuilder = Builder->GetConstBuilder();
	const FMetasoundFrontendGraph* GraphPtr = Private::FindPageGraph(DocBuilder, PageId);
	if (!GraphPtr)
	{
		return Results;
	}

	Results.Reserve(GraphPtr->Edges.Num());
	for (const FMetasoundFrontendEdge& Edge : GraphPtr->Edges)
	{
		FMetaSoundToolsetConnection Wrapped;
		Wrapped.FromNode = Edge.FromNodeID.ToString(EGuidFormats::DigitsWithHyphens);
		Wrapped.ToNode = Edge.ToNodeID.ToString(EGuidFormats::DigitsWithHyphens);

		if (const FMetasoundFrontendNode* FromNode = DocBuilder.FindNode(Edge.FromNodeID))
		{
			if (const FMetasoundFrontendVertex* OutputVertex = FromNode->Interface.Outputs.FindByPredicate(
				[&](const FMetasoundFrontendVertex& V) { return V.VertexID == Edge.FromVertexID; }))
			{
				Wrapped.FromPin = OutputVertex->Name;
			}
		}

		if (const FMetasoundFrontendNode* ToNode = DocBuilder.FindNode(Edge.ToNodeID))
		{
			if (const FMetasoundFrontendVertex* InputVertex = ToNode->Interface.Inputs.FindByPredicate(
				[&](const FMetasoundFrontendVertex& V) { return V.VertexID == Edge.ToVertexID; }))
			{
				Wrapped.ToPin = InputVertex->Name;
			}
		}

		// Skip edges that could not be fully resolved. They indicate a stale or corrupt graph and
		// would otherwise surface as entries with empty pin names.
		if (Wrapped.FromPin.IsNone() || Wrapped.ToPin.IsNone())
		{
			continue;
		}

		Results.Add(MoveTemp(Wrapped));
	}

	return Results;
}

FMetaSoundNodeHandle UE::MetaSoundToolset::Library::FindNodeById(UMetaSoundBuilderBase* Builder,
	const FGuid& NodeId, EMetaSoundBuilderResult& OutResult)
{
	OutResult = EMetaSoundBuilderResult::Failed;
	if (!Builder)
	{
		return FMetaSoundNodeHandle{};
	}

	if (Builder->GetConstBuilder().FindNode(NodeId) == nullptr)
	{
		return FMetaSoundNodeHandle{};
	}

	OutResult = EMetaSoundBuilderResult::Succeeded;
	return FMetaSoundNodeHandle{NodeId};
}

// ---------------------------------------------------------------------------
// Node handle identity
// ---------------------------------------------------------------------------

FMetaSoundNodeHandle UE::MetaSoundToolset::Library::MakeNodeHandle(const FGuid& NodeId)
{
	return FMetaSoundNodeHandle(NodeId);
}

FGuid UE::MetaSoundToolset::Library::GetNodeHandleId(const FMetaSoundNodeHandle& Handle)
{
	return Handle.NodeID;
}

// ---------------------------------------------------------------------------
// Paged graphs
// ---------------------------------------------------------------------------

TArray<UE::MetaSoundToolset::FMetaSoundToolsetPageInfo> UE::MetaSoundToolset::Library::GetGraphPages(
	UMetaSoundBuilderBase* Builder)
{
	TArray<FMetaSoundToolsetPageInfo> Results;
	if (!Builder)
	{
		return Results;
	}

	const FMetaSoundFrontendDocumentBuilder& DocBuilder = Builder->GetConstBuilder();
	const FMetasoundFrontendDocument& Document = DocBuilder.GetConstDocumentChecked();
	const FGuid CurrentBuildPageID = DocBuilder.GetBuildPageID();

	const TArray<FMetasoundFrontendGraph>& Pages = Document.RootGraph.GetConstGraphPages();
	Results.Reserve(Pages.Num());
	for (const FMetasoundFrontendGraph& Page : Pages)
	{
		FMetaSoundToolsetPageInfo Entry;
		Entry.Page = GetPageName(Page.PageID);
		if (Entry.Page.IsNone())
		{
			Entry.PageId = Page.PageID.ToString(EGuidFormats::DigitsWithHyphens);
		}
		Entry.bIsBuildPage = (Page.PageID == CurrentBuildPageID);
		Results.Add(MoveTemp(Entry));
	}

	return Results;
}

FGuid UE::MetaSoundToolset::Library::GetBuildPageId(UMetaSoundBuilderBase* Builder)
{
	return Builder ? Builder->GetConstBuilder().GetBuildPageID() : FGuid();
}

bool UE::MetaSoundToolset::Library::AssetCarriesPage(UMetaSoundBuilderBase* Builder, const FGuid& PageId)
{
	return Builder
		&& Builder->GetConstBuilder().GetConstDocumentChecked().RootGraph.ContainsGraphPage(PageId);
}

FName UE::MetaSoundToolset::Library::GetPageName(const FGuid& PageId)
{
	// Not UMetaSoundSettings::GetPageName: it answers "Default" for an id it cannot find.
	const UMetaSoundSettings* Settings = GetDefault<UMetaSoundSettings>();
	if (Settings)
	{
		if (const FMetaSoundPageSettings* PageSettings = Settings->FindPageSettings(PageId))
		{
			return PageSettings->Name;
		}
	}
	return NAME_None;
}

const FGuid* UE::MetaSoundToolset::Library::FindPageIdByName(FName PageName)
{
	const UMetaSoundSettings* Settings = GetDefault<UMetaSoundSettings>();
	if (!Settings || PageName.IsNone())
	{
		return nullptr;
	}

	const FMetaSoundPageSettings* PageSettings = Settings->FindPageSettings(PageName);
	return PageSettings ? &PageSettings->UniqueId : nullptr;
}

TArray<FName> UE::MetaSoundToolset::Library::GetProjectPages()
{
	TArray<FName> Results;
	const UMetaSoundSettings* Settings = GetDefault<UMetaSoundSettings>();
	if (!Settings)
	{
		return Results;
	}

	// IteratePageSettings yields the default page first, then the project's page list in order.
	Settings->IteratePageSettings([&Results](const FMetaSoundPageSettings& PageSettings)
	{
		Results.Add(PageSettings.Name);
	});

	return Results;
}

void UE::MetaSoundToolset::Library::SetBuildPage(UMetaSoundBuilderBase* Builder, const FGuid& PageId,
	EMetaSoundBuilderResult& OutResult)
{
	OutResult = EMetaSoundBuilderResult::Failed;
	if (!Builder)
	{
		return;
	}

	// SetFocusedPageInternal leaves bSuccess false when the page already matches, reporting a no-op
	// as failure. Answer it here.
	if (Builder->GetConstBuilder().GetBuildPageID() == PageId)
	{
		OutResult = AssetCarriesPage(Builder, PageId)
			? EMetaSoundBuilderResult::Succeeded
			: EMetaSoundBuilderResult::Failed;
		return;
	}

	UMetaSoundEditorSubsystem* EditorSubsystem = GEditor
		? GEditor->GetEditorSubsystem<UMetaSoundEditorSubsystem>() : nullptr;
	if (!EditorSubsystem)
	{
		return;
	}

	// Via the editor subsystem, not DocBuilder.SetBuildPageID: it Modify()s builder, asset and any
	// open Ed graph inside a transaction, then re-registers. A raw SetBuildPageID does none of that.
	constexpr bool bOpenEditor = false;
	constexpr bool bPostTransaction = true;
	if (EditorSubsystem->SetFocusedPage(*Builder, PageId, bOpenEditor, bPostTransaction))
	{
		OutResult = EMetaSoundBuilderResult::Succeeded;
	}
}

TArray<UE::MetaSoundToolset::FMetaSoundToolsetDefaultInfo> UE::MetaSoundToolset::Library::GetGraphInputDefaults(
	UMetaSoundBuilderBase* Builder, const FGuid& PageId)
{
	TArray<FMetaSoundToolsetDefaultInfo> Results;
	if (!Builder)
	{
		return Results;
	}

	const FMetasoundFrontendDocument& Document = Builder->GetConstBuilder().GetConstDocumentChecked();
	const TArray<FMetasoundFrontendClassInput>& Inputs = Document.RootGraph.GetDefaultInterface().Inputs;
	Results.Reserve(Inputs.Num());
	for (const FMetasoundFrontendClassInput& Input : Inputs)
	{
		const FMetasoundFrontendLiteral* Literal = Input.FindConstDefault(PageId);
		if (!Literal)
		{
			continue;
		}

		FMetaSoundToolsetDefaultInfo Entry;
		Entry.Pin = Input.Name;
		Entry.Page = GetPageName(PageId);
		Entry.Value = GetLiteralValueString(*Literal);
		Entry.ValueType = GetLiteralType(*Literal);
		Results.Add(MoveTemp(Entry));
	}

	return Results;
}

void UE::MetaSoundToolset::Library::AddGraphPage(UMetaSoundBuilderBase* Builder, const FGuid& PageId,
	bool bDuplicateLastGraph, bool bSetAsBuildGraph, EMetaSoundBuilderResult& OutResult)
{
	OutResult = EMetaSoundBuilderResult::Failed;
	if (!Builder)
	{
		return;
	}

	// An arbitrary GUID would materialize a page the editor and cooker cannot reason about: no
	// name, no targeting rules.
	const UMetaSoundSettings* Settings = GetDefault<UMetaSoundSettings>();
	if (!Settings || !Settings->FindPageSettings(PageId))
	{
		return;
	}

	// FMetasoundFrontendGraphClass::AddGraphPage checkf-crashes when the page already exists.
	FMetaSoundFrontendDocumentBuilder& DocBuilder = Builder->GetBuilder();
	if (DocBuilder.GetConstDocumentChecked().RootGraph.ContainsGraphPage(PageId))
	{
		return;
	}

	// Added untargeted even when the caller wants it targeted: the engine's bSetAsBuildGraph switches
	// via a raw SetBuildPageID. Switching through SetBuildPage below keeps every page move undoable.
	constexpr bool bSetAsBuildGraphViaEngine = false;
	DocBuilder.AddGraphPage(PageId, bDuplicateLastGraph, bSetAsBuildGraphViaEngine);

	if (bSetAsBuildGraph)
	{
		SetBuildPage(Builder, PageId, OutResult);
		return;
	}

	OutResult = EMetaSoundBuilderResult::Succeeded;
}

void UE::MetaSoundToolset::Library::RemoveGraphPage(UMetaSoundBuilderBase* Builder, const FGuid& PageId,
	EMetaSoundBuilderResult& OutResult)
{
	OutResult = EMetaSoundBuilderResult::Failed;
	if (!Builder)
	{
		return;
	}

	// RemoveGraphPage returns true after dropping the Default page but leaves AdjacentPageID
	// invalid, which then fires an ensureAlways in SetBuildPageID.
	if (PageId == Metasound::Frontend::DefaultPageID)
	{
		return;
	}

	// Returns false on an unknown page. When the removed page is the active build page, the engine
	// swaps the build page to an adjacent entry before returning.
	FMetaSoundFrontendDocumentBuilder& DocBuilder = Builder->GetBuilder();
	if (DocBuilder.RemoveGraphPage(PageId))
	{
		OutResult = EMetaSoundBuilderResult::Succeeded;
	}
}

void UE::MetaSoundToolset::Library::SetGraphInputDefaultOnPage(
	UMetaSoundBuilderBase* Builder, FName InputName, const FMetasoundFrontendLiteral& Default,
	const FGuid& PageId, EMetaSoundBuilderResult& OutResult)
{
	OutResult = EMetaSoundBuilderResult::Failed;
	if (!Builder)
	{
		return;
	}

	// Without this check SetGraphInputDefault would allocate a default against a page the asset
	// does not carry, which is then never read back.
	FMetaSoundFrontendDocumentBuilder& DocBuilder = Builder->GetBuilder();
	if (!DocBuilder.GetConstDocumentChecked().RootGraph.ContainsGraphPage(PageId))
	{
		return;
	}

	if (DocBuilder.SetGraphInputDefault(InputName, Default, &PageId))
	{
		OutResult = EMetaSoundBuilderResult::Succeeded;
	}
}

// ---------------------------------------------------------------------------
// Values
// ---------------------------------------------------------------------------

bool UE::MetaSoundToolset::Library::AreLiteralsEqual(const FMetasoundFrontendLiteral& A,
	const FMetasoundFrontendLiteral& B)
{
	return A.IsEqual(B);
}

FString UE::MetaSoundToolset::Library::GetLiteralValueString(const FMetasoundFrontendLiteral& Literal)
{
	using namespace Metasound;

	// Arrays as JSON because a bare rendering cannot express them unambiguously; scalars bare,
	// matching what a caller writes, so a read value can be written straight back.
	auto SerializeArray = [](const TArray<TSharedPtr<FJsonValue>>& Items)
	{
		FString Json;
		TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Json);
		FJsonSerializer::Serialize(Items, Writer);
		return Json;
	};

	switch (static_cast<ELiteralType>(Literal.GetType()))
	{
		case ELiteralType::Boolean:
		{
			bool Parsed = false;
			return Literal.TryGet(Parsed) ? (Parsed ? TEXT("true") : TEXT("false")) : FString();
		}
		case ELiteralType::Integer:
		{
			int32 Parsed = 0;
			return Literal.TryGet(Parsed) ? LexToString(Parsed) : FString();
		}
		case ELiteralType::Float:
		{
			float Parsed = 0.0f;
			return Literal.TryGet(Parsed) ? Private::FormatFloatRoundTrip(Parsed) : FString();
		}
		case ELiteralType::String:
		{
			FString Parsed;
			return Literal.TryGet(Parsed) ? Parsed : FString();
		}
		case ELiteralType::UObjectProxy:
		{
			// An object literal legitimately holds null — an unset WaveAsset pin, for instance — and
			// that reads as empty, the same string that clears one.
			UObject* Parsed = nullptr;
			return (Literal.TryGet(Parsed) && Parsed) ? Parsed->GetPathName() : FString();
		}
		case ELiteralType::BooleanArray:
		{
			TArray<bool> Parsed;
			if (!Literal.TryGet(Parsed))
			{
				return FString();
			}
			TArray<TSharedPtr<FJsonValue>> Items;
			for (bool Item : Parsed)
			{
				Items.Add(MakeShared<FJsonValueBoolean>(Item));
			}
			return SerializeArray(Items);
		}
		case ELiteralType::IntegerArray:
		{
			TArray<int32> Parsed;
			if (!Literal.TryGet(Parsed))
			{
				return FString();
			}
			TArray<TSharedPtr<FJsonValue>> Items;
			for (int32 Item : Parsed)
			{
				Items.Add(MakeShared<FJsonValueNumber>(Item));
			}
			return SerializeArray(Items);
		}
		case ELiteralType::FloatArray:
		{
			TArray<float> Parsed;
			if (!Literal.TryGet(Parsed))
			{
				return FString();
			}
			// Hand-built rather than routed through FJsonValueNumber, which stores a double: widening
			// each float first renders 0.1f as 0.10000000149011612.
			TArray<FString> Items;
			Items.Reserve(Parsed.Num());
			for (float Item : Parsed)
			{
				Items.Add(Private::FormatFloatRoundTrip(Item));
			}
			return FString::Printf(TEXT("[%s]"), *FString::Join(Items, TEXT(", ")));
		}
		case ELiteralType::StringArray:
		{
			TArray<FString> Parsed;
			if (!Literal.TryGet(Parsed))
			{
				return FString();
			}
			TArray<TSharedPtr<FJsonValue>> Items;
			for (const FString& Item : Parsed)
			{
				Items.Add(MakeShared<FJsonValueString>(Item));
			}
			return SerializeArray(Items);
		}
		case ELiteralType::UObjectProxyArray:
		{
			TArray<UObject*> Parsed;
			if (!Literal.TryGet(Parsed))
			{
				return FString();
			}
			TArray<TSharedPtr<FJsonValue>> Items;
			for (UObject* Item : Parsed)
			{
				Items.Add(MakeShared<FJsonValueString>(Item ? Item->GetPathName() : FString()));
			}
			return SerializeArray(Items);
		}
		default:
			// None, NoneArray and Invalid all mean "carries no value".
			return FString();
	}
}

EMetasoundFrontendLiteralType UE::MetaSoundToolset::Library::GetLiteralType(
	const FMetasoundFrontendLiteral& Literal)
{
	return Literal.GetType();
}

// ---------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------

bool UE::MetaSoundToolset::Library::LayoutGraph(UMetaSoundBuilderBase* Builder, int32& OutNodesPositioned)
{
	OutNodesPositioned = 0;
	if (!Builder)
	{
		return false;
	}

	return Private::LayoutGraphImpl(Builder, OutNodesPositioned);
}

bool UE::MetaSoundToolset::Library::PlaceUnpositionedNodes(UMetaSoundBuilderBase* Builder)
{
	if (!Builder)
	{
		return false;
	}

	FMetaSoundFrontendDocumentBuilder& DocBuilder = Builder->GetBuilder();
	const FMetasoundFrontendGraph* GraphPtr = Private::FindActivePageGraph(DocBuilder);
	if (!GraphPtr)
	{
		return false;
	}

	// The editor draws a node at roughly HeaderPx + max(inputs, outputs) * PinPx. Stacking by a
	// fixed pitch instead is what makes the engine's own InitNodeLocations overlap: its slots are
	// 120 apart and a node with six pins is nearer 220.
	//
	// PinPx is 35 rather than the 30 LayoutGraphImpl uses because rows carrying a widget - a Type
	// dropdown, say - are taller than a plain pin, and 30 measured about 40 short on an 8-pin
	// oscillator. The gap on top of that was chosen by eye against a real graph: 40 left the nodes
	// visibly touching. Both are estimates of what Slate renders, which the document cannot know.
	constexpr double HeaderPx = 40.0;
	constexpr double PinPx = 35.0;
	constexpr double GapPx = 100.0;

	auto NodeHeight = [](const FMetasoundFrontendNode& Node)
	{
		const int32 PinCount = FMath::Max(Node.Interface.Inputs.Num(), Node.Interface.Outputs.Num());
		return HeaderPx + PinCount * PinPx;
	};

	// Keyed by ID rather than pointer: SetNodeLocation below mutates the nodes being iterated.
	TArray<TPair<FGuid, double>> Unpositioned;
	bool bAnyPositioned = false;
	double LeftX = 0.0;
	double BottomY = 0.0;

	for (const FMetasoundFrontendNode& Node : GraphPtr->Nodes)
	{
		if (Node.Style.Display.Locations.IsEmpty())
		{
			Unpositioned.Emplace(Node.GetID(), NodeHeight(Node));
			continue;
		}

		const FVector2D Location = Node.Style.Display.Locations.CreateConstIterator()->Value;
		LeftX = bAnyPositioned ? FMath::Min(LeftX, Location.X) : Location.X;
		BottomY = bAnyPositioned ? FMath::Max(BottomY, Location.Y + NodeHeight(Node))
								 : Location.Y + NodeHeight(Node);
		bAnyPositioned = true;
	}

	if (Unpositioned.IsEmpty())
	{
		return false;
	}

	// Nothing placed yet, so there is no arrangement to preserve and nothing to collide with. The
	// engine's column layout is the better first arrangement, and it is what the new-asset path
	// already uses, so a graph built from scratch keeps looking exactly as it does today.
	if (!bAnyPositioned)
	{
		Builder->InitNodeLocations();
		return true;
	}

	double NextY = BottomY + GapPx;
	for (const TPair<FGuid, double>& Entry : Unpositioned)
	{
		DocBuilder.SetNodeLocation(Entry.Key, FVector2D(LeftX, NextY));
		NextY += Entry.Value + GapPx;
	}

	return true;
}

bool UE::MetaSoundToolset::Library::RefreshEditorGraph(UMetaSoundBuilderBase* Builder)
{
	if (!Builder || !GEditor)
	{
		return false;
	}

	UObject* OwningAsset = Builder->GetBuilder().GetMetasoundAsset().GetOwningAsset();
	if (!OwningAsset)
	{
		return false;
	}

	// Null until an asset editor opens and builds one, which is the only case with a view to sync.
	if (!Builder->GetBuilder().GetMetasoundAsset().GetGraph())
	{
		return false;
	}

	UMetaSoundEditorSubsystem* EditorSubsystem = GEditor->GetEditorSubsystem<UMetaSoundEditorSubsystem>();
	if (!EditorSubsystem)
	{
		return false;
	}

	constexpr bool bForceViewSynchronization = true;
	EditorSubsystem->RegisterGraphWithFrontend(*OwningAsset, bForceViewSynchronization);
	return true;
}

int32 UE::MetaSoundToolset::Library::GetEditorGraphNodeCount(UMetaSoundBuilderBase* Builder)
{
	if (!Builder)
	{
		return INDEX_NONE;
	}

	const UEdGraph* Graph = Builder->GetBuilder().GetMetasoundAsset().GetGraph();
	return Graph ? Graph->Nodes.Num() : INDEX_NONE;
}
