// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/AllOf.h"
#include "Algo/Reverse.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ContentBrowserModule.h"
#include "ControlRig.h"
#include "ControlRigBlueprintGeneratedClass.h"
#include "ControlRigBlueprintLegacy.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "EdGraphNode_Comment.h"
#include "Engine/ObjectLibrary.h"
#include "Engine/PrimaryAssetLabel.h"
#include "Engine/SkeletalMesh.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/FileManager.h"
#include "IContentBrowserSingleton.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RigMapperAssetService.h"
#include "RigMapperAuthoringSubsystem.h"
#include "RigMapperDefinition.h"
#include "RigMapperDefinitionEditorToolkit.h"
#include "RigMapperDefinitionService.h"
#include "RigMapperEditorGraphUtils.h"
#include "RigMapperEditorSubsystem.h"
#include "RigMapperGraph/RigMapperDefinitionEditorGraph.h"
#include "RigMapperGraph/RigMapperDefinitionEditorGraphNode.h"
#include "RigMapperGraph/SRigMapperDefinitionGraphEditor.h"
#include "RigMapperGraphScriptTypes.h"
#include "RigMapperGraphService.h"
#include "RigVMBlueprintGeneratedClass.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "Widgets/Docking/SDockTab.h"

namespace UE::RigMapper::EditorGraph::Tests::AssetLifecycle
{
	static const FString TestRoot = TEXT("/Temp/RigMapperAssetLifecycle");

	/**
	 * Routes the services' scoped transactions into a private buffer so a test leaves the editor's undo
	 * history untouched. Restore before unloading test assets: the private buffer references them.
	 */
	class FScopedPrivateUndo
	{
	public:
		UE_NONCOPYABLE(FScopedPrivateUndo);

		FScopedPrivateUndo()
		{
			if (GEditor)
			{
				// The displaced buffer is no longer referenced by GEditor; keep it alive until restored.
				Displaced.Reset(GEditor->Trans);
				UTransBuffer* Buffer = NewObject<UTransBuffer>();
				Buffer->Initialize(4 * 1024 * 1024);
				Private.Reset(Buffer);
				GEditor->Trans = Buffer;
			}
		}

		~FScopedPrivateUndo()
		{
			Restore();
		}

		int32 GetQueueLength() const
		{
			return Private.IsValid() ? Private->GetQueueLength() : 0;
		}

		// The private buffer directly: the editor's undo first commits any pending widget edit into it.
		bool Undo()
		{
			return Private.IsValid() && Private->Undo();
		}

		bool Redo()
		{
			return Private.IsValid() && Private->Redo();
		}

		void Restore()
		{
			if (!Private.IsValid())
			{
				return;
			}
			if (GEditor && GEditor->Trans == Private.Get())
			{
				GEditor->Trans = Displaced.Get();
			}
			Private->Reset(NSLOCTEXT("RigMapperAssetLifecycle", "DiscardScopedPrivateUndo", "Discard test undo history"));
			Private.Reset();
			Displaced.Reset();
		}

	private:
		TStrongObjectPtr<UTransactor> Displaced;
		TStrongObjectPtr<UTransBuffer> Private;
	};

