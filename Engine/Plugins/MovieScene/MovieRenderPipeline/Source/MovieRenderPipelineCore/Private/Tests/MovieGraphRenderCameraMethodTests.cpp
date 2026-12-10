// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Graph/MovieGraphFilenameResolveParams.h"
#include "Graph/MovieGraphRenderDataIdentifier.h"
#include "Graph/Nodes/MovieGraphCameraNode.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace UE::MovieGraph::Private::Tests::RenderCameraMethod
{
	constexpr EAutomationTestFlags RenderCameraMethodTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	UMovieGraphCameraSettingNode* MakeCameraNode()
	{
		return NewObject<UMovieGraphCameraSettingNode>(GetTransientPackage());
	}

	void SetDeprecatedRenderAllCameras(UMovieGraphCameraSettingNode* InNode, const bool bInOverride, const bool bInValue)
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		InNode->bOverride_bRenderAllCameras = bInOverride;
		InNode->bRenderAllCameras = bInValue;
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	bool IsDeprecatedRenderAllCamerasCleared(const UMovieGraphCameraSettingNode* InNode)
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		return !InNode->bOverride_bRenderAllCameras && !InNode->bRenderAllCameras;
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphRenderCameraMethodMigrationTest, "VirtualProduction.MovieGraph.RenderCameraMethod.DeprecatedRenderAllCameras",
	UE::MovieGraph::Private::Tests::RenderCameraMethod::RenderCameraMethodTestFlags);

bool FMovieGraphRenderCameraMethodMigrationTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::Private::Tests::RenderCameraMethod;

	// Loading and pasting move both deprecated properties at once, and clear them.
	{
		UMovieGraphCameraSettingNode* Node = MakeCameraNode();
		Node->RenderCameraMethod = EMovieGraphRenderCameraMethod::AllCameras;
		SetDeprecatedRenderAllCameras(Node, true, false);
		Node->PostEditImport();
		TestEqual(TEXT("Pasted overridden false: Default"), Node->RenderCameraMethod, EMovieGraphRenderCameraMethod::Default);
		TestTrue(TEXT("Pasted overridden false: the override moves, so Default still overrides upstream nodes"), static_cast<bool>(Node->bOverride_RenderCameraMethod));
		TestTrue(TEXT("Pasted overridden false: the deprecated properties are cleared"), IsDeprecatedRenderAllCamerasCleared(Node));
	}
	{
		UMovieGraphCameraSettingNode* Node = MakeCameraNode();
		SetDeprecatedRenderAllCameras(Node, false, true);
		Node->PostEditImport();
		TestEqual(TEXT("Pasted not overridden true: the value moves"), Node->RenderCameraMethod, EMovieGraphRenderCameraMethod::AllCameras);
		TestFalse(TEXT("Pasted not overridden true: still not overridden"), static_cast<bool>(Node->bOverride_RenderCameraMethod));
		TestTrue(TEXT("Pasted not overridden true: the deprecated properties are cleared"), IsDeprecatedRenderAllCamerasCleared(Node));
	}
	{
		// A value without its override had no effect, so it doesn't replace an overridden Render Camera Method.
		UMovieGraphCameraSettingNode* Node = MakeCameraNode();
		Node->bOverride_RenderCameraMethod = true;
		SetDeprecatedRenderAllCameras(Node, false, true);
		Node->PostEditImport();
		TestEqual(TEXT("Pasted not overridden true, over an overridden method: the method is kept"), Node->RenderCameraMethod, EMovieGraphRenderCameraMethod::Default);
		TestTrue(TEXT("Pasted not overridden true, over an overridden method: the deprecated properties are cleared"), IsDeprecatedRenderAllCamerasCleared(Node));
	}

	{
		// Values that are set on a loaded node (eg, by a script) are ignored: they're cleared before the node is merged.
		UMovieGraphCameraSettingNode* Node = MakeCameraNode();
		SetDeprecatedRenderAllCameras(Node, true, true);
		Node->PrepareForEvaluation();
		TestEqual(TEXT("Script values: the node's method is left alone"), Node->RenderCameraMethod, EMovieGraphRenderCameraMethod::Default);
		TestFalse(TEXT("Script values: the node's override is left alone"), static_cast<bool>(Node->bOverride_RenderCameraMethod));
		TestTrue(TEXT("Script values: the deprecated properties are cleared"), IsDeprecatedRenderAllCamerasCleared(Node));
	}
	{
		// The class default object keeps its defaults.
		UMovieGraphCameraSettingNode* DefaultNode = GetMutableDefault<UMovieGraphCameraSettingNode>();
		TestEqual(TEXT("The default method is Default"), DefaultNode->RenderCameraMethod, EMovieGraphRenderCameraMethod::Default);
		TestFalse(TEXT("The default method isn't overridden"), static_cast<bool>(DefaultNode->bOverride_RenderCameraMethod));
	}

	{
		// The migration that runs after merging (for a connected pin) also never replaces Collection, nor activates it.
		UMovieGraphCameraSettingNode* Node = MakeCameraNode();
		Node->RenderCameraMethod = EMovieGraphRenderCameraMethod::Collection;
		SetDeprecatedRenderAllCameras(Node, true, true);
		Node->PostEditImport();
		TestEqual(TEXT("Migrated: Collection is kept"), Node->RenderCameraMethod, EMovieGraphRenderCameraMethod::Collection);
		TestFalse(TEXT("Migrated: a Collection that isn't overridden stays that way"), static_cast<bool>(Node->bOverride_RenderCameraMethod));
		TestTrue(TEXT("Migrated: cleared"), IsDeprecatedRenderAllCamerasCleared(Node));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphRenderCameraMethodCollectionsTest, "VirtualProduction.MovieGraph.RenderCameraMethod.CollectionsAndMetadata",
	UE::MovieGraph::Private::Tests::RenderCameraMethod::RenderCameraMethodTestFlags);

