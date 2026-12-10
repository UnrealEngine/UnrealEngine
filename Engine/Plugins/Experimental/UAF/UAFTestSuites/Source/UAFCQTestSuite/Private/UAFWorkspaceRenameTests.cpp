// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "UAFTestsUtilities.h"
#include "CQTest.h"
#include "Editor.h"
#include "IWorkspaceEditor.h"
#include "IWorkspaceEditorModule.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "EdGraph/EdGraph.h"
#include "Graph/AnimNextAnimationGraph.h"
#include "Graph/AnimNextAnimationGraphFactory.h"
#include "HAL/FileManager.h"
#include "Logging/LogVerbosity.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "RigVMModel/Nodes/RigVMLibraryNode.h"
#include "RigVMModel/RigVMClient.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"

// The workspace editor restores and persists its open documents through a per-user state file keyed by the root asset path
TEST_CLASS(FUAFWorkspaceRenameTests, "Animation.UAF.Functional")
{
	TWeakObjectPtr<UUAFAnimGraph> AnimationGraphAsset;
	UAssetEditorSubsystem* AssetEditorSubsystem = nullptr;
	UE::Workspace::IWorkspaceEditor* WorkspaceEditor = nullptr;
	TWeakObjectPtr<UObject> RootDocumentObject;
	TWeakObjectPtr<UEdGraph> FunctionGraph;
	FString OldAssetPath;
	FString NewAssetPath;
	FString FocusedObjectPath;
	TArray<FString> StateFiles;

	// These tests create trait-based content.
	// a.UAF.AnimGraph.HideTraitNodes blocks trait-based content by default.
	TOptional<UE::UAF::UncookedOnly::FScopedHideTraitNodesOverride> AllowTraitNodes;

	BEFORE_EACH()
	{
		AllowTraitNodes.Emplace(false);
		AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
		ASSERT_THAT(IsNotNull(AssetEditorSubsystem));
	}

	AFTER_EACH()
	{
		if (AnimationGraphAsset.IsValid())
		{
			AssetEditorSubsystem->CloseAllEditorsForAsset(AnimationGraphAsset.Get());
		}
		for (const FString& StateFile : StateFiles)
		{
			IFileManager::Get().Delete(*StateFile, false, false, true);
		}
		AllowTraitNodes.Reset();
	}

	// A rename while the document is open has to reach the state written on close, which is rebuilt from the open tabs
	TEST_METHOD(RenameWhileOpenPersistsTheNewExport)
	{
		TestCommandBuilder
			.Do(TEXT("Create an anim graph and open it in the workspace editor"), [&]()
			{
				CreateAssetAndOpenEditor();
			})
			.Until(TEXT("The graph document is focused"), [&]()
			{
				return IsDocumentFocused();
			})
			.Then(TEXT("Rename the asset without a redirector"), [&]()
			{
				RenameAsset(TEXT("RenamedWorkspaceTestGraph"));
			})
			.Then(TEXT("The workspace lists the asset at its new path"), [&]()
			{
				AssertWorkspaceListsTheAssetAtItsNewPath();
			})
			.Then(TEXT("The focused document follows the rename"), [&]()
			{
				ASSERT_THAT(AreEqual(NewAssetPath, WorkspaceEditor->GetFocusedWorkspaceDocument().Export.GetTopLevelAssetPath().ToString()));
			})
			.Then(TEXT("Close the editor"), [&]()
			{
				AssetEditorSubsystem->CloseAllEditorsForAsset(AnimationGraphAsset.Get());
			})
			.Until(TEXT("The state file for the new path is written"), [&]()
			{
				return IFileManager::Get().FileExists(*StateFileForAsset(NewAssetPath));
			})
			.Then(TEXT("The persisted exports name the new path only"), [&]()
			{
				AssertStateFileNamesTheNewPathOnly();
			});
	}

	// A tab history node keeps its own payload; reinstated after the rename, it has to catch up before the close path records it
	TEST_METHOD(RenameThenNavigateBackPersistsTheNewExport)
	{
		TestCommandBuilder
			.Do(TEXT("Create an anim graph and open it in the workspace editor"), [&]()
			{
				CreateAssetAndOpenEditor();
			})
			.Until(TEXT("The graph document is focused"), [&]()
			{
				return IsDocumentFocused();
			})
			.Then(TEXT("Navigate the tab to a function graph, which leaves the root document in the tab history"), [&]()
			{
				RootDocumentObject = WorkspaceEditor->GetFocusedWorkspaceDocument().GetObject();

				URigVMLibraryNode* FunctionNode = UAFTestsUtilities::AddFunctionNode(AnimationGraphAsset.Get(), TEXT("WorkspaceRenameTestFunction"));
				ASSERT_THAT(IsNotNull(FunctionNode));
				IRigVMClientHost* ClientHost = CastChecked<IRigVMClientHost>(UE::UAF::UncookedOnly::FUtils::GetEditorData(AnimationGraphAsset.Get()));
				FunctionGraph = Cast<UEdGraph>(ClientHost->GetEditorObjectForRigVMGraph(FunctionNode->GetContainedGraph()));
				ASSERT_THAT(IsTrue(FunctionGraph.IsValid()));

				WorkspaceEditor->OpenObjects({ FunctionGraph.Get() }, FDocumentTracker::NavigatingCurrentDocument);
			})
			.Until(TEXT("The function graph is focused"), [&]()
			{
				return WorkspaceEditor->GetFocusedWorkspaceDocument().GetObject() == FunctionGraph.Get();
			})
			.Then(TEXT("Rename the asset without a redirector"), [&]()
			{
				RenameAsset(TEXT("RenamedWorkspaceTestGraph"));
			})
			.Then(TEXT("Navigate back to the root document"), [&]()
			{
				// The editor reuses the focused tab for the focused object, so the request has to name another document
				WorkspaceEditor->OpenObjects({ RootDocumentObject.Get() }, FDocumentTracker::NavigateBackwards);
			})
			.Until(TEXT("The root document is focused again"), [&]()
			{
				return WorkspaceEditor->GetFocusedWorkspaceDocument().GetObject() == RootDocumentObject.Get();
			})
			.Then(TEXT("The reinstated document follows the rename"), [&]()
			{
				ASSERT_THAT(AreEqual(NewAssetPath, WorkspaceEditor->GetFocusedWorkspaceDocument().Export.GetTopLevelAssetPath().ToString()));
			})
			.Then(TEXT("Close the editor"), [&]()
			{
				AssetEditorSubsystem->CloseAllEditorsForAsset(AnimationGraphAsset.Get());
			})
			.Until(TEXT("The state file for the new path is written"), [&]()
			{
				return IFileManager::Get().FileExists(*StateFileForAsset(NewAssetPath));
			})
			.Then(TEXT("The persisted exports name the new path only"), [&]()
			{
				AssertStateFileNamesTheNewPathOnly();
			});
	}

	// A persisted export whose referenced segment no longer resolves is skipped, although its root still loads
	TEST_METHOD(RestoreSkipsAStaleReferencedExport)
	{
		TestCommandBuilder
			.Do(TEXT("Create an anim graph and open it to learn its document object"), [&]()
			{
				CreateAssetAndOpenEditor();
			})
			.Until(TEXT("The graph document is focused"), [&]()
			{
				return IsDocumentFocused();
			})
			.Then(TEXT("Remember the document and close the editor"), [&]()
			{
				FocusedObjectPath = FSoftObjectPath(WorkspaceEditor->GetFocusedWorkspaceDocument().GetObject()).ToString();
				AssetEditorSubsystem->CloseAllEditorsForAsset(AnimationGraphAsset.Get());
			})
			.Until(TEXT("The editor wrote its state file"), [&]()
			{
				return IFileManager::Get().FileExists(*StateFileForAsset(OldAssetPath));
			})
			.Then(TEXT("Replace the state with a valid document and a stale referenced export"), [&]()
			{
				ASSERT_THAT(IsTrue(AnimationGraphAsset.IsValid()));
				const FString MissingPath = TEXT("/Script/CoreUObject.NoSuchObject");
				const FString StateJson = FString::Printf(TEXT("{\"workspacePath\": \"%s\", \"documentStates\": [")
					TEXT("{\"_structType\": \"/Script/WorkspaceEditor.WorkspaceDocumentState\", \"object\": \"%s\", \"export\": {\"path\": {\"pathSegments\": [\"%s\", \"%s\"]}}}, ")
					TEXT("{\"_structType\": \"/Script/WorkspaceEditor.WorkspaceDocumentState\", \"object\": \"%s\", \"export\": {\"path\": {\"pathSegments\": [\"%s\", \"%s\"]}}}")
					TEXT("]}"),
					*OldAssetPath, *FocusedObjectPath, *OldAssetPath, *AnimationGraphAsset->GetName(), *FocusedObjectPath, *OldAssetPath, *MissingPath);
				ASSERT_THAT(IsTrue(FFileHelper::SaveStringToFile(StateJson, *StateFileForAsset(OldAssetPath))));

				// Exactly one skip, the stale entry; a first-object lookup would have accepted it through the loadable root
				TestRunner->AddExpectedMessage(TEXT("Skipped restoring document"), ELogVerbosity::Display, EAutomationExpectedMessageFlags::Contains, 1, false);
			})
			.Then(TEXT("Reopen the editor"), [&]()
			{
				OpenEditor();
			})
			.Until(TEXT("The graph document is focused"), [&]()
			{
				return IsDocumentFocused();
			})
			.Then(TEXT("The valid document was restored"), [&]()
			{
				ASSERT_THAT(AreEqual(FocusedObjectPath, FSoftObjectPath(WorkspaceEditor->GetFocusedWorkspaceDocument().GetObject()).ToString()));
			});
	}

protected:
	// Where the editor persists the state of the workspace rooted at this asset path; the string builder it uses formats the Guid with hyphens
	static FString StateFileForAsset(const FString& InAssetPath)
	{
		return FPaths::ProjectSavedDir() / TEXT("Config/Workspace") / FGuid::NewDeterministicGuid(InAssetPath).ToString(EGuidFormats::DigitsWithHyphensLower) + TEXT(".json");
	}

	void CreateAssetAndOpenEditor()
	{
		UObject* FactoryObject = UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFAnimGraphFactory>(), UUAFAnimGraph::StaticClass(), "WorkspaceRenameTestGraph");
		ASSERT_THAT(IsNotNull(FactoryObject));
		AnimationGraphAsset = CastChecked<UUAFAnimGraph>(FactoryObject);

		OldAssetPath = FSoftObjectPath(AnimationGraphAsset.Get()).ToString();
		StateFiles.AddUnique(StateFileForAsset(OldAssetPath));
		IFileManager::Get().Delete(*StateFiles.Last(), false, false, true);

		OpenEditor();
	}

	void OpenEditor()
	{
		ASSERT_THAT(IsTrue(AnimationGraphAsset.IsValid()));
		ASSERT_THAT(IsTrue(AssetEditorSubsystem->OpenEditorForAsset(AnimationGraphAsset.Get())));
		WorkspaceEditor = static_cast<UE::Workspace::IWorkspaceEditor*>(AssetEditorSubsystem->FindEditorForAsset(AnimationGraphAsset.Get(), false));
		ASSERT_THAT(IsNotNull(WorkspaceEditor));
	}

	bool IsDocumentFocused() const
	{
		return WorkspaceEditor && WorkspaceEditor->GetFocusedWorkspaceDocument().GetObject() != nullptr;
	}

	// The asset tools move the object into its new package and notify the registry, which raises the rename event the
	// editor listens to; the test does the two steps itself so that no package is saved. The asset tools also rewrite
	// soft references in saved packages, which a workspace built in the transient package never is: the editor keeps
	// its own entries current
	void RenameAsset(const TCHAR* InNewName)
	{
		ASSERT_THAT(IsTrue(AnimationGraphAsset.IsValid()));
		UPackage* NewPackage = CreatePackage(nullptr);
		ASSERT_THAT(IsNotNull(NewPackage));
		ASSERT_THAT(IsTrue(AnimationGraphAsset->Rename(InNewName, NewPackage, REN_DontCreateRedirectors | REN_NonTransactional)));
		NewAssetPath = FSoftObjectPath(AnimationGraphAsset.Get()).ToString();
		StateFiles.AddUnique(StateFileForAsset(NewAssetPath));

		IAssetRegistry::GetChecked().AssetRenamed(AnimationGraphAsset.Get(), OldAssetPath);
	}

	// The editor lists what the workspace's asset entries resolve to, as the outliner does; a stale entry resolves to no asset
	void AssertWorkspaceListsTheAssetAtItsNewPath()
	{
		TArray<FAssetData> Assets;
		WorkspaceEditor->GetAssets(Assets);
		ASSERT_THAT(AreEqual(1, Assets.Num()));
		ASSERT_THAT(AreEqual(NewAssetPath, Assets[0].GetSoftObjectPath().ToString()));
	}

	void AssertStateFileNamesTheNewPathOnly()
	{
		FString StateJson;
		ASSERT_THAT(IsTrue(FFileHelper::LoadFileToString(StateJson, *StateFileForAsset(NewAssetPath))));
		ASSERT_THAT(IsTrue(StateJson.Contains(TEXT("pathSegments"))));
		ASSERT_THAT(IsTrue(StateJson.Contains(NewAssetPath)));
		ASSERT_THAT(IsFalse(StateJson.Contains(OldAssetPath)));
	}
};

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS
