// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Build/CameraAssetAssembleUtils.h"
#include "Core/CameraAsset.h"
#include "Core/CameraRigAsset.h"
#include "Core/CameraRigProxyAsset.h"
#include "Directors/BlueprintCameraDirector.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "Engine/DataTable.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "K2Node_CallFunction.h"
#include "Kismet/DataTableFunctionLibrary.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Nodes/Common/CameraRigCameraNode.h"
#include "Nodes/Common/OffsetCameraNode.h"
#include "Tests/GameplayCamerasEditorTestObjects.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectHash.h"

namespace UE::Cameras::Test
{

/** Rig usage tag values, as sets of package names. */
struct FRigUsageTagValues
{
	TSet<FString> UsedCameraRigs;
	TSet<FString> UsedCameraRigProxies;
	FString NumUsedCameraRigs;
	FString NumUsedCameraRigProxies;

	bool operator==(const FRigUsageTagValues& Other) const
	{
		return UsedCameraRigs.Num() == Other.UsedCameraRigs.Num()
			&& UsedCameraRigs.Includes(Other.UsedCameraRigs)
			&& UsedCameraRigProxies.Num() == Other.UsedCameraRigProxies.Num()
			&& UsedCameraRigProxies.Includes(Other.UsedCameraRigProxies)
			&& NumUsedCameraRigs == Other.NumUsedCameraRigs
			&& NumUsedCameraRigProxies == Other.NumUsedCameraRigProxies;
	}

	static FRigUsageTagValues FromContext(FAssetRegistryTagsContext Context)
	{
		auto GetTagValue = [&Context](FName TagName)
		{
			const UObject::FAssetRegistryTag* Tag = Context.FindTag(TagName);
			return Tag ? Tag->Value : FString();
		};
		auto ParsePackageNames = [](const FString& TagValue)
		{
			TArray<FString> PackageNames;
			TagValue.ParseIntoArrayLines(PackageNames);
			TSet<FString> PackageNameSet;
			PackageNameSet.Append(PackageNames);
			return PackageNameSet;
		};

		FRigUsageTagValues Values;
		Values.UsedCameraRigs = ParsePackageNames(GetTagValue("UsedCameraRigs"));
		Values.UsedCameraRigProxies = ParsePackageNames(GetTagValue("UsedCameraRigProxies"));
		Values.NumUsedCameraRigs = GetTagValue("NumUsedCameraRigs");
		Values.NumUsedCameraRigProxies = GetTagValue("NumUsedCameraRigProxies");
		return Values;
	}
};

/**
 * A camera asset with a Blueprint camera director whose evaluator graph references camera rigs in all the
 * ways rig usage gathering supports, plus an unrelated actor Blueprint like the one in UE-405923.
 * Every asset is in its own in-memory package, so the reference finder's package distances apply.
 */
struct FBlueprintCameraDirectorTestAssets
{
	UCameraAsset* Camera = nullptr;
	UEdGraph* EvaluatorGraph = nullptr;

	UCameraRigAsset* DirectRig = nullptr;
	UCameraRigAsset* PrefabUserRig = nullptr;
	UCameraRigAsset* PrefabRig = nullptr;
	UCameraRigAsset* DataTableRig = nullptr;
	UCameraRigAsset* TableRig = nullptr;
	UCameraRigProxyAsset* DirectProxy = nullptr;
	UCameraRigProxyAsset* TableProxy = nullptr;

	/** Tracker in the director's own evaluator graph (distance 0 from the reference finder's root). */
	UK2Node_SerializeTrackerTest* EvaluatorTrackerNode = nullptr;
	/** Tracker in an unrelated actor Blueprint that the evaluator graph only references by class. */
	UK2Node_SerializeTrackerTest* UnrelatedActorTrackerNode = nullptr;

	TArray<UPackage*> Packages;

	FBlueprintCameraDirectorTestAssets()
	{
		MakeCameraRigsAndProxies();
		UDataTable* DataTable = MakeDataTable();
		UBlueprint* UnrelatedActorBlueprint = MakeUnrelatedActorBlueprint();
		UBlueprint* EvaluatorBlueprint = MakeEvaluatorBlueprint(DataTable, UnrelatedActorBlueprint);
		MakeCamera(EvaluatorBlueprint);
	}

