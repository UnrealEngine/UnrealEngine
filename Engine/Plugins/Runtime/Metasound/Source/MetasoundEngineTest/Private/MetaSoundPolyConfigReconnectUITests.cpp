// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CQTest.h"

#include "EdGraph/EdGraphPin.h"
#include "Editor.h"
#include "IAutomationDriver.h"
#include "IAutomationDriverModule.h"
#include "IMetasoundEditor.h"
#include "Metasound.h"
#include "MetasoundAssetBase.h"
#include "MetaSoundPolyTestNode.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundDocumentBuilderRegistry.h"
#include "MetasoundDocumentInterface.h"
#include "MetasoundEditorGraphNode.h"
#include "MetaSoundEditorTestUtils.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "StructUtils/InstancedStruct.h"
#include "Subsystems/AssetEditorSubsystem.h"

#define LOCTEXT_NAMESPACE "MetaSoundPolyConfigReconnectUITests"

namespace Metasound::Test::PolyConfigReconnectUI
{
	using namespace Metasound::Test::EditorUtils;
	using namespace Metasound::Test::PolyTestNode;

	// Builds a configuration instanced struct selecting the given poly type.
	static TInstancedStruct<FMetaSoundFrontendNodeConfiguration> MakeConfig(EMetaSoundPolyTestType InType)
	{
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Config =
			TInstancedStruct<FMetaSoundFrontendNodeConfiguration>::Make<FMetaSoundPolyTestNodeConfiguration>();
		Config.GetMutable<FMetaSoundPolyTestNodeConfiguration>().SelectedType = InType;
		return Config;
	}

	static bool SetSelectedType(UMetaSoundPatchBuilder& InBuilder, const FGuid& InNodeID, EMetaSoundPolyTestType InType)
	{
		return InBuilder.GetBuilder().SetNodeConfiguration(InNodeID, MakeConfig(InType));
	}

	// bResolved distinguishes "both vertices were found" from
	// "found but not wired", so a regression that drops/renames a vertex cannot be confused for a
	// disconnected edge.
	struct FConnectionProbe
	{
		bool bResolved = false;
		bool bConnected = false;
	};

	static FConnectionProbe ProbeConnection(UMetaSoundPatchBuilder& InBuilder, const FMetaSoundNodeHandle& InSource, const FMetaSoundNodeHandle& InDest)
	{
		EMetaSoundBuilderResult OutResult;
		EMetaSoundBuilderResult InResult;
		const FMetaSoundBuilderNodeOutputHandle Out = InBuilder.FindNodeOutputByName(InSource, OutputVertexName, OutResult);
		const FMetaSoundBuilderNodeInputHandle In = InBuilder.FindNodeInputByName(InDest, InputVertexName, InResult);

		FConnectionProbe Probe;
		Probe.bResolved = (OutResult == EMetaSoundBuilderResult::Succeeded) && (InResult == EMetaSoundBuilderResult::Succeeded);
		Probe.bConnected = Probe.bResolved && InBuilder.NodesAreConnected(Out, In);
		return Probe;
	}

	// The data type currently on a node's "Out" vertex in the document, or NAME_None if absent.
	static FName GetDocumentOutputType(const UMetaSoundPatchBuilder& InBuilder, const FGuid& InNodeID)
	{
		const FMetasoundFrontendVertex* Vertex = InBuilder.GetConstBuilder().FindNodeOutput(InNodeID, OutputVertexName);
		return Vertex ? Vertex->TypeName : NAME_None;
	}

	// The data type currently on a node's "In" vertex in the document, or NAME_None if absent.
	static FName GetDocumentInputType(const UMetaSoundPatchBuilder& InBuilder, const FGuid& InNodeID)
	{
		const FMetasoundFrontendVertex* Vertex = InBuilder.GetConstBuilder().FindNodeInput(InNodeID, InputVertexName);
		return Vertex ? Vertex->TypeName : NAME_None;
	}

	struct FTestContext
	{
		UMetaSoundPatch* Patch = nullptr;
		UMetaSoundPatchBuilder* Builder = nullptr;
		FMetaSoundNodeHandle NodeAHandle;
		FMetaSoundNodeHandle NodeBHandle;
		bool bInitialConnectSucceeded = false;
		IMetasoundEditor* Editor = nullptr;
		UPackage* AssetPackage = nullptr;