	static FString MakeAssetPath(const FString& InPrefix)
	{
		return TestRoot + TEXT("/") + InPrefix + TEXT("_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	}

	static void DeleteSavedFile(const FString& InPackageName)
	{
		const FString Filename = FPackageName::LongPackageNameToFilename(InPackageName, FPackageName::GetAssetPackageExtension());
		IFileManager::Get().Delete(*Filename, false, true, true);
	}

	/**
	 * Lets the next garbage collection reclaim a test package. Its assets are standalone, which the editor's keep
	 * flags would otherwise preserve, so the flag is cleared on every object in it, not only on the package.
	 */
	static void ReleaseTestPackage(const FString& InPackageName)
	{
		if (UPackage* Package = FindPackage(nullptr, *InPackageName))
		{
			// Collected first: deletion subscribers may create or destroy objects, which the iteration forbids.
			TArray<UObject*> Objects;
			GetObjectsWithPackage(Package, Objects, EGetObjectsFlags::None);
			IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
			for (UObject* Object : Objects)
			{
				// A test that returns before deleting its asset would otherwise leave the registry listing it.
				if (AssetRegistry && Object->IsAsset() && AssetRegistry->GetAssetByObjectPath(FSoftObjectPath(Object)).IsValid())
				{
					AssetRegistry->AssetDeleted(Object);
				}
				Object->ClearFlags(RF_Standalone);
			}
			Package->ClearFlags(RF_Standalone);
			Package->MarkAsGarbage();
		}
	}

	static FRigMapperScriptNodeSpec Spec(ERigMapperFeatureType InType, const FString& InName)
	{
		FRigMapperScriptNodeSpec Result;
		Result.NodeType = InType;
		Result.Name = InName;
		return Result;
	}

	static FRigMapperScriptLinkSpec Link(const FString& InFrom, const FString& InTo, int32 InIndex = 0)
	{
		FRigMapperScriptLinkSpec Result;
		Result.FromName = InFrom;
		Result.ToName = InTo;
		Result.InputIndex = InIndex;
		return Result;
	}

	static bool BuildDemoChain(URigMapperDefinition* InDefinition, FAutomationTestBase& InTest)
	{
		if (!InTest.TestTrue(TEXT("Add input"), URigMapperGraphService::AddNode(InDefinition, Spec(ERigMapperFeatureType::Input, TEXT("A"))).bSucceeded))
		{
			return false;
		}
		if (!InTest.TestTrue(TEXT("Add weighted sum"), URigMapperGraphService::AddNode(InDefinition, Spec(ERigMapperFeatureType::WeightedSum, TEXT("Blend"))).bSucceeded))
		{
			return false;
		}
		if (!InTest.TestTrue(TEXT("Add SDK"), URigMapperGraphService::AddNode(InDefinition, Spec(ERigMapperFeatureType::SDK, TEXT("Remap"))).bSucceeded))
		{
			return false;
		}
		if (!InTest.TestTrue(TEXT("Add output"), URigMapperGraphService::AddNode(InDefinition, Spec(ERigMapperFeatureType::Output, TEXT("Y"))).bSucceeded))
		{
			return false;
		}
		if (!InTest.TestTrue(TEXT("Connect A to Blend"), URigMapperGraphService::Connect(InDefinition, Link(TEXT("A"), TEXT("Blend"))).bSucceeded))
		{
			return false;
		}
		if (!InTest.TestTrue(TEXT("Connect Blend to Remap"), URigMapperGraphService::Connect(InDefinition, Link(TEXT("Blend"), TEXT("Remap"))).bSucceeded))
		{
			return false;
		}
		if (!InTest.TestTrue(TEXT("Connect Remap to Y"), URigMapperGraphService::Connect(InDefinition, Link(TEXT("Remap"), TEXT("Y"))).bSucceeded))
		{
			return false;
		}

		FRigMapperScriptWeightedInput Weighted;
		Weighted.Name = TEXT("A");
		Weighted.Weight = 0.5;
		FRigMapperFeatureRange Range;
		Range.bHasLowerBound = true;
		Range.LowerBound = 0.0;
		Range.bHasUpperBound = true;
		Range.UpperBound = 1.0;
		if (!InTest.TestTrue(TEXT("Set WeightedSum"),
			URigMapperGraphService::SetWeightedSum(InDefinition, TEXT("Blend"), { Weighted }, true, Range).bSucceeded))
		{
			return false;
		}

		TArray<FRigMapperSdkKey> Keys;
		Keys.Add({ 0.0, 0.0 });
		Keys.Add({ 1.0, 0.8 });
		return InTest.TestTrue(TEXT("Set SDK keys"), URigMapperGraphService::SetSdkKeys(InDefinition, TEXT("Remap"), Keys).bSucceeded);
	}

	static bool TryFindOutput(const FRigMapperScriptEvaluateResult& InResult, const FString& InName, double& OutValue)
	{
		for (const FRigMapperScriptSample& Sample : InResult.Outputs)
		{
			if (Sample.Name == InName)
			{
				OutValue = Sample.Value;
				return true;
			}
		}
		return false;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperAssetLifecycleWorkflowTest,
	"RigMapper.AssetLifecycle.Workflow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperAssetLifecycleWorkflowTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::AssetLifecycle;

	const FString AssetPath = MakeAssetPath(TEXT("RM_Workflow"));
	const FString PackageName = AssetPath;
	UTransactor* PreviousTrans = GEditor ? GEditor->Trans.Get() : nullptr;
	UTransBuffer* PrivateUndo = NewObject<UTransBuffer>();
	PrivateUndo->Initialize(4 * 1024 * 1024);
	if (GEditor)
	{
		GEditor->Trans = PrivateUndo;
	}
	ON_SCOPE_EXIT
	{
		if (GEditor)
		{
			GEditor->Trans = PreviousTrans;
		}
		ReleaseTestPackage(PackageName);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		DeleteSavedFile(PackageName);
	};

	FRigMapperScriptAssetInfo Created = URigMapperAssetService::CreateDefinition(AssetPath, false);
	if (!TestTrue(TEXT("CreateDefinition succeeds"), Created.bSucceeded) || !TestNotNull(TEXT("Created definition"), Created.Definition.Get()))
	{
		return false;
	}
	URigMapperDefinition* Definition = Created.Definition;
	if (!BuildDemoChain(Definition, *this))
	{
		return false;
	}

	TArray<FRigMapperScriptSample> Samples;
	FRigMapperScriptSample SampleA;
	SampleA.Name = TEXT("A");
	SampleA.Value = 1.0;
	Samples.Add(SampleA);
	const FRigMapperScriptEvaluateResult Eval = URigMapperDefinitionService::EvaluateDefinition(Definition, Samples);
	TestTrue(TEXT("Evaluate reads the unsaved graph"), Eval.bSucceeded);
	TestTrue(TEXT("Evaluate used the editor graph"), Eval.bFromEditorGraph);
	double EvaluatedY = 0.0;
	TestTrue(TEXT("Evaluate produced output Y"), TryFindOutput(Eval, TEXT("Y"), EvaluatedY));
	TestTrue(TEXT("A=1 maps through 0.5*SDK to 0.4"), FMath::IsNearlyEqual(EvaluatedY, 0.4));

	FRigMapperScriptAssetInfo Saved = URigMapperAssetService::SaveDefinition(Definition);
	if (!TestTrue(TEXT("SaveDefinition succeeds"), Saved.bSucceeded))
	{
		return false;
	}
	TestTrue(TEXT("SaveDefinition validates the valid chain it saves"), Definition->WasDefinitionValidated());
	TestFalse(TEXT("Saved package is not dirty"), Saved.bPackageDirty);

	const FString CreatedObjectPath = Created.AssetPath;
	Created.Definition = nullptr;
	Created.Document.Definition = nullptr;
	Saved.Definition = nullptr;
	Saved.Document.Definition = nullptr;
	if (UPackage* Package = FindPackage(nullptr, *PackageName))
	{
		Package->ClearFlags(RF_Standalone);
		Definition->ClearFlags(RF_Standalone);
		ResetLoaders(Package);
		Package->MarkAsGarbage();
	}
	Definition = nullptr;
	if (GEditor)
	{
		GEditor->Trans = PreviousTrans;
	}
	PrivateUndo->Reset(NSLOCTEXT("RigMapperAssetLifecycle", "DiscardPrivateUndo", "Unload definition"));
	PrivateUndo = nullptr;
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestNull(TEXT("GC unloaded the definition"), FindObject<URigMapperDefinition>(nullptr, *CreatedObjectPath));

	// /Temp packages are not scanned by the Asset Registry, so ListDefinitions cannot rediscover
	// them after unload. OpenDefinitionAtPath is the EDA path for a known object path.
	FRigMapperScriptAssetInfo Reopened = URigMapperAssetService::OpenDefinitionAtPath(CreatedObjectPath);
	if (!TestTrue(*FString::Printf(TEXT("OpenDefinitionAtPath after unload: %s"), *Reopened.Status), Reopened.bSucceeded)
		|| !TestNotNull(TEXT("Open after unload loaded the definition"), Reopened.Definition.Get()))
	{
		return false;
	}
	TestTrue(TEXT("Open after unload opened the editor"), Reopened.bEditorOpen);
	URigMapperDefinition* Loaded = Reopened.Definition;
	URigMapperAssetService::CloseDefinition(Loaded, false);
	Reopened.Definition = nullptr;
	Reopened.Document.Definition = nullptr;
	TestTrue(TEXT("Reloaded definition has input A"), Loaded->Inputs.Contains(TEXT("A")));
	TestTrue(TEXT("Reloaded definition has output Y"), Loaded->Outputs.Contains(TEXT("Y")));

	const FRigMapperScriptEvaluateResult ReloadedEval = URigMapperDefinitionService::EvaluateDefinition(Loaded, Samples);
	TestTrue(TEXT("Reloaded evaluate succeeds"), ReloadedEval.bSucceeded);
	double ReloadedY = 0.0;
	TestTrue(TEXT("Reloaded evaluate produced output Y"), TryFindOutput(ReloadedEval, TEXT("Y"), ReloadedY));
	TestTrue(TEXT("Reloaded evaluate matches"), FMath::IsNearlyEqual(ReloadedY, 0.4));

	const FRigMapperScriptAssetInfo Deleted = URigMapperAssetService::DeleteDefinition(Loaded, false, true);
	TestTrue(TEXT("DeleteDefinition succeeds"), Deleted.bSucceeded);
	TestNull(TEXT("Deleted object is gone"), FindObject<URigMapperDefinition>(nullptr, *CreatedObjectPath));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperAssetLifecycleGuardsTest,
	"RigMapper.AssetLifecycle.Guards",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperAssetLifecycleGuardsTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::AssetLifecycle;

	const FRigMapperScriptAssetInfo EnginePath = URigMapperAssetService::CreateDefinition(TEXT("/Engine/RigMapper/RM_Nope"), false);
	TestFalse(TEXT("Create refuses /Engine"), EnginePath.bSucceeded);

	const FString AssetPath = MakeAssetPath(TEXT("RM_Guards"));
	ON_SCOPE_EXIT
	{
		ReleaseTestPackage(AssetPath);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		DeleteSavedFile(AssetPath);
	};

	const FRigMapperScriptAssetInfo Created = URigMapperAssetService::CreateDefinition(AssetPath, false);
	if (!TestTrue(*FString::Printf(TEXT("CreateDefinition succeeds: %s"), *Created.Status), Created.bSucceeded))
	{
		return false;
	}
	const FRigMapperScriptAssetInfo DuplicateCreate = URigMapperAssetService::CreateDefinition(AssetPath, false);
	TestFalse(TEXT("Create refuses an existing package"), DuplicateCreate.bSucceeded);

	URigMapperLinkedDefinitions* Linked = NewObject<URigMapperLinkedDefinitions>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	Linked->SourceDefinitions.Add(Created.Definition);
	const FRigMapperScriptAssetInfo RefusedDelete = URigMapperAssetService::DeleteDefinition(Created.Definition, false, true);
	TestFalse(TEXT("Delete refuses a referenced definition"), RefusedDelete.bSucceeded);
	TestTrue(TEXT("Referenced refuse names the referencer"), RefusedDelete.Status.Contains(TEXT("referenced")));
	Linked->SourceDefinitions.Reset();

	FRigMapperScriptSample Bad;
	Bad.Name = TEXT("A");
	Bad.Value = FMath::Sqrt(-1.0);
	const FRigMapperScriptEvaluateResult BadEval = URigMapperDefinitionService::EvaluateDefinition(Created.Definition, { Bad });
	TestFalse(TEXT("Evaluate rejects a non-finite sample"), BadEval.bSucceeded);

	const FRigMapperScriptSelectionResult SelectClosed = URigMapperGraphService::SelectNodes(Created.Definition, { TEXT("A") });
	TestFalse(TEXT("Select without an open editor fails"), SelectClosed.bSucceeded);
	TestFalse(TEXT("GetFocusState without an open editor fails"), URigMapperGraphService::GetFocusState(Created.Definition).bSucceeded);
	TestFalse(TEXT("RefreshPreview without an open editor fails"), URigMapperGraphService::RefreshPreview(Created.Definition).bSucceeded);

	const FString DuplicatePath = MakeAssetPath(TEXT("RM_GuardsDup"));
	ON_SCOPE_EXIT
	{
		DeleteSavedFile(DuplicatePath);
	};
	const FRigMapperScriptAssetInfo Duplicated = URigMapperAssetService::DuplicateDefinition(Created.Definition, DuplicatePath);
	TestTrue(TEXT("DuplicateDefinition succeeds"), Duplicated.bSucceeded);
	TestTrue(TEXT("Duplicate is a different object"), Duplicated.Definition != Created.Definition);
	if (Duplicated.Definition)
	{
		URigMapperAssetService::DeleteDefinition(Duplicated.Definition, true, true);
	}

	const FRigMapperScriptAssetInfo Deleted = URigMapperAssetService::DeleteDefinition(Created.Definition, false, true);
	TestTrue(TEXT("Delete of an unreferenced definition succeeds"), Deleted.bSucceeded);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperAssetLifecycleContentRootsTest,
	"RigMapper.AssetLifecycle.ContentRoots",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperAssetLifecycleContentRootsTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::AssetLifecycle;

	// RigMapper's own content is mounted at /RigMapper from the engine's plugin folder: engine plugin content.
	const FRigMapperScriptAssetInfo EnginePlugin = URigMapperAssetService::CreateDefinition(TEXT("/RigMapper/RM_Nope"), false);
	TestFalse(TEXT("Create refuses an engine plugin's content root"), EnginePlugin.bSucceeded);
	TestNull(TEXT("The refused engine plugin path created no package"), FindPackage(nullptr, TEXT("/RigMapper/RM_Nope")));
	const FRigMapperScriptAssetInfo Script = URigMapperAssetService::CreateDefinition(TEXT("/Script/RigMapper/RM_Nope"), false);
	TestFalse(TEXT("Create refuses a read-only root"), Script.bSucceeded);

	// Stands in for the mount point UEFN gives a project's content, which is neither /Game nor under the engine.
	const FString Unique = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString MountRoot = TEXT("/RigMapperTestMount") + Unique;
	const FString MountFolder = FPaths::ProjectSavedDir() / TEXT("Automation") / (TEXT("RigMapperTestMount") + Unique);
	FPackageName::RegisterMountPoint(MountRoot + TEXT("/"), MountFolder + TEXT("/"));
	const FString AssetPath = MountRoot + TEXT("/RM_Mounted");
	ON_SCOPE_EXIT
	{
		ReleaseTestPackage(AssetPath);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		FPackageName::UnRegisterMountPoint(MountRoot + TEXT("/"), MountFolder + TEXT("/"));
		IFileManager::Get().DeleteDirectory(*MountFolder, false, true);
	};

	const FRigMapperScriptAssetInfo Created = URigMapperAssetService::CreateDefinition(AssetPath, false);
	if (!TestTrue(*FString::Printf(TEXT("Create accepts a project content root other than /Game: %s"), *Created.Status),
		Created.bSucceeded))
	{
		return false;
	}
	const FRigMapperScriptAssetInfo Saved = URigMapperAssetService::SaveDefinition(Created.Definition);
	TestTrue(*FString::Printf(TEXT("Save accepts the project content root: %s"), *Saved.Status), Saved.bSucceeded);
	const FString Filename = FPackageName::LongPackageNameToFilename(AssetPath, FPackageName::GetAssetPackageExtension());
	TestTrue(TEXT("The saved package is in the mounted folder"), IFileManager::Get().FileExists(*Filename));

	const FRigMapperScriptAssetInfo Deleted = URigMapperAssetService::DeleteDefinition(Created.Definition, false, true);
	TestTrue(*FString::Printf(TEXT("Delete accepts the project content root: %s"), *Deleted.Status), Deleted.bSucceeded);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperAssetLifecyclePresentationTest,
	"RigMapper.AssetLifecycle.Presentation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperAssetLifecyclePresentationTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::AssetLifecycle;
	if (!GEditor)
	{
		AddWarning(TEXT("SKIPPED open/select: GEditor is required."));
		return true;
	}

	FScopedPrivateUndo PrivateUndo;
	const FString AssetPath = MakeAssetPath(TEXT("RM_Present"));
	ON_SCOPE_EXIT
	{
		PrivateUndo.Restore();
		ReleaseTestPackage(AssetPath);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		DeleteSavedFile(AssetPath);
	};

	const FRigMapperScriptAssetInfo Created = URigMapperAssetService::CreateDefinition(AssetPath, false);
	if (!TestTrue(TEXT("CreateDefinition succeeds"), Created.bSucceeded) || !TestNotNull(TEXT("Created definition"), Created.Definition.Get()))
	{
		return false;
	}
	URigMapperDefinition* Definition = Created.Definition;
	if (!BuildDemoChain(Definition, *this))
	{
		return false;
	}
	TestTrue(TEXT("Graph edits are recorded in the private undo buffer"), PrivateUndo.GetQueueLength() > 0);

	const FRigMapperScriptAssetInfo Opened = URigMapperAssetService::OpenDefinitionAtPath(Created.AssetPath);
	if (!TestTrue(*FString::Printf(TEXT("OpenDefinitionAtPath succeeds: %s"), *Opened.Status), Opened.bSucceeded))
	{
		return false;
	}
	TestTrue(TEXT("Editor is open"), Opened.bEditorOpen);
	ON_SCOPE_EXIT
	{
		if (Definition && UE::RigMapper::EditorGraph::IsDefinitionEditorOpen(Definition))
		{
			URigMapperAssetService::CloseDefinition(Definition, true);
		}
	};
	// A restored layout can have the graph tab closed; the selection and focus calls below need it open.
	if (FRigMapperDefinitionEditorToolkit* OpenedToolkit = UE::RigMapper::EditorGraph::FindDefinitionToolkit(Definition))
	{
		if (const TSharedPtr<FTabManager> OpenedTabs = OpenedToolkit->GetTabManager())
		{
			OpenedTabs->TryInvokeTab(FTabId(TEXT("RigMapperEditor_DefinitionGraphView")));
		}
	}

	const FRigMapperScriptSelectionResult Selected = URigMapperGraphService::SelectNodes(Definition, { TEXT("Remap") });
	TestTrue(*FString::Printf(TEXT("SelectNodes succeeds: %s"), *Selected.Status), Selected.bSucceeded);
	TestTrue(TEXT("Selection contains Remap"), Selected.SelectedNames.Contains(TEXT("Remap")));

	const FRigMapperScriptSelectionResult Missing = URigMapperGraphService::SelectNodes(Definition, { TEXT("NoSuchNode") });
	TestFalse(TEXT("Select of a missing name fails"), Missing.bSucceeded);
	if (FRigMapperDefinitionEditorToolkit* Toolkit = UE::RigMapper::EditorGraph::FindDefinitionToolkit(Definition))
	{
		TestTrue(TEXT("A rejected select keeps Remap"), Toolkit->GetSelectedNodeNames().Contains(TEXT("Remap")));
	}

	const FRigMapperScriptSelectionResult Focused = URigMapperGraphService::FocusNode(Definition, TEXT("Blend"));
	TestTrue(TEXT("FocusNode succeeds"), Focused.bSucceeded);
	TestTrue(TEXT("Focus selects the focused node"), Focused.SelectedNames.Contains(TEXT("Blend")));

	const FRigMapperScriptFocusState FocusState = URigMapperGraphService::GetFocusState(Definition);
	TestTrue(TEXT("GetFocusState succeeds"), FocusState.bSucceeded);
	TestTrue(TEXT("Focus mode is on after FocusNode"), FocusState.bFocusMode);
	TestTrue(TEXT("The focused chain runs from A through Blend and Remap to Y"),
		FocusState.FocusedNames == TArray<FString>({ TEXT("A"), TEXT("Blend"), TEXT("Remap"), TEXT("Y") }));
	const FRigMapperScriptFocusState Cleared = URigMapperGraphService::ClearFocus(Definition);
	TestTrue(TEXT("ClearFocus succeeds"), Cleared.bSucceeded);
	TestFalse(TEXT("ClearFocus leaves focus mode"), Cleared.bFocusMode);
	TestFalse(TEXT("GetFocusState agrees focus mode is off"), URigMapperGraphService::GetFocusState(Definition).bFocusMode);
	TestTrue(TEXT("ClearFocus with focus mode off still succeeds"), URigMapperGraphService::ClearFocus(Definition).bSucceeded);

	// A rebuild replaces the focused nodes, so focus mode must not stay on with an empty chain.
	TestTrue(TEXT("Refocus Blend"), URigMapperGraphService::FocusNode(Definition, TEXT("Blend")).bSucceeded);
	// Unlinking a node takes it out of the focused chain; linking it again brings it back.
	TestTrue(TEXT("Disconnect Remap from Y"), URigMapperGraphService::Disconnect(Definition, TEXT("Y"), 0).bSucceeded);
	TestTrue(TEXT("The unlinked output leaves the focused chain"), URigMapperGraphService::GetFocusState(Definition).FocusedNames
		== TArray<FString>({ TEXT("A"), TEXT("Blend"), TEXT("Remap") }));
	TestTrue(TEXT("Reconnect Remap to Y"), URigMapperGraphService::Connect(Definition, Link(TEXT("Remap"), TEXT("Y"))).bSucceeded);
	TestTrue(TEXT("The relinked output rejoins the focused chain"), URigMapperGraphService::GetFocusState(Definition).FocusedNames
		== TArray<FString>({ TEXT("A"), TEXT("Blend"), TEXT("Remap"), TEXT("Y") }));
	if (URigMapperDefinitionEditorGraph* FocusGraph = UE::RigMapper::EditorGraph::FindInitializedGraph(Definition))
	{
		// Unlinked as the graph panel does it, through the schema, which raises no structure update.
		URigMapperDefinitionEditorGraphNode* OutputY = FocusGraph->FindOutputNodeByName(TEXT("Y"));
		UEdGraphPin* OutputPin = OutputY && OutputY->Pins.Num() > 0 ? OutputY->Pins[0] : nullptr;
		if (!OutputPin)
		{
			AddError(TEXT("Y has an input pin"));
		}
		else
		{
			FocusGraph->GetSchema()->BreakPinLinks(*OutputPin, true);
			TestTrue(TEXT("A panel unlink leaves the focused chain"), URigMapperGraphService::GetFocusState(Definition).FocusedNames
				== TArray<FString>({ TEXT("A"), TEXT("Blend"), TEXT("Remap") }));
			TestTrue(TEXT("Reconnect Remap to Y after the panel unlink"),
				URigMapperGraphService::Connect(Definition, Link(TEXT("Remap"), TEXT("Y"))).bSucceeded);
		}
		// Applied first: the rebuild recreates the nodes from the definition, and the rest of the test needs the chain.
		FocusGraph->ApplyToDefinition();
		FocusGraph->RebuildGraph();
		const FRigMapperScriptFocusState Rebuilt = URigMapperGraphService::GetFocusState(Definition);
		TestTrue(TEXT("GetFocusState after a rebuild succeeds"), Rebuilt.bSucceeded);
		TestFalse(TEXT("A rebuild ends focus mode"), Rebuilt.bFocusMode);
	}

	const FRigMapperScriptPreviewInfo IsolateValue = URigMapperGraphService::SetPreviewIsolateValue(Definition, 0.25);
	TestTrue(*FString::Printf(TEXT("SetPreviewIsolateValue succeeds: %s"), *IsolateValue.Status), IsolateValue.bSucceeded);
	TestEqual(TEXT("The preview reports the isolate value"), IsolateValue.IsolateValue, 0.25);
	const FRigMapperScriptPreviewInfo BadIsolateValue = URigMapperGraphService::SetPreviewIsolateValue(Definition, 1.5);
	TestFalse(TEXT("An isolate value outside [0,1] is rejected"), BadIsolateValue.bSucceeded);
	TestEqual(TEXT("A rejected isolate value keeps the previous one"), BadIsolateValue.IsolateValue, 0.25);
	const FRigMapperScriptPreviewInfo Refreshed = URigMapperGraphService::RefreshPreview(Definition);
	TestTrue(*FString::Printf(TEXT("RefreshPreview succeeds: %s"), *Refreshed.Status), Refreshed.bSucceeded);
	TestEqual(TEXT("Refreshing keeps the isolate value"), Refreshed.IsolateValue, 0.25);

	const FRigMapperScriptAssetInfo PosePairs = URigMapperAssetService::OpenPosePairs(Definition);
	TestTrue(*FString::Printf(TEXT("OpenPosePairs succeeds: %s"), *PosePairs.Status), PosePairs.bSucceeded);
	TestTrue(TEXT("OpenPosePairs keeps the editor open"), PosePairs.bEditorOpen);
	// Compared with the Content Browser's own selection: an interactive editor can have assets selected, and the
	// read must report exactly those, while headless both are empty.
	TArray<FAssetData> BrowserSelection;
	if (FContentBrowserModule* ContentBrowser = FModuleManager::GetModulePtr<FContentBrowserModule>(TEXT("ContentBrowser")))
	{
		ContentBrowser->Get().GetSelectedAssets(BrowserSelection);
	}
	const TArray<FRigMapperScriptSelectedAsset> ReportedSelection = URigMapperAssetService::GetContentBrowserSelection();
	if (TestEqual(TEXT("The selection read matches the Content Browser"), ReportedSelection.Num(), BrowserSelection.Num()))
	{
		for (int32 Index = 0; Index < BrowserSelection.Num(); ++Index)
		{
			TestEqual(TEXT("Selected asset path matches"), ReportedSelection[Index].AssetPath, BrowserSelection[Index].GetObjectPathString());
		}
	}

	// The toolkit keeps its graph widget after the graph tab closes; the graph verbs must still see it closed.
	// Layout saving stays off until the editor is closed, so the closed tab never reaches the user's saved layout.
	const TSharedRef<FGlobalTabmanager> GlobalTabs = FGlobalTabmanager::Get();
	const bool bCouldSaveLayouts = GlobalTabs->CanSavePersistentLayouts();
	GlobalTabs->SetCanSavePersistentLayouts(false);
	{
		// Scoped so the tab and its graph widget are released before the asset is deleted.
		FRigMapperDefinitionEditorToolkit* GraphToolkit = UE::RigMapper::EditorGraph::FindDefinitionToolkit(Definition);
		const TSharedPtr<FTabManager> ToolkitTabs = GraphToolkit ? GraphToolkit->GetTabManager() : nullptr;
		const TSharedPtr<SDockTab> GraphDockTab = ToolkitTabs
			? ToolkitTabs->FindExistingLiveTab(FTabId(TEXT("RigMapperEditor_DefinitionGraphView")))
			: nullptr;
		TestNotNull(TEXT("The graph tab is open"), GraphDockTab.Get());
		if (GraphToolkit && GraphDockTab.IsValid())
		{
			TestTrue(TEXT("Select A before closing the graph tab"), URigMapperGraphService::SelectNodes(Definition, { TEXT("A") }).bSucceeded);
			GraphDockTab->RequestCloseTab();
			TestTrue(TEXT("The toolkit keeps its graph widget"), GraphToolkit->GetGraphEditorWidget().IsValid());
			// Otherwise an isolating preview would keep driving the selection no longer shown.
			TestTrue(TEXT("Closing the graph tab clears its selection"), GraphToolkit->GetGraphEditorWidget().IsValid()
				&& GraphToolkit->GetGraphEditorWidget()->GetSelectedNodes().IsEmpty());
			TestFalse(TEXT("GetFocusState with the graph tab closed fails"), URigMapperGraphService::GetFocusState(Definition).bSucceeded);
			TestFalse(TEXT("ClearFocus with the graph tab closed fails"), URigMapperGraphService::ClearFocus(Definition).bSucceeded);
			TestFalse(TEXT("Select with the graph tab closed fails"),
				URigMapperGraphService::SelectNodes(Definition, { TEXT("A") }).bSucceeded);
			TestEqual(TEXT("Nothing is reported selected after the graph tab closes"),
				URigMapperGraphService::GetSelectedNodes(Definition).SelectedNames.Num(), 0);
			// The Structure panel selects through the retained graph editor while the graph tab is closed.
			if (GraphToolkit->GetGraphEditorWidget().IsValid())
			{
				GraphToolkit->GetGraphEditorWidget()->SelectNodes({ TEXT("A") }, {}, {}, {});
				TestTrue(TEXT("A Structure panel selection is reported with the graph tab closed"),
					URigMapperGraphService::GetSelectedNodes(Definition).SelectedNames == TArray<FString>({ TEXT("A") }));
				GraphToolkit->GetGraphEditorWidget()->SelectNodes({}, {}, {}, {});
			}
		}
	}

	const FRigMapperScriptAssetInfo Closed = URigMapperAssetService::CloseDefinition(Definition, false);
	GlobalTabs->SetCanSavePersistentLayouts(bCouldSaveLayouts);
	TestTrue(TEXT("CloseDefinition succeeds"), Closed.bSucceeded);
	TestFalse(TEXT("Editor is closed"), UE::RigMapper::EditorGraph::IsDefinitionEditorOpen(Definition));

	URigMapperAssetService::DeleteDefinition(Definition, true, true);
	Definition = nullptr;
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperAssetLifecycleSessionCloseTest,
	"RigMapper.AssetLifecycle.SessionClose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperAssetLifecycleSessionCloseTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::AssetLifecycle;
	if (!GEditor)
	{
		AddWarning(TEXT("SKIPPED session-close: GEditor is required."));
		return true;
	}
	URigMapperAuthoringSubsystem* Subsystem = GEditor->GetEditorSubsystem<URigMapperAuthoringSubsystem>();
	if (!TestNotNull(TEXT("Authoring subsystem exists"), Subsystem))
	{
		return false;
	}

	FScopedPrivateUndo PrivateUndo;
	const FString AssetPath = MakeAssetPath(TEXT("RM_SessionClose"));
	URigMapperDefinition* Definition = nullptr;
	ON_SCOPE_EXIT
	{
		if (Definition)
		{
			URigMapperAssetService::CloseDefinition(Definition, true);
			URigMapperAssetService::DeleteDefinition(Definition, true, true);
		}
		PrivateUndo.Restore();
		ReleaseTestPackage(AssetPath);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		DeleteSavedFile(AssetPath);
	};

	const FRigMapperScriptAssetInfo Created = URigMapperAssetService::CreateDefinition(AssetPath, false);
	if (!TestTrue(TEXT("CreateDefinition succeeds"), Created.bSucceeded) || !TestNotNull(TEXT("Created definition"), Created.Definition.Get()))
	{
		return false;
	}
	Definition = Created.Definition;
	if (!BuildDemoChain(Definition, *this))
	{
		return false;
	}
	if (URigMapperDefinitionEditorGraph* Graph = UE::RigMapper::EditorGraph::FindInitializedGraph(Definition))
	{
		Graph->ApplyToDefinition();
		Definition->InvalidateCache();
	}
	if (!TestTrue(TEXT("OpenDefinition succeeds"), URigMapperAssetService::OpenDefinition(Definition).bSucceeded))
	{
		return false;
	}

	TestTrue(TEXT("OpenSession succeeds"), Subsystem->OpenSession(Definition).bSucceeded);
	TestTrue(TEXT("StartNewMappingGroup dirties the session"), Subsystem->StartNewMappingGroup(Definition).bDirty);
	TestTrue(TEXT("Session is dirty before close"), Subsystem->GetSession(Definition).bDirty);

	const FRigMapperScriptAssetInfo Refused = URigMapperAssetService::CloseDefinition(Definition, false);
	TestFalse(TEXT("Close without consent is refused while Pose Pairs is dirty"), Refused.bSucceeded);
	TestTrue(TEXT("Refused close names the Pose Pairs session"), Refused.Status.Contains(TEXT("Pose Pairs")));
	TestTrue(TEXT("Editor stays open after refused close"), UE::RigMapper::EditorGraph::IsDefinitionEditorOpen(Definition));
	TestTrue(TEXT("Dirty session survives refused close"), Subsystem->GetSession(Definition).bExists && Subsystem->GetSession(Definition).bDirty);

	const FRigMapperScriptAssetInfo Discarded = URigMapperAssetService::CloseDefinition(Definition, true);
	TestTrue(TEXT("Consented close succeeds"), Discarded.bSucceeded);
	TestFalse(TEXT("Editor is closed"), UE::RigMapper::EditorGraph::IsDefinitionEditorOpen(Definition));
	TestFalse(TEXT("Consented close discards the session"), Subsystem->GetSession(Definition).bExists);

	TestTrue(TEXT("Reopen editor"), URigMapperAssetService::OpenDefinition(Definition).bSucceeded);
	const FRigMapperScriptSessionInfo ReopenedSession = Subsystem->OpenSession(Definition);
	TestTrue(TEXT("Reopen session succeeds"), ReopenedSession.bSucceeded && ReopenedSession.bExists);
	TestFalse(TEXT("Reopened session is not dirty"), ReopenedSession.bDirty);

	URigMapperAssetService::CloseDefinition(Definition, true);
	URigMapperAssetService::DeleteDefinition(Definition, true, true);
	Definition = nullptr;
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperAssetLifecycleConflictCloseTest,
	"RigMapper.AssetLifecycle.ConflictClose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperAssetLifecycleConflictCloseTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::AssetLifecycle;
	if (!GEditor)
	{
		AddWarning(TEXT("SKIPPED conflict-close: GEditor is required."));
		return true;
	}

	FScopedPrivateUndo PrivateUndo;
	const FString AssetPath = MakeAssetPath(TEXT("RM_ConflictClose"));
	URigMapperDefinition* Definition = nullptr;
	ON_SCOPE_EXIT
	{
		if (Definition)
		{
			URigMapperAssetService::CloseDefinition(Definition, true);
			URigMapperAssetService::DeleteDefinition(Definition, true, true);
		}
		PrivateUndo.Restore();
		ReleaseTestPackage(AssetPath);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		DeleteSavedFile(AssetPath);
	};

	const FRigMapperScriptAssetInfo Created = URigMapperAssetService::CreateDefinition(AssetPath, false);
	if (!TestTrue(TEXT("CreateDefinition succeeds"), Created.bSucceeded) || !TestNotNull(TEXT("Created definition"), Created.Definition.Get()))
	{
		return false;
	}
	Definition = Created.Definition;
	if (!BuildDemoChain(Definition, *this))
	{
		return false;
	}
	URigMapperDefinitionEditorGraph* Graph = UE::RigMapper::EditorGraph::FindInitializedGraph(Definition);
	if (!TestNotNull(TEXT("Graph is initialized"), Graph))
	{
		return false;
	}
	Graph->ApplyToDefinition();
	Definition->InvalidateCache();
	if (!TestTrue(TEXT("OpenDefinition succeeds"), URigMapperAssetService::OpenDefinition(Definition).bSucceeded))
	{
		return false;
	}

	// Unapplied graph work, then an external definition change the graph has not adopted.
	Graph->MarkDefinitionOutOfSync();
	Definition->Inputs.Add(TEXT("ExternalInput"));
	if (!TestTrue(TEXT("The fixture is a sync conflict"), Graph->HasSyncConflictWithDefinition()))
	{
		return false;
	}

	// A host-driven close bypasses the asset service's conflict refusal and reaches OnClose directly.
	// Count 0 = at least once: the toolkit host can deliver OnClose more than once per close.
	AddExpectedMessage(TEXT("on close: the definition also changed outside the graph"), EAutomationExpectedMessageFlags::Contains, 0);
	GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->CloseAllEditorsForAsset(Definition);
	TestFalse(TEXT("Editor is closed"), UE::RigMapper::EditorGraph::IsDefinitionEditorOpen(Definition));
	TestTrue(TEXT("Closing does not write the graph over the external change"), Definition->Inputs.Contains(TEXT("ExternalInput")));
	TestTrue(TEXT("The conflict remains to be resolved"), Graph->HasSyncConflictWithDefinition());

	URigMapperAssetService::DeleteDefinition(Definition, true, true);
	Definition = nullptr;
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperAssetLifecycleUnsavedReferencerTest,
	"RigMapper.AssetLifecycle.UnsavedReferencer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperAssetLifecycleUnsavedReferencerTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::AssetLifecycle;

	const FString AssetPath = MakeAssetPath(TEXT("RM_UnsavedRef"));
	const FString ReferencerPackageName = MakeAssetPath(TEXT("RM_UnsavedRefHolder"));
	// Held strongly: the delete below collects garbage, and nothing else keeps this unsaved package alive.
	TStrongObjectPtr<UPackage> ReferencerPackage(CreatePackage(*ReferencerPackageName));
	ON_SCOPE_EXIT
	{
		ReferencerPackage->SetDirtyFlag(false);
		ReferencerPackage->MarkAsGarbage();
		ReferencerPackage.Reset();
		ReleaseTestPackage(AssetPath);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		DeleteSavedFile(AssetPath);
	};

	const FRigMapperScriptAssetInfo Created = URigMapperAssetService::CreateDefinition(AssetPath, false);
	if (!TestTrue(*FString::Printf(TEXT("CreateDefinition succeeds: %s"), *Created.Status), Created.bSucceeded))
	{
		return false;
	}

	// A never-saved asset holding a strong reference: the asset registry has no record of it, and it is
	// none of the RigMapper types the typed scans look for, so delete used to proceed and null the reference.
	UObjectLibrary* Holder = NewObject<UObjectLibrary>(ReferencerPackage.Get(), TEXT("Holder"), RF_Public | RF_Standalone);
	if (!TestTrue(TEXT("Holder references the definition"), Holder->AddObject(Created.Definition)))
	{
		return false;
	}
	ReferencerPackage->MarkPackageDirty();

	const FRigMapperScriptAssetInfo RefusedDelete = URigMapperAssetService::DeleteDefinition(Created.Definition, false, true);
	TestFalse(TEXT("Delete refuses a definition referenced only by unsaved content"), RefusedDelete.bSucceeded);
	TestTrue(TEXT("Refusal names the unsaved referencer"), RefusedDelete.Status.Contains(ReferencerPackageName));

	Holder->RemoveObject(Created.Definition);
	Holder->ClearFlags(RF_Standalone);

	// A soft reference is a serialized path, not a UObject reference, so it needs its own check.
	UPrimaryAssetLabel* SoftHolder = NewObject<UPrimaryAssetLabel>(ReferencerPackage.Get(), TEXT("SoftHolder"), RF_Public | RF_Standalone);
	SoftHolder->ExplicitAssets.Add(TSoftObjectPtr<UObject>(Created.Definition));
	ReferencerPackage->MarkPackageDirty();
	const FRigMapperScriptAssetInfo SoftRefusedDelete = URigMapperAssetService::DeleteDefinition(Created.Definition, false, true);
	if (!TestFalse(TEXT("Delete refuses a definition soft-referenced only by unsaved content"), SoftRefusedDelete.bSucceeded))
	{
		// The definition is gone, so the rest of the test has nothing to delete.
		return false;
	}
	TestTrue(TEXT("Refusal names the unsaved soft referencer"), SoftRefusedDelete.Status.Contains(ReferencerPackageName));
	SoftHolder->ExplicitAssets.Reset();
	SoftHolder->ClearFlags(RF_Standalone);

	const FRigMapperScriptAssetInfo Deleted = URigMapperAssetService::DeleteDefinition(Created.Definition, false, true);
	TestTrue(*FString::Printf(TEXT("Delete succeeds once the reference is gone: %s"), *Deleted.Status), Deleted.bSucceeded);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperAssetLifecycleUnsavedControlRigTest,
	"RigMapper.AssetLifecycle.UnsavedControlRig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperAssetLifecycleUnsavedControlRigTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::AssetLifecycle;

	const FString AssetPath = MakeAssetPath(TEXT("RM_UnsavedRig"));
	const FString RigPackageName = MakeAssetPath(TEXT("CR_UnsavedRig"));
	ON_SCOPE_EXIT
	{
		if (UPackage* RigPackage = FindPackage(nullptr, *RigPackageName))
		{
			RigPackage->SetDirtyFlag(false);
		}
		ReleaseTestPackage(RigPackageName);
		ReleaseTestPackage(AssetPath);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		DeleteSavedFile(AssetPath);
	};

	const FRigMapperScriptAssetInfo Created = URigMapperAssetService::CreateDefinition(AssetPath, false);
	if (!TestTrue(*FString::Printf(TEXT("CreateDefinition succeeds: %s"), *Created.Status), Created.bSucceeded))
	{
		return false;
	}

	// An unsaved Control Rig Blueprint that does not reference the definition. Delete serializes the objects of every
	// unsaved package to look for soft references, and this class creates a temporary VM each time it is serialized.
	UPackage* RigPackage = CreatePackage(*RigPackageName);
	const UBlueprint* RigBlueprint = FKismetEditorUtilities::CreateBlueprint(
		UControlRig::StaticClass(),
		RigPackage,
		*FPackageName::GetLongPackageAssetName(RigPackageName),
		BPTYPE_Normal,
		UControlRigBlueprint::StaticClass(),
		URigVMBlueprintGeneratedClass::StaticClass());
	if (!TestNotNull(TEXT("A Control Rig Blueprint is created"), RigBlueprint))
	{
		return false;
	}
	TestNotNull(TEXT("Its class is the one that creates a VM when serialized"),
		Cast<UControlRigBlueprintGeneratedClass>(RigBlueprint->GeneratedClass.Get()));
	RigPackage->MarkPackageDirty();
	TestTrue(TEXT("The Control Rig Blueprint is unsaved"), RigPackage->IsDirty());

	const FRigMapperScriptAssetInfo Deleted = URigMapperAssetService::DeleteDefinition(Created.Definition, false, true);
	TestTrue(*FString::Printf(TEXT("Delete succeeds while a Control Rig Blueprint is unsaved: %s"), *Deleted.Status), Deleted.bSucceeded);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperAssetLifecycleFailedConversionTest,
	"RigMapper.AssetLifecycle.FailedConversionDiscardsAsset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperAssetLifecycleFailedConversionTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::AssetLifecycle;

	const FString PackageName = MakeAssetPath(TEXT("AS_FailedConversion"));
	const FString AssetName = FPackageName::GetShortName(PackageName);
	const FString CsvPath = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("RigMapperFailedConversion"), TEXT(".csv"));
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*CsvPath);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	};

