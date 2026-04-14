// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorExportTools.h"

#include "DNA.h"
#include "DNAUtils.h"
#include "SkelMeshDNAUtils.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Logging/MessageLog.h"
#include "Materials/MaterialInterface.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"

#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterAnalytics.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanSDKEditor.h"
#include "DCC/MetaHumanCharacterDCCExport.h"
#include "Tools/MetaHumanCharacterEditorToolTargetUtil.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditorExportTools"

// DCC Export

UInteractiveToolPropertySet* UMetaHumanCharacterEditorDCCExportTool::CreateExportProperties()
{
	return NewObject<UMetaHumanCharacterEditorDCCExportProperties>(this);
}

FText UMetaHumanCharacterEditorDCCExportTool::GetExportToolDisplayName() const
{
	return LOCTEXT("DCCExportToolName", "DCC Export");
}

FText UMetaHumanCharacterEditorDCCExportTool::GetExportButtonText() const
{
	return LOCTEXT("DCCExportButtonText", "Export DCC Package");
}

bool UMetaHumanCharacterEditorDCCExportTool::CanExport(FText& OutErrorMsg) const
{
	const UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);

	if (!IsValid(Character) || !Character->IsCharacterValid())
	{
		OutErrorMsg = LOCTEXT("DCCExportDisabled_InvalidCharacter", "Character is not valid.");
		return false;
	}

	const UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
	check(Subsystem);
	if (Subsystem->GetRiggingState(Character) != EMetaHumanCharacterRigState::Rigged)
	{
		OutErrorMsg = LOCTEXT("DCCExportDisabled_NotRigged", "Character is not rigged. Create a rig before exporting.");
		return false;
	}

	if (!Character->HasHighResolutionTextures())
	{
		OutErrorMsg = LOCTEXT("DCCExportDisabled_NoHighResTextures", "The Character is missing textures, use Download Texture Sources to create them before exporting.");
		return false;
	}

	// DCCExportTool should only have UMetaHumanCharacterEditorDCCExportProperties
	const UMetaHumanCharacterEditorDCCExportProperties* DCCExportProperties = CastChecked<UMetaHumanCharacterEditorDCCExportProperties>(GetExportProperties());
	if (DCCExportProperties->ExternalPath.Path.IsEmpty())
	{
		OutErrorMsg = LOCTEXT("NoExternalPath", "Please specify an external path for the DCC export.");
		return false;
	}

	return true;
}

void UMetaHumanCharacterEditorDCCExportTool::Export() const
{
	UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	const UMetaHumanCharacterEditorDCCExportProperties* DCCExportProperties = Cast<UMetaHumanCharacterEditorDCCExportProperties>(GetExportProperties());

	// These are validated by CanExport() which gates the Export button
	check(IsValid(Character) && Character->IsCharacterValid());
	check(DCCExportProperties);

	FMetaHumanCharacterEditorDCCExportParameters ExportParams;
	ExportParams.OutputFolderPath = DCCExportProperties->ExternalPath.Path;
	ExportParams.bBakeFaceMakeup = DCCExportProperties->bBakeMakeUp;
	ExportParams.bExportZipFile = DCCExportProperties->bCompressInZipFile;
	ExportParams.ArchiveName = DCCExportProperties->ArchiveName;

	FMetaHumanCharacterEditorDCCExport::ExportCharacterForDCC(Character, ExportParams);
}

// DNA Export

UInteractiveToolPropertySet* UMetaHumanCharacterEditorDNAExportTool::CreateExportProperties()
{
	return NewObject<UMetaHumanCharacterEditorDNAExportProperties>(this);
}

FText UMetaHumanCharacterEditorDNAExportTool::GetExportToolDisplayName() const
{
	return LOCTEXT("DNAExportToolName", "DNA Export");
}

FText UMetaHumanCharacterEditorDNAExportTool::GetExportButtonText() const
{
	return LOCTEXT("DNAExportButtonText", "Export DNA");
}

