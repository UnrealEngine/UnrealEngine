// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigLogicEditor.h"
#include "Logging/LogMacros.h"
#include "RigUnit_RigLogic.h"
#include "EditorFramework/AssetImportData.h"
#include "IAssetTypeActions.h"
#include "Toolkits/AssetEditorToolkit.h"
#include "ISettingsModule.h"
#include "DNAAssetUserData.h"
#include "DNA.h"
#include "CoordinateSystemCustomization.h"
#include "RigLogicPerPlatformCustomization.h"
#include "PropertyEditorModule.h"
#include "Misc/Paths.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetRegistry/AssetData.h"
#include "UObject/AssetRegistryTagsContext.h"

IMPLEMENT_MODULE(FRigLogicEditor, RigLogicEditor)

DEFINE_LOG_CATEGORY_STATIC(LogRigLogicEditor, Log, All);

#define LOCTEXT_NAMESPACE "RigLogicEditor"

void FRigLogicEditor::StartupModule()
{
	UObject::FAssetRegistryTag::OnGetExtraObjectTagsWithContext.AddStatic(&GetAssetRegistryTagsForDNA);

	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PropertyModule.RegisterCustomPropertyTypeLayout(
		TEXT("CoordinateSystem"),
		FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FCoordinateSystemCustomization::MakeInstance)
	);

	PropertyModule.RegisterCustomPropertyTypeLayout(
		TEXT("PerPlatformERigLogicCalculationType"),
		FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FPerPlatformEnumCustomization::MakeInstanceCalculationType)
	);

	PropertyModule.RegisterCustomPropertyTypeLayout(
		TEXT("PerPlatformERigLogicFloatingPointType"),
		FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FPerPlatformEnumCustomization::MakeInstanceFloatingPointType)
	);
}

void FRigLogicEditor::GetAssetRegistryTagsForDNA(FAssetRegistryTagsContext Context)
{
	const USkeletalMesh* SkelMesh = Cast<USkeletalMesh>(Context.GetObject());
	if (SkelMesh)
	{
		FString DNAName;
		
		const TArray<UAssetUserData*>* AssetUserDataArray = SkelMesh->GetAssetUserDataArray();
		if (AssetUserDataArray->IsEmpty())
		{
			return;
		}

		for (const UAssetUserData* AssetUserData : *AssetUserDataArray)
		{
			if (const UDNAAssetUserData* DNAAssetUserData = Cast<UDNAAssetUserData>(AssetUserData))
			{
				if (UDNA* DNA = DNAAssetUserData->DNAAsset)
				{
					DNAName = DNA->GetPackage()->GetName();
					break;
				}
			}
			else
			{
				if (const UDNAAsset* DNAAsset = Cast<UDNAAsset>(AssetUserData))
				{
					if (DNAAsset->AssetImportData)
					{
						DNAName = DNAAsset->AssetImportData->GetFirstFilename();
						FPaths::NormalizeFilename(DNAName);
						break;
					}
				}
			}
		}

		if (DNAName.IsEmpty())
		{
			DNAName = (LOCTEXT("DnaNotOnSkeletalMesh", "No DNA Attached")).ToString();
		}
			
		Context.AddTag(UObject::FAssetRegistryTag("DNA", DNAName, UObject::FAssetRegistryTag::TT_Alphabetical));
	}
}

void FRigLogicEditor::ShutdownModule()
{
	if (FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.UnregisterCustomPropertyTypeLayout(TEXT("CoordinateSystem"));
		PropertyModule.UnregisterCustomPropertyTypeLayout(TEXT("PerPlatformERigLogicCalculationType"));
		PropertyModule.UnregisterCustomPropertyTypeLayout(TEXT("PerPlatformERigLogicFloatingPointType"));
	}
}


#undef LOCTEXT_NAMESPACE
