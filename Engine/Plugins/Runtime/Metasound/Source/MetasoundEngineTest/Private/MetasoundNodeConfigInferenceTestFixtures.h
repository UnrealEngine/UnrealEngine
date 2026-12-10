// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/IDelegateInstance.h"
#include "MetasoundBuilderBase.h"
#include "MetasoundFrontend.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundNodeConfigDataTypeApiTestFixtures.h"
#include "MetasoundVertex.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "MetasoundNodeConfigInferenceTestFixtures.generated.h"

class UAudioComponent;
class UMetaSoundPatchBuilder;
class UMetaSoundSourceBuilder;
struct FMetaSoundFrontendDocumentBuilder;

// A test node for builder data type inference. FScopedInferenceProbeNode registers it only for its own lifetime. Its operator binds no
// vertex, so the automated node sweep would fail it.

/** Configuration of the inference probe node. The input In and the output Out share one data type, float or int32, and start unset. The
 * output Extra is float unless the knobs below tie it to the data type. Every data type API call is counted. The knobs that make the
 * configuration misreport live in the probe state, so a copy the builder makes behaves the same. */
USTRUCT()
struct FMetaSoundInferenceProbeTestNodeConfiguration : public FMetaSoundFrontendNodeConfiguration
{
	GENERATED_BODY()

	/** The data type of In and Out. NAME_None leaves them unset. */
	UPROPERTY()
	FName DataType;

	/** Once typed, In is accessed by value, so a set changes its access type. */
	UPROPERTY()
	bool bTypedInputIsValue = false;

	/** Extra takes the data type of In and Out once they are typed, and the change list reports it. */
	UPROPERTY()
	bool bExtraOutputFollowsDataType = false;

	/** Extra goes away once In and Out are typed, and the change list reports it removed. */
	UPROPERTY()
	bool bRemoveExtraOutputWhenTyped = false;

	/** A float output Added appears once In and Out are typed, and the change list reports it added. */
	UPROPERTY()
	bool bAddOutputWhenTyped = false;

	virtual TInstancedStruct<FMetasoundFrontendClassInterface> OverrideDefaultInterface(const FMetasoundFrontendClass& InNodeClass) const override;

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	/** Listed, with float and int32 and unset allowed, for In and Out. Fixed for Extra. */
	UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
	virtual FMetaSoundFrontendSettableDataTypes GetSettableVertexDataTypes(const FMetasoundFrontendClass& InClass,
		const FMetasoundFrontendNode& InNode, FName InVertexName, Metasound::EVertexDirection InDirection) const override;

protected:
	/** Accepts a listed data type, or NAME_None, for In or Out, and reports In, Out, and Extra as the knobs and the probe state say. */
	UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
	virtual bool ResolveVertexDataType(const FMetasoundFrontendClass& InClass, const FMetasoundFrontendNode& InNode,
		FName InVertexName, Metasound::EVertexDirection InDirection, FName InDataType,
		FMetaSoundFrontendVertexDataTypeResolution& OutResolution) const override;

	UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
	virtual bool ApplyVertexDataType(const FMetasoundFrontendClass& InClass, const FMetasoundFrontendNode& InNode,
		FName InVertexName, Metasound::EVertexDirection InDirection, const FMetaSoundFrontendVertexDataTypeResolution& InResolution) override;

public:
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

private:
	bool IsSettable(FName InVertexName, Metasound::EVertexDirection InDirection, FName InDataType) const;
};

namespace Metasound::Test::NodeConfigInferenceFixtures
{
	FMetasoundFrontendClassName GetProbeClassName();
	FVertexName GetProbeInputName();
	FVertexName GetProbeOutputName();
	FVertexName GetProbeExtraOutputName();
	FVertexName GetProbeAddedOutputName();

	/** The data types In and Out list, in order. */
	TArray<FName> GetProbeDataTypes();

	/** Shared by every probe configuration, including the copies the builder makes. */
	struct FProbeState
	{
		int32 NumCanSetCalls = 0;
		int32 NumTrySetCalls = 0;

		// "CanSet" or "TrySet", one entry per call, in call order.
		TArray<FString> Calls;

		// TrySetVertexDataType refuses.
		bool bRefuseTrySet = false;

		// If not INDEX_NONE, the configuration resolves a requested data type to ResolvedDataType after this many CanSetVertexDataType calls.
		// Later CanSetVertexDataType calls report it for In and Out, and TrySetVertexDataType sets it. The set data type then differs from
		// the data type the builder inferred the edge from, so the edge is invalid once the data type is set.
		int32 ResolveDataTypeAfterNumCanSetCalls = INDEX_NONE;
		FName ResolvedDataType;
	};