bool UMetaHumanCharacterEditorDNAExportTool::CanExport(FText& OutErrorMsg) const
{
	const UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);

	if (!IsValid(MetaHumanCharacter) || !MetaHumanCharacter->IsCharacterValid())
	{
		OutErrorMsg = LOCTEXT("DNAExportDisabled_InvalidCharacter", "Character is not valid.");
		return false;
	}

	const UMetaHumanCharacterEditorDNAExportProperties* DNAExportProperties = CastChecked<UMetaHumanCharacterEditorDNAExportProperties>(GetExportProperties());

	if (DNAExportProperties->ProjectPath.Path.IsEmpty())
	{
		OutErrorMsg = LOCTEXT("DNAExportDisabled_NoPath", "Please specify a project path for the DNA export.");
		return false;
	}

	if (!DNAExportProperties->bDNAHead && !DNAExportProperties->bDNABody)
	{
		OutErrorMsg = LOCTEXT("DNAExportDisabled_NothingSelected", "Please enable at least one export option.");
		return false;
	}

	if (DNAExportProperties->bDNAHead && !MetaHumanCharacter->HasFaceDNA())
	{
		OutErrorMsg = LOCTEXT("DNAExportDisabled_NoFaceDNA", "Character does not have face DNA. Create a rig before exporting.");
		return false;
	}

	return true;
}

namespace UE::MetaHuman::DNAExport
{

/**
 * Creates a standalone UDNA asset at the given package path from the provided DNA reader.
 */
static UDNA* CreateDNAAsset(const FString& InPackagePath, const FString& InAssetName, TSharedPtr<IDNAReader> InDNAReader)
{
	UPackage* NewPackage = CreatePackage(*InPackagePath);
	UDNA* NewDNA = NewObject<UDNA>(NewPackage, FName(*InAssetName));
	NewDNA->SetDNAReader(InDNAReader);
	NewDNA->ConvertDNAReaderToInitialSource();
	NewDNA->SetFlags(RF_Public | RF_Transactional | RF_Standalone);

	FAssetRegistryModule::AssetCreated(NewDNA);
	NewDNA->MarkPackageDirty();

	return NewDNA;
}

} // namespace UE::MetaHuman::DNAExport

void UMetaHumanCharacterEditorDNAExportTool::Export() const
{
	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	const UMetaHumanCharacterEditorDNAExportProperties* DNAExportProperties = Cast<UMetaHumanCharacterEditorDNAExportProperties>(GetExportProperties());

	// These are validated by CanExport() which gates the Export button
	check(IsValid(MetaHumanCharacter) && MetaHumanCharacter->IsCharacterValid());
	check(DNAExportProperties);

	UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
	check(Subsystem);

	const FString CharacterName = MetaHumanCharacter->GetName();
	const FString ExportPath = DNAExportProperties->ProjectPath.Path / FString::Printf(TEXT("%s_DNAExport"), *CharacterName);

	bool bHasErrors = false;

	// Export Head DNA
	if (DNAExportProperties->bDNAHead)
	{
		TArray<uint8> FaceDNABuffer = MetaHumanCharacter->GetFaceDNABuffer();
		if (TSharedPtr<IDNAReader> FaceDNAReader = ReadDNAFromBuffer(&FaceDNABuffer))
		{
			const FString HeadAssetName = FString::Printf(TEXT("%s_Head"), *CharacterName);
			UE::MetaHuman::DNAExport::CreateDNAAsset(ExportPath / HeadAssetName, HeadAssetName, FaceDNAReader);
			UE::MetaHuman::Analytics::RecordSaveFaceDNAEvent(MetaHumanCharacter);
		}
		else
		{
			FMessageLog(UE::MetaHuman::MessageLogName).Error(LOCTEXT("DNAExportFailure_Head", "Failed to read face DNA buffer."));
			bHasErrors = true;
		}
	}

	// Export Body DNA
	if (DNAExportProperties->bDNABody)
	{
		const USkeletalMesh* ConstBodySkeletalMesh = Subsystem->GetBodyEditMesh(MetaHumanCharacter);
		USkeletalMesh* BodySkeletalMesh = const_cast<USkeletalMesh*>(ConstBodySkeletalMesh);
		if (TSharedPtr<IDNAReader> DNAReader = USkelMeshDNAUtils::GetDNAReader(BodySkeletalMesh))
		{
			TSharedRef<IDNAReader> BodyDnaReader = Subsystem->GetBodyState(MetaHumanCharacter)->StateToDna(DNAReader->Unwrap());
			const FString BodyAssetName = FString::Printf(TEXT("%s_Body"), *CharacterName);
			UE::MetaHuman::DNAExport::CreateDNAAsset(ExportPath / BodyAssetName, BodyAssetName, BodyDnaReader);
			UE::MetaHuman::Analytics::RecordSaveBodyDNAEvent(MetaHumanCharacter);
		}
		else
		{
			FMessageLog(UE::MetaHuman::MessageLogName).Error(LOCTEXT("DNAExportFailure_Body", "Failed to read body DNA from skeletal mesh."));
			bHasErrors = true;
		}
	}

	if (bHasErrors)
	{
		FMessageLog(UE::MetaHuman::MessageLogName).Open(EMessageSeverity::Error, /*bForce=*/ false);
	}
	else
	{
		FNotificationInfo Info(LOCTEXT("DNAExportSuccess", "DNA export completed successfully."));
		Info.ExpireDuration = 5.0f;
		Info.bFireAndForget = true;
		Info.bUseSuccessFailIcons = true;

		const TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info);
		if (Notification)
		{
			Notification->SetCompletionState(SNotificationItem::CS_Success);
		}
	}
}

