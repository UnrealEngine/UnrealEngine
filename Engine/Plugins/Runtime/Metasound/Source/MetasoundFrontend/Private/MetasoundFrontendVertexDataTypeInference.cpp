// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundFrontendVertexDataTypeInference.h"

#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundPolymorphic.h"
#include "MetasoundVertex.h"

namespace Metasound::Frontend::VertexDataTypeInference
{
	namespace InferencePrivate
	{
		// A caller that tries several sets reports the most specific refusal.
		int32 GetRefusalRank(FConnectability::EReason InReason)
		{
			switch (InReason)
			{
				case FConnectability::EReason::ConflictsWithExistingEdges:
					return 3;

				case FConnectability::EReason::IncompatibleAccessTypes:
					return 2;

				case FConnectability::EReason::IncompatibleDataTypes:
					return 1;

				default:
					return 0;
			}
		}

		void NoteRefusal(FConnectability::EReason InReason, FConnectability::EReason& InOutReason)
		{
			if (GetRefusalRank(InReason) > GetRefusalRank(InOutReason))
			{
				InOutReason = InReason;
			}
		}

		const FMetasoundFrontendVertex* FindNodeVertex(const FMetasoundFrontendNode& InNode, FName InVertexName, EVertexDirection InDirection)
		{
			auto HasName = [InVertexName](const FMetasoundFrontendVertex& InVertex)
			{
				return InVertex.Name == InVertexName;
			};

			if (InDirection == EVertexDirection::Input)
			{
				return InNode.Interface.Inputs.FindByPredicate(HasName);
			}
			return InNode.Interface.Outputs.FindByPredicate(HasName);
		}

		FConnectability::EReason FindEdgeDataTypeRefusal(FName InSourceDataType, EMetasoundFrontendVertexAccessType InSourceAccessType,
			FName InDestinationDataType, EMetasoundFrontendVertexAccessType InDestinationAccessType)
		{
			if (CanConnectVertexDataTypes(InSourceDataType, InSourceAccessType, InDestinationDataType, InDestinationAccessType))
			{
				return FConnectability::EReason::None;
			}
			return IsCastable(InSourceDataType, InDestinationDataType)
				? FConnectability::EReason::IncompatibleAccessTypes
				: FConnectability::EReason::IncompatibleDataTypes;
		}

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		bool DoesInputEdgeConflict(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FMetasoundFrontendNode& InNode,
			const FMetaSoundFrontendVertexDataTypeChange& InChange, bool bInMustCarryNoEdge, const FMetasoundFrontendVertexHandle& InReplacedInput,
			const FGuid& InPageID)
		{
			const FGuid& NodeID = InNode.GetID();
			const FMetasoundFrontendVertex* NodeInput = FindNodeVertex(InNode, InChange.VertexName, EVertexDirection::Input);
			if (!NodeInput || (FMetasoundFrontendVertexHandle{ NodeID, NodeInput->VertexID } == InReplacedInput))
			{
				return false;
			}

			const FMetasoundFrontendNode* ConnectedNode = nullptr;
			const FMetasoundFrontendVertex* ConnectedOutput =
				InBuilder.FindNodeOutputConnectedToNodeInput(NodeID, NodeInput->VertexID, &ConnectedNode, &InPageID);
			if (!ConnectedOutput || !ConnectedNode)
			{
				return false;
			}

			if (bInMustCarryNoEdge)
			{
				return true;
			}

			const EMetasoundFrontendVertexAccessType OutputAccessType =
				InBuilder.GetNodeOutputAccessType(ConnectedNode->GetID(), ConnectedOutput->VertexID, &InPageID);
			return !CanConnectVertexDataTypes(ConnectedOutput->TypeName, OutputAccessType, InChange.DataType,
				FMetasoundFrontendClassVertex::GetEffectiveAccessType(InChange.AccessType));
		}