	FProbeState& GetProbeState();
	void ResetProbeState();

	/** Registers the probe node on construction and unregisters it, and resets the probe state, on destruction. */
	class FScopedInferenceProbeNode
	{
	public:
		FScopedInferenceProbeNode();
		~FScopedInferenceProbeNode();

		FScopedInferenceProbeNode(const FScopedInferenceProbeNode&) = delete;
		FScopedInferenceProbeNode& operator=(const FScopedInferenceProbeNode&) = delete;

		bool IsRegistered() const;

	private:
		bool bIsRegistered = false;
	};

	/** Owns a transient patch builder, and releases its document from the builder registry when it goes out of scope. */
	class FScopedInferencePatchBuilder
	{
	public:
		explicit FScopedInferencePatchBuilder(FName InBuilderName);
		~FScopedInferencePatchBuilder();

		FScopedInferencePatchBuilder(const FScopedInferencePatchBuilder&) = delete;
		FScopedInferencePatchBuilder& operator=(const FScopedInferencePatchBuilder&) = delete;

		bool IsValid() const;
		FMetaSoundFrontendDocumentBuilder& Get() const;

	private:
		UMetaSoundPatchBuilder* PatchBuilder = nullptr;
		FMetasoundFrontendClassName ClassName;
	};

	/** Owns a transient mono source builder, and an audio component that auditions it with live updates. The live-audition callbacks
	 * send every document change to the dynamic operator transactor. The transactor logs an error for a transaction on a node it does
	 * not hold, and the error fails the test. Stops the component and releases the builder's document when it goes out of scope. */
	class FScopedLiveAuditionSourceBuilder
	{
	public:
		explicit FScopedLiveAuditionSourceBuilder(FName InBuilderName);
		~FScopedLiveAuditionSourceBuilder();

		FScopedLiveAuditionSourceBuilder(const FScopedLiveAuditionSourceBuilder&) = delete;
		FScopedLiveAuditionSourceBuilder& operator=(const FScopedLiveAuditionSourceBuilder&) = delete;

		bool IsValid() const;
		UMetaSoundBuilderBase& GetObject() const;
		FMetaSoundFrontendDocumentBuilder& Get() const;

		/** Auditions the builder with live updates enabled. Returns whether live updates are on. */
		bool StartLiveAudition();

		FMetaSoundBuilderNodeOutputHandle OnPlay;
		FMetaSoundBuilderNodeInputHandle OnFinished;

	private:
		UMetaSoundSourceBuilder* SourceBuilder = nullptr;
		UAudioComponent* AudioComponent = nullptr;
		FMetasoundFrontendClassName ClassName;
	};

	/** The CAT Make and Break node classes. Their configurations are private to MetasoundStandardNodes, so the tests reach them
	 * by class name. */
	FMetasoundFrontendClassName GetCatMakeClassName();
	FMetasoundFrontendClassName GetCatBreakClassName();
	FName GetCatMonoFormat();
	FName GetCatStereoFormat();

	/** The format vertex of a CAT node: Make's output, Break's input. Its data type sets the node's format. */
	FName GetCatMakeFormatVertexName();
	FName GetCatBreakFormatVertexName();

	// Nodes are returned by ID. Adding a node can reallocate the graph's node array and leave an earlier node pointer dangling.

	/** Adds a data type API fixture node, and sets its In vertex and variant to InDataType unless InDataType is NAME_None. Returns the
	 * node's ID, or an invalid ID on failure. */
	FGuid AddFixtureNode(FMetaSoundFrontendDocumentBuilder& InBuilder, NodeConfigDataTypeApiFixtures::ETestNode InNode, FName InDataType);

	/** Adds an inference probe node. Its vertices start unset. */
	FGuid AddProbeNode(FMetaSoundFrontendDocumentBuilder& InBuilder);

	FGuid AddNodeOfClass(FMetaSoundFrontendDocumentBuilder& InBuilder, const FMetasoundFrontendClassName& InClassName);

	FGuid AddGraphInput(FMetaSoundFrontendDocumentBuilder& InBuilder, FName InName, FName InDataType,
		EMetasoundFrontendVertexAccessType InAccessType = EMetasoundFrontendVertexAccessType::Reference);

	FGuid AddGraphOutput(FMetaSoundFrontendDocumentBuilder& InBuilder, FName InName, FName InDataType);

	/** The edge between the named vertices, or an edge with no node IDs if either vertex is missing. Nothing is added. */
	FMetasoundFrontendEdge MakeEdge(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InFromNodeID, FName InOutputName,
		const FGuid& InToNodeID, FName InInputName);