		bool IsValid() const { return Patch != nullptr && Builder != nullptr && Editor != nullptr; }

		void Cleanup()
		{
			if (Editor)
			{
				Editor->CloseWindow(EAssetEditorCloseReason::AssetEditorHostClosed);
				Editor = nullptr;
			}

			if (Patch)
			{
				TScriptInterface<IMetaSoundDocumentInterface> DocInterface(Patch);
				if (Frontend::IDocumentBuilderRegistry* Registry = Frontend::IDocumentBuilderRegistry::Get())
				{
					const FMetasoundFrontendDocument& Doc = DocInterface->GetConstDocument();
					const FMetasoundFrontendClassName& ClassName = Doc.RootGraph.Metadata.GetClassName();
					Registry->FinishBuilding(ClassName);
				}
			
				// Async registration of the temp graph used in the test sometimes (e.g. AutoUpdate) requires that the node being tested is still registered.
				// Wait for registration of the temp graph to complete here so we can safely unregister the node within it.
				Metasound::Frontend::INodeClassRegistry::Get()->WaitForAsyncGraphRegistration(Patch->GetGraphRegistryKey());

				// Unregister and destroy the transient asset to avoid polluting other tests with transient assets
				static_cast<FMetasoundAssetBase*>(Patch)->UnregisterGraphWithFrontend();
				Patch->ClearFlags(RF_Public | RF_Standalone);
				Patch->MarkAsGarbage();
			}

			if (AssetPackage)
			{
				AssetPackage->MarkAsGarbage();
			}

			Patch = nullptr;
			Builder = nullptr;
			AssetPackage = nullptr;
		}
	};

	// Creates a patch with two PolyTestNodes — A configured to DerivedA (source), B left at its
	// default Base interface (sink) — wired A.Out -> B.In, then opens the MetaSound editor.
	static FTestContext CreateTestContext()
	{
		FTestContext Context;

		EMetaSoundBuilderResult Result;
		Context.Builder = UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder(TEXT("PolyConfigReconnectUITest"), Result);
		if (!Context.Builder || Result != EMetaSoundBuilderResult::Succeeded)
		{
			return Context;
		}

		Context.NodeAHandle = Context.Builder->AddNodeByClassName(NodeClassName, Result);
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			return Context;
		}
		Context.NodeBHandle = Context.Builder->AddNodeByClassName(NodeClassName, Result);
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			return Context;
		}

		// A outputs DerivedA; B keeps the default Base interface. DerivedA is castable to Base, so the
		// initial wire is valid. A failed connect here means poly registration is broken
		SetSelectedType(*Context.Builder, Context.NodeAHandle.NodeID, EMetaSoundPolyTestType::DerivedA);
		Context.Builder->ConnectNodes(Context.NodeAHandle, OutputVertexName, Context.NodeBHandle, InputVertexName, Result);
		Context.bInitialConnectSucceeded = (Result == EMetaSoundBuilderResult::Succeeded);

		// Locations are required so the editor's graph sync creates visual nodes for them.
		Context.Builder->SetNodeLocation(Context.NodeAHandle, FVector2D(100.0, 200.0), Result);
		Context.Builder->SetNodeLocation(Context.NodeBHandle, FVector2D(500.0, 200.0), Result);

		const FString PackagePath = FString::Printf(TEXT("/Temp/PolyConfigReconnectUITest_%s"), *FGuid::NewGuid().ToString());
		Context.AssetPackage = CreatePackage(*PackagePath);
		if (!Context.AssetPackage)
		{
			return Context;
		}

		const FName AssetName = TEXT("PolyConfigReconnectUITestPatch");
		Context.Patch = NewObject<UMetaSoundPatch>(Context.AssetPackage, AssetName, RF_Public);
		if (!Context.Patch)
		{
			return Context;
		}

		FMetaSoundBuilderOptions Options;
		Options.Name = AssetName;
		Options.ExistingMetaSound = Context.Patch;
		Options.bForceUniqueClassName = true;
		Options.bAddToRegistry = true;
		Context.Builder->Build(Options);

		if (!GEditor)
		{
			return Context;
		}
		if (UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
		{
			AssetEditorSubsystem->OpenEditorForAsset(Context.Patch);
			for (IAssetEditorInstance* EditorInstance : AssetEditorSubsystem->FindEditorsForAsset(Context.Patch))
			{
				if (EditorInstance->GetEditorName() == FName("MetaSoundEditor"))
				{
					Context.Editor = static_cast<IMetasoundEditor*>(EditorInstance);
					break;
				}
			}
		}

		return Context;
	}
}