	void MakeCameraRigsAndProxies()
	{
		DirectRig = MakeCameraRig(TEXT("DirectRig"));
		PrefabRig = MakeCameraRig(TEXT("PrefabRig"));
		PrefabUserRig = FCameraRigAssetAssembler(TEXT("PrefabUserRig"), MakePackage(TEXT("PrefabUserRig")))
			.MakeRootNode<UCameraRigCameraNode>()
				.Setup([this](UCameraRigCameraNode* Node)
					{
						Node->CameraRigReference.SetCameraRig(PrefabRig);
					})
				.Done()
			.Get();
		MarkAsAsset(PrefabUserRig);
		TableRig = MakeCameraRig(TEXT("TableRig"));
		DirectProxy = NewObject<UCameraRigProxyAsset>(MakePackage(TEXT("DirectProxy")), "DirectProxy");
		MarkAsAsset(DirectProxy);
		TableProxy = NewObject<UCameraRigProxyAsset>(MakePackage(TEXT("TableProxy")), "TableProxy");
		MarkAsAsset(TableProxy);
	}

	UDataTable* MakeDataTable()
	{
		UPackage* DataTablePackage = MakePackage(TEXT("DataTable"));
		DataTableRig = MakeCameraRig(TEXT("DataTableRig"), DataTablePackage);
		UDataTable* DataTable = NewObject<UDataTable>(DataTablePackage, "DataTable");
		MarkAsAsset(DataTable);
		DataTable->RowStruct = FCameraRigTestTableRow::StaticStruct();
		FCameraRigTestTableRow DataTableRow;
		DataTableRow.CameraRig = DataTableRig;
		DataTable->AddRow("Row", DataTableRow);
		return DataTable;
	}

	UBlueprint* MakeUnrelatedActorBlueprint()
	{
		UBlueprint* UnrelatedActorBlueprint = FKismetEditorUtilities::CreateBlueprint(
				AActor::StaticClass(), MakePackage(TEXT("BP_UnrelatedActor")), "BP_UnrelatedActor", BPTYPE_Normal);
		UnrelatedActorTrackerNode = AddTrackerNode(FBlueprintEditorUtils::FindEventGraph(UnrelatedActorBlueprint));
		return UnrelatedActorBlueprint;
	}

	UBlueprint* MakeEvaluatorBlueprint(UDataTable* DataTable, UBlueprint* UnrelatedActorBlueprint)
	{
		UBlueprint* EvaluatorBlueprint = FKismetEditorUtilities::CreateBlueprint(
				UBlueprintCameraDirectorEvaluator::StaticClass(), MakePackage(TEXT("BP_Evaluator")), "BP_Evaluator", BPTYPE_Normal);
		EvaluatorGraph = FBlueprintEditorUtils::FindEventGraph(EvaluatorBlueprint);
		AddActivateCameraRigNode(DirectRig);
		AddActivateCameraRigNode(PrefabUserRig);
		AddCallFunctionNode(
				UBlueprintCameraDirectorEvaluator::StaticClass(),
				GET_FUNCTION_NAME_CHECKED(UBlueprintCameraDirectorEvaluator, ActivateCameraRigViaProxy),
				"CameraRigProxy",
				DirectProxy);
		AddCallFunctionNode(
				UDataTableFunctionLibrary::StaticClass(),
				GET_FUNCTION_NAME_CHECKED(UDataTableFunctionLibrary, GetDataTableRowNames),
				"Table",
				DataTable);
		// Like FindEvaluationContextOwnerActor set to the actor class in UE-405923.
		AddCallFunctionNode(
				UBlueprintCameraDirectorEvaluator::StaticClass(),
				GET_FUNCTION_NAME_CHECKED(UBlueprintCameraDirectorEvaluator, FindEvaluationContextOwnerActor),
				"ActorClass",
				UnrelatedActorBlueprint->GeneratedClass);
		EvaluatorTrackerNode = AddTrackerNode(EvaluatorGraph);
		return EvaluatorBlueprint;
	}

	void MakeCamera(UBlueprint* EvaluatorBlueprint)
	{
		Camera = FCameraAssetAssembler(MakePackage(TEXT("Camera")))
			.MakeDirector<UBlueprintCameraDirector>()
				.Setup([this, EvaluatorBlueprint](UBlueprintCameraDirector* Director)
					{
						Director->CameraDirectorEvaluatorClass = EvaluatorBlueprint->GeneratedClass;
						FCameraRigProxyRedirectTableEntry& Entry = Director->CameraRigProxyRedirectTable.Entries.AddDefaulted_GetRef();
						Entry.CameraRigProxy = TableProxy;
						Entry.CameraRig = TableRig;
					})
				.Done()
			.Get();
		MarkAsAsset(Camera);
	}

	~FBlueprintCameraDirectorTestAssets()
	{
		for (UPackage* Package : Packages)
		{
			ForEachObjectWithPackage(Package, [](UObject* Object)
				{
					Object->ClearFlags(RF_Public | RF_Standalone);
					return true;
				});
			Package->MarkAsGarbage();
		}
	}

	UPackage* MakePackage(const TCHAR* AssetName)
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/GameplayCamerasTests/%s_%s"), AssetName, *FGuid::NewGuid().ToString()));
		Packages.Add(Package);
		return Package;
	}

