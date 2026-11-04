// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimSequence.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Engine/ObjectLibrary.h"
#include "Engine/PrimaryAssetLabel.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/FileManager.h"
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
#include "RigMapperGraphScriptTypes.h"
#include "RigMapperGraphService.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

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
		if (UPackage* ToUnload = FindPackage(nullptr, *PackageName))
		{
			ToUnload->ClearFlags(RF_Standalone);
			ToUnload->MarkAsGarbage();
		}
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
	TestFalse(TEXT("Saved package is not dirty"), Saved.bPackageDirty);

	const FString CreatedObjectPath = Created.AssetPath;
	Created.Definition = nullptr;
	Created.Document.Definition = nullptr;
	Saved.Definition = nullptr;
	Saved.Document.Definition = nullptr;
	if (UPackage* Package = FindPackage(nullptr, *PackageName))
	{
		Package->ClearFlags(RF_Standalone);
		if (Definition)
		{
			Definition->ClearFlags(RF_Standalone);
		}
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
		if (UPackage* ToUnload = FindPackage(nullptr, *AssetPath))
		{
			ToUnload->ClearFlags(RF_Standalone);
			ToUnload->MarkAsGarbage();
		}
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
		if (UPackage* ToUnload = FindPackage(nullptr, *AssetPath))
		{
			ToUnload->ClearFlags(RF_Standalone);
			ToUnload->MarkAsGarbage();
		}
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

	const FRigMapperScriptSelectionResult Selected = URigMapperGraphService::SelectNodes(Definition, { TEXT("Remap") });
	TestTrue(TEXT("SelectNodes succeeds"), Selected.bSucceeded);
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

	const FRigMapperScriptAssetInfo PosePairs = URigMapperAssetService::OpenPosePairs(Definition);
	TestTrue(*FString::Printf(TEXT("OpenPosePairs succeeds: %s"), *PosePairs.Status), PosePairs.bSucceeded);
	TestTrue(TEXT("OpenPosePairs keeps the editor open"), PosePairs.bEditorOpen);
	// Headless there is no Content Browser selection; the read must still succeed and load nothing.
	TestEqual(TEXT("No Content Browser selection headless"), URigMapperAssetService::GetContentBrowserSelection().Num(), 0);

	const FRigMapperScriptAssetInfo Closed = URigMapperAssetService::CloseDefinition(Definition, false);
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
		if (UPackage* ToUnload = FindPackage(nullptr, *AssetPath))
		{
			ToUnload->ClearFlags(RF_Standalone);
			ToUnload->MarkAsGarbage();
		}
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
		if (UPackage* ToUnload = FindPackage(nullptr, *AssetPath))
		{
			ToUnload->ClearFlags(RF_Standalone);
			ToUnload->MarkAsGarbage();
		}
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
		if (UPackage* ToUnload = FindPackage(nullptr, *AssetPath))
		{
			ToUnload->ClearFlags(RF_Standalone);
			ToUnload->MarkAsGarbage();
		}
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

#endif // WITH_DEV_AUTOMATION_TESTS
