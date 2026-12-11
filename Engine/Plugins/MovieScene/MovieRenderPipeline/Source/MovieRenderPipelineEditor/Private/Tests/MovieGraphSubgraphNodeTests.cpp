// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "MovieGraphEditorTestUtilities.h"

#include "Async/Async.h"
#include "AutoRTFM.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "Delegates/IDelegateInstance.h"
#include "Graph/MovieGraphConfig.h"
#include "Graph/Nodes/MovieGraphSubgraphNode.h"
#include "HAL/FileManager.h"
#include "Internationalization/Text.h"
#include "Misc/AutomationTest.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Linker.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"

namespace UE::MovieGraph::Private::Tests::Subgraph
{
namespace
{
constexpr EAutomationTestFlags SubgraphTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

/**
 * A graph asset in a package that can be saved to disk. The package has a mount point of its own, which is removed along with the saved file
 * when this is destroyed.
 */
class FSavableGraph
{
public:
	explicit FSavableGraph(const TCHAR* InAssetName)
	{
		// The package stays loaded after the test, so the mount root (and so the package name) is new each run
		const FString RunId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		MountRoot = FString::Printf(TEXT("/MovieGraphSubgraphNodeTests_%s/"), *RunId);
		MountContentDir = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("MovieGraphSubgraphNodeTests"), RunId) + TEXT("/");
		FPackageName::RegisterMountPoint(MountRoot, MountContentDir);

		const FString PackageName = MountRoot + InAssetName;
		Filename = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
		Package.Reset(CreatePackage(*PackageName));
		Graph.Reset(NewObject<UMovieGraphConfig>(Package.Get(), InAssetName, RF_Public | RF_Standalone | RF_Transactional));
	}

	~FSavableGraph()
	{
		ResetLoaders(Package.Get());
		ForEachObjectWithPackage(Package.Get(), [](UObject* Object)
		{
			Object->ClearFlags(RF_Standalone);
			return true;
		});

		IFileManager::Get().Delete(*Filename);
		IFileManager::Get().DeleteDirectory(*MountContentDir, false, true);
		FPackageName::UnRegisterMountPoint(MountRoot, MountContentDir);
	}

	UE_NONCOPYABLE(FSavableGraph)

	/** Saves the package the way a user's save does. Returns whether the package was saved. */
	bool Save() const
	{
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		return UPackage::SavePackage(Package.Get(), Graph.Get(), *Filename, SaveArgs);
	}

	UMovieGraphConfig* GetGraph() const
	{
		return Graph.Get();
	}

	/** The root that the graph's package is mounted under, with a slash at each end. */
	const FString& GetMountRoot() const
	{
		return MountRoot;
	}

private:
	FString MountRoot;
	FString MountContentDir;
	FString Filename;
	TStrongObjectPtr<UPackage> Package;
	TStrongObjectPtr<UMovieGraphConfig> Graph;
};
}