bool FMovieGraphRenderCameraMethodCollectionsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::Private::Tests::RenderCameraMethod;

	UMovieGraphCameraSettingNode* Node = MakeCameraNode();
	TestFalse(TEXT("Default doesn't use sidecar cameras"), Node->UsesSidecarCameras());
	Node->RenderCameraMethod = EMovieGraphRenderCameraMethod::AllCameras;
	TestTrue(TEXT("All Cameras uses sidecar cameras"), Node->UsesSidecarCameras());
	Node->RenderCameraMethod = EMovieGraphRenderCameraMethod::Collection;
	TestFalse(TEXT("Collection doesn't use sidecar cameras (the renderer renders the collections' cameras)"), Node->UsesSidecarCameras());

	TestTrue(TEXT("No collections by default"), Node->GetRenderCameraCollections().IsEmpty());
	Node->AddRenderCameraCollection(TEXT("Heroes"));
	Node->AddRenderCameraCollection(TEXT("Wides"));
	Node->AddRenderCameraCollection(TEXT("Heroes"));
	Node->AddRenderCameraCollection(NAME_None);
	TestEqual(TEXT("Collections are added once each, in order, and None is ignored"), Node->GetRenderCameraCollections(), TArray<FName>({ TEXT("Heroes"), TEXT("Wides") }));

	// The override flags are private; they're read through reflection, the way graph flattening reads them. They're set just before the node is
	// merged, so PrepareForEvaluation() is called first.
	const FBoolProperty* CollectionsOverride = FindFProperty<FBoolProperty>(UMovieGraphCameraSettingNode::StaticClass(), TEXT("bOverride_RenderCameraCollections"));
	const FBoolProperty* DisabledCollectionsOverride = FindFProperty<FBoolProperty>(UMovieGraphCameraSettingNode::StaticClass(), TEXT("bOverride_DisabledRenderCameraCollections"));
	TestNotNull(TEXT("The collections have an override flag"), CollectionsOverride);
	TestNotNull(TEXT("The disabled collections have an override flag"), DisabledCollectionsOverride);
	auto AreCollectionsMerged = [this, Node, CollectionsOverride, DisabledCollectionsOverride]()
	{
		Node->PrepareForEvaluation();
		if (!CollectionsOverride || !DisabledCollectionsOverride)
		{
			return false;
		}

		const bool bCollectionsMerged = CollectionsOverride->GetPropertyValue_InContainer(Node);
		TestEqual(TEXT("The disabled collections are merged with the collections"), DisabledCollectionsOverride->GetPropertyValue_InContainer(Node), bCollectionsMerged);
		return bCollectionsMerged;
	};

	Node->bOverride_RenderCameraMethod = false;
	TestFalse(TEXT("Collection that isn't overridden: the collections don't replace upstream collections"), AreCollectionsMerged());
	Node->bOverride_RenderCameraMethod = true;
	TestTrue(TEXT("Overridden to Collection: the collections replace upstream collections"), AreCollectionsMerged());
	Node->RenderCameraMethod = EMovieGraphRenderCameraMethod::AllCameras;
	TestFalse(TEXT("Overridden to All Cameras: the collections don't replace upstream collections"), AreCollectionsMerged());
	Node->RenderCameraMethod = EMovieGraphRenderCameraMethod::Collection;

	// Gets the collections that the node writes to metadata, if any.
	auto GetCollectionsMetadata = [Node]() -> TOptional<FString>
	{
		FMovieGraphResolveArgs FormatArgs;
		Node->GetFormatResolveArgs(FormatArgs, FMovieGraphRenderDataIdentifier());
		const FString* Metadata = FormatArgs.FileMetadata.Find(TEXT("unreal/camera/renderCameraCollections"));
		return Metadata ? TOptional<FString>(*Metadata) : TOptional<FString>();
	};

	// Enable/disable.
	TestTrue(TEXT("Collections are enabled when added"), Node->IsRenderCameraCollectionEnabled(TEXT("Heroes")) && Node->IsRenderCameraCollectionEnabled(TEXT("Wides")));
	Node->SetRenderCameraCollectionEnabled(TEXT("Heroes"), false);
	TestFalse(TEXT("A collection can be disabled"), Node->IsRenderCameraCollectionEnabled(TEXT("Heroes")));
	TestEqual(TEXT("A disabled collection stays on the node"), Node->GetRenderCameraCollections(), TArray<FName>({ TEXT("Heroes"), TEXT("Wides") }));
	TestEqual(TEXT("Only enabled collections are used"), Node->GetEnabledRenderCameraCollections(), TArray<FName>({ TEXT("Wides") }));
	TestTrue(TEXT("Disabled collections aren't written to metadata"), (GetCollectionsMetadata().Get(FString()) == TEXT("Wides")));
	Node->SetRenderCameraCollectionEnabled(TEXT("Heroes"), true);
	TestTrue(TEXT("A collection can be enabled again"), Node->IsRenderCameraCollectionEnabled(TEXT("Heroes")));
	Node->SetRenderCameraCollectionEnabled(TEXT("Heroes"), false);

	TestFalse(TEXT("Removing a missing collection fails"), Node->RemoveRenderCameraCollection(TEXT("Missing")));
	TestTrue(TEXT("Removing a collection succeeds"), Node->RemoveRenderCameraCollection(TEXT("Heroes")));
	TestEqual(TEXT("The other collection remains"), Node->GetRenderCameraCollections(), TArray<FName>({ TEXT("Wides") }));

	TestTrue(TEXT("Collection: the collections are written to metadata"), (GetCollectionsMetadata().Get(FString()) == TEXT("Wides")));

	Node->RenderCameraMethod = EMovieGraphRenderCameraMethod::AllCameras;
	TestFalse(TEXT("All Cameras: no collections metadata"), GetCollectionsMetadata().IsSet());

	TestTrue(TEXT("Removing the last collection succeeds"), Node->RemoveRenderCameraCollection(TEXT("Wides")));
	Node->RenderCameraMethod = EMovieGraphRenderCameraMethod::Collection;
	TestFalse(TEXT("Overridden to Collection without collections: upstream collections aren't replaced"), AreCollectionsMerged());

	// Disabling a collection that isn't on the node does nothing, so it's enabled when it's added later.
	Node->SetRenderCameraCollectionEnabled(TEXT("Closeups"), false);
	Node->AddRenderCameraCollection(TEXT("Closeups"));
	TestTrue(TEXT("A collection disabled before it was added is enabled"), Node->IsRenderCameraCollectionEnabled(TEXT("Closeups")));
	Node->RemoveRenderCameraCollection(TEXT("Closeups"));

	TArray<FName> MissingCollectionNames;
	Node->AddRenderCameraCollection(TEXT("Heroes"));
	TestTrue(TEXT("A removed collection is enabled when it's added again"), Node->IsRenderCameraCollectionEnabled(TEXT("Heroes")));
	TestTrue(TEXT("Without an evaluated graph, no collections are found"), Node->FindRenderCameraCollections(nullptr, &MissingCollectionNames).IsEmpty());
	TestEqual(TEXT("Without an evaluated graph, every collection is missing"), MissingCollectionNames, TArray<FName>({ TEXT("Heroes") }));

	MissingCollectionNames.Reset();
	Node->SetRenderCameraCollectionEnabled(TEXT("Heroes"), false);
	Node->FindRenderCameraCollections(nullptr, &MissingCollectionNames);
	TestTrue(TEXT("Disabled collections are never missing"), MissingCollectionNames.IsEmpty());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
