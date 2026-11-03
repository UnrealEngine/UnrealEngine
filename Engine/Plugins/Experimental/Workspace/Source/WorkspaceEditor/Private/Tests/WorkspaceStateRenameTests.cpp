// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"
#include "GraphDocumentState.h"
#include "WorkspaceAssetRegistryInfo.h"
#include "WorkspaceDocumentState.h"
#include "WorkspaceState.h"
#include "AssetRegistry/AssetData.h"
#include "Containers/UnrealString.h"
#include "Misc/PackageName.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

// The root document export repeats the asset name as its identifier
static FWorkspaceOutlinerItemExport MakeRootExport(const FSoftObjectPath& InAssetPath)
{
	return FWorkspaceOutlinerItemExport(InAssetPath.GetAssetFName(), InAssetPath);
}

// An asset reference carries the referenced path as its identifier and the referenced root export in its data
static FWorkspaceOutlinerItemExport MakeAssetReferenceExport(const FSoftObjectPath& InReferencedAssetPath, const FWorkspaceOutlinerItemExport& InParentExport)
{
	FWorkspaceOutlinerItemExport Export(FName(InReferencedAssetPath.ToString()), InParentExport);
	Export.GetData().InitializeAs<FWorkspaceOutlinerAssetReferenceItemData>();
	FWorkspaceOutlinerAssetReferenceItemData& ReferenceData = Export.GetData().GetMutable<FWorkspaceOutlinerAssetReferenceItemData>();
	ReferenceData.ReferredObjectPath = InReferencedAssetPath;
	ReferenceData.ReferredExport = MakeRootExport(InReferencedAssetPath);
	return Export;
}

TEST_CLASS(FWorkspaceExportRemapTests, "Editor.Workspace.Export")
{
	const FSoftObjectPath OldAssetPath = FSoftObjectPath(TEXT("/Game/Tests/OldTree.OldTree"));
	const FSoftObjectPath NewAssetPath = FSoftObjectPath(TEXT("/Game/Tests/NewTree.NewTree"));
	const FSoftObjectPath ReferencedAssetPath = FSoftObjectPath(TEXT("/Game/Tests/Referenced.Referenced"));
	const FSoftObjectPath RenamedReferencedAssetPath = FSoftObjectPath(TEXT("/Game/Tests/Renamed.Renamed"));

	TEST_METHOD(RootExportFollowsRename)
	{
		FWorkspaceOutlinerItemExport Export = MakeRootExport(OldAssetPath);
		Export.RemapAssetPath(OldAssetPath, NewAssetPath);

		ASSERT_THAT(AreEqual(MakeRootExport(NewAssetPath).GetFullPath(), Export.GetFullPath()));
	}

	TEST_METHOD(SubobjectIdentifierKeepsItsName)
	{
		FWorkspaceOutlinerItemExport Export(FName("EditorData.Graph"), OldAssetPath);
		Export.RemapAssetPath(OldAssetPath, NewAssetPath);

		ASSERT_THAT(AreEqual(NewAssetPath.ToString(), Export.GetTopLevelAssetPath().ToString()));
		ASSERT_THAT(AreEqual(FString(TEXT("EditorData.Graph")), Export.GetIdentifier().ToString()));
	}

	TEST_METHOD(SubobjectSegmentKeepsItsSuffix)
	{
		FWorkspaceOutlinerItemExport Export(FName("Node"), FSoftObjectPath(TEXT("/Game/Tests/OldTree.OldTree:Sub")));
		Export.RemapAssetPath(OldAssetPath, NewAssetPath);

		ASSERT_THAT(AreEqual(FString(TEXT("/Game/Tests/NewTree.NewTree:Sub")), Export.GetTopLevelAssetPath().ToString()));
		ASSERT_THAT(AreEqual(FString(TEXT("Node")), Export.GetIdentifier().ToString()));
	}

	TEST_METHOD(UnrelatedAssetIsUntouched)
	{
		FWorkspaceOutlinerItemExport Export = MakeRootExport(ReferencedAssetPath);
		Export.RemapAssetPath(OldAssetPath, NewAssetPath);

		ASSERT_THAT(AreEqual(MakeRootExport(ReferencedAssetPath).GetFullPath(), Export.GetFullPath()));
	}

	TEST_METHOD(AssetReferenceFollowsRenameOfReferencedAsset)
	{
		FWorkspaceOutlinerItemExport Export = MakeAssetReferenceExport(ReferencedAssetPath, MakeRootExport(OldAssetPath));
		Export.RemapAssetPath(ReferencedAssetPath, RenamedReferencedAssetPath);

		const FWorkspaceOutlinerItemExport Expected = MakeAssetReferenceExport(RenamedReferencedAssetPath, MakeRootExport(OldAssetPath));
		ASSERT_THAT(AreEqual(Expected.GetFullPath(), Export.GetFullPath()));
		ASSERT_THAT(AreEqual(Expected.GetResolvedExport().GetFullPath(), Export.GetResolvedExport().GetFullPath()));
		ASSERT_THAT(AreEqual(RenamedReferencedAssetPath.ToString(), Export.GetData().Get<FWorkspaceOutlinerAssetReferenceItemData>().ReferredObjectPath.ToString()));
	}

	TEST_METHOD(RenameMatchesTheOldPathCaseInsensitively)
	{
		FWorkspaceOutlinerItemExport Export = MakeRootExport(OldAssetPath);
		Export.RemapAssetPath(FSoftObjectPath(OldAssetPath.ToString().ToLower()), NewAssetPath);

		ASSERT_THAT(AreEqual(MakeRootExport(NewAssetPath).GetFullPath(), Export.GetFullPath()));
	}
};

