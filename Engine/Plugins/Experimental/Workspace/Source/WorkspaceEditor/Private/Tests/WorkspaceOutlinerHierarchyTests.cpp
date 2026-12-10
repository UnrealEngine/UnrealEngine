// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Misc/ScopeExit.h"
#include "Outliner/WorkspaceOutlinerHierarchy.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"
#include "Workspace.h"

namespace UE::Workspace::Tests
{

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWorkspaceOutlinerResolveReferredAssetDataTest, "Editor.Workspace.Outliner.ResolveReferredAssetData",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWorkspaceOutlinerResolveReferredAssetDataTest::RunTest(const FString& Parameters)
{
	using UE::Workspace::FWorkspaceOutlinerHierarchy;

	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();

	// A null reference does not resolve
	TestFalse(TEXT("A null path does not resolve"), FWorkspaceOutlinerHierarchy::ResolveReferredAssetData(FSoftObjectPath()).IsValid());

	// A new (never-saved) asset is absent from the cached AssetRegistry state, and resolves from a live snapshot
	{
		const FString PackageName = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), FName(TEXT("/Temp/WorkspaceOutlinerResolveTest"))).ToString();
		UPackage* Package = CreatePackage(*PackageName);
		UWorkspace* Workspace = NewObject<UWorkspace>(Package, FName(TEXT("ReferredWorkspace")), RF_Public | RF_Standalone | RF_Transactional);
		ON_SCOPE_EXIT
		{
			Workspace->ClearFlags(RF_Public | RF_Standalone);
			Workspace->MarkAsGarbage();
			Package->MarkAsGarbage();
		};

		const FSoftObjectPath WorkspacePath(Workspace);
		TestFalse(TEXT("A never-saved asset is not in the cached AssetRegistry state"), AssetRegistry.GetAssetByObjectPath(WorkspacePath, /*bIncludeOnlyOnDiskAssets*/true).IsValid());

		const FAssetData Resolved = FWorkspaceOutlinerHierarchy::ResolveReferredAssetData(WorkspacePath);
		TestTrue(TEXT("A never-saved asset resolves from a live snapshot"), Resolved.IsValid());
		TestEqual(TEXT("The never-saved asset resolves to its own path"), Resolved.GetSoftObjectPath(), WorkspacePath);
	}

	// A saved asset resolves from the cached AssetRegistry state while its package is clean, and from a live snapshot once it is dirty
	{
		AssetRegistry.WaitForCompletion();

		const FSoftObjectPath OnDiskPath(TEXT("/Engine/EngineResources/DefaultTexture.DefaultTexture"));
		UObject* OnDiskObject = OnDiskPath.TryLoad();
		if (!TestNotNull(TEXT("The on-disk test asset loads"), OnDiskObject))
		{
			return false;
		}

		UPackage* OnDiskPackage = OnDiskObject->GetPackage();
		const bool bWasDirty = OnDiskPackage->IsDirty();
		ON_SCOPE_EXIT
		{
			OnDiskPackage->SetDirtyFlag(bWasDirty);
		};

		const FAssetData Cached = AssetRegistry.GetAssetByObjectPath(OnDiskPath, /*bIncludeOnlyOnDiskAssets*/true);
		TestTrue(TEXT("The on-disk test asset is in the cached AssetRegistry state"), Cached.IsValid());

		OnDiskPackage->SetDirtyFlag(false);
		const FAssetData ResolvedClean = FWorkspaceOutlinerHierarchy::ResolveReferredAssetData(OnDiskPath);
		TestTrue(TEXT("A clean saved asset resolves"), ResolvedClean.IsValid());
		TestEqual(TEXT("A clean saved asset resolves to its own path"), ResolvedClean.GetSoftObjectPath(), OnDiskPath);
		TestEqual(TEXT("A clean saved asset resolves with the cached tags"), ResolvedClean.TagsAndValues.Num(), Cached.TagsAndValues.Num());

		OnDiskPackage->SetDirtyFlag(true);
		const FAssetData ResolvedDirty = FWorkspaceOutlinerHierarchy::ResolveReferredAssetData(OnDiskPath);
		const FAssetData Live = AssetRegistry.GetAssetByObjectPath(OnDiskPath);
		TestTrue(TEXT("A dirty saved asset resolves"), ResolvedDirty.IsValid());
		TestEqual(TEXT("A dirty saved asset resolves to its own path"), ResolvedDirty.GetSoftObjectPath(), OnDiskPath);
		TestEqual(TEXT("A dirty saved asset resolves with the live tags"), ResolvedDirty.TagsAndValues.Num(), Live.TagsAndValues.Num());
	}

	return true;
}

} // namespace UE::Workspace::Tests

#endif // WITH_DEV_AUTOMATION_TESTS