	/** The edge from the only output of a graph input node to the named input. */
	FMetasoundFrontendEdge MakeEdgeFromGraphInput(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InGraphInputNodeID,
		const FGuid& InToNodeID, FName InInputName);

	/** The edge from the named output to the only input of a graph output node. */
	FMetasoundFrontendEdge MakeEdgeToGraphOutput(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InFromNodeID, FName InOutputName,
		const FGuid& InGraphOutputNodeID);

	/** Adds the edge with AddEdge if it is valid and its input is free. Returns whether it was added. */
	bool AddValidEdge(FMetaSoundFrontendDocumentBuilder& InBuilder, const FMetasoundFrontendEdge& InEdge);

	/** What GetConnectability reports for an edge, with the data types it infers for the edge's vertices. */
	struct FConnectabilityWithInference : public Frontend::FConnectability
	{
		TArray<Frontend::FInferredVertexInfo> InferredVertexDataTypes;

		/** The edge connects once its vertices take the inferred data types. */
		bool ConnectsByInference() const
		{
			return (Connectable == EConnectable::Yes) && !InferredVertexDataTypes.IsEmpty();
		}
	};

	FConnectabilityWithInference GetConnectabilityWithInference(const FMetaSoundFrontendDocumentBuilder& InBuilder,
		const FMetasoundFrontendEdge& InEdge);

	/** Adds the edge with TryAddEdgeWithDataTypeInference, replacing the input's existing edge. */
	bool ReplaceEdge(FMetaSoundFrontendDocumentBuilder& InBuilder, const FMetasoundFrontendEdge& InEdge);

	/** Sets a data type through the node's configuration, on a copy, and stores the copy with SetNodeConfiguration. */
	bool SetDataTypeThroughConfiguration(FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID, FName InVertexName,
		EVertexDirection InDirection, FName InDataType);

	/** Replaces a probe node's configuration with a copy that InEdit changes, and updates the interface through SetNodeConfiguration. */
	bool EditProbeConfiguration(FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID,
		TFunctionRef<void(FMetaSoundInferenceProbeTestNodeConfiguration&)> InEdit);

	/** The node state a refused or rolled back operation must leave unchanged. */
	struct FNodeSnapshot
	{
		bool bFound = false;
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration;
		TInstancedStruct<FMetasoundFrontendClassInterface> ClassInterfaceOverride;
		FMetasoundFrontendNodeInterface Interface;
		TArray<FMetasoundFrontendVertexLiteral> InputLiterals;
	};

	FNodeSnapshot TakeNodeSnapshot(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID);

	/** One line per way the node differs from the snapshot, or an empty array if it is the same. Vertex IDs and order are compared. */
	TArray<FString> DiffNodeSnapshot(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID, const FNodeSnapshot& InSnapshot);

	/** One line per way the node's class interface override differs from the one a template node stores when created or auto-updated.
	 * That override has one class vertex per node vertex, in order, with the same name, data type, vertex ID, and Reference access. Empty if
	 * it matches. */
	TArray<FString> FindTemplateOverrideProblems(const FMetasoundFrontendNode& InNode);

	/** The build graph's edges, sorted so two lists compare as sets. */
	TArray<FMetasoundFrontendEdge> GetSortedEdges(const FMetaSoundFrontendDocumentBuilder& InBuilder);

	/** Records, in order, the configuration updates, edge removals, and edge additions the builder broadcasts for its build page while
	 * in scope, as "ConfigurationUpdated", "EdgeRemoved", and "EdgeAdded", each followed by the node or edge it names. */
	class FScopedBuilderEventRecorder
	{
	public:
		explicit FScopedBuilderEventRecorder(FMetaSoundFrontendDocumentBuilder& InBuilder);
		~FScopedBuilderEventRecorder();

		FScopedBuilderEventRecorder(const FScopedBuilderEventRecorder&) = delete;
		FScopedBuilderEventRecorder& operator=(const FScopedBuilderEventRecorder&) = delete;

		/** Counts the recorded events of kind InKind. */
		int32 Count(const TCHAR* InKind) const;

		/** Returns the index of the first recorded event of kind InKind, or INDEX_NONE. */
		int32 Find(const TCHAR* InKind) const;

		TArray<FString> Kinds;
		TArray<FGuid> NodeIDs;
		TArray<FMetasoundFrontendEdge> Edges;

	private:
		FMetaSoundFrontendDocumentBuilder& Builder;

		// The page bound at construction. The destructor unbinds from it even if the build page changes in between.
		FGuid PageID;
		FDelegateHandle ConfigurationHandle;
		FDelegateHandle EdgeAddedHandle;
		FDelegateHandle EdgeRemovedHandle;
	};
} // namespace Metasound::Test::NodeConfigInferenceFixtures