	const TArray<FString> CsvLines = { TEXT("curve_name, frame_number, value"), TEXT("CurveA, 0, 1.0"), TEXT("CurveA, 1, 0.5") };
	if (!TestTrue(TEXT("Test CSV is written"), FFileHelper::SaveStringArrayToFile(CsvLines, *CsvPath)))
	{
		return false;
	}

	// A real skeleton: if the asset survived, its async compression would assert on a boneless one.
	USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	if (!TestNotNull(TEXT("Engine skeletal cube loads"), Mesh) || !TestNotNull(TEXT("Engine skeletal cube has a skeleton"), Mesh->GetSkeleton()))
	{
		return false;
	}

	FFilePath InputFile;
	InputFile.FilePath = CsvPath;
	FDirectoryPath NewAssetPath;
	NewAssetPath.Path = FPackageName::GetLongPackagePath(PackageName);

	// The file reads fine, but with no definitions the processor is invalid, so the conversion fails only after
	// the destination asset has been created and registered.
	const FString ObjectPath = PackageName + TEXT(".") + AssetName;
	bool bAnnouncedDeleted = false;
	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	const FDelegateHandle DeletedHandle = AssetRegistry.OnInMemoryAssetDeleted().AddLambda([&bAnnouncedDeleted, &ObjectPath](UObject* InDeleted)
	{
		bAnnouncedDeleted |= InDeleted && InDeleted->GetPathName() == ObjectPath;
	});
	ON_SCOPE_EXIT
	{
		AssetRegistry.OnInMemoryAssetDeleted().Remove(DeletedHandle);
	};

