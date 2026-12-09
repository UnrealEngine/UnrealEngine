// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGComponentLite.h"
#include "PCGEditor.h"
#include "PCGGraph.h"
#include "Grid/PCGPartitionActor.h"
#include "Graph/PCGStackContext.h"
#include "Widgets/SPCGEditorGraphDebugObjectTree.h"

#include "GameFramework/Actor.h"
#include "Editor.h"
#include "Misc/AutomationTest.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/UnrealType.h"
#include "Widgets/Views/STreeView.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGPartitionDebugSelectionTest, "Plugins.PCG.ComponentPartition.Editor.RestoreLiteLocalSelection", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPCGPartitionDebugSelectionTest::RunTest(const FString& Parameters)
{
	UPCGGraph* Graph = NewObject<UPCGGraph>();
	UPCGComponentLite* Original = NewObject<UPCGComponentLite>(NewObject<AActor>());
	UPCGComponentLite* OtherOriginal = NewObject<UPCGComponentLite>(NewObject<AActor>());
	APCGPartitionActor* PartitionActor = NewObject<APCGPartitionActor>();
	FUInt32Property* GridSizeProperty = FindFProperty<FUInt32Property>(APCGPartitionActor::StaticClass(), "PCGGridSize");
	UTEST_NOT_NULL("Partition grid size", GridSizeProperty);
	GridSizeProperty->SetPropertyValue_InContainer(PartitionActor, 25600);
	FMapProperty* RecordsProperty = FindFProperty<FMapProperty>(APCGPartitionActor::StaticClass(), "LocalToOriginalBase");
	UTEST_NOT_NULL("Local records", RecordsProperty);
	using FRecords = TMap<TObjectPtr<UPCGComponentBase>, TSoftObjectPtr<UPCGComponentBase>>;
	FRecords& Records = *RecordsProperty->ContainerPtrToValuePtr<FRecords>(PartitionActor);
	auto MakeLocal = [PartitionActor, &Records](UPCGComponentLite* InOriginal, uint32 InGridSize)
	{
		UPCGComponentLite* Local = NewObject<UPCGComponentLite>(PartitionActor);
		Local->MarkAsLocalComponent();
		Local->SetGenerationGridSize(InGridSize);
		Records.Add(Local, InOriginal);
		return Local;
	};
	auto MakeItem = [Graph](UPCGComponentLite* Local)
	{
		FPCGStack Stack;
		Stack.PushFrame(Local);
		Stack.PushFrame(Graph);
		return MakeShared<FPCGEditorGraphDebugObjectItem_PCGSource>(Local, Graph, Stack, true, false, true);
	};
	const TSharedRef<FPCGEditor> Editor = MakeShared<FPCGEditor>();
	// The toolkit destructor unregisters even when no editor tabs were initialized.
	GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->NotifyAssetOpened(Graph, &Editor.Get());
	const TSharedRef<SPCGEditorGraphDebugObjectTree> Tree = SNew(SPCGEditorGraphDebugObjectTree, Editor);
	UPCGComponentLite* OldLocal = MakeLocal(Original, 25600);
	const FPCGEditorGraphDebugObjectItemPtr OldItem = MakeItem(OldLocal);
	Tree->AllGraphItems = { OldItem };
	Tree->RootItems = { OldItem };
	Tree->OnSelectionChanged(OldItem, ESelectInfo::Direct);
	UTEST_TRUE("Selection remembers Lite original", Tree->SelectedOriginalSource.Get() == Original);
	UTEST_EQUAL("Selection remembers local grid", Tree->SelectedGridSize, 25600u);
	UTEST_TRUE("Selection remembers cell", Tree->SelectedGridCoord == PartitionActor->GetGridCoord());
	const FPCGStack SavedStack = Tree->SelectedStack;

	UPCGComponentLite* Replacement = MakeLocal(Original, 25600);
	const FPCGEditorGraphDebugObjectItemPtr ReplacementItem = MakeItem(Replacement);
	const FPCGEditorGraphDebugObjectItemPtr OtherOriginalItem = MakeItem(MakeLocal(OtherOriginal, 25600));
	const FPCGEditorGraphDebugObjectItemPtr OtherGridItem = MakeItem(MakeLocal(Original, 12800));
	Records.Remove(OldLocal);
	Tree->AllGraphItems = { OtherOriginalItem, OtherGridItem, ReplacementItem };
	Tree->RootItems = Tree->AllGraphItems;
	Tree->RestoreTreeState();
	UTEST_TRUE("Recreated local selected by original and grid", Tree->DebugObjectTreeView->IsItemSelected(ReplacementItem));
	UTEST_FALSE("Other original not selected", Tree->DebugObjectTreeView->IsItemSelected(OtherOriginalItem));
	UTEST_FALSE("Other grid not selected", Tree->DebugObjectTreeView->IsItemSelected(OtherGridItem));

	Tree->DebugObjectTreeView->ClearSelection();
	Tree->SelectedStack = SavedStack;
	Tree->SelectedGraph = Graph;
	Tree->SelectedGridSize = 25600;
	Tree->SelectedGridCoord = PartitionActor->GetGridCoord();
	Tree->SelectedOriginalSource.Reset();
	Tree->RestoreTreeState();
	UTEST_EQUAL("Missing original cannot fuzzy-match a local", Tree->DebugObjectTreeView->GetNumItemsSelected(), 0);
	return true;
}