	/** Gives an object the flags of a saved asset, so that other packages can reference it. */
	static void MarkAsAsset(UObject* Asset)
	{
		Asset->SetFlags(RF_Public | RF_Standalone);
	}

	UCameraRigAsset* MakeCameraRig(const TCHAR* Name, UPackage* Package = nullptr)
	{
		UCameraRigAsset* CameraRig = FCameraRigAssetAssembler(Name, Package ? Package : MakePackage(Name))
			.MakeRootNode<UOffsetCameraNode>()
				.Done()
			.Get();
		MarkAsAsset(CameraRig);
		return CameraRig;
	}

	void AddActivateCameraRigNode(UCameraRigAsset* CameraRig)
	{
		AddCallFunctionNode(
				UBlueprintCameraDirectorEvaluator::StaticClass(),
				GET_FUNCTION_NAME_CHECKED(UBlueprintCameraDirectorEvaluator, ActivateCameraRig),
				"CameraRig",
				CameraRig);
	}

	void AddCallFunctionNode(UClass* FunctionClass, FName FunctionName, FName PinName, UObject* PinDefaultObject)
	{
		FGraphNodeCreator<UK2Node_CallFunction> NodeCreator(*EvaluatorGraph);
		UK2Node_CallFunction* Node = NodeCreator.CreateNode();
		Node->SetFromFunction(FunctionClass->FindFunctionByName(FunctionName));
		NodeCreator.Finalize();
		Node->FindPinChecked(PinName)->DefaultObject = PinDefaultObject;
	}

	static UK2Node_SerializeTrackerTest* AddTrackerNode(UEdGraph* Graph)
	{
		FGraphNodeCreator<UK2Node_SerializeTrackerTest> NodeCreator(*Graph);
		UK2Node_SerializeTrackerTest* Node = NodeCreator.CreateNode();
		NodeCreator.Finalize();
		return Node;
	}

	FRigUsageTagValues GetLiveRigUsageTags() const
	{
		FAssetRegistryTagsContextData TagsContextData(Camera, EAssetRegistryTagsCaller::Uncategorized);
		FAssetRegistryTagsContext TagsContext(TagsContextData);
		// UCameraAsset's override is protected, so go through UObject like the asset registry does.
		static_cast<const UObject*>(Camera)->GetAssetRegistryTags(TagsContext);
		return FRigUsageTagValues::FromContext(TagsContext);
	}

	/** Saves the camera asset's package to a temporary file and returns the rig usage tags written by that save. */
	bool SaveCamera(FRigUsageTagValues& OutSavedTags) const
	{
		FDelegateHandle TagsHandle = UObject::FAssetRegistryTag::OnGetExtraObjectTagsWithContext.AddLambda(
				[this, &OutSavedTags](FAssetRegistryTagsContext Context)
				{
					if (Context.IsSaving() && Context.GetObject() == Camera)
					{
						OutSavedTags = FRigUsageTagValues::FromContext(Context);
					}
				});

		UPackage* Package = Camera->GetPackage();
		const FString Filename = FPaths::Combine(
				FPaths::AutomationTransientDir(),
				FPackageName::GetShortName(Package) + FPackageName::GetAssetPackageExtension());
		ON_SCOPE_EXIT
		{
			UObject::FAssetRegistryTag::OnGetExtraObjectTagsWithContext.Remove(TagsHandle);
			IFileManager::Get().Delete(*Filename);
		};

		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		SaveArgs.SaveFlags = SAVE_NoError;
		return UPackage::SavePackage(Package, Camera, *Filename, SaveArgs);
	}

	/** Resets the tracker nodes, so that the next checks only cover what happens after this call. */
	void ResetTrackerNodes()
	{
		for (UK2Node_SerializeTrackerTest* TrackerNode : { EvaluatorTrackerNode, UnrelatedActorTrackerNode })
		{
			TrackerNode->bSerializedByReferenceCollector = false;
			TrackerNode->bSerializedByReferenceCollectorWhileSavingPackage = false;
		}
	}

	/**
	 * Checks that rig usage gathering visited both tracker nodes, but not while a package was being saved.
	 * UK2Node::Serialize finds objects when a saving reference collector visits it, which is fatal during a package save.
	 */
	void TestTrackerNodes(FAutomationTestBase& Test) const
	{
		Test.TestTrue(TEXT("EvaluatorTrackerNodeVisited"), EvaluatorTrackerNode->bSerializedByReferenceCollector);
		Test.TestFalse(TEXT("EvaluatorTrackerNodeSerializedWhileSaving"), EvaluatorTrackerNode->bSerializedByReferenceCollectorWhileSavingPackage);
		Test.TestTrue(TEXT("UnrelatedActorTrackerNodeVisited"), UnrelatedActorTrackerNode->bSerializedByReferenceCollector);
		Test.TestFalse(TEXT("UnrelatedActorTrackerNodeSerializedWhileSaving"), UnrelatedActorTrackerNode->bSerializedByReferenceCollectorWhileSavingPackage);
	}