	AddExpectedErrorPlain(TEXT("Rig Mapper Processor is invalid"), EAutomationExpectedErrorFlags::Contains, 1);
	const UAnimSequence* Converted = URigMapperEditorSubsystem::ConvertCsvToAnimSequenceNew(
		InputFile, Mesh, TArray<URigMapperDefinition*>(), FFrameRate(30, 1), NewAssetPath, FName(*AssetName));
	TestNull(TEXT("Failed conversion returns no asset"), Converted);

	TestFalse(TEXT("Failed conversion leaves no live asset"), IsValid(FindObject<UAnimSequence>(nullptr, *ObjectPath)));
	const UPackage* Package = FindPackage(nullptr, *PackageName);
	TestTrue(TEXT("Failed conversion leaves no dirty package to save"), !Package || !Package->IsDirty());
	// The creation was announced to the asset registry, so the discard must announce the removal too.
	TestTrue(TEXT("Failed conversion tells the asset registry the asset is gone"), bAnnouncedDeleted);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperAssetLifecycleCommentsTest,
	"RigMapper.AssetLifecycle.Comments",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperAssetLifecycleCommentsTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::AssetLifecycle;
	if (!GEditor || GEditor->IsTransactionActive())
	{
		AddWarning(TEXT("SKIPPED comments: an idle editor is required for undo."));
		return true;
	}

