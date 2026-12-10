// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CQTest.h"

#include "HAL/FileManager.h"
#include "Metasound.h"
#include "MetasoundAssetBase.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundDocumentInterface.h"
#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendDocumentBuilderRegistry.h"
#include "MetasoundFrontendLiteral.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundNodeConfigInlineTestNode.h"
#include "MetasoundPrimitives.h"
#include "MetasoundVertex.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UnrealType.h"

// Covers the sub-interface count edits of FMetaSoundDynamicInterfaceNodeConfiguration applied through
// FMetaSoundFrontendDocumentBuilder::SetNodeConfiguration, and the GraphCore sub-interface queries they read.
// Instances are appended and removed from the end only, so no vertex is renamed.

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Metasound::Test::NodeSubInterfaceCount
{
	using namespace Metasound::Test::NodeConfigInline;

	// Owns a transient patch builder, and releases its document from the builder registry when it goes out of scope.
	class FScopedPatchBuilder
	{
	public:
		explicit FScopedPatchBuilder(FName InBuilderName)
		{
			EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
			UMetaSoundPatchBuilder* NewBuilder = UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder(InBuilderName, Result);
			if (NewBuilder && Result == EMetaSoundBuilderResult::Succeeded)
			{
				PatchBuilder = NewBuilder;
				ClassName = NewBuilder->GetConstBuilder().GetConstDocumentChecked().RootGraph.Metadata.GetClassName();
			}
		}

		~FScopedPatchBuilder()
		{
			if (PatchBuilder)
			{
				Frontend::IDocumentBuilderRegistry::GetChecked().FinishBuilding(ClassName);
			}
		}

		bool IsValid() const
		{
			return PatchBuilder != nullptr;
		}

		FMetaSoundFrontendDocumentBuilder& Get() const
		{
			return PatchBuilder->GetBuilder();
		}

		UMetaSoundPatchBuilder& GetPatchBuilder() const
		{
			return *PatchBuilder;
		}

	private:
		TObjectPtr<UMetaSoundPatchBuilder> PatchBuilder;
		FMetasoundFrontendClassName ClassName;
	};

	TInstancedStruct<FMetaSoundFrontendNodeConfiguration> MakeConfiguration(uint32 InChannels, FName InType)
	{
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = TInstancedStruct<FMetaSoundFrontendNodeConfiguration>::Make<FMetaSoundDynamicInterfaceNodeConfiguration>();
		FMetaSoundDynamicInterfaceNodeConfiguration& DynamicConfiguration = Configuration.GetMutable<FMetaSoundDynamicInterfaceNodeConfiguration>();
		DynamicConfiguration.VariantSelections.Add(TestNode::TypeVariantName, InType);
		DynamicConfiguration.SubInterfaceCounts.Add(TestNode::ChannelsName, InChannels);
		return Configuration;
	}

	// Adds a test node with the given configuration. Returns an invalid ID on failure.
	FGuid AddTestNode(FMetaSoundFrontendDocumentBuilder& InBuilder, uint32 InChannels, FName InType)
	{
		const FMetasoundFrontendNode* Node = InBuilder.AddNodeByClassName(TestNode::ClassName, 1);
		if (!Node)
		{
			return { };
		}
		const FGuid NodeID = Node->GetID();
		return InBuilder.SetNodeConfiguration(NodeID, MakeConfiguration(InChannels, InType)) ? NodeID : FGuid();
	}

	FGuid FindInputID(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID, FName InName)
	{
		const FMetasoundFrontendVertex* Vertex = InBuilder.FindNodeInput(InNodeID, InName);
		return Vertex ? Vertex->VertexID : FGuid();
	}

	FGuid FindOutputID(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID, FName InName)
	{
		const FMetasoundFrontendVertex* Vertex = InBuilder.FindNodeOutput(InNodeID, InName);
		return Vertex ? Vertex->VertexID : FGuid();
	}

	bool TryConnect(FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InFromNodeID, FName InOutputName, const FGuid& InToNodeID, FName InInputName)
	{
		FMetasoundFrontendEdge Edge;
		Edge.FromNodeID = InFromNodeID;
		Edge.FromVertexID = FindOutputID(InBuilder, InFromNodeID, InOutputName);
		Edge.ToNodeID = InToNodeID;
		Edge.ToVertexID = FindInputID(InBuilder, InToNodeID, InInputName);
		if (!InBuilder.CanAddEdge(Edge))
		{
			return false;
		}
		InBuilder.AddEdge(MoveTemp(Edge));
		return true;
	}

	int32 NumEdges(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID, const FGuid& InVertexID)
	{
		return InVertexID.IsValid() ? InBuilder.FindEdges(InNodeID, InVertexID).Num() : 0;
	}

	TInstancedStruct<FMetaSoundFrontendNodeConfiguration> CopyConfiguration(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID)
	{
		return TInstancedStruct<FMetaSoundFrontendNodeConfiguration>(InBuilder.FindNodeConfiguration(InNodeID));
	}

	// Names the properties of InStruct that differ between the two values. Transient properties are skipped, because a load does
	// not restore them. A value that Identical rejects but that exports to the same text, such as an equal FText, counts as equal.
	TArray<FString> FindChangedSavedProperties(const UScriptStruct& InStruct, const void* InSaved, const void* InLoaded)
	{
		TArray<FString> Changed;
		for (TFieldIterator<FProperty> It(&InStruct); It; ++It)
		{
			if (It->HasAnyPropertyFlags(CPF_Transient) || It->Identical_InContainer(InSaved, InLoaded, 0, PPF_None))
			{
				continue;
			}

			FString SavedText;
			FString LoadedText;
			It->ExportText_InContainer(0, SavedText, InSaved, nullptr, nullptr, PPF_None);
			It->ExportText_InContainer(0, LoadedText, InLoaded, nullptr, nullptr, PPF_None);
			if (SavedText != LoadedText)
			{
				Changed.Add(It->GetName());
			}
		}
		return Changed;
	}

	const FMetasoundFrontendClass* FindClass(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID)
	{
		const FMetasoundFrontendNode* Node = InBuilder.FindNode(InNodeID);
		return Node ? InBuilder.FindDependency(Node->ClassID) : nullptr;
	}

	// Sets the channel count on a copy of the node's configuration and applies it. Returns false if either step fails.
	bool SetChannelCount(FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID, uint32 InCount)
	{
		const FMetasoundFrontendClass* Class = FindClass(InBuilder, InNodeID);
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = CopyConfiguration(InBuilder, InNodeID);
		FMetaSoundDynamicInterfaceNodeConfiguration* Dynamic = Configuration.GetMutablePtr<FMetaSoundDynamicInterfaceNodeConfiguration>();
		return Class && Dynamic && Dynamic->TrySetSubInterfaceCount(*Class, TestNode::ChannelsName, InCount)
			&& InBuilder.SetNodeConfiguration(InNodeID, MoveTemp(Configuration));
	}

	bool HasUniqueVertexIDs(const TArray<FMetasoundFrontendVertex>& InVertices)
	{
		TSet<FGuid> IDs;
		for (const FMetasoundFrontendVertex& Vertex : InVertices)
		{
			bool bAlreadyInSet = false;
			IDs.Add(Vertex.VertexID, &bAlreadyInSet);
			if (bAlreadyInSet)
			{
				return false;
			}
		}
		return true;
	}
} // namespace Metasound::Test::NodeSubInterfaceCount