// Geometry Export

UInteractiveToolPropertySet* UMetaHumanCharacterEditorGeometryExportTool::CreateExportProperties()
{
	return NewObject<UMetaHumanCharacterEditorGeometryExportProperties>(this);
}

FText UMetaHumanCharacterEditorGeometryExportTool::GetExportToolDisplayName() const
{
	return LOCTEXT("GeometryExportToolName", "Geometry Export");
}

FText UMetaHumanCharacterEditorGeometryExportTool::GetExportButtonText() const
{
	return LOCTEXT("GeometryExportButtonText", "Export Geometry");
}

bool UMetaHumanCharacterEditorGeometryExportTool::CanExport(FText& OutErrorMsg) const
{
	const UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	if (!IsValid(Character) || !Character->IsCharacterValid())
	{
		OutErrorMsg = LOCTEXT("GeometryExportDisabled_InvalidCharacter", "Character is not valid.");
		return false;
	}

	const UMetaHumanCharacterEditorGeometryExportProperties* GeometryExportProperties = CastChecked<UMetaHumanCharacterEditorGeometryExportProperties>(GetExportProperties());

	if (GeometryExportProperties->ProjectPath.Path.IsEmpty())
	{
		OutErrorMsg = LOCTEXT("GeometryExportDisabled_NoPath", "Please specify a project path for the geometry export.");
		return false;
	}

	if (!GeometryExportProperties->bHeadSkeletalMesh && !GeometryExportProperties->bBodySkeletalMesh && !GeometryExportProperties->bFullBodySkeletalMesh)
	{
		OutErrorMsg = LOCTEXT("GeometryExportDisabled_NothingSelected", "Please enable at least one export option.");
		return false;
	}

	return true;
}

