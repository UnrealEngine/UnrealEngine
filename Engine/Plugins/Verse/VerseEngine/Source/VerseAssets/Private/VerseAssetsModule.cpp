// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseAssetsModule.h"
#include "Assets/VerseAssetsReflection.h"
#include "Assets/AssetTypes.h"

#include "IVersePredictsModule.h"

void FVerseAssetsModule::StartupModule()
{
	UE_LOGF(LogVerseAssets, Verbose, "VerseAssets: StartupModule");

	VersePredicts().WithManagedObjectHandler(
		TEXT("VerseAssets:UVerseAssetPtr"),
		[](FVersePredictsManagedObjectHandler& Handler)
		{
			Handler.ServerClaimObject = [](UObject* Obj)
			{
				auto* AssetPtr = Cast<UVerseAssetPtr>(Obj);
				return AssetPtr && AssetPtr->GetAssetPath() != NAME_None;
			};

			Handler.ServerGetObjectID = [](UObject* Obj, FVersePredictsManagedObjectServer& Info)
			{
				auto* AssetPtr = Cast<UVerseAssetPtr>(Obj);
				check(AssetPtr);
				const FName AssetPath = AssetPtr->GetAssetPath();
				check(AssetPath != NAME_None);
				FString ID{AssetPath.ToString()};
				Info.ManagedID << ID;
			};

			Handler.ClientSetObjectID = [](UObject* Obj, FVersePredictsManagedObjectClient& Info)
			{
				UVerseAssetPtr* AssetPtr = CastChecked<UVerseAssetPtr>(Obj);
				FString AssetID;
				Info.ManagedID << AssetID;
				AssetPtr->SetAssetPath(AssetID);
			};
		});

	verse::VerseAssetsReflection::RegisterTypes();
}

void FVerseAssetsModule::ShutdownModule()
{
	UE_LOGF(LogVerseAssets, Verbose, "VerseAssets: ShutdownModule");

	verse::VerseAssetsReflection::UnregisterTypes();
}

IMPLEMENT_MODULE(FVerseAssetsModule, VerseAssets)