/**
 * 1) Construct a subgraph node on another thread, as the async loading thread does for the nodes of a graph that it loads
 * 2) Verify the node isn't registered for package saves on that thread, and is registered on the game thread's next tick
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphSubgraphRegistrationThreadTest, "VirtualProduction.MovieGraph.Subgraph.RegistersForSavesOnGameThread", SubgraphTestFlags);
bool FMovieGraphSubgraphRegistrationThreadTest::RunTest(const FString& Parameters)
{
	UMovieGraphSubgraphNode* SubgraphNode = nullptr;
	bool bConstructedOffGameThread = false;
	Async(EAsyncExecution::Thread, [&SubgraphNode, &bConstructedOffGameThread]()
	{
		bConstructedOffGameThread = !IsInGameThread();
		SubgraphNode = NewObject<UMovieGraphSubgraphNode>(GetTransientPackage());
	}).Wait();

	if (!TestNotNull(TEXT("The subgraph node is constructed"), SubgraphNode))
	{
		return false;
	}

	// An object that is made on another thread is kept from garbage collection until its Async flag is cleared
	ON_SCOPE_EXIT
	{
		SubgraphNode->AtomicallyClearInternalFlags(EInternalObjectFlags::Async);
	};

	TestTrue(TEXT("The subgraph node is constructed on another thread"), bConstructedOffGameThread);
	TestFalse(TEXT("The other thread doesn't register the node for package saves"), UPackage::PackageSavedWithContextEvent.IsBoundToObject(SubgraphNode));

	FTSTicker::GetCoreTicker().Tick(0.0f);
	TestTrue(TEXT("The node is registered for package saves on the game thread's next tick"), UPackage::PackageSavedWithContextEvent.IsBoundToObject(SubgraphNode));

	return true;
}

/**
 * 1) Point a subgraph node at a graph asset that doesn't exist, then save a graph asset that the node doesn't use
 * 2) Verify the save doesn't try to load the subgraph node's graph asset
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphSubgraphSaveDoesNotLoadTest, "VirtualProduction.MovieGraph.Subgraph.SaveDoesNotLoadSubgraphAsset", SubgraphTestFlags);
bool FMovieGraphSubgraphSaveDoesNotLoadTest::RunTest(const FString& Parameters)
{
	// Saving to the test's own mount point logs warnings. Errors are not suppressed, so that an error fails the test.
	SetupTest(this, /* bSuppressLogWarnings= */ true, /* bSuppressLogErrors= */ false);

	const FSavableGraph UnrelatedGraph(TEXT("UnrelatedGraph"));
	UMovieGraphConfig* ParentGraph = CreateNewMovieGraphConfig("SubgraphSaveDoesNotLoadTest_Parent");
	UMovieGraphSubgraphNode* SubgraphNode = ParentGraph ? ParentGraph->ConstructRuntimeNode<UMovieGraphSubgraphNode>() : nullptr;
	if (!UnrelatedGraph.GetGraph() || !SubgraphNode)
	{
		AddError(TEXT("Unable to create the graphs and the subgraph node."));
		return false;
	}

	// The asset doesn't exist, so nothing is loaded, but each attempt to load it is counted. Its name is new each run, so that the count
	// doesn't depend on attempts that were made before.
	const FString MissingAssetName = FString::Printf(TEXT("SubgraphNodeTestMissing_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	const FString MissingAssetPath = FString::Printf(TEXT("%s%s.%s"), *UnrelatedGraph.GetMountRoot(), *MissingAssetName, *MissingAssetName);
	int32 NumLoadAttempts = 0;
	const FDelegateHandle LoadHandle = FCoreDelegates::OnSyncLoadPackage.AddLambda([&NumLoadAttempts, &MissingAssetName] AUTORTFM_ENABLE (const FString& InPackageName)
	{
		if (InPackageName.Contains(MissingAssetName))
		{
			++NumLoadAttempts;
		}
	});
	ON_SCOPE_EXIT
	{
		FCoreDelegates::OnSyncLoadPackage.Remove(LoadHandle);
	};

	// Setting the asset updates the node's pins, which does try to load the asset
	SubgraphNode->SetSubGraphAsset(TSoftObjectPtr<UMovieGraphConfig>(FSoftObjectPath(MissingAssetPath)));
	const int32 NumLoadAttemptsBeforeSave = NumLoadAttempts;
	TestTrue(TEXT("Attempts to load the subgraph node's graph asset are counted"), NumLoadAttemptsBeforeSave > 0);

	if (!TestTrue(TEXT("The unrelated graph asset is saved"), UnrelatedGraph.Save()))
	{
		return false;
	}
	TestEqual(TEXT("Saving another asset doesn't try to load the subgraph node's graph asset"), NumLoadAttempts, NumLoadAttemptsBeforeSave);

	return true;
}

/**
 * 1) Point a subgraph node at a graph asset, add an input to that graph, then save the graph asset
 * 2) Verify the subgraph node gets a pin for the new input when the graph asset is saved, and not before
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphSubgraphSaveRefreshesPinsTest, "VirtualProduction.MovieGraph.Subgraph.SavingSubgraphAssetRefreshesPins", SubgraphTestFlags);
bool FMovieGraphSubgraphSaveRefreshesPinsTest::RunTest(const FString& Parameters)
{
	// Saving to the test's own mount point logs warnings. Errors are not suppressed, so that an error fails the test.
	SetupTest(this, /* bSuppressLogWarnings= */ true, /* bSuppressLogErrors= */ false);

	const FSavableGraph Subgraph(TEXT("SubgraphAsset"));
	UMovieGraphConfig* ParentGraph = CreateNewMovieGraphConfig("SubgraphSaveRefreshesPinsTest_Parent");
	UMovieGraphSubgraphNode* SubgraphNode = ParentGraph ? ParentGraph->ConstructRuntimeNode<UMovieGraphSubgraphNode>() : nullptr;
	if (!Subgraph.GetGraph() || !SubgraphNode)
	{
		AddError(TEXT("Unable to create the graphs and the subgraph node."));
		return false;
	}

	SubgraphNode->SetSubGraphAsset(TSoftObjectPtr<UMovieGraphConfig>(Subgraph.GetGraph()));

	const UMovieGraphInput* NewInput = Subgraph.GetGraph()->AddInput(FText::FromString(TEXT("NewInput")));
	if (!TestNotNull(TEXT("An input is added to the subgraph"), NewInput))
	{
		return false;
	}

	const FName NewInputPinName(NewInput->GetMemberName());
	TestNull(TEXT("The subgraph node has no pin for the new input before the save"), SubgraphNode->GetInputPin(NewInputPinName));

	if (!TestTrue(TEXT("The subgraph asset is saved"), Subgraph.Save()))
	{
		return false;
	}
	TestNotNull(TEXT("The subgraph node has a pin for the new input after the save"), SubgraphNode->GetInputPin(NewInputPinName));

	return true;
}

