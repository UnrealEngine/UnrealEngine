// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphSchema.h"
#include "Editor/UnrealEdEngine.h"
#include "GraphEditorActions.h"
#include "Metasound.h"
#include "MetasoundAssetBase.h"
#include "MetasoundAssetSubsystem.h"
#include "MetasoundBuilderBase.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundDocumentBuilderRegistry.h"
#include "MetasoundDocumentInterface.h"
#include "MetasoundEditorCommands.h"
#include "MetasoundEditorGraphBuilder.h"
#include "MetasoundEditorGraphNode.h"
#include "MetasoundEditorModule.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundFacade.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundFrontendSearchEngine.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundUObjectRegistry.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Preferences/UnrealEdOptions.h"
#include "SourceCodeNavigation.h"
#include "ToolMenu.h"
#include "ToolMenuSection.h"
#include "UnrealEdGlobals.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace Metasound::Editor::ExternalNodeNavigationTestPrivate
{
	const Frontend::FModuleInfo ModuleInfo{ TEXT("Metasound"), TEXT("MetasoundEditor") };
	const FName NativeNodeName("ExternalNodeNavigationNative");

	class FNativeOperator : public FNoOpOperator
	{
	public:
		static FNodeClassMetadata CreateNodeClassMetadata()
		{
			return FNodeClassMetadata
			{
				FNodeClassName{ "Test", NativeNodeName, "" },
				1, // Major Version
				0, // Minor Version
				INVTEXT("Native Navigation Test Node"),
				INVTEXT("Test node defined in C++ for the editor's node navigation.")
			};
		}

		static const FNodeClassMetadata& GetNodeInfo()
		{
			static const FNodeClassMetadata Info = CreateNodeClassMetadata();
			return Info;
		}

		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			return MakeUnique<FNativeOperator>();
		}

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override {}
		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override {}
	};

	using FNativeNode = TNodeFacade<FNativeOperator>;

	const FName NodeActionsSectionName("MetasoundGraphSchemaNodeActions");
}