	static FString GetPackageName(const UObject* Object)
	{
		return Object->GetPackage()->GetName();
	}
};

}  // namespace UE::Cameras::Test

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCameraDirectorBlueprintSaveRigUsageTest, "System.Engine.GameplayCameras.CameraDirector.BlueprintSaveRigUsage", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCameraDirectorBlueprintSaveRigUsageTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cameras::Test;

	using FAssets = FBlueprintCameraDirectorTestAssets;
	FAssets Assets;

	const FRigUsageTagValues LiveTags = Assets.GetLiveRigUsageTags();
	const TSet<FString> ExpectedCameraRigs {
		FAssets::GetPackageName(Assets.DirectRig),
		FAssets::GetPackageName(Assets.PrefabUserRig),
		FAssets::GetPackageName(Assets.DataTableRig),
		FAssets::GetPackageName(Assets.TableRig) };
	const TSet<FString> ExpectedCameraRigProxies {
		FAssets::GetPackageName(Assets.DirectProxy),
		FAssets::GetPackageName(Assets.TableProxy) };
	UTEST_TRUE(TEXT("LiveUsedCameraRigs"), LiveTags.UsedCameraRigs.Num() == ExpectedCameraRigs.Num() && LiveTags.UsedCameraRigs.Includes(ExpectedCameraRigs));
	UTEST_EQUAL(TEXT("LiveNumUsedCameraRigs"), LiveTags.NumUsedCameraRigs, FString(TEXT("4")));
	UTEST_FALSE(TEXT("LivePrefabRigExcluded"), LiveTags.UsedCameraRigs.Contains(FAssets::GetPackageName(Assets.PrefabRig)));
	UTEST_TRUE(TEXT("LiveUsedCameraRigProxies"), LiveTags.UsedCameraRigProxies.Num() == ExpectedCameraRigProxies.Num() && LiveTags.UsedCameraRigProxies.Includes(ExpectedCameraRigProxies));
	UTEST_EQUAL(TEXT("LiveNumUsedCameraRigProxies"), LiveTags.NumUsedCameraRigProxies, FString(TEXT("2")));

	Assets.ResetTrackerNodes();

	FRigUsageTagValues SavedTags;
	UTEST_TRUE(TEXT("Saved"), Assets.SaveCamera(SavedTags));
	Assets.TestTrackerNodes(*this);
	UTEST_TRUE(TEXT("SavedTagsMatchLiveTags"), SavedTags == LiveTags);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCameraDirectorBlueprintSaveAfterEditTest, "System.Engine.GameplayCameras.CameraDirector.BlueprintSaveAfterEdit", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCameraDirectorBlueprintSaveAfterEditTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cameras::Test;

	FBlueprintCameraDirectorTestAssets Assets;

	FRigUsageTagValues FirstSavedTags;
	UTEST_TRUE(TEXT("FirstSaved"), Assets.SaveCamera(FirstSavedTags));
	UTEST_EQUAL(TEXT("FirstSavedNumUsedCameraRigs"), FirstSavedTags.NumUsedCameraRigs, FString(TEXT("4")));

	UCameraRigAsset* AddedRig = Assets.MakeCameraRig(TEXT("AddedRig"));
	Assets.AddActivateCameraRigNode(AddedRig);
	const FString AddedRigPackageName = FBlueprintCameraDirectorTestAssets::GetPackageName(AddedRig);

	// Tags requested outside of a save must reflect the current graph, not what was gathered for the last save.
	const FRigUsageTagValues LiveTags = Assets.GetLiveRigUsageTags();
	UTEST_EQUAL(TEXT("LiveNumUsedCameraRigs"), LiveTags.NumUsedCameraRigs, FString(TEXT("5")));
	UTEST_TRUE(TEXT("LiveHasAddedRig"), LiveTags.UsedCameraRigs.Contains(AddedRigPackageName));

	Assets.ResetTrackerNodes();

	FRigUsageTagValues SecondSavedTags;
	UTEST_TRUE(TEXT("SecondSaved"), Assets.SaveCamera(SecondSavedTags));
	Assets.TestTrackerNodes(*this);
	UTEST_EQUAL(TEXT("SecondSavedNumUsedCameraRigs"), SecondSavedTags.NumUsedCameraRigs, FString(TEXT("5")));
	UTEST_TRUE(TEXT("SecondSavedHasAddedRig"), SecondSavedTags.UsedCameraRigs.Contains(AddedRigPackageName));

	return true;
}
