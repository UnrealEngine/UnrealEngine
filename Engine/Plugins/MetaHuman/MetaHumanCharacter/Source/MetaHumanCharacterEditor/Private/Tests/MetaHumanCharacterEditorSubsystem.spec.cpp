// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"

#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanCharacterGeneratedAssets.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanTypes.h"
#include "Animation/AnimInstance.h"
#include "Engine/Texture2D.h"
#include "Algo/Contains.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ImageCore.h"
#include "UObject/GCObjectScopeGuard.h"
#include "DNA.h"


#if WITH_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FMetaHumanCharacterEditorSubsystemTest, TEXT("MetaHumanCreator.EditorSubsystem"), EAutomationTestFlags::EngineFilter | EAutomationTestFlags::EditorContext)

	void ValidateGeneratedAssets(const FMetaHumanCharacterGeneratedAssets& InGeneratedAssets)
	{
		ValidateFaceSKM(InGeneratedAssets);
		ValidateBodySKM(InGeneratedAssets);
		ValidateFaceTextures(InGeneratedAssets);
		ValidateBodyTextures(InGeneratedAssets);
}

	void ValidateFaceSKM(const FMetaHumanCharacterGeneratedAssets& InGeneratedAssets)
	{
		USkeletalMesh* FaceMesh = InGeneratedAssets.FaceMesh;
		TestNotNull(TEXT("Face Mesh"), FaceMesh);

		if (FaceMesh)
		{
			TestNotNull(TEXT("Face SKM Skeleton"), FaceMesh->GetSkeleton());
			TestNotNull(TEXT("Face SKM Post Process ABP"), FaceMesh->GetPostProcessAnimBlueprint().Get());
			TestNotNull(TEXT("Face SKM Physics Asset"), FaceMesh->GetPhysicsAsset());

			UDNA* DNAUserData = USkelMeshDNAUtils::GetMeshDNAAsset(FaceMesh);
			TestNotNull(TEXT("Face SKM DNA"), DNAUserData);
			TestTrue(TEXT("Face SKM DNA Behavior Reader"), DNAUserData->GetDNAReader().IsValid());

			TestTrue(TEXT("Face SKM in metadata"), Algo::ContainsBy(InGeneratedAssets.Metadata, FaceMesh, &FMetaHumanGeneratedAssetMetadata::Object));
		}
	}

	void ValidateBodySKM(const FMetaHumanCharacterGeneratedAssets& InGeneratedAssets)
	{
		TestNotNull(TEXT("Body Mesh"), InGeneratedAssets.BodyMesh.Get());
		TestNotNull(TEXT("Body Physics Asset"), InGeneratedAssets.PhysicsAsset.Get());

		UDNA* DNAUserData = USkelMeshDNAUtils::GetMeshDNAAsset(InGeneratedAssets.BodyMesh);
		TestNotNull(TEXT("Body SKM DNA"), DNAUserData);
		TestTrue(TEXT("Body SKM DNA Behavior Reader"), DNAUserData->GetDNAReader().IsValid());

		TestTrue(TEXT("Body SKM in metadata"), Algo::ContainsBy(InGeneratedAssets.Metadata, InGeneratedAssets.BodyMesh, &FMetaHumanGeneratedAssetMetadata::Object));
	}

	void ValidateFaceTextures(const FMetaHumanCharacterGeneratedAssets& InGeneratedAssets)
	{
		for (EFaceTextureType TextureType : TEnumRange<EFaceTextureType>())
		{
			TestTrue(TEXT("Contains Face Texture Type"), InGeneratedAssets.SynthesizedFaceTextures.Contains(TextureType));
			if (const TObjectPtr<UTexture2D>* FaceTexturePtr = InGeneratedAssets.SynthesizedFaceTextures.Find(TextureType))
			{
				const UTexture2D* FaceTexture = *FaceTexturePtr;
				TestNotNull(TEXT("Face Texture is not null"), FaceTexture);
				TestTrue(TEXT("Face Texture Source"), FaceTexture && FaceTexture->Source.IsValid());
				TestTrue(TEXT("Face Texture in metadata"), Algo::ContainsBy(InGeneratedAssets.Metadata, FaceTexture, &FMetaHumanGeneratedAssetMetadata::Object));
			}
		}
	}

	void ValidateBodyTextures(const FMetaHumanCharacterGeneratedAssets& InGeneratedAssets)
	{
		for (EBodyTextureType TextureType : TEnumRange<EBodyTextureType>())
		{
			TestTrue(TEXT("Contains Body Texture Type"), InGeneratedAssets.BodyTextures.Contains(TextureType));
			if (const TObjectPtr<UTexture2D>* BodyTexturePtr = InGeneratedAssets.BodyTextures.Find(TextureType))
			{
				const UTexture2D* BodyTexture = *BodyTexturePtr;
				TestNotNull(TEXT("Body Texture is not null"), BodyTexture);
				TestTrue(TEXT("Body Texture Source"), BodyTexture && BodyTexture->Source.IsValid());
				//TestTrue(TEXT("Body Face in metadata"), Algo::ContainsBy(InGeneratedAssets.Metadata, BodyTexture, &FMetaHumanGeneratedAssetMetadata::Object));
			}
		}
	}

	void ValidateFaceSKMMaterials(TNotNull<USkeletalMesh*> InFaceMesh)
	{
		const TArray<FName> SkinSlotNames =
		{
			FMetaHumanCharacterSkinMaterials::GetSkinMaterialSlotName(EMetaHumanCharacterSkinMaterialSlot::LOD0),
			FMetaHumanCharacterSkinMaterials::GetSkinMaterialSlotName(EMetaHumanCharacterSkinMaterialSlot::LOD1),
			FMetaHumanCharacterSkinMaterials::GetSkinMaterialSlotName(EMetaHumanCharacterSkinMaterialSlot::LOD2),
			FMetaHumanCharacterSkinMaterials::GetSkinMaterialSlotName(EMetaHumanCharacterSkinMaterialSlot::LOD3),
			FMetaHumanCharacterSkinMaterials::GetSkinMaterialSlotName(EMetaHumanCharacterSkinMaterialSlot::LOD4),
			FMetaHumanCharacterSkinMaterials::GetSkinMaterialSlotName(EMetaHumanCharacterSkinMaterialSlot::LOD5to7),
			FMetaHumanCharacterSkinMaterials::EyeLeftSlotName,
			FMetaHumanCharacterSkinMaterials::EyeRightSlotName,
			FMetaHumanCharacterSkinMaterials::SalivaSlotName,
			FMetaHumanCharacterSkinMaterials::EyeShellSlotName,
			FMetaHumanCharacterSkinMaterials::EyeEdgeSlotName,
			FMetaHumanCharacterSkinMaterials::TeethSlotName,
			FMetaHumanCharacterSkinMaterials::EyelashesSlotName,
			FMetaHumanCharacterSkinMaterials::EyelashesHiLodSlotName,
		};

		for (const FName& SlotName : SkinSlotNames)
		{
			FSkeletalMaterial* MaterialSlot = Algo::FindBy(InFaceMesh->GetMaterials(), SlotName, &FSkeletalMaterial::MaterialSlotName);
			TestNotNull("Face Material Slot", MaterialSlot);
			if (MaterialSlot)
			{
				TestNotNull("Face Material Interface for Slot", MaterialSlot->MaterialInterface.Get());
			}
		}
	}

	void ValidateFaceSKMMaterials(TNotNull<USkeletalMesh*> InFaceMesh, const FMetaHumanCharacterFaceMaterialSet& InExpectedMaterialSet)
	{
		auto ValidateSkinMaterial = [this, InFaceMesh](FName InSlotName, const UMaterialInterface* InExpectedMaterialInterface)
			{
				FSkeletalMaterial* MaterialSlot = Algo::FindBy(InFaceMesh->GetMaterials(), InSlotName, &FSkeletalMaterial::MaterialSlotName);
				TestNotNull("Face Material Slot", MaterialSlot);

				if (MaterialSlot)
				{
					TestNotNull("Face Material Interface for Slot", MaterialSlot->MaterialInterface.Get());
					TestEqual<const UMaterialInterface*>(TEXT("Face Material Interface for Slot"), MaterialSlot->MaterialInterface.Get(), InExpectedMaterialInterface);
				}
			};

		FMetaHumanCharacterSkinMaterials::ForEachFaceMaterialSlot(InExpectedMaterialSet, ValidateSkinMaterial);
	}

	TObjectPtr<UMetaHumanCharacter> Character;
	TObjectPtr<UObject> GeneratedOuter;