		bool DoesOutputEdgeConflict(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FMetasoundFrontendNode& InNode,
			const FMetaSoundFrontendVertexDataTypeChange& InChange, bool bInMustCarryNoEdge, const FMetasoundFrontendVertexHandle& InReplacedInput,
			const FGuid& InPageID)
		{
			const FGuid& NodeID = InNode.GetID();
			const FMetasoundFrontendVertex* NodeOutput = FindNodeVertex(InNode, InChange.VertexName, EVertexDirection::Output);
			if (!NodeOutput)
			{
				return false;
			}

			const EMetasoundFrontendVertexAccessType ChangedAccessType = FMetasoundFrontendClassVertex::GetEffectiveAccessType(InChange.AccessType);
			TArray<const FMetasoundFrontendNode*> ConnectedNodes;
			const TArray<const FMetasoundFrontendVertex*> ConnectedInputs =
				InBuilder.FindNodeInputsConnectedToNodeOutput(NodeID, NodeOutput->VertexID, &ConnectedNodes, &InPageID);
			for (int32 ConnectedIndex = 0; ConnectedIndex < ConnectedInputs.Num(); ++ConnectedIndex)
			{
				const FGuid& ConnectedNodeID = ConnectedNodes[ConnectedIndex]->GetID();
				const FMetasoundFrontendVertex& ConnectedInput = *ConnectedInputs[ConnectedIndex];
				if (FMetasoundFrontendVertexHandle{ ConnectedNodeID, ConnectedInput.VertexID } == InReplacedInput)
				{
					continue;
				}

				if (bInMustCarryNoEdge)
				{
					return true;
				}

				const EMetasoundFrontendVertexAccessType InputAccessType =
					InBuilder.GetNodeInputAccessType(ConnectedNodeID, ConnectedInput.VertexID, &InPageID);
				if (!CanConnectVertexDataTypes(InChange.DataType, ChangedAccessType, ConnectedInput.TypeName, InputAccessType))
				{
					return true;
				}
			}
			return false;
		}

		// Checks the edges on the vertices that are changed. The apply step removes an edge it makes invalid, so this runs before any set.
		// A vertex that has a data type can be retyped only if no changed vertex carries an edge. For an unset vertex, each edge on a changed vertex
		// must stay valid, and a removed vertex must carry none. The edge into InReplacedInput does not count, because a caller replacing
		// that connection removes it before AddEdge.
		FConnectability::EReason FindChangedVertexEdgeConflict(const FMetaSoundFrontendDocumentBuilder& InBuilder,
			const FMetasoundFrontendNode& InNode, bool bInVertexHasDataType, TConstArrayView<FMetaSoundFrontendVertexDataTypeChange> InChanges,
			const FMetasoundFrontendVertexHandle& InReplacedInput, const FGuid& InPageID)
		{
			for (const FMetaSoundFrontendVertexDataTypeChange& Change : InChanges)
			{
				// An added vertex carries no edge.
				if (Change.Kind == EMetaSoundFrontendVertexChangeKind::Added)
				{
					continue;
				}

				const bool bMustCarryNoEdge = bInVertexHasDataType || (Change.Kind == EMetaSoundFrontendVertexChangeKind::Removed);
				const bool bConflicts = (Change.Direction == EVertexDirection::Input)
					? DoesInputEdgeConflict(InBuilder, InNode, Change, bMustCarryNoEdge, InReplacedInput, InPageID)
					: DoesOutputEdgeConflict(InBuilder, InNode, Change, bMustCarryNoEdge, InReplacedInput, InPageID);
				if (bConflicts)
				{
					return FConnectability::EReason::ConflictsWithExistingEdges;
				}
			}

			return FConnectability::EReason::None;
		}

		// One vertex of the edge. Class is null when the vertex's node has no configuration, so its data type cannot be set and its
		// support stays Fixed.
		struct FInferenceVertex
		{
			const FMetasoundFrontendNode* Node = nullptr;
			const FMetasoundFrontendClass* Class = nullptr;
			const FMetasoundFrontendVertex* Vertex = nullptr;
			EMetasoundFrontendVertexAccessType AccessType = EMetasoundFrontendVertexAccessType::Unset;
			EVertexDirection Direction = EVertexDirection::Input;
			FMetaSoundFrontendSettableDataTypes Settable;
		};

		struct FInferenceContext
		{
			const FMetaSoundFrontendDocumentBuilder& Builder;
			const FGuid& PageID;

			// The edge's destination may already have an edge. A caller replacing the connection removes it first.
			FMetasoundFrontendVertexHandle ReplacedInput;

			FInferenceVertex Source;
			FInferenceVertex Destination;
			FConnectability::EReason Refusal = FConnectability::EReason::None;
		};

		bool HasDataType(const FInferenceVertex& InVertex)
		{
			return !InVertex.Vertex->IsUnset();
		}