// Test in editor that polymorphic connections work as expected when the type of
// metasound vertex changes due to a node config change. 
TEST_CLASS(MetaSoundPolyConfigReconnectUITests, "Audio.Metasound.PolyConfigReconnect.UI")
{

	Metasound::Test::PolyConfigReconnectUI::FTestContext Context;
	TSharedPtr<IAutomationDriver, ESPMode::ThreadSafe> Driver;
	bool bTestNodeRegistered = false;

	BEFORE_EACH()
	{
		bTestNodeRegistered = Metasound::Test::PolyTestNode::RegisterTestNode();

		if (!IAutomationDriverModule::Get().IsEnabled())
		{
			IAutomationDriverModule::Get().Enable();
		}
		Driver = IAutomationDriverModule::Get().CreateDriver().ToSharedPtr();
	}

	AFTER_EACH()
	{
		Driver.Reset();
		if (IAutomationDriverModule::Get().IsEnabled())
		{
			IAutomationDriverModule::Get().Disable();
		}


		Context.Cleanup();

		Metasound::Test::PolyTestNode::UnregisterTestNode();
	}

	TEST_METHOD(ConfigRetype_PreservesPolymorphicConnection)
	{
		using namespace Metasound::Test::PolyConfigReconnectUI;

		TestCommandBuilder
			.Do(TEXT("Build graph + open editor"), [this]()
			{
				ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("PolyTestNode registered in BEFORE_EACH")));

				Context = CreateTestContext();
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("asset + builder + editor are valid")));
				ASSERT_THAT(IsTrue(Context.bInitialConnectSucceeded,
					TEXT("initial connect A.Out (DerivedA) -> B.In (Base) succeeded (DerivedA castable to Base)")));
			})
			.Until(TEXT("Editor ready"), [this]()
			{
				return Context.Editor != nullptr && Context.Editor->GetMetasoundObject() != nullptr;
			})
			.Then(TEXT("Pre-assert: editor graph shows A.Out wired to B.In"), [this]()
			{
				UMetasoundEditorGraphNode* A = FindEditorGraphNode(Context.Patch, Context.NodeAHandle.NodeID);
				UMetasoundEditorGraphNode* B = FindEditorGraphNode(Context.Patch, Context.NodeBHandle.NodeID);
				UEdGraphPin* Out = FindSinglePin(A, EGPD_Output);
				UEdGraphPin* In = FindSinglePin(B, EGPD_Input);
				ASSERT_THAT(IsTrue(Out != nullptr && In != nullptr && Out->LinkedTo.Contains(In),
					TEXT("editor pin wire exists before the retype")));
			})
			.Then(TEXT("Pre-assert: document agrees the wire exists"), [this]()
			{
				const FConnectionProbe Probe = ProbeConnection(*Context.Builder, Context.NodeAHandle, Context.NodeBHandle);
				ASSERT_THAT(IsTrue(Probe.bResolved, TEXT("both vertices resolve before the retype")));
				ASSERT_THAT(IsTrue(Probe.bConnected, TEXT("document connection exists before the retype")));
			})
			.Then(TEXT("Retype A: DerivedA -> DerivedB via node configuration"), [this]()
			{
				const bool bConfigSet = SetSelectedType(*Context.Builder, Context.NodeAHandle.NodeID, EMetaSoundPolyTestType::DerivedB);
				ASSERT_THAT(IsTrue(bConfigSet, TEXT("SetNodeConfiguration(DerivedB) was applied")));
			})
			.Then(TEXT("Assert the retype actually changed the vertex type in place"), [this]()
			{
				const FName OutType = GetDocumentOutputType(*Context.Builder, Context.NodeAHandle.NodeID);
				ASSERT_THAT(AreEqual(OutType, GetDataTypeName(EMetaSoundPolyTestType::DerivedB),
					TEXT("A.Out retyped to DerivedB (vertex preserved by name, not removed)")));
			})
			.Then(TEXT("Assert connection preserved (DerivedB still castable to Base)"), [this]()
			{
				const FConnectionProbe Probe = ProbeConnection(*Context.Builder, Context.NodeAHandle, Context.NodeBHandle);
				ASSERT_THAT(IsTrue(Probe.bResolved, TEXT("both vertices still resolve after the retype")));
				ASSERT_THAT(IsTrue(Probe.bConnected,
					TEXT("connection preserved after the polymorphic config retype")));
			});
	}

	// Once a retype makes the edge non-castable, the connection must be dropped
	TEST_METHOD(ConfigRetype_DropsConnectionWhenCastDirectionReverses)
	{
		using namespace Metasound::Test::PolyConfigReconnectUI;

		TestCommandBuilder
			.Do(TEXT("Build graph + open editor"), [this]()
			{
				ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("PolyTestNode registered in BEFORE_EACH")));

				Context = CreateTestContext();
				ASSERT_THAT(IsTrue(Context.IsValid(), TEXT("asset + builder + editor are valid")));
				ASSERT_THAT(IsTrue(Context.bInitialConnectSucceeded,
					TEXT("initial connect A.Out (DerivedA) -> B.In (Base) succeeded")));
			})
			.Until(TEXT("Editor ready"), [this]()
			{
				return Context.Editor != nullptr && Context.Editor->GetMetasoundObject() != nullptr;
			})
			.Then(TEXT("Retype B (sink) Base -> DerivedA; edge DerivedA -> DerivedA stays castable"), [this]()
			{
				const bool bConfigSet = SetSelectedType(*Context.Builder, Context.NodeBHandle.NodeID, EMetaSoundPolyTestType::DerivedA);
				ASSERT_THAT(IsTrue(bConfigSet, TEXT("SetNodeConfiguration(B, DerivedA) was applied")));

				const FConnectionProbe Probe = ProbeConnection(*Context.Builder, Context.NodeAHandle, Context.NodeBHandle);
				ASSERT_THAT(IsTrue(Probe.bConnected, TEXT("still connected after retyping the sink to the same derived type")));
			})
			.Then(TEXT("Retype A (source) DerivedA -> Base; edge becomes Base -> DerivedA (a downcast)"), [this]()
			{
				const bool bConfigSet = SetSelectedType(*Context.Builder, Context.NodeAHandle.NodeID, EMetaSoundPolyTestType::Base);
				ASSERT_THAT(IsTrue(bConfigSet, TEXT("SetNodeConfiguration(A, Base) was applied")));
			})
			.Then(TEXT("Assert both vertices retyped in place"), [this]()
			{
				ASSERT_THAT(AreEqual(GetDocumentOutputType(*Context.Builder, Context.NodeAHandle.NodeID),
					GetDataTypeName(EMetaSoundPolyTestType::Base), TEXT("A.Out is now Base")));
				ASSERT_THAT(AreEqual(GetDocumentInputType(*Context.Builder, Context.NodeBHandle.NodeID),
					GetDataTypeName(EMetaSoundPolyTestType::DerivedA), TEXT("B.In is now DerivedA")));
			})
			.Then(TEXT("Assert connection DROPPED (Base is not castable to DerivedA)"), [this]()
			{
				const FConnectionProbe Probe = ProbeConnection(*Context.Builder, Context.NodeAHandle, Context.NodeBHandle);
				ASSERT_THAT(IsTrue(Probe.bResolved, TEXT("both vertices still resolve after the retype")));
				ASSERT_THAT(IsTrue(!Probe.bConnected,
					TEXT("connection dropped: the reversed cast direction (Base -> DerivedA) is invalid")));
			});
	}
};

#undef LOCTEXT_NAMESPACE

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
