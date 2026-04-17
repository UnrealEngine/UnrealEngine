// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorExportTools.h"

#include "DNA.h"
#include "DNAUtils.h"
#include "SkelMeshDNAUtils.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Texture2D.h"
#include "Logging/MessageLog.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInterface.h"
#include "Misc/ScopedSlowTask.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"

#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterAnalytics.h"
#include "MetaHumanCharacterEditorSettings.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanCharacterGeneratedAssets.h"
#include "MetaHumanCharacterPaletteUnpackHelpers.h"
#include "MetaHumanSDKEditor.h"
#include "DCC/MetaHumanCharacterDCCExport.h"
#include "Subsystem/MetaHumanCharacterSkinMaterials.h"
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

// MaterialsExport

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
	return LOCTEXT("MaterialsExportButtonText_Materials", "Export Materials");
}

bool UMetaHumanCharacterEditorMaterialsExportTool::CanExport(FText& OutErrorMsg) const
{
	const UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);

	if (!IsValid(Character) || !Character->IsCharacterValid())
	{
		OutErrorMsg = LOCTEXT("MaterialsExportDisabled_InvalidCharacter", "Character is not valid.");
		return false;
	}

	if (!Character->HasHighResolutionTextures())
	{
		OutErrorMsg = LOCTEXT("MaterialsExportDisabled_NoHighResTextures", "The Character is missing textures. Use Download Texture Sources to create them before exporting.");
		return false;
	}

	const UMetaHumanCharacterEditorMaterialsExportProperties* MaterialsExportProperties = CastChecked<UMetaHumanCharacterEditorMaterialsExportProperties>(GetExportProperties());

	if (MaterialsExportProperties->ProjectPath.Path.IsEmpty())
	{
		OutErrorMsg = LOCTEXT("MaterialsExportDisabled_NoPath", "Please specify a project path for the materials export.");
		return false;
	}

	return true;
}