		FInferenceVertex MakeInferenceVertex(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID,
			const FMetasoundFrontendVertex& InVertex, EMetasoundFrontendVertexAccessType InAccessType, EVertexDirection InDirection,
			const FGuid& InPageID)
		{
			FInferenceVertex InferenceVertex;
			InferenceVertex.Node = InBuilder.FindNode(InNodeID, &InPageID);
			InferenceVertex.Vertex = &InVertex;
			InferenceVertex.AccessType = InAccessType;
			InferenceVertex.Direction = InDirection;
			if (InferenceVertex.Node && InferenceVertex.Node->Configuration.IsValid())
			{
				InferenceVertex.Class = InBuilder.FindDependency(InferenceVertex.Node->ClassID);
			}

			if (InferenceVertex.Class)
			{
				InferenceVertex.Settable = InferenceVertex.Node->Configuration.Get().GetSettableVertexDataTypes(*InferenceVertex.Class,
					*InferenceVertex.Node, InVertex.Name, InDirection);
			}
			return InferenceVertex;
		}

		// Asks the vertex's node configuration whether the vertex can take InDataType, and checks the edges on every changed vertex.
		// Calls only CanSetVertexDataType, so nothing is set.
		bool TryFindInferredDataType(FInferenceContext& InOutContext, const FInferenceVertex& InVertex, FName InDataType,
			FInferredVertexInfo& OutInferred)
		{
			if (!InVertex.Class)
			{
				NoteRefusal(FConnectability::EReason::IncompatibleDataTypes, InOutContext.Refusal);
				return false;
			}

			const FMetasoundFrontendNode& Node = *InVertex.Node;
			TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
			const FMetaSoundFrontendNodeConfiguration& Configuration = Node.Configuration.Get();
			if (InDataType.IsNone()
				|| !Configuration.CanSetVertexDataType(*InVertex.Class, Node, InVertex.Vertex->Name, InVertex.Direction, InDataType, &Changes))
			{
				NoteRefusal(FConnectability::EReason::IncompatibleDataTypes, InOutContext.Refusal);
				return false;
			}

			// The configuration may resolve the requested data type. The vertex's own entry says what it will hold.
			const FMetaSoundFrontendVertexDataTypeChange* VertexChange = Changes.FindByPredicate(
				[&InVertex](const FMetaSoundFrontendVertexDataTypeChange& InChange)
				{
					return (InChange.VertexName == InVertex.Vertex->Name) && (InChange.Direction == InVertex.Direction)
						&& (InChange.Kind != EMetaSoundFrontendVertexChangeKind::Removed);
				});
			if (!VertexChange || VertexChange->DataType.IsNone())
			{
				NoteRefusal(FConnectability::EReason::IncompatibleDataTypes, InOutContext.Refusal);
				return false;
			}

			const FConnectability::EReason EdgeConflict = FindChangedVertexEdgeConflict(InOutContext.Builder, Node, HasDataType(InVertex),
				Changes, InOutContext.ReplacedInput, InOutContext.PageID);
			if (EdgeConflict != FConnectability::EReason::None)
			{
				NoteRefusal(EdgeConflict, InOutContext.Refusal);
				return false;
			}

			OutInferred.NodeID = Node.GetID();
			OutInferred.VertexName = InVertex.Vertex->Name;
			OutInferred.Direction = InVertex.Direction;
			OutInferred.DataType = VertexChange->DataType;
			OutInferred.AccessType = FMetasoundFrontendClassVertex::GetEffectiveAccessType(VertexChange->AccessType);
			return true;
		}

		// The refusal for the edge once the inferred data types are set. A null inferred data type leaves that vertex as it is.
		FConnectability::EReason FindNewEdgeRefusal(const FInferenceContext& InContext, const FInferredVertexInfo* InSourceInferred,
			const FInferredVertexInfo* InDestinationInferred)
		{
			const FInferenceVertex& Source = InContext.Source;
			const FInferenceVertex& Destination = InContext.Destination;
			return FindEdgeDataTypeRefusal(
				InSourceInferred ? InSourceInferred->DataType : Source.Vertex->TypeName,
				InSourceInferred ? InSourceInferred->AccessType : Source.AccessType,
				InDestinationInferred ? InDestinationInferred->DataType : Destination.Vertex->TypeName,
				InDestinationInferred ? InDestinationInferred->AccessType : Destination.AccessType);
		}