	FScopedPrivateUndo PrivateUndo;
	const FString AssetPath = MakeAssetPath(TEXT("RM_Comments"));
	ON_SCOPE_EXIT
	{
		PrivateUndo.Restore();
		ReleaseTestPackage(AssetPath);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		DeleteSavedFile(AssetPath);
	};

	const FRigMapperScriptAssetInfo Created = URigMapperAssetService::CreateDefinition(AssetPath, false);
	if (!TestTrue(TEXT("CreateDefinition succeeds"), Created.bSucceeded) || !TestNotNull(TEXT("Created definition"), Created.Definition.Get()))
	{
		return false;
	}
	URigMapperDefinition* Definition = Created.Definition;
	const FRigMapperScriptCommentList NoGraph = URigMapperGraphService::ListComments(Definition);
	TestTrue(TEXT("ListComments without a graph succeeds"), NoGraph.bSucceeded);
	TestEqual(TEXT("A definition without a graph has no comments"), NoGraph.Comments.Num(), 0);
	TestNull(TEXT("ListComments does not create a graph"), UE::RigMapper::EditorGraph::FindInitializedGraph(Definition));
	FRigMapperScriptCommentUpdate NoGraphUpdate;
	NoGraphUpdate.bSetText = true;
	NoGraphUpdate.Text = TEXT("Missing");
	TestFalse(TEXT("UpdateComment without a graph fails"), URigMapperGraphService::UpdateComment(Definition, FGuid::NewGuid(), NoGraphUpdate).bSucceeded);
	TestFalse(TEXT("RemoveComment without a graph fails"), URigMapperGraphService::RemoveComment(Definition, FGuid::NewGuid()).bSucceeded);
	TestNull(TEXT("A failed comment edit does not create a graph"), UE::RigMapper::EditorGraph::FindInitializedGraph(Definition));
	if (!BuildDemoChain(Definition, *this))
	{
		return false;
	}

