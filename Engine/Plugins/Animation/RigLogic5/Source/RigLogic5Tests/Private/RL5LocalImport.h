// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR && RIGLOGIC5TESTS_WITH_DNA3EDITOR

#include "CoreMinimal.h"
#include "AssetImportTask.h"
#include "AssetRegistry/AssetData.h"
#include "DNA3Asset.h"
#include "DNA3AssetFactory.h"
#include "DNA3CoordinateSystem.h"
#include "DNA3LegacyDNAConverter.h"
#include "DNA3ImportOptions.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Templates/Casts.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace UE::RL5Developer::Tests
{
	// A rig file of the local project as a DNA3 asset: a .dna3 file imported through the factory as the
	// editor imports one, a legacy file's bytes through the converter. System is the stored image's
	// coordinate system as
	// "XAxis,YAxis,ZAxis,XRotation,YRotation,ZRotation" in the options' enumerator names, the import's
	// default system when empty. Null, with the error added, when the file makes no asset.
	inline UDNA3Asset* ImportLocalRig(FAutomationTestBase& Test, const FString& SourcePath, const FString& System)
	{
		UDNA3ImportOptions* Options = NewObject<UDNA3ImportOptions>(GetTransientPackage());
		if (!System.IsEmpty())
		{
			TArray<FString> Parts;
			System.ParseIntoArray(Parts, TEXT(","));
			const UEnum* Axes = StaticEnum<EDNA3AxisDirection>();
			const UEnum* Turns = StaticEnum<EDNA3RotationDirection>();
			int64 Values[6] = {INDEX_NONE, INDEX_NONE, INDEX_NONE, INDEX_NONE, INDEX_NONE, INDEX_NONE};
			for (int32 Part = 0; Part < 6 && Parts.Num() == 6; ++Part)
			{
				Values[Part] = (Part < 3 ? Axes : Turns)->GetValueByNameString(Parts[Part]);
			}
			if (Values[0] == INDEX_NONE || Values[1] == INDEX_NONE || Values[2] == INDEX_NONE || Values[3] == INDEX_NONE || Values[4] == INDEX_NONE || Values[5] == INDEX_NONE)
			{
				Test.AddError(TEXT("RL5_TEST_SYSTEM does not name three axis directions and three rotation directions"));
				return nullptr;
			}
			Options->CoordinateSystem.XAxis = static_cast<EDNA3AxisDirection>(Values[0]);
			Options->CoordinateSystem.YAxis = static_cast<EDNA3AxisDirection>(Values[1]);
			Options->CoordinateSystem.ZAxis = static_cast<EDNA3AxisDirection>(Values[2]);
			Options->CoordinateSystem.XRotation = static_cast<EDNA3RotationDirection>(Values[3]);
			Options->CoordinateSystem.YRotation = static_cast<EDNA3RotationDirection>(Values[4]);
			Options->CoordinateSystem.ZRotation = static_cast<EDNA3RotationDirection>(Values[5]);
		}

		UPackage* Package = CreatePackage(TEXT("/Temp/RigLogic5Tests/LocalRig"));
		Package->SetFlags(RF_Transient);
		const FName Name = MakeUniqueObjectName(Package, UDNA3Asset::StaticClass(), TEXT("LocalRig"));
		const EObjectFlags Flags = RF_Public | RF_Standalone | RF_Transient;
		const bool bLegacy = FPaths::GetExtension(SourcePath).ToLower() == TEXT("dna");
		UDNA3Asset* Asset = nullptr;
		if (bLegacy)
		{
			Asset = NewObject<UDNA3Asset>(Package, Name, Flags);
			TArray<uint8> Legacy;
			if (!FFileHelper::LoadFileToArray(Legacy, *SourcePath) || !UDNA3AssetFactory::ImportSource(FDNA3LegacyDNAConverter().ConvertSource(SourcePath, Legacy), *Options, Asset))
			{
				Asset->ClearFlags(RF_Public | RF_Standalone);
				Asset->MarkAsGarbage();
				Asset = nullptr;
			}
		}
		else
		{
			UDNA3AssetFactory* Factory = NewObject<UDNA3AssetFactory>(GetTransientPackage());
			UAssetImportTask* Task = NewObject<UAssetImportTask>(GetTransientPackage());
			Task->bAutomated = true;
			Task->Filename = SourcePath;
			Task->Options = Options;
			Factory->AssetImportTask = Task;
			bool bCancelled = false;
			Asset = Cast<UDNA3Asset>(Factory->ImportObject(UDNA3Asset::StaticClass(), Package, Name, Flags, SourcePath, nullptr, bCancelled));
		}
		if (Asset == nullptr)
		{
			Test.AddError(TEXT("the rig file named by the environment makes no DNA3 asset"));
			return nullptr;
		}
		const FAssetData Tagged(Asset);
		FString NumFragments;
		FString NumLODs;
		Tagged.GetTagValue(TEXT("NumFragments"), NumFragments);
		Tagged.GetTagValue(TEXT("NumLODs"), NumLODs);
		Test.AddInfo(FString::Printf(TEXT("%s: %s fragment(s), %s LOD(s), %s"), bLegacy ? TEXT("converted") : TEXT("imported"), *NumFragments, *NumLODs, System.IsEmpty() ? TEXT("the default coordinate system") : *System));
		return Asset;
	}
}

#endif