namespace UE::MetaHuman::GeometryExport
{

/**
 * Duplicates a skeletal mesh into a new standalone asset at the given package path.
 * Converts any attached DNA reader to a serializable form so the asset can be saved.
 */
static USkeletalMesh* DuplicateSkeletalMeshToPackage(const USkeletalMesh* InSourceMesh, const FString& InPackagePath, const FString& InAssetName)
{
	if (!IsValid(InSourceMesh))
	{
		return nullptr;
	}

	UPackage* NewPackage = CreatePackage(*InPackagePath);
	USkeletalMesh* NewMesh = DuplicateObject(InSourceMesh, NewPackage, FName(*InAssetName));

	if (!IsValid(NewMesh))
	{
		return nullptr;
	}

	if (UDNA* DNAAsset = USkelMeshDNAUtils::GetMeshDNAAsset(NewMesh))
	{
		DNAAsset->ConvertDNAReaderToInitialSource();
	}

	NewMesh->SetFlags(RF_Public | RF_Transactional | RF_Standalone);

	FAssetRegistryModule::AssetCreated(NewMesh);
	NewMesh->MarkPackageDirty();

	return NewMesh;
}

/**
 * Replaces all material slots on a skeletal mesh with persistent topology materials from plugin content.
 * Assigns materials based on slot names so the mesh can be saved and reloaded without losing materials.
 */
static void ApplyTopologyMaterials(USkeletalMesh* InMesh, bool bIsHeadMesh)
{
	UMaterialInterface* HeadMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.Material'/" UE_PLUGIN_NAME "/Materials/M_GrayTexture_Head.M_GrayTexture_Head'"));
	UMaterialInterface* EyeMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.Material'/" UE_PLUGIN_NAME "/Materials/M_GrayTexture_Eyes.M_GrayTexture_Eyes'"));
	UMaterialInterface* TeethMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.Material'/" UE_PLUGIN_NAME "/Materials/M_GrayTexture_Teeth.M_GrayTexture_Teeth'"));
	UMaterialInterface* BodyMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.Material'/" UE_PLUGIN_NAME "/Materials/M_GrayTexture_Body.M_GrayTexture_Body'"));
	UMaterialInterface* HideMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.Material'/" UE_PLUGIN_NAME "/Materials/M_Hide.M_Hide'"));

	for (FSkeletalMaterial& Material : InMesh->GetMaterials())
	{
		if (bIsHeadMesh)
		{
			const FString SlotName = Material.MaterialSlotName.ToString();
			if (SlotName.Contains(TEXT("head"), ESearchCase::IgnoreCase))
			{
				Material.MaterialInterface = HeadMaterial;
			}
			else if (SlotName.Contains(TEXT("eyeLeft"), ESearchCase::IgnoreCase) || SlotName.Contains(TEXT("eyeRight"), ESearchCase::IgnoreCase))
			{
				Material.MaterialInterface = EyeMaterial;
			}
			else if (SlotName.Contains(TEXT("teeth"), ESearchCase::IgnoreCase))
			{
				Material.MaterialInterface = TeethMaterial;
			}
			else
			{
				Material.MaterialInterface = HideMaterial;
			}
		}
		else
		{
			Material.MaterialInterface = BodyMaterial;
		}
	}

	InMesh->MarkPackageDirty();
}

} // namespace UE::MetaHuman::GeometryExport