/**
 * 1) Point a subgraph node at a graph asset, add an input to that graph, then save the graph asset while the node is flagged as still loading
 * 2) Verify that save doesn't refresh the node, and a save after the flag is cleared does
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphSubgraphSaveSkipsLoadingNodeTest, "VirtualProduction.MovieGraph.Subgraph.SaveSkipsNodeThatIsStillLoading", SubgraphTestFlags);
bool FMovieGraphSubgraphSaveSkipsLoadingNodeTest::RunTest(const FString& Parameters)
{
	// Saving to the test's own mount point logs warnings. Errors are not suppressed, so that an error fails the test.
	SetupTest(this, /* bSuppressLogWarnings= */ true, /* bSuppressLogErrors= */ false);

	const FSavableGraph Subgraph(TEXT("SubgraphAsset"));
	UMovieGraphConfig* ParentGraph = CreateNewMovieGraphConfig("SubgraphSaveSkipsLoadingNodeTest_Parent");
	UMovieGraphSubgraphNode* SubgraphNode = ParentGraph ? ParentGraph->ConstructRuntimeNode<UMovieGraphSubgraphNode>() : nullptr;
	if (!Subgraph.GetGraph() || !SubgraphNode)
	{
		AddError(TEXT("Unable to create the graphs and the subgraph node."));
		return false;
	}

	SubgraphNode->SetSubGraphAsset(TSoftObjectPtr<UMovieGraphConfig>(Subgraph.GetGraph()));

	const UMovieGraphInput* NewInput = Subgraph.GetGraph()->AddInput(FText::FromString(TEXT("NewInput")));
	if (!TestNotNull(TEXT("An input is added to the subgraph"), NewInput))
	{
		return false;
	}

	const FName NewInputPinName(NewInput->GetMemberName());

	// The loader keeps this flag on a node until the node has finished loading
	SubgraphNode->SetFlags(RF_NeedPostLoad);
	const bool bSavedWhileLoading = Subgraph.Save();
	SubgraphNode->ClearFlags(RF_NeedPostLoad);

	if (!TestTrue(TEXT("The subgraph asset is saved while the node is still loading"), bSavedWhileLoading))
	{
		return false;
	}
	TestNull(TEXT("A save doesn't refresh a node that is still loading"), SubgraphNode->GetInputPin(NewInputPinName));

	if (!TestTrue(TEXT("The subgraph asset is saved again"), Subgraph.Save()))
	{
		return false;
	}
	TestNotNull(TEXT("A save refreshes the node once it has finished loading"), SubgraphNode->GetInputPin(NewInputPinName));

	return true;
}
}

#endif // WITH_DEV_AUTOMATION_TESTS