BEGIN_DEFINE_SPEC(
	FMetasoundEditorExternalNodeNavigationSpec,
	TEXT("Audio.Metasound.Editor.ExternalNodeNavigation"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	TArray<TStrongObjectPtr<UPackage>> Packages;
	TArray<TStrongObjectPtr<UMetaSoundPatch>> MetaSounds;
	bool bWasRestricted = false;

	UMetasoundEditorGraphExternalNode* AssetNode = nullptr;
	UMetasoundEditorGraphExternalNode* NativeNode = nullptr;
	UMetaSoundPatch* ReferencedPatch = nullptr;

	Metasound::Editor::IMetasoundEditorModule& GetEditorModule() const
	{
		return FModuleManager::GetModuleChecked<Metasound::Editor::IMetasoundEditorModule>(Metasound::Editor::IMetasoundEditorModule::ModuleName);
	}

	UMetaSoundPatch* CreatePatch(const FString& InNamePrefix)
	{
		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		UMetaSoundPatchBuilder* Builder = UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder(FName(*InNamePrefix), Result);
		if (!TestNotNull(TEXT("Patch builder"), Builder))
		{
			return nullptr;
		}

		const FName AssetName(FString::Printf(TEXT("%s_%s"), *InNamePrefix, *FGuid::NewGuid().ToString()));
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/MetasoundEditorExternalNodeNavigationTest/%s"), *AssetName.ToString()));
		UMetaSoundPatch* MetaSound = NewObject<UMetaSoundPatch>(Package, AssetName, RF_Public | RF_Standalone | RF_Transactional);
		Packages.Emplace(Package);
		MetaSounds.Emplace(MetaSound);

		FMetaSoundBuilderOptions Options;
		Options.Name = AssetName;
		Options.ExistingMetaSound = MetaSound;
		Options.bForceUniqueClassName = true;
		Options.bAddToRegistry = true;
		Builder->Build(Options);

		Metasound::Engine::FMetaSoundAssetManager::GetChecked().AddOrUpdateFromObject(*MetaSound);
		return MetaSound;
	}

	// Adds a node of each kind to a saved patch with an editor graph: one that references another patch and one defined in C++.
	bool CreateNodes()
	{
		using namespace Metasound;
		using namespace Metasound::Editor::ExternalNodeNavigationTestPrivate;

		ReferencedPatch = CreatePatch(TEXT("NavigationReferenced"));
		UMetaSoundPatch* Referencer = CreatePatch(TEXT("NavigationReferencer"));
		if (!TestNotNull(TEXT("Referenced patch"), ReferencedPatch) || !TestNotNull(TEXT("Referencer patch"), Referencer))
		{
			return false;
		}

		UMetaSoundBuilderBase& Builder = Engine::FDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(*Referencer);
		Editor::FGraphBuilder::BindEditorGraph(Builder.GetConstBuilder());

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		const FMetaSoundNodeHandle AssetNodeHandle = Builder.AddNode(ReferencedPatch, Result);
		if (!TestEqual(TEXT("Added the node that references the patch"), Result, EMetaSoundBuilderResult::Succeeded))
		{
			return false;
		}

		const FMetaSoundFrontendDocumentBuilder& DocBuilder = Builder.GetConstBuilder();
		const FMetasoundFrontendNode* AssetFrontendNode = DocBuilder.FindNode(AssetNodeHandle.NodeID);
		const FMetasoundFrontendClass* AssetClass = AssetFrontendNode ? DocBuilder.FindDependency(AssetFrontendNode->ClassID) : nullptr;
		if (!TestNotNull(TEXT("Referenced patch class"), AssetClass))
		{
			return false;
		}
		AssetNode = Editor::FGraphBuilder::AddExternalNode(*Referencer, AssetNodeHandle.NodeID, AssetClass->Metadata, false);

		const TArray<FMetasoundFrontendClass> NativeClasses = Frontend::ISearchEngine::Get().FindClassesWithName({ "Test", NativeNodeName, "" }, true /* bSortByVersion */);
		if (!TestEqual(TEXT("Native test classes"), NativeClasses.Num(), 1))
		{
			return false;
		}
		NativeNode = Editor::FGraphBuilder::AddExternalNode(*Referencer, NativeClasses[0].Metadata, false);

		return TestNotNull(TEXT("Asset node"), AssetNode) && TestNotNull(TEXT("Native node"), NativeNode);
	}

	static const FToolMenuSection* BuildNodeActions(const UMetasoundEditorGraphExternalNode& InNode, UToolMenu& OutMenu)
	{
		using namespace Metasound::Editor::ExternalNodeNavigationTestPrivate;

		// The graph editor fills the menu from the schema first, then from the node.
		UGraphNodeContextMenuContext* Context = NewObject<UGraphNodeContextMenuContext>();
		Context->Init(InNode.GetGraph(), &InNode, nullptr, false);
		InNode.GetGraph()->GetSchema()->GetContextMenuActions(&OutMenu, Context);
		InNode.GetNodeContextMenuActions(&OutMenu, Context);
		return OutMenu.FindSection(NodeActionsSectionName);
	}

	static bool HasNodeAction(const UMetasoundEditorGraphExternalNode& InNode, FName InEntryName)
	{
		UToolMenu* Menu = NewObject<UToolMenu>();
		const FToolMenuSection* Section = BuildNodeActions(InNode, *Menu);
		return Section && Section->FindEntry(InEntryName);
	}

	static bool IsSourceNavigationAvailable()
	{
		return GUnrealEd && GUnrealEd->GetUnrealEdOptions()->IsCPPAllowed() && FSourceCodeNavigation::IsCompilerAvailable();
	}

END_DEFINE_SPEC(FMetasoundEditorExternalNodeNavigationSpec)

void FMetasoundEditorExternalNodeNavigationSpec::Define()
{
	using namespace Metasound;
	using namespace Metasound::Editor::ExternalNodeNavigationTestPrivate;

	BeforeEach([this]()
	{
		FGraphEditorCommands::Register();
		Editor::FEditorCommands::Register();

		bWasRestricted = GetEditorModule().IsRestrictedMode();
		GetEditorModule().SetRestrictedMode(false);

		// Registered only for this test so nothing else ever sees it.
		TestTrue(TEXT("Registered the native test node"),
			Frontend::RegisterNode<FNativeNode>(ModuleInfo, Frontend::FNodeClassSourceLocation{ TEXT(__FILE__), __LINE__ }));
	});

	AfterEach([this]()
	{
		using namespace Metasound::Frontend;

		IDocumentBuilderRegistry& BuilderRegistry = IDocumentBuilderRegistry::GetChecked();
		for (TStrongObjectPtr<UMetaSoundPatch>& MetaSound : MetaSounds)
		{
			if (!MetaSound)
			{
				continue;
			}

			const TScriptInterface<const IMetaSoundDocumentInterface> DocInterface(MetaSound.Get());
			BuilderRegistry.FinishBuilding(DocInterface->GetConstDocument().RootGraph.Metadata.GetClassName());
			if (FMetasoundAssetBase* AssetBase = IMetasoundUObjectRegistry::Get().GetObjectAsAssetBase(MetaSound.Get()))
			{
				INodeClassRegistry::Get()->WaitForAsyncGraphRegistration(AssetBase->GetGraphRegistryKey());
				AssetBase->UnregisterGraphWithFrontend();
			}
			Engine::FMetaSoundAssetManager::GetChecked().RemoveAsset(*MetaSound);
			MetaSound->ClearFlags(RF_Public | RF_Standalone);
			MetaSound->MarkAsGarbage();
		}

		for (TStrongObjectPtr<UPackage>& Package : Packages)
		{
			if (Package)
			{
				Package->MarkAsGarbage();
			}
		}

		MetaSounds.Reset();
		Packages.Reset();
		AssetNode = nullptr;
		NativeNode = nullptr;
		ReferencedPatch = nullptr;

		Frontend::UnregisterNode<FNativeNode>(ModuleInfo);
		GetEditorModule().SetRestrictedMode(bWasRestricted);
	});

	It(TEXT("finds the patch a node references, and no asset for a C++ node"), [this]()
	{
		if (!CreateNodes())
		{
			return;
		}

		TestTrue(TEXT("Asset node references the patch"), AssetNode->FindReferencedAsset() == ReferencedPatch);
		TestNull(TEXT("C++ node references no asset"), NativeNode->FindReferencedAsset());
	});

	It(TEXT("jumps to the definition of C++ nodes only"), [this]()
	{
		if (!CreateNodes())
		{
			return;
		}

		const Frontend::FNodeClassSourceLocation SourceLocation = Frontend::INodeClassRegistry::GetChecked().GetSourceLocation(Frontend::FNodeClassRegistryKey(FNativeOperator::GetNodeInfo()));
		TestEqual(TEXT("Registration file"), FPaths::GetCleanFilename(SourceLocation.File), FString(TEXT("MetasoundEditorExternalNodeNavigationTest.cpp")));
		TestTrue(TEXT("Registration line"), SourceLocation.Line > 0);

		TestEqual(TEXT("C++ node can jump to its definition when an IDE is available"), NativeNode->CanJumpToDefinition(), IsSourceNavigationAvailable());
		TestFalse(TEXT("Asset node has no C++ definition"), AssetNode->CanJumpToDefinition());
	});

	It(TEXT("offers Browse to Asset for asset nodes and Goto Definition for C++ nodes"), [this]()
	{
		if (!CreateNodes())
		{
			return;
		}

		const FName BrowseEntryName = Editor::FEditorCommands::Get().BrowserSync->GetCommandName();
		const FName DefinitionEntryName = FGraphEditorCommands::Get().GoToDefinition->GetCommandName();

		TestTrue(TEXT("Asset node offers Browse to Asset"), HasNodeAction(*AssetNode, BrowseEntryName));
		TestFalse(TEXT("Asset node does not offer Goto Definition"), HasNodeAction(*AssetNode, DefinitionEntryName));
		TestFalse(TEXT("C++ node does not offer Browse to Asset"), HasNodeAction(*NativeNode, BrowseEntryName));
		TestEqual(TEXT("C++ node offers Goto Definition when an IDE is available"), HasNodeAction(*NativeNode, DefinitionEntryName), IsSourceNavigationAvailable());
	});

	It(TEXT("keeps Browse to Asset in restricted mode"), [this]()
	{
		if (!CreateNodes())
		{
			return;
		}

		GetEditorModule().SetRestrictedMode(true);
		const FName BrowseEntryName = Editor::FEditorCommands::Get().BrowserSync->GetCommandName();
		TestTrue(TEXT("Asset node offers Browse to Asset in restricted mode"), HasNodeAction(*AssetNode, BrowseEntryName));
		TestFalse(TEXT("C++ node does not offer Browse to Asset in restricted mode"), HasNodeAction(*NativeNode, BrowseEntryName));
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