		bool TryAdoptConnectedDataType(FInferenceContext& InOutContext, const FInferenceVertex& InRetyped, const FInferenceVertex& InConnected,
			TArray<FInferredVertexInfo>& OutInferred)
		{
			if (!InRetyped.Class)
			{
				NoteRefusal(FConnectability::EReason::IncompatibleDataTypes, InOutContext.Refusal);
				return false;
			}

			const FName SettableDataType = InRetyped.Settable.FindSettable(InRetyped.Direction, InConnected.Vertex->TypeName);
			FInferredVertexInfo Inferred;
			if (!TryFindInferredDataType(InOutContext, InRetyped, SettableDataType, Inferred))
			{
				return false;
			}

			const bool bRetypesDestination = (InRetyped.Direction == EVertexDirection::Input);
			const FConnectability::EReason EdgeRefusal = bRetypesDestination
				? FindNewEdgeRefusal(InOutContext, nullptr, &Inferred)
				: FindNewEdgeRefusal(InOutContext, &Inferred, nullptr);
			if (EdgeRefusal != FConnectability::EReason::None)
			{
				NoteRefusal(EdgeRefusal, InOutContext.Refusal);
				return false;
			}

			OutInferred.Add(MoveTemp(Inferred));
			return true;
		}

		// The base data type whose tree lies inside the other support: the narrower base of two polymorphic supports, or the one base
		// when the other support takes any data type.
		FName FindNarrowerBaseDataType(const FMetaSoundFrontendSettableDataTypes& InDestination,
			const FMetaSoundFrontendSettableDataTypes& InSource)
		{
			const FName DestinationBase = InDestination.BaseDataType;
			const FName SourceBase = InSource.BaseDataType;
			if (!DestinationBase.IsNone() && !SourceBase.IsNone())
			{
				if (IsCastable(SourceBase, DestinationBase))
				{
					return SourceBase;
				}
				return IsCastable(DestinationBase, SourceBase) ? DestinationBase : FName();
			}

			const bool bDestinationIsAny = (InDestination.Kind == EMetaSoundFrontendSettableDataTypeKind::Any);
			const bool bSourceIsAny = (InSource.Kind == EMetaSoundFrontendSettableDataTypeKind::Any);
			if (bSourceIsAny && !DestinationBase.IsNone())
			{
				return DestinationBase;
			}
			return (bDestinationIsAny && !SourceBase.IsNone()) ? SourceBase : FName();
		}

		TArray<FName> FindCommonDataTypes(const FInferenceContext& InContext)
		{
			const FMetaSoundFrontendSettableDataTypes& DestinationSupport = InContext.Destination.Settable;
			const FMetaSoundFrontendSettableDataTypes& SourceSupport = InContext.Source.Settable;
			const bool bDestinationIsListed = (DestinationSupport.Kind == EMetaSoundFrontendSettableDataTypeKind::Listed);
			const bool bSourceIsListed = (SourceSupport.Kind == EMetaSoundFrontendSettableDataTypeKind::Listed);

			// A listed support keeps its order, filtered by the other support. The destination's order wins when both list.
			TArray<FName> CommonDataTypes;
			if (bDestinationIsListed || bSourceIsListed)
			{
				const FMetaSoundFrontendSettableDataTypes& Ordered = bDestinationIsListed ? DestinationSupport : SourceSupport;
				const FMetaSoundFrontendSettableDataTypes& Other = bDestinationIsListed ? SourceSupport : DestinationSupport;
				for (const FName& DataType : Ordered.ListedDataTypes)
				{
					if (Other.Contains(DataType))
					{
						CommonDataTypes.Add(DataType);
					}
				}
				return CommonDataTypes;
			}

			// Neither support lists its data types, so the narrower tree's default concrete data type is the one candidate.
			const FName NarrowerBase = FindNarrowerBaseDataType(DestinationSupport, SourceSupport);
			const IDataTypeRegistryEntry* CandidateEntry = NarrowerBase.IsNone() ? nullptr
				: IDataTypeRegistry::Get().FindDefaultConcreteDataType(NarrowerBase);
			const FName Candidate = CandidateEntry ? CandidateEntry->GetDataTypeInfo().DataTypeName : FName();
			if (!Candidate.IsNone() && DestinationSupport.Contains(Candidate) && SourceSupport.Contains(Candidate))
			{
				CommonDataTypes.Add(Candidate);
			}
			return CommonDataTypes;
		}