TEST_CLASS(FWorkspaceStateRenameTests, "Editor.Workspace.State")
{
	const FSoftObjectPath OldAssetPath = FSoftObjectPath(TEXT("/Game/Tests/OldTree.OldTree"));
	const FSoftObjectPath NewAssetPath = FSoftObjectPath(TEXT("/Game/Tests/NewTree.NewTree"));
	const FSoftObjectPath OldGraphPath = FSoftObjectPath(TEXT("/Game/Tests/OldTree.OldTree:EditorData.Graph"));
	const FSoftObjectPath NewGraphPath = FSoftObjectPath(TEXT("/Game/Tests/NewTree.NewTree:EditorData.Graph"));
	const FSoftObjectPath ReferencedAssetPath = FSoftObjectPath(TEXT("/Game/Tests/Referenced.Referenced"));
	const FSoftObjectPath RenamedReferencedAssetPath = FSoftObjectPath(TEXT("/Game/Tests/Renamed.Renamed"));

	TStrongObjectPtr<UWorkspaceState> State;

	BEFORE_EACH()
	{
		State.Reset(NewObject<UWorkspaceState>(GetTransientPackage()));

		// The shape the editor persists: a graph inside the root asset, and a document opened through an asset reference
		TInstancedStruct<FGraphDocumentState> GraphState = TInstancedStruct<FGraphDocumentState>::Make();
		GraphState.GetMutable().Object = OldGraphPath;
		GraphState.GetMutable().Export = MakeRootExport(OldAssetPath);
		State->DocumentStates.Add(GraphState);

		TInstancedStruct<FWorkspaceDocumentState> ReferenceState = TInstancedStruct<FWorkspaceDocumentState>::Make();
		ReferenceState.GetMutable().Object = ReferencedAssetPath;
		ReferenceState.GetMutable().Export = MakeAssetReferenceExport(ReferencedAssetPath, MakeRootExport(OldAssetPath));
		State->DocumentStates.Add(MoveTemp(ReferenceState));
	}

	AFTER_EACH()
	{
		State.Reset();
	}

	void Rename(const FSoftObjectPath& InFrom, const FSoftObjectPath& InTo) const
	{
		const FString PackageName = InTo.GetLongPackageName();
		const FAssetData RenamedAsset(FName(*PackageName), FName(*FPackageName::GetLongPackagePath(PackageName)), InTo.GetAssetFName(), UObject::StaticClass()->GetClassPathName());
		State->HandleAssetRenamed(RenamedAsset, InFrom.ToString());
	}

	TEST_METHOD(RenameOfRootAssetMovesObjectAndExport)
	{
		Rename(OldAssetPath, NewAssetPath);

		const FWorkspaceDocumentState& GraphState = State->DocumentStates[0].Get();
		ASSERT_THAT(AreEqual(NewGraphPath.ToString(), GraphState.Object.ToString()));
		ASSERT_THAT(AreEqual(MakeRootExport(NewAssetPath).GetFullPath(), GraphState.Export.GetFullPath()));

		const FWorkspaceDocumentState& ReferenceState = State->DocumentStates[1].Get();
		ASSERT_THAT(AreEqual(ReferencedAssetPath.ToString(), ReferenceState.Object.ToString()));
		ASSERT_THAT(AreEqual(MakeAssetReferenceExport(ReferencedAssetPath, MakeRootExport(NewAssetPath)).GetFullPath(), ReferenceState.Export.GetFullPath()));
	}

	TEST_METHOD(RenameOfReferencedAssetMovesTheReferenceOnly)
	{
		Rename(ReferencedAssetPath, RenamedReferencedAssetPath);

		const FWorkspaceDocumentState& GraphState = State->DocumentStates[0].Get();
		ASSERT_THAT(AreEqual(OldGraphPath.ToString(), GraphState.Object.ToString()));
		ASSERT_THAT(AreEqual(MakeRootExport(OldAssetPath).GetFullPath(), GraphState.Export.GetFullPath()));

		const FWorkspaceDocumentState& ReferenceState = State->DocumentStates[1].Get();
		ASSERT_THAT(AreEqual(RenamedReferencedAssetPath.ToString(), ReferenceState.Object.ToString()));

		const FWorkspaceOutlinerItemExport Expected = MakeAssetReferenceExport(RenamedReferencedAssetPath, MakeRootExport(OldAssetPath));
		ASSERT_THAT(AreEqual(Expected.GetFullPath(), ReferenceState.Export.GetFullPath()));
		ASSERT_THAT(AreEqual(Expected.GetResolvedExport().GetFullPath(), ReferenceState.Export.GetResolvedExport().GetFullPath()));
		ASSERT_THAT(AreEqual(RenamedReferencedAssetPath.ToString(), ReferenceState.Export.GetData().Get<FWorkspaceOutlinerAssetReferenceItemData>().ReferredObjectPath.ToString()));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