namespace UE::MetaHuman::MaterialsExport
{

/**
 * Collected exported material instances, keyed by their character slot.
 *
 * @param Skin			Face skin MICs per LOD slot.
 * @param TeethAndEyes	Teeth, eyes, eyelashes, and lacrimal fluid MICs per slot.
 * @param Body			Body skin MIC, or nullptr if not exported.
 */
struct FExportedMaterials
{
	TSortedMap<EMetaHumanCharacterSkinMaterialSlot, UMaterialInstanceConstant*> Skin;
	TMap<EMetaHumanCharacterTeethAndEyesSlot, UMaterialInstanceConstant*> TeethAndEyes;
	UMaterialInstanceConstant* Body = nullptr;
};

/**
 * Creates a persistent MIC in the given package from a source material instance.
 * Directly creates the MIC with the correct name in the target package and copies all parameters.
 *
 * @param InSourceMaterial	Source material instance to copy from.
 * @param InPackagePath		Full package path for the new MIC (e.g. /Game/MetaHumans/Export/Materials/Face/MI_Face_Skin_LOD0).
 * @param InAssetName		Asset name for the new MIC.
 * @return The created MIC, or nullptr on failure.
 */
static UMaterialInstanceConstant* CreateMaterialInPackage(const UMaterialInstance* InSourceMaterial, const FString& InPackagePath, const FString& InAssetName)
{
	if (!IsValid(InSourceMaterial) || !InSourceMaterial->Parent)
	{
		return nullptr;
	}

	UPackage* NewPackage = CreatePackage(*InPackagePath);
	UMaterialInstanceConstant* NewMaterial = NewObject<UMaterialInstanceConstant>(NewPackage, FName(*InAssetName));
	NewMaterial->SetParentEditorOnly(InSourceMaterial->Parent);

	UE::MetaHuman::PaletteUnpackHelpers::CopyMaterialParametersIfNeeded(EMaterialParameterType::Scalar, InSourceMaterial, NewMaterial);
	UE::MetaHuman::PaletteUnpackHelpers::CopyMaterialParametersIfNeeded(EMaterialParameterType::Vector, InSourceMaterial, NewMaterial);
	UE::MetaHuman::PaletteUnpackHelpers::CopyMaterialParametersIfNeeded(EMaterialParameterType::Texture, InSourceMaterial, NewMaterial);
	UE::MetaHuman::PaletteUnpackHelpers::CopyMaterialParametersIfNeeded(EMaterialParameterType::StaticSwitch, InSourceMaterial, NewMaterial);

	// Note: Caller is responsible for calling PostEditChange after remapping texture parameters
	// to ensure the render proxy references the final persistent textures (see UE-23902).
	NewMaterial->SetFlags(RF_Public | RF_Transactional | RF_Standalone);

	FAssetRegistryModule::AssetCreated(NewMaterial);
	NewMaterial->MarkPackageDirty();

	return NewMaterial;
}

/**
 * Duplicates all textures from the given map into persistent packages under InExportPath.
 * Builds a transient-to-persistent remap so callers can update material references.
 *
 * @param InSourceTextures		Source textures to persist (typically from GeneratedAssets).
 * @param InExportPath			Root directory for the exported texture packages.
 * @param InOutTextureRemap		Appended with transient -> persistent entries for each exported texture.
 */
template<typename TextureEnumType>
static bool PersistTextures(
	const TMap<TextureEnumType, TObjectPtr<UTexture2D>>& InSourceTextures,
	const FString& InExportPath,
	TMap<UTexture2D*, UTexture2D*>& InOutTextureRemap)
{
	bool bHasErrors = false;

	for (const TPair<TextureEnumType, TObjectPtr<UTexture2D>>& TexturePair : InSourceTextures)
	{
		if (!IsValid(TexturePair.Value))
		{
			continue;
		}

		const FString TextureName = TexturePair.Value->GetFName().GetPlainNameString();
		const FString PackagePath = InExportPath / TEXT("Textures") / TextureName;
		UPackage* NewPackage = CreatePackage(*PackagePath);
		UTexture2D* PersistentTexture = DuplicateObject(TexturePair.Value.Get(), NewPackage, FName(*TextureName));

		if (IsValid(PersistentTexture))
		{
			PersistentTexture->SetFlags(RF_Public | RF_Transactional | RF_Standalone);
			FAssetRegistryModule::AssetCreated(PersistentTexture);
			PersistentTexture->MarkPackageDirty();

			InOutTextureRemap.Add(TexturePair.Value.Get(), PersistentTexture);
		}
		else
		{
			FMessageLog(UE::MetaHuman::MessageLogName).Error(
				FText::Format(LOCTEXT("MaterialsExportFailure_Texture", "Failed to export texture: {0}"),
					FText::FromString(TextureName)));
			bHasErrors = true;
		}
	}

	return !bHasErrors;
}

/**
 * Remaps texture parameter references on a material using the transient-to-persistent map.
 * Only parameters whose current value appears in the remap are modified.
 *
 * @param InMaterial		Material instance whose texture params to remap.
 * @param InTextureRemap	Transient-to-persistent texture pointer map.
 */
static void RemapMaterialTextures(UMaterialInstance* InMaterial, const TMap<UTexture2D*, UTexture2D*>& InTextureRemap)
{
	if (!IsValid(InMaterial))
	{
		return;
	}

	for (FTextureParameterValue& TextureParam : InMaterial->TextureParameterValues)
	{
		if (UTexture2D* const* PersistentTexture = InTextureRemap.Find(Cast<UTexture2D>(TextureParam.ParameterValue)))
		{
			TextureParam.ParameterValue = *PersistentTexture;
		}
	}
}

/**
 * Exports all materials from a generated MetaHuman character as persistent MIC assets.
 * Creates MICs for face skin (per-LOD), teeth, eyes, eyelashes, and body, then remaps
 * their texture parameters to reference the persistent textures from InTextureRemap.
 *
 * @param InGeneratedAssets		Generated character assets containing source materials.
 * @param InExportPath			Root export directory (Materials/ subfolder is appended).
 * @param InTextureRemap		Transient-to-persistent texture map for remapping material params.
 * @param OutExportedMaterials	Populated with the exported MICs keyed by slot.
 * @return True if all materials exported successfully.
 */
static bool ExportMaterials(
	const FMetaHumanCharacterGeneratedAssets& InGeneratedAssets,
	const FString& InExportPath,
	const TMap<UTexture2D*, UTexture2D*>& InTextureRemap,
	FExportedMaterials& OutExportedMaterials)
{
	bool bHasErrors = false;

	FMetaHumanCharacterFaceMaterialSet FaceMaterials = FMetaHumanCharacterSkinMaterials::GetHeadMaterialsFromMesh(InGeneratedAssets.FaceMesh);

	auto ExportMaterial = [&](const UMaterialInstance* Material, const FString& AssetName, const FString& SubFolder) -> UMaterialInstanceConstant*
	{
		if (!IsValid(Material))
		{
			return nullptr;
		}

		const FString PackagePath = InExportPath / SubFolder / TEXT("Materials") / AssetName;
		UMaterialInstanceConstant* ExportedMaterial = CreateMaterialInPackage(Material, PackagePath, AssetName);
		if (!IsValid(ExportedMaterial))
		{
			FMessageLog(UE::MetaHuman::MessageLogName).Error(
				FText::Format(LOCTEXT("MaterialsExportFailure_Material", "Failed to export material: {0}"),
					FText::FromString(AssetName)));
			return nullptr;
		}

		RemapMaterialTextures(ExportedMaterial, InTextureRemap);
		ExportedMaterial->PostEditChange();
		return ExportedMaterial;
	};

	// Export face skin materials (per LOD slot)
	FaceMaterials.ForEachSkinMaterial<UMaterialInstance>(
		[&](EMetaHumanCharacterSkinMaterialSlot Slot, UMaterialInstance* Material)
		{
			const FString SlotName = StaticEnum<EMetaHumanCharacterSkinMaterialSlot>()->GetAuthoredNameStringByValue(static_cast<int64>(Slot));
			const FString AssetName = FString::Printf(TEXT("MI_Face_Skin_%s"), *SlotName);
			if (UMaterialInstanceConstant* Exported = ExportMaterial(Material, AssetName, TEXT("Face")))
			{
				OutExportedMaterials.Skin.Add(Slot, Exported);
			}
			else if (IsValid(Material))
			{
				bHasErrors = true;
			}
		});

	// Export teeth, eyes, and eyelashes materials
	struct FTeethAndEyesEntry
	{
		EMetaHumanCharacterTeethAndEyesSlot Slot;
		UMaterialInstance* Material;
		const TCHAR* Name;
	};

	const TArray<FTeethAndEyesEntry> TeethAndEyesMaterials =
	{
		{ EMetaHumanCharacterTeethAndEyesSlot::EyeLeft,		FaceMaterials.EyeLeft,		TEXT("Eye_Left") },
		{ EMetaHumanCharacterTeethAndEyesSlot::EyeRight,		FaceMaterials.EyeRight,		TEXT("Eye_Right") },
		{ EMetaHumanCharacterTeethAndEyesSlot::EyeShell,		FaceMaterials.EyeShell,		TEXT("EyeShell") },
		{ EMetaHumanCharacterTeethAndEyesSlot::LacrimalFluid,	FaceMaterials.LacrimalFluid,	TEXT("LacrimalFluid") },
		{ EMetaHumanCharacterTeethAndEyesSlot::Teeth,			FaceMaterials.Teeth,			TEXT("Teeth") },
		{ EMetaHumanCharacterTeethAndEyesSlot::Eyelashes,		FaceMaterials.Eyelashes,		TEXT("Eyelashes") },
		{ EMetaHumanCharacterTeethAndEyesSlot::EyelashesHiLods,	FaceMaterials.EyelashesHiLods,	TEXT("EyelashesHiLODs") },
	};

	for (const FTeethAndEyesEntry& Entry : TeethAndEyesMaterials)
	{
		const FString AssetName = FString::Printf(TEXT("MI_Face_%s"), Entry.Name);
		if (UMaterialInstanceConstant* Exported = ExportMaterial(Entry.Material, AssetName, TEXT("Face")))
		{
			OutExportedMaterials.TeethAndEyes.Add(Entry.Slot, Exported);
		}
		else if (IsValid(Entry.Material))
		{
			bHasErrors = true;
		}
	}

	// Export body material - TryGenerateCharacterAssets guarantees BodyMesh has at least one material slot
	UMaterialInstance* BodyMaterialInstance = Cast<UMaterialInstance>(InGeneratedAssets.BodyMesh->GetMaterials()[0].MaterialInterface);
	{
		const FString AssetName = FString::Printf(TEXT("MI_Body_Skin"));
		if (UMaterialInstanceConstant* Exported = ExportMaterial(BodyMaterialInstance, AssetName, TEXT("Body")))
		{
			OutExportedMaterials.Body = Exported;
		}
		else if (IsValid(BodyMaterialInstance))
		{
			bHasErrors = true;
		}
	}


	return !bHasErrors;
}

/**
 * Writes exported materials into the character's TextureMaterialOverrides as material overrides.
 *
 * @param InCharacter			Character to apply overrides to.
 * @param InExportedMaterials	Exported MICs to set as overrides.
 */
static void ApplyMaterialOverrides(UMetaHumanCharacter* InCharacter, const FExportedMaterials& InExportedMaterials)
{
	FMetaHumanCharacterMaterialOverrideSet& Overrides = InCharacter->SkinSettings.TextureMaterialOverrides.MaterialOverrides;
	InCharacter->SkinSettings.TextureMaterialOverrides.bEnableMaterialOverrides = true;

	for (const auto& [Slot, Material] : InExportedMaterials.Skin)
	{
		Overrides.Skin.FindOrAdd(Slot) = Material;
	}
	for (const auto& [Slot, Material] : InExportedMaterials.TeethAndEyes)
	{
		Overrides.TeethAndEyes.FindOrAdd(Slot) = Material;
	}
	if (IsValid(InExportedMaterials.Body))
	{
		Overrides.Body = InExportedMaterials.Body;
	}

	InCharacter->MarkPackageDirty();
}

/**
 * Reparents exported skin LOD materials so they form a parent chain (LOD0 -> LOD1 -> LOD2 -> ...).
 * 
 * @param InExportedSkinMaterials	Exported skin MICs keyed by LOD slot that needs reparenting
 */
static void ReparentSkinLODMaterials(const TSortedMap<EMetaHumanCharacterSkinMaterialSlot, UMaterialInstanceConstant*>& InExportedSkinMaterials)
{
	TArray<UMaterialInstanceConstant*> SkinMaterials;
	InExportedSkinMaterials.GenerateValueArray(SkinMaterials);

	for (int32 Index = 0; Index < SkinMaterials.Num() - 1; ++Index)
	{
		UMaterialInstanceConstant* NewParent = SkinMaterials[Index];
		UMaterialInstanceConstant* Material = Cast<UMaterialInstanceConstant>(SkinMaterials[Index + 1]);

		if (Material && NewParent)
		{
			FMetaHumanCharacterSkinMaterials::SetMaterialInstanceParent(Material, NewParent);
		}
	}
}

} // namespace UE::MetaHuman::MaterialsExport