		bool TryCommonDataType(FInferenceContext& InOutContext, TArray<FInferredVertexInfo>& OutInferred)
		{
			const FInferenceVertex& Source = InOutContext.Source;
			const FInferenceVertex& Destination = InOutContext.Destination;
			for (const FName& CommonDataType : FindCommonDataTypes(InOutContext))
			{
				const bool bRetypeDestination = (CommonDataType != Destination.Vertex->TypeName);
				const bool bRetypeSource = (CommonDataType != Source.Vertex->TypeName);
				if (!bRetypeDestination && !bRetypeSource)
				{
					continue;
				}

				FInferredVertexInfo DestinationInferred;
				FInferredVertexInfo SourceInferred;
				if (bRetypeDestination && !TryFindInferredDataType(InOutContext, Destination, CommonDataType, DestinationInferred))
				{
					continue;
				}

				if (bRetypeSource && !TryFindInferredDataType(InOutContext, Source, CommonDataType, SourceInferred))
				{
					continue;
				}

				const FConnectability::EReason EdgeRefusal = FindNewEdgeRefusal(InOutContext, bRetypeSource ? &SourceInferred : nullptr,
					bRetypeDestination ? &DestinationInferred : nullptr);
				if (EdgeRefusal != FConnectability::EReason::None)
				{
					NoteRefusal(EdgeRefusal, InOutContext.Refusal);
					continue;
				}

				if (bRetypeDestination)
				{
					OutInferred.Add(MoveTemp(DestinationInferred));
				}

				if (bRetypeSource)
				{
					OutInferred.Add(MoveTemp(SourceInferred));
				}
				return true;
			}

			return false;
		}

		// Finds vertex data types that make the edge valid. Sets nothing. A retype that would change a vertex carrying an edge is refused.
		bool TryInfer(FInferenceContext& InOutContext, TArray<FInferredVertexInfo>& OutInferred)
		{
			const FInferenceVertex& Source = InOutContext.Source;
			const FInferenceVertex& Destination = InOutContext.Destination;
			if (!Source.Class && !Destination.Class)
			{
				return false;
			}

			// Two unset vertices would need data types propagated through the graph, which inference does not do.
			if (!HasDataType(Source) && !HasDataType(Destination))
			{
				InOutContext.Refusal = FConnectability::EReason::IncompatibleDataTypes;
				return false;
			}

			if (!HasDataType(Destination) || !HasDataType(Source))
			{
				// The unset vertex adopts the data type of the other vertex.
				const bool bDestinationIsUnset = !HasDataType(Destination);
				if (TryAdoptConnectedDataType(InOutContext, bDestinationIsUnset ? Destination : Source, bDestinationIsUnset ? Source : Destination,
					OutInferred))
				{
					return true;
				}
			}
			else if (TryAdoptConnectedDataType(InOutContext, Destination, Source, OutInferred)
				|| TryAdoptConnectedDataType(InOutContext, Source, Destination, OutInferred))
			{
				return true;
			}

			if (!Destination.Class || !Source.Class)
			{
				return false;
			}
			return TryCommonDataType(InOutContext, OutInferred);
		}
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	} // namespace InferencePrivate

	bool TryInferVertexDataTypes(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FMetasoundFrontendEdge& InEdge,
		const FGuid& InPageID, TArray<FInferredVertexInfo>& OutInferred, FConnectability::EReason& OutRefusal)
	{
		using namespace InferencePrivate;

		OutInferred.Reset();
		OutRefusal = FConnectability::EReason::None;

		const FMetasoundFrontendVertex* SourceVertex = InBuilder.FindNodeOutput(InEdge.FromNodeID, InEdge.FromVertexID, &InPageID);
		const FMetasoundFrontendVertex* DestinationVertex = InBuilder.FindNodeInput(InEdge.ToNodeID, InEdge.ToVertexID, &InPageID);
		if (!SourceVertex || !DestinationVertex)
		{
			return false;
		}

		FInferenceContext Context
		{
			.Builder = InBuilder,
			.PageID = InPageID,
			.ReplacedInput = InEdge.GetToVertexHandle(),
			.Source = MakeInferenceVertex(InBuilder, InEdge.FromNodeID, *SourceVertex,
				InBuilder.GetNodeOutputAccessType(InEdge.FromNodeID, InEdge.FromVertexID, &InPageID), EVertexDirection::Output, InPageID),
			.Destination = MakeInferenceVertex(InBuilder, InEdge.ToNodeID, *DestinationVertex,
				InBuilder.GetNodeInputAccessType(InEdge.ToNodeID, InEdge.ToVertexID, &InPageID), EVertexDirection::Input, InPageID)
		};

		const bool bInferred = TryInfer(Context, OutInferred);
		OutRefusal = Context.Refusal;
		return bInferred;
	}
} // namespace Metasound::Frontend::VertexDataTypeInference