	const FRigMapperScriptGraphEditResult Added = URigMapperGraphService::AddComment(Definition, TEXT("Chain"), { TEXT("Blend"), TEXT("Remap") });
	if (!TestTrue(*FString::Printf(TEXT("AddComment succeeds: %s"), *Added.Status), Added.bSucceeded))
	{
		return false;
	}
	const FGuid CommentGuid = Added.AffectedNodeGuid;
	const auto FindComment = [this, Definition, CommentGuid](FRigMapperScriptCommentInfo& OutInfo)
	{
		const FRigMapperScriptCommentList List = URigMapperGraphService::ListComments(Definition);
		TestTrue(TEXT("ListComments succeeds"), List.bSucceeded);
		const FRigMapperScriptCommentInfo* Found = List.Comments.FindByPredicate([CommentGuid](const FRigMapperScriptCommentInfo& Info)
		{
			return Info.Guid == CommentGuid;
		});
		if (Found)
		{
			OutInfo = *Found;
		}
		return Found != nullptr;
	};

	FRigMapperScriptCommentInfo Info;
	if (!TestTrue(TEXT("ListComments reports the added comment"), FindComment(Info)))
	{
		return false;
	}
	TestEqual(TEXT("Listed text"), Info.Text, FString(TEXT("Chain")));
	TestTrue(TEXT("Listed comment encloses Blend and Remap"),
		Info.EnclosedNodeNames.Contains(TEXT("Blend")) && Info.EnclosedNodeNames.Contains(TEXT("Remap")));
	TestTrue(TEXT("Listed comment has a size"), Info.Width > 0.0 && Info.Height > 0.0);

	FRigMapperScriptCommentUpdate TextUpdate;
	TextUpdate.bSetText = true;
	TextUpdate.Text = TEXT("Remapped chain");
	TestTrue(TEXT("UpdateComment sets the text"), URigMapperGraphService::UpdateComment(Definition, CommentGuid, TextUpdate).bSucceeded);

	FRigMapperScriptCommentUpdate BoundsUpdate;
	BoundsUpdate.bSetBounds = true;
	BoundsUpdate.X = -5000.0;
	BoundsUpdate.Y = -5000.0;
	BoundsUpdate.Width = 120.0;
	BoundsUpdate.Height = 80.0;
	TestTrue(TEXT("UpdateComment sets the bounds"), URigMapperGraphService::UpdateComment(Definition, CommentGuid, BoundsUpdate).bSucceeded);
	if (TestTrue(TEXT("The comment is still listed"), FindComment(Info)))
	{
		TestEqual(TEXT("Updated text"), Info.Text, FString(TEXT("Remapped chain")));
		TestEqual(TEXT("Updated X"), Info.X, -5000.0);
		TestEqual(TEXT("Updated width"), Info.Width, 120.0);
		TestEqual(TEXT("Updated height"), Info.Height, 80.0);
		TestEqual(TEXT("The moved box encloses nothing"), Info.EnclosedNodeNames.Num(), 0);
	}

	FRigMapperScriptCommentUpdate EncloseUpdate;
	EncloseUpdate.bSetEnclosedNodes = true;
	EncloseUpdate.EncloseNames = { TEXT("A") };
	TestTrue(TEXT("UpdateComment refits around nodes"), URigMapperGraphService::UpdateComment(Definition, CommentGuid, EncloseUpdate).bSucceeded);
	if (TestTrue(TEXT("The refit comment is listed"), FindComment(Info)))
	{
		TestTrue(TEXT("The refit comment encloses A only"), Info.EnclosedNodeNames == TArray<FString>({ TEXT("A") }));
	}

	// Membership is the box, as the graph editor sees it when the comment is dragged.
	const URigMapperDefinitionEditorGraph* CommentGraph = UE::RigMapper::EditorGraph::FindInitializedGraph(Definition);
	if (!TestNotNull(TEXT("The comments graph exists"), CommentGraph))
	{
		return false;
	}
	const URigMapperDefinitionEditorGraphNode* NodeA = nullptr;
	for (const UEdGraphNode* Node : CommentGraph->Nodes)
	{
		const URigMapperDefinitionEditorGraphNode* RigMapperNode = Cast<URigMapperDefinitionEditorGraphNode>(Node);
		if (RigMapperNode && RigMapperNode->NodeName == TEXT("A"))
		{
			NodeA = RigMapperNode;
		}
	}
	// A plain check: TestNotNull does not tell static analysis that NodeA is set afterwards.
	if (!NodeA)
	{
		AddError(TEXT("Node A exists"));
		return false;
	}
	// A box holding only A's center is not enough: the graph editor would not move A with it either.
	FRigMapperScriptCommentUpdate PartialBounds = BoundsUpdate;
	PartialBounds.X = NodeA->NodePosX + 1.0;
	PartialBounds.Y = NodeA->NodePosY - 100.0;
	PartialBounds.Width = NodeA->GetDimensions().X;
	PartialBounds.Height = NodeA->GetDimensions().Y + 200.0;
	TestTrue(TEXT("Place the box over part of A"), URigMapperGraphService::UpdateComment(Definition, CommentGuid, PartialBounds).bSucceeded);
	if (TestTrue(TEXT("The partly covering comment is listed"), FindComment(Info)))
	{
		TestFalse(TEXT("A node partly outside the box is not enclosed"), Info.EnclosedNodeNames.Contains(TEXT("A")));
	}
	TestTrue(TEXT("Place Blend on A"), URigMapperGraphService::SetNodePosition(Definition, TEXT("Blend"), NodeA->NodePosX, NodeA->NodePosY).bSucceeded);
	const FRigMapperScriptGraphEditResult RefitOverBlend = URigMapperGraphService::UpdateComment(Definition, CommentGuid, EncloseUpdate);
	TestTrue(TEXT("Refit around A over Blend"), RefitOverBlend.bSucceeded);
	TestTrue(*FString::Printf(TEXT("The refit names the other node it covers: %s"), *RefitOverBlend.Status),
		RefitOverBlend.Status.Contains(TEXT("also covers Blend")));
	const auto EnclosesOnly = [this, &FindComment, &Info](const TCHAR* InWhat, const TArray<FString>& InExpected)
	{
		if (TestTrue(*FString::Printf(TEXT("%s: the comment is listed"), InWhat), FindComment(Info)))
		{
			TestTrue(*FString::Printf(TEXT("%s: encloses %s, got %s"), InWhat, *FString::Join(InExpected, TEXT(",")),
				*FString::Join(Info.EnclosedNodeNames, TEXT(","))), Info.EnclosedNodeNames == InExpected);
		}
	};
	EnclosesOnly(TEXT("Refit over another node"), { TEXT("A"), TEXT("Blend") });
	TestTrue(TEXT("Rename A"), URigMapperGraphService::RenameNode(Definition, TEXT("A"), TEXT("A2")).bSucceeded);
	EnclosesOnly(TEXT("After a rename"), { TEXT("A2"), TEXT("Blend") });
	TestTrue(TEXT("Rename A back"), URigMapperGraphService::RenameNode(Definition, TEXT("A2"), TEXT("A")).bSucceeded);
	TestTrue(TEXT("LayoutNodes succeeds"), URigMapperGraphService::LayoutNodes(Definition).bSucceeded);
	if (TestTrue(TEXT("After a layout: the comment is listed"), FindComment(Info)))
	{
		TestTrue(TEXT("After a layout the comment still encloses A and Blend"),
			Info.EnclosedNodeNames.Contains(TEXT("A")) && Info.EnclosedNodeNames.Contains(TEXT("Blend")));
	}
	TestTrue(TEXT("The layout undoes"), PrivateUndo.Undo());
	EnclosesOnly(TEXT("After undoing the layout"), { TEXT("A"), TEXT("Blend") });
	const int32 AX = NodeA->NodePosX;
	const int32 AY = NodeA->NodePosY;
	TestTrue(TEXT("Move A out of the box"), URigMapperGraphService::SetNodePosition(Definition, TEXT("A"), -9000.0, -9000.0).bSucceeded);
	if (TestTrue(TEXT("The comment is listed after A moves"), FindComment(Info)))
	{
		TestFalse(TEXT("A moved out of the box is no longer enclosed"), Info.EnclosedNodeNames.Contains(TEXT("A")));
	}
	TestTrue(TEXT("Move A back"), URigMapperGraphService::SetNodePosition(Definition, TEXT("A"), AX, AY).bSucceeded);