void UMetaHumanCharacterEditorMaterialsExportTool::Export() const
{
	UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	const UMetaHumanCharacterEditorMaterialsExportProperties* MaterialsExportProperties = Cast<UMetaHumanCharacterEditorMaterialsExportProperties>(GetExportProperties());

	// These are validated by CanExport() which gates the Export button
	check(IsValid(Character) && Character->IsCharacterValid());
	check(MaterialsExportProperties);

	const FString CharacterName = Character->GetName();
	const FString BaseExportDir = MaterialsExportProperties->ProjectPath.Path / FString::Printf(TEXT("%s_MaterialsExport"), *CharacterName);

	// Determine export directory - create a unique name
	FString ExportPath = BaseExportDir;
	if (IAssetRegistry::Get()->PathExists(BaseExportDir))
	{
		int32 Suffix = 1;
		do
		{
			ExportPath = FString::Printf(TEXT("%s_%d"), *BaseExportDir, Suffix++);
		}
		while (IAssetRegistry::Get()->PathExists(ExportPath));
	}

	FScopedSlowTask ExportTask(3, FText::Format(LOCTEXT("MaterialsExport_TaskMessage", "Exporting {0} Materials"), FText::FromString(CharacterName)));
	ExportTask.MakeDialog();

	// Step 0: Generate character assets with VT support based on MHC editor settings
	ExportTask.EnterProgressFrame(0, LOCTEXT("MaterialsExport_Step0", "Generating character assets..."));
	FMetaHumanCharacterGeneratedAssetOptions GenerateOptions;
	GenerateOptions.bEnableVirtualTextureSupport = GetDefault<UMetaHumanCharacterEditorSettings>()->ShouldUseVirtualTextures();

	FMetaHumanCharacterGeneratedAssets GeneratedAssets;
	if (!UMetaHumanCharacterEditorSubsystem::Get()->TryGenerateCharacterAssets(Character, GetTransientPackage(), GenerateOptions, GeneratedAssets))
	{
		FMessageLog(UE::MetaHuman::MessageLogName).Error(LOCTEXT("MaterialsExportFailure_GenerateAssets", "Failed to generate character assets for materials export."));
		FMessageLog(UE::MetaHuman::MessageLogName).Open(EMessageSeverity::Error, /*bForce=*/ false);
		return;
	}

	// Step 1: Persist all textures and build transient -> persistent remap
	ExportTask.EnterProgressFrame(1, LOCTEXT("MaterialsExport_Step1", "Exporting textures..."));

	TMap<UTexture2D*, UTexture2D*> TextureRemap;
	bool bHasErrors = false;

	if (!UE::MetaHuman::MaterialsExport::PersistTextures(GeneratedAssets.SynthesizedFaceTextures, ExportPath / TEXT("Face"), TextureRemap))
	{
		bHasErrors = true;
	}

	if (!UE::MetaHuman::MaterialsExport::PersistTextures(GeneratedAssets.BodyTextures, ExportPath / TEXT("Body"), TextureRemap))
	{
		bHasErrors = true;
	}

	// Step 2: Export materials
	ExportTask.EnterProgressFrame(1, LOCTEXT("MaterialsExport_Step2", "Exporting materials..."));
	UE::MetaHuman::MaterialsExport::FExportedMaterials ExportedMaterials;
	if (UE::MetaHuman::MaterialsExport::ExportMaterials(GeneratedAssets, ExportPath, TextureRemap, ExportedMaterials))
	{
		UE::MetaHuman::MaterialsExport::ReparentSkinLODMaterials(ExportedMaterials.Skin);
	}
	else
	{
		bHasErrors = true;
	}

	// Step 3: Apply as overrides if requested
	if (MaterialsExportProperties->bMaterialsApplyAsOverrides)
	{
		UE::MetaHuman::MaterialsExport::ApplyMaterialOverrides(Character, ExportedMaterials);
		UMetaHumanCharacterEditorSubsystem::Get()->ApplySkinSettings(Character, Character->SkinSettings);
		ExportTask.EnterProgressFrame(1, LOCTEXT("MaterialsExport_Step3", "Applying overrides..."));
	}
	else
	{
		ExportTask.EnterProgressFrame();
	}

	if (bHasErrors)
	{
		FMessageLog(UE::MetaHuman::MessageLogName).Open(EMessageSeverity::Error, /*bForce=*/ false);
	}
	else
	{
		FNotificationInfo Info(LOCTEXT("MaterialsExportSuccess", "Materials export completed successfully."));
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

#undef LOCTEXT_NAMESPACE