END_DEFINE_SPEC(FMetaHumanCharacterEditorSubsystemTest)


void FMetaHumanCharacterEditorSubsystemTest::Define()
{
	BeforeEach([this]()
		{
			UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterSubsystem = UMetaHumanCharacterEditorSubsystem::Get();
			TestNotNull(TEXT("MetaHumanCharacterSubsystem"), MetaHumanCharacterSubsystem);
			
			if (!Character)
			{
				Character = NewObject<UMetaHumanCharacter>(GetTransientPackage());
				TestFalse(TEXT("Character is not valid"), Character->IsCharacterValid());
				TestTrue(TEXT("Initial FaceStateData is empty"), Character->GetFaceStateData().GetSize() == 0);
 
				MetaHumanCharacterSubsystem->InitializeMetaHumanCharacter(Character);

				// Create test textures so that TryGenerateCharacterAssets() generates Source for them
				TestTrue(TEXT("Add Character to Editor Subsystem"), MetaHumanCharacterSubsystem->TryAddObjectToEdit(Character));
				FImage BlankImage;
				BlankImage.Init(2048, 2048, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
				for (EFaceTextureType TextureType : TEnumRange<EFaceTextureType>())
				{
					Character->StoreSynthesizedFaceTexture(TextureType, BlankImage);
				}
				for (EBodyTextureType TextureType : TEnumRange<EBodyTextureType>())
				{
					Character->StoreHighResBodyTexture(TextureType, BlankImage);
				}
				Character->SetHasHighResolutionTextures(true);
				MetaHumanCharacterSubsystem->RemoveObjectToEdit(Character);
			}
			TestNotNull(TEXT("Character is not null"), Character.Get());
			TestTrue(TEXT("Character is valid"), Character->IsCharacterValid());

			if (!GeneratedOuter)
			{
				// Prepare an Outer package for generated assets
				GeneratedOuter = CreatePackage(TEXT("/Engine/Transient/MH_GeneratedAssets_Test"));
			}
			TestNotNull(TEXT("Generated Outer Package"), GeneratedOuter.Get());
		});

	AfterEach([this]()
		{
			UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterSubsystem = UMetaHumanCharacterEditorSubsystem::Get();
			TestNotNull(TEXT("MetaHumanCharacterSubsystem"), MetaHumanCharacterSubsystem);

			MetaHumanCharacterSubsystem->RemoveObjectToEdit(Character);
		});

	It("TestTryAddObjectToEdit", [this]()
		{
			// Ensure test data are setup and created
			TestNotNull(TEXT("Character is not null"), Character.Get());
			TestTrue(TEXT("Character is valid"), Character->IsCharacterValid());

			// Prevent the Character from being GC'ed as creating SKMs from DNAs triggers GC (see CVarMHCRebuildMeshDescriptionAfterInterchange)
			FGCObjectScopeGuard Guard(Character);

			UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterSubsystem = UMetaHumanCharacterEditorSubsystem::Get();
			TestNotNull(TEXT("MetaHumanCharacterSubsystem"), MetaHumanCharacterSubsystem);
			TestTrue(TEXT("Add Character to Editor Subsystem"), MetaHumanCharacterSubsystem->TryAddObjectToEdit(Character));

			const TSharedRef<FMetaHumanCharacterEditorData>* CharacterEditorDataPtr = MetaHumanCharacterSubsystem->GetMetaHumanCharacterEditorData(Character);
			TestNotNull(TEXT("Character Editor Data is not null"), CharacterEditorDataPtr);

			// Test the editor data contains SKMs and any materials
			if (CharacterEditorDataPtr)
			{
				const FMetaHumanCharacterEditorData& CharacterEditorData = CharacterEditorDataPtr->Get();
				TestNotNull(TEXT("Character Editor Data contains Face Mesh"), CharacterEditorData.FaceMesh.Get());
				TestNotNull(TEXT("Character Editor Data contains Body Mesh"), CharacterEditorData.BodyMesh.Get());

				TestFalse(TEXT("Character Editor Data has Face materials assigned"), CharacterEditorData.HeadMaterials.Skin.IsEmpty());
				TestNotNull(TEXT("Character Editor Data has EyeLeft material assigned"), CharacterEditorData.HeadMaterials.EyeLeft.Get());
				TestNotNull(TEXT("Character Editor Data has EyeRight material assigned"), CharacterEditorData.HeadMaterials.EyeRight.Get());
				TestNotNull(TEXT("Character Editor Data has EyeShell material assigned"), CharacterEditorData.HeadMaterials.EyeShell.Get());
				TestNotNull(TEXT("Character Editor Data has LacrimalFluid material assigned"), CharacterEditorData.HeadMaterials.LacrimalFluid.Get());
				TestNotNull(TEXT("Character Editor Data has Teeth material assigned"), CharacterEditorData.HeadMaterials.Teeth.Get());
				TestNotNull(TEXT("Character Editor Data has Eyelashes material assigned"), CharacterEditorData.HeadMaterials.Eyelashes.Get());
				TestNotNull(TEXT("Character Editor Data has EyelashesHiLods material assigned"), CharacterEditorData.HeadMaterials.EyelashesHiLods.Get());

				ValidateFaceSKMMaterials(CharacterEditorData.FaceMesh);
				ValidateFaceSKMMaterials(CharacterEditorData.FaceMesh, CharacterEditorData.HeadMaterials);

				if (FSkeletalMaterial* MaterialSlot = Algo::FindBy(
					CharacterEditorData.BodyMesh->GetMaterials(), FMetaHumanCharacterSkinMaterials::BodySlotName, &FSkeletalMaterial::MaterialSlotName))
				{
					TestEqual<const UMaterialInterface*>(TEXT("Body Material Interface for Slot"), 
						MaterialSlot->MaterialInterface, Cast<const UMaterialInterface>(CharacterEditorData.BodyMaterial));
				}
			}

		});

	It("TestTryGenerateCharacterAssets", [this]()
		{
			// Ensure test data are setup and created
			TestNotNull(TEXT("Character is not null"), Character.Get());
			TestTrue(TEXT("Character is valid"), Character->IsCharacterValid());
			TestNotNull(TEXT("Generated Outer Package"), GeneratedOuter.Get());

			// Prevent the edited assets from being GC'ed as creating SKMs from DNAs triggers GC (see CVarMHCRebuildMeshDescriptionAfterInterchange)
			TGCObjectsScopeGuard<UObject> Guard({ Character, GeneratedOuter });

			UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterSubsystem = UMetaHumanCharacterEditorSubsystem::Get();
			TestNotNull(TEXT("MetaHumanCharacterSubsystem"), MetaHumanCharacterSubsystem);
			TestTrue(TEXT("Add Character to Editor Subsystem"), MetaHumanCharacterSubsystem->TryAddObjectToEdit(Character));

			FMetaHumanCharacterGeneratedAssets GeneratedAssets;
			TestTrue("Generate Character Assets", MetaHumanCharacterSubsystem->TryGenerateCharacterAssets(Character, GeneratedOuter, GeneratedAssets));
			ValidateGeneratedAssets(GeneratedAssets);
		});
}

#endif