void UMetaHumanCharacterEditorGeometryExportTool::Export() const
{
	UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
	const UMetaHumanCharacterEditorGeometryExportProperties* GeometryExportProperties = Cast<UMetaHumanCharacterEditorGeometryExportProperties>(GetExportProperties());

	// These are validated by CanExport() which gates the Export button
	check(IsValid(Character) && Character->IsCharacterValid());
	check(Subsystem);
	check(GeometryExportProperties);

	const TSharedRef<FMetaHumanCharacterEditorData>* CharacterDataPtr = Subsystem->GetMetaHumanCharacterEditorData(Character);
	// Editor data must exist for a valid character that is open in the editor
	check(CharacterDataPtr);

	const TSharedRef<FMetaHumanCharacterEditorData>& CharacterData = *CharacterDataPtr;
	const FString CharacterName = Character->GetName();
	const FString ExportPath = GeometryExportProperties->ProjectPath.Path / FString::Printf(TEXT("%s_GeometryExport"), *CharacterName);

	bool bHasErrors = false;

	// Export Head Skeletal Mesh
	if (GeometryExportProperties->bHeadSkeletalMesh)
	{
		const FString HeadAssetName = FString::Printf(TEXT("%s_Head"), *CharacterName);
		const FString HeadPackagePath = ExportPath / HeadAssetName;

		USkeletalMesh* ExportedHeadMesh = UE::MetaHuman::GeometryExport::DuplicateSkeletalMeshToPackage(
			CharacterData->FaceMesh, HeadPackagePath, HeadAssetName);

		if (!IsValid(ExportedHeadMesh))
		{
			FMessageLog(UE::MetaHuman::MessageLogName).Error(LOCTEXT("GeometryExportFailure_Head", "Failed to export head skeletal mesh."));
			bHasErrors = true;
		}
		else
		{
			UE::MetaHuman::GeometryExport::ApplyTopologyMaterials(ExportedHeadMesh, /*bIsHeadMesh=*/ true);
		}
	}

	// Export Body Skeletal Mesh
	if (GeometryExportProperties->bBodySkeletalMesh)
	{
		const FString BodyAssetName = FString::Printf(TEXT("%s_Body"), *CharacterName);
		const FString BodyPackagePath = ExportPath / BodyAssetName;

		USkeletalMesh* ExportedBodyMesh = UE::MetaHuman::GeometryExport::DuplicateSkeletalMeshToPackage(
			CharacterData->BodyMesh, BodyPackagePath, BodyAssetName);

		if (!IsValid(ExportedBodyMesh))
		{
			FMessageLog(UE::MetaHuman::MessageLogName).Error(LOCTEXT("GeometryExportFailure_Body", "Failed to export body skeletal mesh."));
			bHasErrors = true;
		}
		else
		{
			UE::MetaHuman::GeometryExport::ApplyTopologyMaterials(ExportedBodyMesh, /*bIsHeadMesh=*/ false);
		}
	}

	// Export Full Body Skeletal Mesh using CreateCombinedFaceAndBodyMesh
	// which produces a proper standalone asset
	if (GeometryExportProperties->bFullBodySkeletalMesh)
	{
		const FString FullBodyAssetName = FString::Printf(TEXT("%s_FullBody"), *CharacterName);
		const FString FullBodyPackagePath = ExportPath / FullBodyAssetName;

		USkeletalMesh* FullBodyMesh = Subsystem->CreateCombinedFaceAndBodyMesh(Character, FullBodyPackagePath);
		if (!IsValid(FullBodyMesh))
		{
			FMessageLog(UE::MetaHuman::MessageLogName).Error(LOCTEXT("GeometryExportFailure_FullBody", "Failed to export full body skeletal mesh."));
			bHasErrors = true;
		}
		else
		{
			// The combined mesh inherits transient materials from the editing meshes.
			// Apply persistent body topology material so it survives save/reload.
			UE::MetaHuman::GeometryExport::ApplyTopologyMaterials(FullBodyMesh, /*bIsHeadMesh=*/ false);
		}
	}

	if (bHasErrors)
	{
		FMessageLog(UE::MetaHuman::MessageLogName).Open(EMessageSeverity::Error, /*bForce=*/ false);
	}
	else
	{
		FNotificationInfo Info(LOCTEXT("GeometryExportSuccess", "Geometry export completed successfully."));
		Info.ExpireDuration = 5.0f;
		Info.bFireAndForget = true;
		Info.bUseSuccessFailIcons = true;

		const TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info);
		if (Notification)
		{
			Notification->SetCompletionState(SNotificationItem::CS_Success);
		}
	}
}

// Materials Export

UInteractiveToolPropertySet* UMetaHumanCharacterEditorMaterialsExportTool::CreateExportProperties()
{
	return NewObject<UMetaHumanCharacterEditorMaterialsExportProperties>(this);
}

FText UMetaHumanCharacterEditorMaterialsExportTool::GetExportToolDisplayName() const
{
	return LOCTEXT("MaterialsExportToolName", "Materials Export");
}

FText UMetaHumanCharacterEditorMaterialsExportTool::GetExportButtonText() const
{
	return LOCTEXT("MaterialsExportButtonText", "Export Materials");
}

#undef LOCTEXT_NAMESPACE