TEST_CLASS(MetasoundNodeSubInterfaceCountTests, "Audio.Metasound.Builder.NodeSubInterfaceCount")
{
	BEFORE_EACH()
	{
		Metasound::Test::NodeConfigInline::TestNode::Register();
	}

	AFTER_EACH()
	{
		Metasound::Test::NodeConfigInline::TestNode::Unregister();
	}

	// Removing the last of 3 instances drops its vertices with their edges. The earlier instances keep their vertex IDs, edges and
	// input defaults.
	TEST_METHOD(RemoveLastInstance_KeepsEarlierEdgesDefaultsAndIDs)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeSubInterfaceCount;

		FScopedPatchBuilder PatchBuilder("NodeSubInterfaceCountRemoveLast");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FName FloatName = GetMetasoundDataTypeName<float>();
		const FGuid SourceID = AddTestNode(Builder, 1, FloatName);
		const FGuid TargetID = AddTestNode(Builder, 3, FloatName);
		const FGuid SinkID = AddTestNode(Builder, 2, FloatName);
		ASSERT_THAT(IsTrue(SourceID.IsValid() && TargetID.IsValid() && SinkID.IsValid(), TEXT("The test nodes are added")));

		const FName In0 = TestNode::ChannelInputName;
		const FName In1 = GetInstanceName(TestNode::ChannelInputName, 1);
		const FName In2 = GetInstanceName(TestNode::ChannelInputName, 2);
		const FName Out1 = GetInstanceName(TestNode::ChannelOutputName, 1);
		const FName Out2 = GetInstanceName(TestNode::ChannelOutputName, 2);
		ASSERT_THAT(IsTrue(TryConnect(Builder, SourceID, TestNode::ChannelOutputName, TargetID, In0), TEXT("Instance 0 input is connected")));
		ASSERT_THAT(IsTrue(TryConnect(Builder, SourceID, TestNode::ChannelOutputName, TargetID, In2), TEXT("Instance 2 input is connected")));
		ASSERT_THAT(IsTrue(TryConnect(Builder, TargetID, Out1, SinkID, TestNode::ChannelInputName), TEXT("Instance 1 output is connected")));
		ASSERT_THAT(IsTrue(TryConnect(Builder, TargetID, Out2, SinkID, GetInstanceName(TestNode::ChannelInputName, 1)), TEXT("Instance 2 output is connected")));

		FMetasoundFrontendLiteral Default;
		Default.Set(0.5f);
		const FGuid In0ID = FindInputID(Builder, TargetID, In0);
		const FGuid In1ID = FindInputID(Builder, TargetID, In1);
		const FGuid Out1ID = FindOutputID(Builder, TargetID, Out1);
		const FGuid Out2ID = FindOutputID(Builder, TargetID, Out2);
		ASSERT_THAT(IsTrue(Builder.SetNodeInputDefault(TargetID, In1ID, Default), TEXT("Instance 1 input gets a default")));

		ASSERT_THAT(IsTrue(SetChannelCount(Builder, TargetID, 2), TEXT("The last instance is removed")));

		ASSERT_THAT(IsNull(Builder.FindNodeInput(TargetID, In2), TEXT("Input 2 is gone")));
		ASSERT_THAT(IsNull(Builder.FindNodeOutput(TargetID, Out2), TEXT("Output 2 is gone")));
		ASSERT_THAT(IsTrue(FindInputID(Builder, TargetID, In0) == In0ID && FindInputID(Builder, TargetID, In1) == In1ID, TEXT("The earlier inputs keep their IDs")));
		ASSERT_THAT(IsTrue(FindOutputID(Builder, TargetID, Out1) == Out1ID, TEXT("The earlier output keeps its ID")));
		ASSERT_THAT(AreEqual(NumEdges(Builder, TargetID, In0ID), 1, TEXT("Instance 0 keeps its edge")));
		ASSERT_THAT(AreEqual(NumEdges(Builder, TargetID, Out1ID), 1, TEXT("Instance 1 keeps its output edge")));
		ASSERT_THAT(AreEqual(NumEdges(Builder, TargetID, Out2ID), 0, TEXT("The removed output's edge is gone")));
		ASSERT_THAT(AreEqual(Builder.GetConstDocumentChecked().RootGraph.GetConstDefaultGraph().Edges.Num(), 2, TEXT("Only the two kept edges remain")));
		const FMetasoundFrontendVertexLiteral* KeptDefault = Builder.FindNodeInputDefault(TargetID, In1ID);
		float KeptValue = 0.0f;
		ASSERT_THAT(IsTrue(KeptDefault && KeptDefault->Value.TryGet(KeptValue) && KeptValue == 0.5f, TEXT("Instance 1 keeps its default")));
	}

	// Appending keeps the existing vertex IDs. Removing and appending again gives every vertex its own ID.
	TEST_METHOD(AppendAfterRemove_KeepsVertexIDsUnique)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeSubInterfaceCount;

		FScopedPatchBuilder PatchBuilder("NodeSubInterfaceCountAppend");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid TargetID = AddTestNode(Builder, 2, GetMetasoundDataTypeName<float>());
		ASSERT_THAT(IsTrue(TargetID.IsValid(), TEXT("The test node is added")));
		const FName In1 = GetInstanceName(TestNode::ChannelInputName, 1);
		const FGuid In0ID = FindInputID(Builder, TargetID, TestNode::ChannelInputName);
		const FGuid In1ID = FindInputID(Builder, TargetID, In1);

		ASSERT_THAT(IsTrue(SetChannelCount(Builder, TargetID, 3), TEXT("An instance is appended")));
		ASSERT_THAT(IsTrue(FindInputID(Builder, TargetID, TestNode::ChannelInputName) == In0ID && FindInputID(Builder, TargetID, In1) == In1ID, TEXT("Appending keeps the existing IDs")));
		ASSERT_THAT(IsTrue(FindInputID(Builder, TargetID, GetInstanceName(TestNode::ChannelInputName, 2)).IsValid(), TEXT("The appended input exists")));

		ASSERT_THAT(IsTrue(SetChannelCount(Builder, TargetID, 1), TEXT("Two instances are removed")));
		ASSERT_THAT(IsTrue(SetChannelCount(Builder, TargetID, 3), TEXT("Two instances are appended again")));
		const FMetasoundFrontendNode* Node = Builder.FindNode(TargetID);
		ASSERT_THAT(IsNotNull(Node));
		ASSERT_THAT(IsTrue(HasUniqueVertexIDs(Node->Interface.Inputs), TEXT("Every input has its own vertex ID")));
		ASSERT_THAT(IsTrue(HasUniqueVertexIDs(Node->Interface.Outputs), TEXT("Every output has its own vertex ID")));
	}

	// The configuration's count edits respect the sub-interface's min and max.
	TEST_METHOD(SubInterfaceCountEdits_RespectMinAndMax)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeSubInterfaceCount;

		FScopedPatchBuilder PatchBuilder("NodeSubInterfaceCountCounts");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FGuid TargetID = AddTestNode(Builder, 2, GetMetasoundDataTypeName<float>());
		const FMetasoundFrontendClass* Class = FindClass(Builder, TargetID);
		ASSERT_THAT(IsNotNull(Class));

		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = CopyConfiguration(Builder, TargetID);
		FMetaSoundDynamicInterfaceNodeConfiguration& Dynamic = Configuration.GetMutable<FMetaSoundDynamicInterfaceNodeConfiguration>();
		ASSERT_THAT(AreEqual(Dynamic.GetSubInterfaceCount(*Class, TestNode::TapsName), 1u, TEXT("An unset count is the default")));
		ASSERT_THAT(IsFalse(Dynamic.CanSetSubInterfaceCount(*Class, TestNode::ChannelsName, 9), TEXT("Above max is refused")));
		ASSERT_THAT(IsFalse(Dynamic.CanSetSubInterfaceCount(*Class, TestNode::ChannelsName, 0), TEXT("Below min is refused")));
		ASSERT_THAT(IsFalse(Dynamic.TrySetSubInterfaceCount(*Class, TestNode::ChannelsName, 2), TEXT("The same count changes nothing")));
		ASSERT_THAT(IsFalse(Dynamic.CanSetSubInterfaceCount(*Class, FName("Missing"), 1), TEXT("An unknown sub-interface is refused")));
		ASSERT_THAT(IsTrue(Dynamic.TrySetSubInterfaceCount(*Class, TestNode::ChannelsName, 8)));
		ASSERT_THAT(AreEqual(Dynamic.GetSubInterfaceCount(*Class, TestNode::ChannelsName), 8u));

		ASSERT_THAT(IsTrue(Dynamic.TrySetSubInterfaceCount(*Class, TestNode::TapsName, 0), TEXT("The last tap is removed")));
		ASSERT_THAT(AreEqual(Dynamic.GetSubInterfaceCount(*Class, TestNode::TapsName), 0u, TEXT("Taps is at its minimum")));
	}

	// The vertex interface answers which instance holds a vertex, and how many instances a sub-interface has.
	TEST_METHOD(GraphCoreQueries_FindInstancesAndCounts)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigInline;

		const FClassInterface ClassInterface = TestNode::CreateClassInterface();
		const TMap<FName, uint32> Counts { { TestNode::ChannelsName, 3 }, { TestNode::TapsName, 2 } };
		const TMap<FName, FName> Selections { { TestNode::TypeVariantName, GetMetasoundDataTypeName<float>() } };
		const FVertexInterface VertexInterface = ClassInterface.CreateVertexInterface(Counts, Selections);

		const FInputVertexInterface& Inputs = VertexInterface.GetInputInterface();
		const FOutputVertexInterface& Outputs = VertexInterface.GetOutputInterface();
		ASSERT_THAT(AreEqual(Inputs.FindSubInterfaceInstanceIndex(TestNode::ChannelsName, TestNode::ChannelInputName), 0));
		ASSERT_THAT(AreEqual(Inputs.FindSubInterfaceInstanceIndex(TestNode::ChannelsName, GetInstanceName(TestNode::ChannelInputName, 2)), 2));
		ASSERT_THAT(AreEqual(Outputs.FindSubInterfaceInstanceIndex(TestNode::ChannelsName, GetInstanceName(TestNode::ChannelOutputName, 1)), 1));
		ASSERT_THAT(AreEqual(Inputs.FindSubInterfaceInstanceIndex(TestNode::ChannelsName, TestNode::ValueInputName), INDEX_NONE,
			TEXT("A vertex outside the sub-interface has no instance")));
		ASSERT_THAT(AreEqual(Inputs.FindSubInterfaceInstanceIndex(TestNode::TapsName, GetInstanceName(TestNode::ChannelInputName, 1)), INDEX_NONE,
			TEXT("Another sub-interface's vertex has no instance")));
		ASSERT_THAT(AreEqual(Inputs.FindSubInterfaceInstanceIndex(TestNode::TapsName, GetInstanceName(TestNode::TapInputName, 1)), 1));

		ASSERT_THAT(AreEqual(Inputs.GetNumSubInterfaceInstances(TestNode::TapsName), 2));
		ASSERT_THAT(AreEqual(Outputs.GetNumSubInterfaceInstances(TestNode::TapsName), 0, TEXT("Taps has no outputs")));
		ASSERT_THAT(AreEqual(VertexInterface.GetNumSubInterfaceInstances(TestNode::TapsName), 2, TEXT("An inputs-only sub-interface counts its inputs")));
		ASSERT_THAT(AreEqual(VertexInterface.GetNumSubInterfaceInstances(TestNode::ChannelsName), 3));

		const FVertexInterface Clamped = ClassInterface.CreateVertexInterface(TMap<FName, uint32> { { TestNode::ChannelsName, 100 } }, Selections);
		ASSERT_THAT(AreEqual(Clamped.GetNumSubInterfaceInstances(TestNode::ChannelsName), 8, TEXT("The count is clamped to max")));
		ASSERT_THAT(AreEqual(Clamped.GetNumSubInterfaceInstances(TestNode::TapsName), 1, TEXT("An unset count is the default")));
	}

	// Removes the last of 4 instances, saves the patch to disk, and loads it into a fresh package. The loaded document matches
	// the saved one: every node, so the vertex names, vertex IDs, input defaults and configuration, and every edge.
	TEST_METHOD(RemoveLastInstance_SurvivesSaveAndReload)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeSubInterfaceCount;

		FScopedPatchBuilder PatchBuilder("NodeSubInterfaceCountSaveLoad");
		ASSERT_THAT(IsTrue(PatchBuilder.IsValid(), TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder.Get();

		const FName FloatName = GetMetasoundDataTypeName<float>();
		const FGuid SourceID = AddTestNode(Builder, 1, FloatName);
		const FGuid TargetID = AddTestNode(Builder, 4, FloatName);
		const FGuid SinkID = AddTestNode(Builder, 1, FloatName);
		ASSERT_THAT(IsTrue(SourceID.IsValid() && TargetID.IsValid() && SinkID.IsValid(), TEXT("The test nodes are added")));

		const FName In0 = TestNode::ChannelInputName;
		const FName In1 = GetInstanceName(TestNode::ChannelInputName, 1);
		const FName In2 = GetInstanceName(TestNode::ChannelInputName, 2);
		const FName In3 = GetInstanceName(TestNode::ChannelInputName, 3);
		const FName Out3 = GetInstanceName(TestNode::ChannelOutputName, 3);
		ASSERT_THAT(IsTrue(TryConnect(Builder, SourceID, TestNode::ChannelOutputName, TargetID, In0), TEXT("Instance 0 input is connected")));
		ASSERT_THAT(IsTrue(TryConnect(Builder, SourceID, TestNode::ChannelOutputName, TargetID, In2), TEXT("Instance 2 input is connected")));
		ASSERT_THAT(IsTrue(TryConnect(Builder, TargetID, Out3, SinkID, TestNode::ChannelInputName), TEXT("Instance 3 output is connected")));
		FMetasoundFrontendLiteral KeptDefault;
		KeptDefault.Set(0.25f);
		FMetasoundFrontendLiteral RemovedDefault;
		RemovedDefault.Set(0.75f);
		ASSERT_THAT(IsTrue(Builder.SetNodeInputDefault(TargetID, FindInputID(Builder, TargetID, In1), KeptDefault), TEXT("Instance 1 input gets a default")));
		ASSERT_THAT(IsTrue(Builder.SetNodeInputDefault(TargetID, FindInputID(Builder, TargetID, In3), RemovedDefault), TEXT("Instance 3 input gets a default")));

		ASSERT_THAT(IsTrue(SetChannelCount(Builder, TargetID, 3), TEXT("The last instance is removed")));

		// The patch is built into a package under /Temp, which maps to a folder on disk.
		const FString PackageName = FString::Printf(TEXT("/Temp/NodeSubInterfaceCountSaveLoad_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
		const FString Filename = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
		const FString AssetName = TEXT("NodeSubInterfaceCountSaveLoadPatch");
		UPackage* SavedPackage = CreatePackage(*PackageName);
		UMetaSoundPatch* SavedPatch = NewObject<UMetaSoundPatch>(SavedPackage, *AssetName, RF_Public | RF_Standalone);
		UPackage* LoadedPackage = nullptr;
		ON_SCOPE_EXIT
		{
			for (UPackage* Package : { SavedPackage, LoadedPackage })
			{
				if (!Package)
				{
					continue;
				}
				if (UMetaSoundPatch* Patch = FindObject<UMetaSoundPatch>(Package, *AssetName))
				{
					FMetasoundAssetBase* Asset = static_cast<FMetasoundAssetBase*>(Patch);
					if (Asset->IsRegistered())
					{
						Frontend::INodeClassRegistry::Get()->WaitForAsyncGraphRegistration(Asset->GetGraphRegistryKey());
						Asset->UnregisterGraphWithFrontend();
					}
					Patch->ClearFlags(RF_Public | RF_Standalone);
					Patch->MarkAsGarbage();
				}
				ResetLoaders(Package);
				Package->MarkAsGarbage();
			}
			IFileManager::Get().Delete(*Filename, false, true, true);
		};

		FMetaSoundBuilderOptions Options;
		Options.Name = FName(AssetName);
		Options.ExistingMetaSound = SavedPatch;
		Options.bForceUniqueClassName = true;
		Options.bAddToRegistry = false;
		PatchBuilder.GetPatchBuilder().Build(Options);
		const FMetasoundFrontendDocument SavedDocument = static_cast<const IMetaSoundDocumentInterface*>(SavedPatch)->GetConstDocument();

		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		ASSERT_THAT(IsTrue(UPackage::SavePackage(SavedPackage, SavedPatch, *Filename, SaveArgs), TEXT("The package saves to disk")));

		// Moves the saved package aside, so the load reads the file instead of finding the package in memory.
		SavedPackage->Rename(*MakeUniqueObjectName(nullptr, UPackage::StaticClass(), "NodeSubInterfaceCountSaveLoadOld").ToString(), nullptr,
			REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);

		LoadedPackage = LoadPackage(nullptr, *PackageName, LOAD_None);
		const UMetaSoundPatch* LoadedPatch = LoadedPackage ? FindObject<UMetaSoundPatch>(LoadedPackage, *AssetName) : nullptr;
		if (!LoadedPatch)
		{
			AddError(TEXT("The package does not load from disk"));
			return;
		}
		ASSERT_THAT(IsTrue(LoadedPatch != SavedPatch, TEXT("The load made a new object")));
		const FMetasoundFrontendDocument& LoadedDocument = static_cast<const IMetaSoundDocumentInterface*>(LoadedPatch)->GetConstDocument();

		const FMetasoundFrontendGraph& SavedGraph = SavedDocument.RootGraph.GetConstDefaultGraph();
		const FMetasoundFrontendGraph& LoadedGraph = LoadedDocument.RootGraph.GetConstDefaultGraph();
		ASSERT_THAT(AreEqual(LoadedGraph.Nodes.Num(), SavedGraph.Nodes.Num(), TEXT("The node count matches")));
		for (const FMetasoundFrontendNode& SavedNode : SavedGraph.Nodes)
		{
			const FMetasoundFrontendNode* LoadedNode = LoadedGraph.Nodes.FindByPredicate([&SavedNode](const FMetasoundFrontendNode& InNode) { return InNode.GetID() == SavedNode.GetID(); });
			ASSERT_THAT(IsNotNull(LoadedNode, TEXT("Every node loads")));
			TArray<FString> ChangedProperties = FindChangedSavedProperties(*FMetasoundFrontendNode::StaticStruct(), &SavedNode, LoadedNode);
			const FMetasoundFrontendClassInterface* SavedOverride = SavedNode.ClassInterfaceOverride.GetPtr();
			const FMetasoundFrontendClassInterface* LoadedOverride = LoadedNode->ClassInterfaceOverride.GetPtr();
			if (SavedOverride && LoadedOverride)
			{
				// The override holds a transient change ID, so it is compared by its saved properties.
				ChangedProperties.Remove(TEXT("ClassInterfaceOverride"));
				for (const FString& Name : FindChangedSavedProperties(*FMetasoundFrontendClassInterface::StaticStruct(), SavedOverride, LoadedOverride))
				{
					ChangedProperties.Add(TEXT("ClassInterfaceOverride.") + Name);
				}
			}
			ASSERT_THAT(IsTrue(ChangedProperties.IsEmpty(),
				*FString::Printf(TEXT("Node '%s' loads unchanged (changed: %s)"), *SavedNode.Name.ToString(), *FString::Join(ChangedProperties, TEXT(", ")))));
		}
		ASSERT_THAT(AreEqual(LoadedGraph.Edges.Num(), SavedGraph.Edges.Num(), TEXT("The edge count matches")));
		for (const FMetasoundFrontendEdge& SavedEdge : SavedGraph.Edges)
		{
			ASSERT_THAT(IsTrue(LoadedGraph.Edges.Contains(SavedEdge), TEXT("Every edge loads")));
		}

		// The loaded target node holds the removal: three instances, unique vertex IDs, and the kept edges and default.
		const FMetasoundFrontendNode* Target = LoadedGraph.Nodes.FindByPredicate([&TargetID](const FMetasoundFrontendNode& InNode) { return InNode.GetID() == TargetID; });
		ASSERT_THAT(IsNotNull(Target));
		const FMetaSoundDynamicInterfaceNodeConfiguration* LoadedConfiguration = Target->Configuration.GetPtr<FMetaSoundDynamicInterfaceNodeConfiguration>();
		ASSERT_THAT(IsTrue(LoadedConfiguration && LoadedConfiguration->SubInterfaceCounts.FindRef(TestNode::ChannelsName) == 3, TEXT("The loaded count is 3")));
		ASSERT_THAT(IsFalse(Target->Interface.Inputs.ContainsByPredicate([&In3](const FMetasoundFrontendVertex& InVertex) { return InVertex.Name == In3; }), TEXT("Instance 3 is gone")));
		ASSERT_THAT(IsTrue(HasUniqueVertexIDs(Target->Interface.Inputs), TEXT("Every loaded input has its own vertex ID")));

		auto FindLoadedInputID = [Target](FName InName)
		{
			const FMetasoundFrontendVertex* Vertex = Target->Interface.Inputs.FindByPredicate([InName](const FMetasoundFrontendVertex& InVertex) { return InVertex.Name == InName; });
			return Vertex ? Vertex->VertexID : FGuid();
		};
		auto HasLoadedEdgeTo = [&LoadedGraph, &TargetID](const FGuid& InVertexID)
		{
			return InVertexID.IsValid() && LoadedGraph.Edges.ContainsByPredicate([&TargetID, &InVertexID](const FMetasoundFrontendEdge& InEdge)
			{
				return InEdge.ToNodeID == TargetID && InEdge.ToVertexID == InVertexID;
			});
		};
		ASSERT_THAT(IsTrue(HasLoadedEdgeTo(FindLoadedInputID(In0)), TEXT("Instance 0 keeps its edge")));
		ASSERT_THAT(IsTrue(HasLoadedEdgeTo(FindLoadedInputID(In2)), TEXT("Instance 2 keeps its edge")));
		ASSERT_THAT(IsFalse(LoadedGraph.Edges.ContainsByPredicate([&TargetID](const FMetasoundFrontendEdge& InEdge) { return InEdge.FromNodeID == TargetID; }),
			TEXT("The removed output's edge stays gone")));

		const FGuid LoadedIn1ID = FindLoadedInputID(In1);
		const FMetasoundFrontendVertexLiteral* LoadedDefault = Target->InputLiterals.FindByPredicate([&LoadedIn1ID](const FMetasoundFrontendVertexLiteral& InLiteral) { return InLiteral.VertexID == LoadedIn1ID; });
		float LoadedValue = 0.0f;
		ASSERT_THAT(IsTrue(LoadedDefault && LoadedDefault->Value.TryGet(LoadedValue) && LoadedValue == 0.25f, TEXT("Instance 1's default survives the reload")));
	}
};

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