	FRigMapperScriptCommentUpdate Conflicting = BoundsUpdate;
	Conflicting.bSetEnclosedNodes = true;
	Conflicting.EncloseNames = { TEXT("A") };
	TestFalse(TEXT("Bounds and enclosed nodes together are rejected"),
		URigMapperGraphService::UpdateComment(Definition, CommentGuid, Conflicting).bSucceeded);
	FRigMapperScriptCommentUpdate BadSize = BoundsUpdate;
	BadSize.Width = 0.0;
	TestFalse(TEXT("A zero width is rejected"), URigMapperGraphService::UpdateComment(Definition, CommentGuid, BadSize).bSucceeded);
	TestFalse(TEXT("An empty update is rejected"),
		URigMapperGraphService::UpdateComment(Definition, CommentGuid, FRigMapperScriptCommentUpdate()).bSucceeded);
	TestFalse(TEXT("An unknown GUID is rejected"),
		URigMapperGraphService::UpdateComment(Definition, FGuid::NewGuid(), TextUpdate).bSucceeded);
	const FRigMapperScriptGraphEditResult AddedNode = URigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::Input, TEXT("B")));
	if (TestTrue(TEXT("AddNode B succeeds"), AddedNode.bSucceeded && AddedNode.AffectedNodeGuid.IsValid()))
	{
		TestFalse(TEXT("A node GUID is not a comment GUID"),
			URigMapperGraphService::RemoveComment(Definition, AddedNode.AffectedNodeGuid).bSucceeded);
	}

	// Applied first, so a removal that wrongly marks the graph out of sync is caught.
	URigMapperDefinitionEditorGraph* Graph = UE::RigMapper::EditorGraph::FindInitializedGraph(Definition);
	if (!TestNotNull(TEXT("The comments graph exists"), Graph))
	{
		return false;
	}
	Graph->ApplyToDefinition();
	TestFalse(TEXT("The applied graph is in sync"), Graph->IsDefinitionOutOfSync());
	TestTrue(TEXT("RemoveComment succeeds"), URigMapperGraphService::RemoveComment(Definition, CommentGuid).bSucceeded);
	TestFalse(TEXT("The removed comment is no longer listed"), FindComment(Info));
	TestFalse(TEXT("Removing a comment leaves the graph in sync"), Graph->IsDefinitionOutOfSync());

	TestTrue(TEXT("The comment removal undoes"), PrivateUndo.Undo());
	if (TestTrue(TEXT("Undo restores the removed comment"), FindComment(Info)))
	{
		TestEqual(TEXT("The restored comment keeps its text"), Info.Text, FString(TEXT("Remapped chain")));
	}
	TestTrue(TEXT("The comment removal redoes"), PrivateUndo.Redo());
	TestFalse(TEXT("Redo removes the comment again"), FindComment(Info));

	// Outputs have their own namespace, so a feature and an output can share a name; a comment takes both.
	TestTrue(TEXT("Add an output named like a feature"),
		URigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::Output, TEXT("Remap"))).bSucceeded);
	const FRigMapperScriptGraphEditResult Shared = URigMapperGraphService::AddComment(Definition, TEXT("Shared"), { TEXT("Remap") });
	if (TestTrue(*FString::Printf(TEXT("A shared name can be enclosed: %s"), *Shared.Status), Shared.bSucceeded))
	{
		const FRigMapperScriptCommentList List = URigMapperGraphService::ListComments(Definition);
		const FRigMapperScriptCommentInfo* SharedInfo = List.Comments.FindByPredicate([&Shared](const FRigMapperScriptCommentInfo& CommentInfo)
		{
			return CommentInfo.Guid == Shared.AffectedNodeGuid;
		});
		if (TestNotNull(TEXT("The shared-name comment is listed"), SharedInfo))
		{
			// EnclosedNodeNames lists each name once, so count the nodes the graph's own rule encloses.
			int32 RemapCount = 0;
			for (const TPair<UEdGraphNode_Comment*, TArray<UEdGraphNode*>>& Content : Graph->CollectCommentContents())
			{
				if (Content.Key->NodeGuid != Shared.AffectedNodeGuid)
				{
					continue;
				}
				for (const UEdGraphNode* Node : Content.Value)
				{
					const URigMapperDefinitionEditorGraphNode* RigMapperNode = Cast<URigMapperDefinitionEditorGraphNode>(Node);
					RemapCount += RigMapperNode && RigMapperNode->NodeName == TEXT("Remap") ? 1 : 0;
				}
			}
			TestEqual(TEXT("Both nodes named Remap are enclosed"), RemapCount, 2);
		}
	}
	TestTrue(TEXT("Add an output named like a feature but for case"),
		URigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::Output, TEXT("blend"))).bSucceeded);
	const FRigMapperScriptGraphEditResult CaseOnly = URigMapperGraphService::AddComment(Definition, TEXT("Case"), { TEXT("Blend"), TEXT("blend") });
	if (TestTrue(*FString::Printf(TEXT("Names differing in case can be enclosed: %s"), *CaseOnly.Status), CaseOnly.bSucceeded))
	{
		const FRigMapperScriptCommentList List = URigMapperGraphService::ListComments(Definition);
		const FRigMapperScriptCommentInfo* CaseInfo = List.Comments.FindByPredicate([&CaseOnly](const FRigMapperScriptCommentInfo& CommentInfo)
		{
			return CommentInfo.Guid == CaseOnly.AffectedNodeGuid;
		});
		if (TestNotNull(TEXT("The case comment is listed"), CaseInfo))
		{
			const auto HasExactName = [CaseInfo](const TCHAR* InName)
			{
				return CaseInfo->EnclosedNodeNames.ContainsByPredicate([InName](const FString& Name)
				{
					return Name.Equals(InName, ESearchCase::CaseSensitive);
				});
			};
			TestTrue(TEXT("ListComments keeps both spellings"), HasExactName(TEXT("Blend")) && HasExactName(TEXT("blend")));
		}
	}

	URigMapperAssetService::DeleteDefinition(Definition, true, true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperAssetLifecycleScriptDiagnosticsTest,
	"RigMapper.AssetLifecycle.ScriptDiagnostics",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperAssetLifecycleScriptDiagnosticsTest::RunTest(const FString& Parameters)
{
	// Linked-chain diagnostics.
	URigMapperDefinition* Source = NewObject<URigMapperDefinition>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	const FString Json = TEXT(R"({
		"inputs": ["In"],
		"features": {
			"Sum": { "type": "weighted_sum", "input_features": ["In"], "params": { "weights": [0.5] } }
		},
		"outputs": { "Out": "Sum" }
	})");
	if (!TestTrue(TEXT("Source definition loads"), Source->LoadFromJsonString(Json)))
	{
		return false;
	}
	// Baking needs at least two layers; the second reads the first's output.
	URigMapperDefinition* Layer = NewObject<URigMapperDefinition>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	const FString LayerJson = TEXT(R"({
		"inputs": ["Out"],
		"features": {
			"Scale": { "type": "weighted_sum", "input_features": ["Out"], "params": { "weights": [2.0] } },
			"Half": { "type": "weighted_sum", "input_features": ["Out"], "params": { "weights": [0.5] } }
		},
		"outputs": { "Final": "Scale", "Halved": "Half" }
	})");
	if (!TestTrue(TEXT("Second layer loads"), Layer->LoadFromJsonString(LayerJson)))
	{
		return false;
	}
	URigMapperLinkedDefinitions* Linked = NewObject<URigMapperLinkedDefinitions>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	Linked->SourceDefinitions = { Source, Layer };

	// The runtime logs this warning whenever the baked definition fails, alongside the context it fills.
	AddExpectedMessage(TEXT("Failed to validate the baked definition"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);
	const FRigMapperScriptValidationReport NoBaked = URigMapperDefinitionService::ValidateLinkedDefinitions(Linked);
	TestTrue(TEXT("ValidateLinkedDefinitions runs without a baked definition"), NoBaked.bSucceeded);
	TestFalse(TEXT("A chain without a baked definition is invalid"), NoBaked.bValid);
	TestTrue(*FString::Printf(TEXT("Status names the missing baked definition: %s"), *NoBaked.Status),
		NoBaked.Status.Contains(TEXT("No baked definition")));
	TestTrue(TEXT("Context names the missing baked definition"),
		NoBaked.Context.Messages.ContainsByPredicate([](const FRigMapperValidationMessage& Message)
		{
			return Message.Message.Contains(TEXT("No baked definition"));
		}));

	Linked->BakedDefinition = NewObject<URigMapperDefinition>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	const FRigMapperScriptValidationReport Unbaked = URigMapperDefinitionService::ValidateLinkedDefinitions(Linked);
	TestFalse(TEXT("An unbaked chain is invalid"), Unbaked.bValid);
	TestTrue(*FString::Printf(TEXT("Status says to bake: %s"), *Unbaked.Status), Unbaked.Status.Contains(TEXT("BakeDefinitions")));
	TestTrue(TEXT("The unbaked chain reports errors in Context"), Unbaked.Context.HasErrors());

	if (TestTrue(TEXT("The chain bakes"), Linked->BakeDefinitions()))
	{
		const FRigMapperScriptValidationReport Baked = URigMapperDefinitionService::ValidateLinkedDefinitions(Linked);
		TestTrue(*FString::Printf(TEXT("A baked chain is valid: %s"), *Baked.Status), Baked.bValid);
		TestFalse(TEXT("A valid chain reports no errors"), Baked.Context.HasErrors());
		const auto HasStaleWarning = [](const FRigMapperScriptValidationReport& InReport)
		{
			return InReport.Context.Messages.ContainsByPredicate([](const FRigMapperValidationMessage& Message)
			{
				return Message.Message.Contains(TEXT("differs from baking the current source definitions"));
			});
		};
		TestFalse(TEXT("A fresh bake is not reported out of date"), HasStaleWarning(Baked));

		// The order a bake lists features in follows the final source's outputs and does not change the mapping.
		FRigMapperFeatureDefinitions& BakedFeatures = Linked->BakedDefinition->Features;
		if (TestTrue(TEXT("The bake has features to reorder"), BakedFeatures.WeightedSums.Num() > 1))
		{
			const FRigMapperFeatureDefinitions FreshFeatures = BakedFeatures;
			Algo::Reverse(BakedFeatures.WeightedSums);
			TestFalse(TEXT("A bake with its features reordered is not reported out of date"),
				HasStaleWarning(URigMapperDefinitionService::ValidateLinkedDefinitions(Linked)));
			BakedFeatures = FreshFeatures;
		}

		// A source edit without a rebake leaves both bakes valid, but the runtime still evaluates the stored one.
		Source->Features.WeightedSums[0].Inputs[TEXT("In")] = 0.25;
		const FRigMapperScriptValidationReport Stale = URigMapperDefinitionService::ValidateLinkedDefinitions(Linked);
		TestTrue(TEXT("A stale bake is reported out of date"), HasStaleWarning(Stale));
		TestTrue(*FString::Printf(TEXT("Status says the bake is out of date: %s"), *Stale.Status), Stale.Status.Contains(TEXT("out of date")));
		Source->Features.WeightedSums[0].Inputs[TEXT("In")] = 0.5;

		// Graph edits applied on save leave a definition's earlier validated state set.
		Source->bValidated = true;
		Source->Outputs.Add(TEXT("Broken"), TEXT("MissingFeature"));
		TestFalse(TEXT("A definition validated before its latest edit is rechecked"),
			URigMapperDefinitionService::ValidateLinkedDefinitions(Linked).bValid);
		Source->Outputs.Remove(TEXT("Broken"));

		// A layer that no longer reads the previous layer's output still leaves the stored bake valid, and the
		// chain check only warns about it; baking the current layers would drop every output.
		URigMapperDefinition* StoredBake = Linked->BakedDefinition;
		const TArray<FString> StoredBakeOutputs = [StoredBake]()
		{
			TArray<FString> Keys;
			StoredBake->Outputs.GetKeys(Keys);
			return Keys;
		}();
		Layer->Inputs = { TEXT("Unconnected") };
		// Every feature moves to the new input, so the layer itself stays valid and only the bake can fail.
		for (FRigMapperWsFeature& Feature : Layer->Features.WeightedSums)
		{
			Feature.Inputs = { { TEXT("Unconnected"), 2.0 } };
		}
		TestTrue(TEXT("The disconnected layer is itself valid"), Layer->IsDefinitionValid(nullptr, false, true));
		const FRigMapperScriptValidationReport Disconnected = URigMapperDefinitionService::ValidateLinkedDefinitions(Linked);
		TestFalse(TEXT("A chain whose current layers no longer bake is invalid"), Disconnected.bValid);
		TestTrue(TEXT("The bake is what fails"), Disconnected.Context.Messages.ContainsByPredicate([](const FRigMapperValidationMessage& Message)
		{
			return Message.Message.Contains(TEXT("Baking the current source definitions gives an invalid definition"));
		}));
		TestTrue(TEXT("The failed bake is reported in Context"), Disconnected.Context.HasErrors());
		TestTrue(TEXT("The check leaves the stored bake in place"), Linked->BakedDefinition == StoredBake);
		TArray<FString> OutputsAfter;
		StoredBake->Outputs.GetKeys(OutputsAfter);
		TestEqual(TEXT("The check leaves the stored bake unchanged"), OutputsAfter, StoredBakeOutputs);
	}
	TestFalse(TEXT("ValidateLinkedDefinitions rejects null"), URigMapperDefinitionService::ValidateLinkedDefinitions(nullptr).bSucceeded);

	// Rig channel discovery.
	TestFalse(TEXT("ListRigChannels rejects a null mesh"), URigMapperDefinitionService::ListRigChannels(nullptr, {}, FString()).bSucceeded);
	USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr,
		TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP.TutorialTPP"));
	if (!TestNotNull(TEXT("Test mesh loads"), Mesh))
	{
		return false;
	}
	TestFalse(TEXT("ListRigChannels rejects bones"),
		URigMapperDefinitionService::ListRigChannels(Mesh, { ERigMapperRigElementSource::Bone }, FString()).bSucceeded);
	const FRigMapperScriptRigChannelList All = URigMapperDefinitionService::ListRigChannels(Mesh, {}, FString());
	TestTrue(*FString::Printf(TEXT("ListRigChannels succeeds: %s"), *All.Status), All.bSucceeded);
	// Otherwise the filter checks below would be skipped by a discovery that lost every channel.
	// Curve metadata, which discovery lists; morph targets alone are not channels.
	const bool bMeshHasCurves = Mesh->GetSkeleton() && Mesh->GetSkeleton()->GetNumCurveMetaData() > 0;
	if (bMeshHasCurves)
	{
		TestTrue(TEXT("A mesh with curves lists channels"), All.Channels.Num() > 0);
	}
	bool bSorted = true;
	bool bAllDrivable = true;
	for (int32 Index = 0; Index < All.Channels.Num(); ++Index)
	{
		bAllDrivable &= All.Channels[Index].IsDrivable();
		if (Index > 0 && All.Channels[Index - 1].Name.Compare(All.Channels[Index].Name, ESearchCase::CaseSensitive) > 0)
		{
			bSorted = false;
		}
	}
	TestTrue(TEXT("Channels are sorted by name"), bSorted);
	TestTrue(TEXT("Only drivable channels are listed"), bAllDrivable);
	const FRigMapperScriptRigChannelList None = URigMapperDefinitionService::ListRigChannels(Mesh, {}, TEXT("NoChannelHasThisName_7f3a"));
	TestTrue(TEXT("A filter matching nothing still succeeds"), None.bSucceeded);
	TestEqual(TEXT("A filter matching nothing lists nothing"), None.Channels.Num(), 0);
	if (!All.Channels.IsEmpty())
	{
		const FRigMapperRigElement& First = All.Channels[0];
		const FRigMapperScriptRigChannelList Filtered = URigMapperDefinitionService::ListRigChannels(Mesh, { First.Source },
			First.Name.ToUpper());
		TestTrue(TEXT("The name filter is case-insensitive and the source filter keeps the channel"), Filtered.Channels.Contains(First));
		TestTrue(TEXT("The source filter excludes other kinds"), Algo::AllOf(Filtered.Channels, [&First](const FRigMapperRigElement& Element)
		{
			return Element.Source == First.Source;
		}));
	}
	else
	{
		AddInfo(TEXT("The test mesh exposes no curves; filter checks were skipped."));
	}

	// A default rig that loads but provides no hierarchy lists no Control Rig channels, so discovery must not succeed.
	const TSoftObjectPtr<UObject> OriginalRig = Mesh->GetDefaultAnimatingRig();
	Mesh->SetDefaultAnimatingRig(TSoftObjectPtr<UObject>(Mesh->GetSkeleton()));
	const FRigMapperScriptRigChannelList NoHierarchy = URigMapperDefinitionService::ListRigChannels(Mesh,
		{ ERigMapperRigElementSource::ControlRigControl }, FString());
	const FRigMapperScriptRigChannelList CurvesOnly = URigMapperDefinitionService::ListRigChannels(Mesh,
		{ ERigMapperRigElementSource::SkeletonCurve }, FString());
	Mesh->SetDefaultAnimatingRig(OriginalRig);
	TestFalse(TEXT("A default rig without a hierarchy fails Control Rig discovery"), NoHierarchy.bSucceeded);
	TestTrue(*FString::Printf(TEXT("Discovery that skips the Control Rig still succeeds: %s"), *CurvesOnly.Status),
		CurvesOnly.bSucceeded);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
