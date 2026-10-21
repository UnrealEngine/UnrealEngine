// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/FileManager.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RigMapperDefinition.h"
#include "RigMapperDefinitionService.h"
#include "RigMapperEditorGraphUtils.h"
#include "RigMapperGraph/RigMapperDefinitionEditorGraph.h"
#include "RigMapperGraph/RigMapperDefinitionEditorGraphNode.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectGlobals.h"

/**
 * Document-lifecycle coverage for the editor graph as the authoritative authoring state:
 *  - saving through UPackage::SavePackage (the Save All / content-browser path, which never calls
 *    the toolkit's Save button) applies an unapplied graph to the definition before persisting,
 *  - a definition that changed outside the graph (bake/JSON) must not destroy unapplied graph work,
 *  - inspection verbs read the unsaved graph without creating one and never dirty packages.
 */

namespace UE::RigMapper::EditorGraph::Tests::Lifecycle
{
	static const FString TestRoot = TEXT("/Temp/RigMapperLifecycleTests");

	static URigMapperDefinition* MakeDefinition(UPackage* InPackage)
	{
		URigMapperDefinition* Definition = NewObject<URigMapperDefinition>(InPackage, TEXT("Definition"),
			RF_Public | RF_Standalone | RF_Transactional);
		Definition->Inputs.Add(TEXT("SourceA"));
		FRigMapperWsFeature Blend(TEXT("Blend"));
		Blend.Inputs.Add(TEXT("SourceA"), 1.0);
		Definition->Features.WeightedSums.Add(Blend);
		Definition->Outputs.Add(TEXT("TargetBlend"), TEXT("Blend"));
		return Definition;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperDefinitionPreSaveApplyTest,
	"RigMapper.DefinitionLifecycle.PreSaveAppliesGraph",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperDefinitionPreSaveApplyTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::Lifecycle;

	const FString PackageName = TestRoot + TEXT("/RM_PreSave_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UPackage* Package = CreatePackage(*PackageName);
	Package->SetDirtyFlag(true);
	URigMapperDefinition* Definition = MakeDefinition(Package);

	URigMapperDefinitionEditorGraph* Graph = UE::RigMapper::EditorGraph::GetOrCreateInitializedGraph(Definition);
	if (!TestNotNull(TEXT("The graph is initialized"), Graph))
	{
		return false;
	}
	URigMapperDefinitionEditorGraphNode* Unapplied = Graph->CreateGraphNode(ERigMapperFeatureType::Input,
		nullptr, FVector2f::ZeroVector, false, TEXT("UnsavedInput"));
	if (!TestNotNull(TEXT("The unapplied node was created"), Unapplied))
	{
		return false;
	}
	TestTrue(TEXT("The graph reports unapplied changes before saving"), Graph->IsDefinitionOutOfSync());
	TestFalse(TEXT("The definition does not yet contain the graph edit"), Definition->Inputs.Contains(TEXT("UnsavedInput")));

	const FString Filename = FPackageName::LongPackageNameToFilename(PackageName) + TEXT(".uasset");
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
	if (!TestTrue(TEXT("The definition package saves"), UPackage::SavePackage(Package, Definition, *Filename, SaveArgs)))
	{
		return false;
	}
	TestTrue(TEXT("Pre-save applied the graph to the definition"), Definition->Inputs.Contains(TEXT("UnsavedInput")));
	TestFalse(TEXT("The graph is applied after the save"), Graph->IsDefinitionOutOfSync());

	// Unload and reload: the saved package itself must carry the graph content, not just memory.
	ON_SCOPE_EXIT
	{
		if (UPackage* ToUnload = FindPackage(nullptr, *PackageName))
		{
			ToUnload->ClearFlags(RF_Standalone);
			ToUnload->MarkAsGarbage();
		}
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		IFileManager::Get().Delete(*Filename, false, true, true);
	};
	// The old in-memory package must not shadow the reload; GC frees it (find it by name so the
	// PreSave test cannot keep the stale one alive through locals).
	Definition->ClearFlags(RF_Standalone);
	Definition = nullptr;
	Graph = nullptr;
	Package->ClearFlags(RF_Standalone);
	ResetLoaders(Package);
	Package->MarkAsGarbage();
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestNull(TEXT("GC unloaded the definition"), FindObject<URigMapperDefinition>(nullptr, *(PackageName + TEXT(".Definition"))));

	UPackage* LoadedPackage = LoadPackage(nullptr, *PackageName, LOAD_None);
	if (!TestNotNull(TEXT("The saved package reloads"), LoadedPackage))
	{
		return false;
	}
	URigMapperDefinition* LoadedDefinition = LoadObject<URigMapperDefinition>(LoadedPackage, TEXT("Definition"));
	if (!TestNotNull(TEXT("The saved definition reloads"), LoadedDefinition))
	{
		return false;
	}
	TestTrue(TEXT("The reloaded definition contains the graph edit"), LoadedDefinition->Inputs.Contains(TEXT("UnsavedInput")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperDefinitionSyncConflictTest,
	"RigMapper.DefinitionLifecycle.SyncConflict",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperDefinitionSyncConflictTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::Lifecycle;

	const FString PackageName = TestRoot + TEXT("/RM_ConflictSave_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UPackage* Package = CreatePackage(*PackageName);
	URigMapperDefinition* Definition = MakeDefinition(Package);
	URigMapperDefinitionEditorGraph* Graph = UE::RigMapper::EditorGraph::GetOrCreateInitializedGraph(Definition);
	URigMapperDefinitionEditorGraphNode* BlendNode = Graph->FindFeatureNodeByName(TEXT("Blend"));
	if (!TestNotNull(TEXT("The blend node exists"), BlendNode))
	{
		return false;
	}

	// Artist edit not yet applied, then the definition changes outside the graph (bake/JSON shape).
	Graph->CreateGraphNode(ERigMapperFeatureType::Input, nullptr, FVector2f::ZeroVector, false, TEXT("ArtistInput"));
	TestTrue(TEXT("The graph holds unapplied work"), Graph->IsDefinitionOutOfSync());
	Definition->Inputs.Add(TEXT("ExternalInput"));
	TestTrue(TEXT("External mutation plus unapplied work is a conflict"), Graph->HasSyncConflictWithDefinition());

	Graph->SyncGraphFromDefinition();
	TestTrue(TEXT("A conflicting sync keeps the existing nodes"), Graph->FindFeatureNodeByName(TEXT("Blend")) == BlendNode);
	TestNotNull(TEXT("A conflicting sync keeps the unapplied artist node"), Graph->FindFeatureNodeByName(TEXT("ArtistInput")));
	TestNull(TEXT("A conflicting sync does not adopt the external change"), Graph->FindFeatureNodeByName(TEXT("ExternalInput")));

	const FString Filename = FPackageName::LongPackageNameToFilename(PackageName) + TEXT(".uasset");
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*Filename, false, true, true);
	};
	if (!TestTrue(TEXT("A conflicting package still saves"), UPackage::SavePackage(Package, Definition, *Filename, SaveArgs)))
	{
		return false;
	}
	TestTrue(TEXT("A conflicting save keeps the external definition edit"), Definition->Inputs.Contains(TEXT("ExternalInput")));
	TestFalse(TEXT("A conflicting save does not apply the unapplied graph over it"), Definition->Inputs.Contains(TEXT("ArtistInput")));
	TestNotNull(TEXT("A conflicting save keeps the unapplied artist node"), Graph->FindFeatureNodeByName(TEXT("ArtistInput")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperDefinitionInspectionTest,
	"RigMapper.DefinitionLifecycle.Inspection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperDefinitionInspectionTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::Lifecycle;

	const FString PackageName = TestRoot + TEXT("/RM_Inspect_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UPackage* Package = CreatePackage(*PackageName);
	URigMapperDefinition* Definition = MakeDefinition(Package);
	ON_SCOPE_EXIT
	{
		if (UPackage* ToUnload = FindPackage(nullptr, *PackageName))
		{
			if (URigMapperDefinition* Remaining = FindObject<URigMapperDefinition>(ToUnload, TEXT("Definition")))
			{
				Remaining->ClearFlags(RF_Standalone);
			}
			ToUnload->ClearFlags(RF_Standalone);
			ToUnload->MarkAsGarbage();
		}
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	};
	Package->SetDirtyFlag(false);

	// Without a graph every verb reads the definition without creating one or dirtying the package.
	FRigMapperScriptNodeList WithoutGraph = FRigMapperDefinitionService::ListNodes(Definition, FString());
	TestTrue(TEXT("Listing nodes succeeds"), WithoutGraph.bSucceeded);
	TestFalse(TEXT("Listing nodes did not create a graph"), WithoutGraph.bFromEditorGraph);
	TestEqual(TEXT("All definition entries are listed"), WithoutGraph.Nodes.Num(), 3);
	TestNull(TEXT("No editor graph was created"), UE::RigMapper::EditorGraph::FindInitializedGraph(Definition));
	TestFalse(TEXT("Inspection did not dirty the package"), Package->IsDirty());

	const FRigMapperScriptNodeList Filtered = FRigMapperDefinitionService::ListNodes(Definition, TEXT("*Blend*"));
	TestEqual(TEXT("Wildcard filtering matches the feature and its output"), Filtered.Nodes.Num(), 2);

	FRigMapperScriptDocumentInfo Document = FRigMapperDefinitionService::GetDocument(Definition);
	TestTrue(TEXT("Document inspection succeeds"), Document.bSucceeded);
	TestFalse(TEXT("No editor graph is reported"), Document.bHasEditorGraph);
	TestFalse(TEXT("No unapplied changes are reported"), Document.bHasUnappliedGraphChanges);

	FRigMapperScriptValidationReport ValidReport = FRigMapperDefinitionService::ValidateDefinition(Definition);
	TestTrue(TEXT("Validation succeeds"), ValidReport.bSucceeded);
	TestFalse(TEXT("Validation did not use an editor graph"), ValidReport.bFromEditorGraph);
	TestFalse(TEXT("Validation did not dirty the package"), Package->IsDirty());
	TestTrue(TEXT("Validation produced a valid result"), ValidReport.bValid);

	TestFalse(TEXT("DescribeDefinition without a graph describes the saved definition"),
		FRigMapperDefinitionService::DescribeDefinition(Definition).Contains(TEXT("error")));

	// With a graph holding unapplied work, inspection reads the unsaved graph.
	URigMapperDefinitionEditorGraph* Graph = UE::RigMapper::EditorGraph::GetOrCreateInitializedGraph(Definition);
	URigMapperDefinitionEditorGraphNode* Unapplied = Graph->CreateGraphNode(ERigMapperFeatureType::Input,
		nullptr, FVector2f::ZeroVector, false, TEXT("UnsavedInput"));
	const FRigMapperScriptNodeList WithGraph = FRigMapperDefinitionService::ListNodes(Definition, FString());
	TestTrue(TEXT("Listing nodes uses the editor graph"), WithGraph.bFromEditorGraph);
	TestEqual(TEXT("The unapplied node is listed"), WithGraph.Nodes.Num(), 4);
	const FRigMapperScriptNodeInfo* UnsavedInfo = WithGraph.Nodes.FindByPredicate([](const FRigMapperScriptNodeInfo& Node)
	{
		return Node.Name == TEXT("UnsavedInput");
	});
	if (TestNotNull(TEXT("The unapplied node info exists"), UnsavedInfo))
	{
		TestTrue(TEXT("Graph nodes report their Guid"), UnsavedInfo->NodeGuid == Unapplied->NodeGuid);
	}

	const FRigMapperScriptDocumentInfo DirtyDocument = FRigMapperDefinitionService::GetDocument(Definition);
	TestTrue(TEXT("Unapplied graph changes are reported"), DirtyDocument.bHasUnappliedGraphChanges);
	TestFalse(TEXT("No sync conflict without an external definition change"), DirtyDocument.bInSyncConflict);
	TestEqual(TEXT("The graph generation Guid is reported"), DirtyDocument.GraphGuid, Graph->GraphGuid);

	const FRigMapperScriptValidationReport GraphReport = FRigMapperDefinitionService::ValidateDefinition(Definition);
	TestTrue(TEXT("Validation reads the unsaved graph"), GraphReport.bFromEditorGraph);
	TestTrue(TEXT("DescribeDefinition reads the unsaved graph"),
		FRigMapperDefinitionService::DescribeDefinition(Definition).Contains(TEXT("UnsavedInput")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperDefinitionPreviewMeshReferencesTest,
	"RigMapper.DefinitionLifecycle.PreviewMeshReferences",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperDefinitionPreviewMeshReferencesTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::Lifecycle;
	if (!GEditor || GEditor->IsTransactionActive())
	{
		AddWarning(TEXT("SKIPPED preview mesh persistence and transaction coverage: an idle editor is required."));
		return true;
	}

	const FString PackageName = TestRoot + TEXT("/RM_PreviewMeshes_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString Filename = FPackageName::LongPackageNameToFilename(PackageName) + TEXT(".uasset");
	const FSoftObjectPath SourcePath(TEXT("/Temp/RigMapperLifecycleTests/UnresolvedSource.UnresolvedSource"));
	const FSoftObjectPath TargetPath(TEXT("/Temp/RigMapperLifecycleTests/UnresolvedTarget.UnresolvedTarget"));
	UPackage* Package = CreatePackage(*PackageName);
	URigMapperDefinition* Definition = MakeDefinition(Package);
	URigMapperDefinitionEditorGraph* Graph = UE::RigMapper::EditorGraph::GetOrCreateInitializedGraph(Definition);
	if (!TestNotNull(TEXT("The definition graph is initialized"), Graph))
	{
		return false;
	}

	ON_SCOPE_EXIT
	{
		if (UPackage* ToUnload = FindPackage(nullptr, *PackageName))
		{
			ToUnload->ClearFlags(RF_Standalone);
			ForEachObjectWithPackage(ToUnload, [](UObject* Object)
			{
				Object->ClearFlags(RF_Standalone);
				return true;
			}, EGetObjectsFlags::IncludeNestedObjects);
			ResetLoaders(ToUnload);
			ToUnload->MarkAsGarbage();
		}
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		IFileManager::Get().Delete(*Filename, false, true, true);
	};

	TestTrue(TEXT("New definition has no persisted source mesh"), Definition->SourceSkeletalMesh.IsNull());
	TestTrue(TEXT("New definition has no persisted target mesh"), Definition->TargetSkeletalMesh.IsNull());
	const uint32 DefinitionHash = Definition->ComputeContentHash();
	const FGuid GraphGuid = Graph->GraphGuid;
	const int32 GraphNodeCount = Graph->Nodes.Num();
	const bool bWasValid = Definition->IsDefinitionValid();
	int32 ChangeNotifications = 0;
	const FDelegateHandle ChangedHandle = Definition->OnPreviewMeshesChanged.AddLambda([&ChangeNotifications]()
	{
		++ChangeNotifications;
	});

	TStrongObjectPtr<UTransactor> PreviousTransactor(GEditor->Trans);
	TStrongObjectPtr<UTransBuffer> PrivateBuffer(NewObject<UTransBuffer>());
	PrivateBuffer->Initialize(4 * 1024 * 1024);
	GEditor->Trans = PrivateBuffer.Get();
	ON_SCOPE_EXIT
	{
		GEditor->Trans = PreviousTransactor.Get();
	};

	TestTrue(TEXT("Publishing previously empty mesh references reports a change"),
		UE::RigMapper::EditorGraph::SetPreviewMeshes(Definition, SourcePath, TargetPath));
	TestEqual(TEXT("Source path is stored without resolving the asset"),
		Definition->SourceSkeletalMesh.ToSoftObjectPath(), SourcePath);
	TestEqual(TEXT("Target path is stored without resolving the asset"),
		Definition->TargetSkeletalMesh.ToSoftObjectPath(), TargetPath);
	TestEqual(TEXT("A mesh-pair change broadcasts once"), ChangeNotifications, 1);
	TestEqual(TEXT("A mesh-pair change creates one undo entry"), PrivateBuffer->GetQueueLength(), 1);
	TestNull(TEXT("Persisting a source soft path does not eagerly load its mesh"),
		FindObject<USkeletalMesh>(nullptr, *SourcePath.ToString()));
	TestNull(TEXT("Persisting a target soft path does not eagerly load its mesh"),
		FindObject<USkeletalMesh>(nullptr, *TargetPath.ToString()));
	TestEqual(TEXT("Preview references do not alter runtime definition content"), Definition->ComputeContentHash(), DefinitionHash);
	TestEqual(TEXT("Preview references do not replace the graph"), Graph->GraphGuid, GraphGuid);
	TestEqual(TEXT("Preview references do not alter graph nodes"), Graph->Nodes.Num(), GraphNodeCount);
	TestEqual(TEXT("Preview references do not alter runtime validation"), Definition->IsDefinitionValid(), bWasValid);

	TestFalse(TEXT("Publishing an unchanged pair is a no-op"),
		UE::RigMapper::EditorGraph::SetPreviewMeshes(Definition, SourcePath, TargetPath));
	TestEqual(TEXT("An unchanged pair does not broadcast"), ChangeNotifications, 1);
	TestEqual(TEXT("An unchanged pair creates no transaction"), PrivateBuffer->GetQueueLength(), 1);
	TestTrue(TEXT("Preview mesh references undo"), PrivateBuffer->Undo());
	TestTrue(TEXT("Undo clears the source reference"), Definition->SourceSkeletalMesh.IsNull());
	TestTrue(TEXT("Undo clears the target reference"), Definition->TargetSkeletalMesh.IsNull());
	TestTrue(TEXT("Preview mesh references redo"), PrivateBuffer->Redo());
	TestEqual(TEXT("Redo restores the source reference"), Definition->SourceSkeletalMesh.ToSoftObjectPath(), SourcePath);
	TestEqual(TEXT("Redo restores the target reference"), Definition->TargetSkeletalMesh.ToSoftObjectPath(), TargetPath);

	Definition->OnPreviewMeshesChanged.Remove(ChangedHandle);
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
	const bool bSaved = UPackage::SavePackage(Package, Definition, *Filename, SaveArgs);
	if (!TestTrue(TEXT("The definition package with preview paths saves"), bSaved))
	{
		return false;
	}
	// Release transaction references before forcing the fixture package out of memory.
	PrivateBuffer->Reset(FText::FromString(TEXT("Preview mesh persistence test")));
	GEditor->Trans = PreviousTransactor.Get();
	PrivateBuffer.Reset();
	Definition->ClearFlags(RF_Standalone);
	Definition = nullptr;
	Graph = nullptr;
	Package->ClearFlags(RF_Standalone);
	ResetLoaders(Package);
	Package->MarkAsGarbage();
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

	UPackage* LoadedPackage = LoadPackage(nullptr, *PackageName, LOAD_None);
	if (!TestNotNull(TEXT("The saved package reloads"), LoadedPackage))
	{
		return false;
	}
	URigMapperDefinition* LoadedDefinition = LoadObject<URigMapperDefinition>(LoadedPackage, TEXT("Definition"));
	if (!TestNotNull(TEXT("The saved definition reloads"), LoadedDefinition))
	{
		return false;
	}
	TestEqual(TEXT("The source soft path survives package reload"),
		LoadedDefinition->SourceSkeletalMesh.ToSoftObjectPath(), SourcePath);
	TestEqual(TEXT("The target soft path survives package reload"),
		LoadedDefinition->TargetSkeletalMesh.ToSoftObjectPath(), TargetPath);
	TestNull(TEXT("Reloading the definition still does not load the source mesh"),
		FindObject<USkeletalMesh>(nullptr, *SourcePath.ToString()));
	TestNull(TEXT("Reloading the definition still does not load the target mesh"),
		FindObject<USkeletalMesh>(nullptr, *TargetPath.ToString()));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
