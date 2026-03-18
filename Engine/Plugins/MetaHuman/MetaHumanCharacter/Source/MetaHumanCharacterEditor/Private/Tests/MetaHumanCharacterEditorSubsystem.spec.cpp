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
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "MeshDescription.h"
#include "SkeletalMeshAttributes.h"
#include "MetaHumanRigEvaluatedState.h"
#include "MetaHumanCharacterSkelMeshUtils.h"
#include "MetaHumanCommonDataUtils.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectArray.h"


#if WITH_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FMetaHumanCharacterEditorSubsystemTest, "MetaHumanCreator.EditorSubsystem", EAutomationTestFlags::EngineFilter | EAutomationTestFlags::EditorContext)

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
			if (DNAUserData)
			{
				TestTrue(TEXT("Face SKM DNA Behavior Reader"), DNAUserData->GetDNAReader().IsValid());
			}

			TestTrue(TEXT("Face SKM in metadata"), Algo::ContainsBy(InGeneratedAssets.Metadata, FaceMesh, &FMetaHumanGeneratedAssetMetadata::Object));
		}
	}

	void ValidateBodySKM(const FMetaHumanCharacterGeneratedAssets& InGeneratedAssets)
	{
		TestNotNull(TEXT("Body Mesh"), InGeneratedAssets.BodyMesh.Get());
		TestNotNull(TEXT("Body Physics Asset"), InGeneratedAssets.PhysicsAsset.Get());

		UDNA* DNAUserData = USkelMeshDNAUtils::GetMeshDNAAsset(InGeneratedAssets.BodyMesh);
		TestNotNull(TEXT("Body SKM DNA"), DNAUserData);
		if (DNAUserData)
		{
			TestTrue(TEXT("Body SKM DNA Behavior Reader"), DNAUserData->GetDNAReader().IsValid());
		}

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
				// TODO: Body textures are not currently tracked in GeneratedAssets.Metadata
				//TestTrue(TEXT("Body Texture in metadata"), Algo::ContainsBy(InGeneratedAssets.Metadata, BodyTexture, &FMetaHumanGeneratedAssetMetadata::Object));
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
			TestNotNull(TEXT("Face Material Slot"), MaterialSlot);
			if (MaterialSlot)
			{
				TestNotNull(TEXT("Face Material Interface for Slot"), MaterialSlot->MaterialInterface.Get());
			}
		}
	}

	void ValidateFaceSKMMaterials(TNotNull<USkeletalMesh*> InFaceMesh, const FMetaHumanCharacterFaceMaterialSet& InExpectedMaterialSet)
	{
		auto ValidateSkinMaterial = [this, InFaceMesh](FName InSlotName, const UMaterialInterface* InExpectedMaterialInterface)
			{
				FSkeletalMaterial* MaterialSlot = Algo::FindBy(InFaceMesh->GetMaterials(), InSlotName, &FSkeletalMaterial::MaterialSlotName);
				TestNotNull(TEXT("Face Material Slot"), MaterialSlot);

				if (MaterialSlot)
				{
					TestNotNull(TEXT("Face Material Interface for Slot"), MaterialSlot->MaterialInterface.Get());
					TestEqual<const UMaterialInterface*>(TEXT("Face Material Interface for Slot"), MaterialSlot->MaterialInterface.Get(), InExpectedMaterialInterface);
				}
			};

		FMetaHumanCharacterSkinMaterials::ForEachFaceMaterialSlot(InExpectedMaterialSet, ValidateSkinMaterial);
	}

	/** Compare two FSharedBuffers for byte equality */
	bool AreBuffersEqual(const FSharedBuffer& A, const FSharedBuffer& B)
	{
		if (A.GetSize() != B.GetSize())
		{
			return false;
		}
		if (A.GetSize() == 0)
		{
			return true;
		}
		return FMemory::Memcmp(A.GetData(), B.GetData(), A.GetSize()) == 0;
	}

	/** Check if vertex arrays differ beyond tolerance */
	bool DoVerticesDiffer(const TArray<FVector3f>& InA, const TArray<FVector3f>& InB, float InTolerance = 0.001f)
	{
		if (InA.Num() != InB.Num())
		{
			return true;
		}
		for (int32 Index = 0; Index < InA.Num(); ++Index)
		{
			if (!InA[Index].Equals(InB[Index], InTolerance))
			{
				return true;
			}
		}
		return false;
	}

	/** Snapshot LOD0 vertex positions from a skeletal mesh */
	TArray<FVector3f> SnapshotLOD0Positions(const USkeletalMesh* InMesh)
	{
		TArray<FVector3f> Result;
		const FSkeletalMeshModel* Model = InMesh->GetImportedModel();
		if (!Model || Model->LODModels.Num() == 0)
		{
			return Result;
		}
		TArray<FSoftSkinVertex> Verts;
		Model->LODModels[0].GetVertices(Verts);
		Result.Reserve(Verts.Num());
		for (const FSoftSkinVertex& V : Verts)
		{
			Result.Add(V.Position);
		}
		return Result;
	}

	/** Common setup: create a character, initialize it, and add it for editing */
	bool SetupCharacterForEditing()
	{
		Character = TStrongObjectPtr<UMetaHumanCharacter>(NewObject<UMetaHumanCharacter>(GetTransientPackage()));
		UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
		TestNotNull(TEXT("Subsystem"), Subsystem);
		if (!Subsystem)
		{
			return false;
		}
		
		Subsystem->InitializeMetaHumanCharacter(Character.Get());
		
		return TestTrue(TEXT("Add Character for editing"), Subsystem->TryAddObjectToEdit(Character.Get()));
	}

	TStrongObjectPtr<UMetaHumanCharacter> Character;
	TStrongObjectPtr<UObject> GeneratedOuter;

END_DEFINE_SPEC(FMetaHumanCharacterEditorSubsystemTest)


void FMetaHumanCharacterEditorSubsystemTest::Define()
{
	// =========================================================================
	// Asset Generation Tests
	// =========================================================================
	Describe("AssetGeneration", [this]()
	{
		BeforeEach([this]()
		{
			UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterSubsystem = UMetaHumanCharacterEditorSubsystem::Get();
			TestNotNull(TEXT("MetaHumanCharacterSubsystem"), MetaHumanCharacterSubsystem);

			if (!Character)
			{
				Character = TStrongObjectPtr<UMetaHumanCharacter>(NewObject<UMetaHumanCharacter>(GetTransientPackage()));
				TestFalse(TEXT("Character is not valid"), Character->IsCharacterValid());
				TestTrue(TEXT("Initial FaceStateData is empty"), Character->GetFaceStateData().GetSize() == 0);

				MetaHumanCharacterSubsystem->InitializeMetaHumanCharacter(Character.Get());

				// Create test textures so that TryGenerateCharacterAssets() generates Source for them
				TestTrue(TEXT("Add Character to Editor Subsystem"), MetaHumanCharacterSubsystem->TryAddObjectToEdit(Character.Get()));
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
				MetaHumanCharacterSubsystem->RemoveObjectToEdit(Character.Get());
			}
			TestNotNull(TEXT("Character is not null"), Character.Get());
			TestTrue(TEXT("Character is valid"), Character->IsCharacterValid());

			if (!GeneratedOuter)
			{
				GeneratedOuter.Reset(CreatePackage(TEXT("/Engine/Transient/MH_GeneratedAssets_Test")));
			}
			TestNotNull(TEXT("Generated Outer Package"), GeneratedOuter.Get());
		});

		AfterEach([this]()
		{
			UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterSubsystem = UMetaHumanCharacterEditorSubsystem::Get();
			TestNotNull(TEXT("MetaHumanCharacterSubsystem"), MetaHumanCharacterSubsystem);

			if (Character.IsValid() && MetaHumanCharacterSubsystem->IsObjectAddedForEditing(Character.Get()))
			{
				MetaHumanCharacterSubsystem->RemoveObjectToEdit(Character.Get());
			}
		});

		It("should create editor data with valid meshes and materials", [this]()
		{
			// Ensure test data are setup and created
			TestNotNull(TEXT("Character is not null"), Character.Get());
			TestTrue(TEXT("Character is valid"), Character->IsCharacterValid());

			// TStrongObjectPtr prevents GC — no FGCObjectScopeGuard needed

			UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterSubsystem = UMetaHumanCharacterEditorSubsystem::Get();
			TestNotNull(TEXT("MetaHumanCharacterSubsystem"), MetaHumanCharacterSubsystem);
			TestTrue(TEXT("Add Character to Editor Subsystem"), MetaHumanCharacterSubsystem->TryAddObjectToEdit(Character.Get()));

			const TSharedRef<FMetaHumanCharacterEditorData>* CharacterEditorDataPtr = MetaHumanCharacterSubsystem->GetMetaHumanCharacterEditorData(Character.Get());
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

	It("should generate character assets with valid SKMs and textures", [this]()
		{
			// Ensure test data are setup and created
			TestNotNull(TEXT("Character is not null"), Character.Get());
			TestTrue(TEXT("Character is valid"), Character->IsCharacterValid());
			TestNotNull(TEXT("Generated Outer Package"), GeneratedOuter.Get());

			// TStrongObjectPtr prevents GC — no TGCObjectsScopeGuard needed

			UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterSubsystem = UMetaHumanCharacterEditorSubsystem::Get();
			TestNotNull(TEXT("MetaHumanCharacterSubsystem"), MetaHumanCharacterSubsystem);
			TestTrue(TEXT("Add Character to Editor Subsystem"), MetaHumanCharacterSubsystem->TryAddObjectToEdit(Character.Get()));

			FMetaHumanCharacterGeneratedAssets GeneratedAssets;
			TestTrue(TEXT("Generate Character Assets"), MetaHumanCharacterSubsystem->TryGenerateCharacterAssets(Character.Get(), GeneratedOuter.Get(), GeneratedAssets));
			ValidateGeneratedAssets(GeneratedAssets);
		});
	}); // end AssetGeneration

	// =========================================================================
	// Lifecycle Tests
	// =========================================================================
	Describe("Lifecycle", [this]()
	{
		AfterEach([this]()
		{
			UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
			if (Subsystem && Character.IsValid() && Subsystem->IsObjectAddedForEditing(Character.Get()))
			{
				Subsystem->RemoveObjectToEdit(Character.Get());
			}
			Character.Reset();
		});

		Describe("InitializeMetaHumanCharacter", [this]()
		{
			It("should populate face and body state data", [this]()
			{
				Character = TStrongObjectPtr<UMetaHumanCharacter>(NewObject<UMetaHumanCharacter>(GetTransientPackage()));
				TestTrue(TEXT("Face state empty before init"), Character->GetFaceStateData().GetSize() == 0);
				TestTrue(TEXT("Body state empty before init"), Character->GetBodyStateData().GetSize() == 0);

				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);
				Subsystem->InitializeMetaHumanCharacter(Character.Get());

				TestTrue(TEXT("Face state populated"), Character->GetFaceStateData().GetSize() > 0);
				TestTrue(TEXT("Body state populated"), Character->GetBodyStateData().GetSize() > 0);
			});
		});

		Describe("TryAddObjectToEdit", [this]()
		{
			It("should succeed for a valid initialized character", [this]()
			{
				Character = TStrongObjectPtr<UMetaHumanCharacter>(NewObject<UMetaHumanCharacter>(GetTransientPackage()));
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);
				Subsystem->InitializeMetaHumanCharacter(Character.Get());

				TestTrue(TEXT("Add succeeds"), Subsystem->TryAddObjectToEdit(Character.Get()));
				TestTrue(TEXT("Is added"), Subsystem->IsObjectAddedForEditing(Character.Get()));
			});

			It("should create editor data with valid meshes", [this]()
			{
				Character = TStrongObjectPtr<UMetaHumanCharacter>(NewObject<UMetaHumanCharacter>(GetTransientPackage()));
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);
				Subsystem->InitializeMetaHumanCharacter(Character.Get());
				TestTrue(TEXT("Add Character to Editor Subsystem"), Subsystem->TryAddObjectToEdit(Character.Get()));

				const TSharedRef<FMetaHumanCharacterEditorData>* CharacterEditorDataPtr = Subsystem->GetMetaHumanCharacterEditorData(Character.Get());
				TestNotNull(TEXT("Editor data"), CharacterEditorDataPtr);
				if (CharacterEditorDataPtr)
				{
					TestNotNull(TEXT("Face mesh"), CharacterEditorDataPtr->Get().FaceMesh.Get());
					TestNotNull(TEXT("Body mesh"), CharacterEditorDataPtr->Get().BodyMesh.Get());
				}
			});

			It("should reject adding the same character twice", [this]()
			{
				Character = TStrongObjectPtr<UMetaHumanCharacter>(NewObject<UMetaHumanCharacter>(GetTransientPackage()));
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);
				Subsystem->InitializeMetaHumanCharacter(Character.Get());
				TestTrue(TEXT("First add succeeds"), Subsystem->TryAddObjectToEdit(Character.Get()));

				AddExpectedError(TEXT("already added for editing"), EAutomationExpectedErrorFlags::Contains);
				TestFalse(TEXT("Second add fails"), Subsystem->TryAddObjectToEdit(Character.Get()));
				TestTrue(TEXT("Still added"), Subsystem->IsObjectAddedForEditing(Character.Get()));
			});

			It("should support multiple different characters", [this]()
			{
				Character = TStrongObjectPtr<UMetaHumanCharacter>(NewObject<UMetaHumanCharacter>(GetTransientPackage()));
				TStrongObjectPtr<UMetaHumanCharacter> Character2(NewObject<UMetaHumanCharacter>(GetTransientPackage()));

				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);
				Subsystem->InitializeMetaHumanCharacter(Character.Get());
				Subsystem->InitializeMetaHumanCharacter(Character2.Get());

				TestTrue(TEXT("Add first"), Subsystem->TryAddObjectToEdit(Character.Get()));
				TestTrue(TEXT("Add second"), Subsystem->TryAddObjectToEdit(Character2.Get()));
				TestTrue(TEXT("First is editing"), Subsystem->IsObjectAddedForEditing(Character.Get()));
				TestTrue(TEXT("Second is editing"), Subsystem->IsObjectAddedForEditing(Character2.Get()));

				Subsystem->RemoveObjectToEdit(Character2.Get());
			});
		});

		Describe("IsObjectAddedForEditing", [this]()
		{
			It("should return true for added character", [this]()
			{
				Character = TStrongObjectPtr<UMetaHumanCharacter>(NewObject<UMetaHumanCharacter>(GetTransientPackage()));
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);
				Subsystem->InitializeMetaHumanCharacter(Character.Get());
				TestTrue(TEXT("Add succeeds"), Subsystem->TryAddObjectToEdit(Character.Get()));
				TestTrue(TEXT("Is added"), Subsystem->IsObjectAddedForEditing(Character.Get()));
			});

			It("should return false for non-added character", [this]()
			{
				Character = TStrongObjectPtr<UMetaHumanCharacter>(NewObject<UMetaHumanCharacter>(GetTransientPackage()));
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);
				Subsystem->InitializeMetaHumanCharacter(Character.Get());
				TestFalse(TEXT("Not added"), Subsystem->IsObjectAddedForEditing(Character.Get()));
			});

			It("should return false after RemoveObjectToEdit", [this]()
			{
				Character = TStrongObjectPtr<UMetaHumanCharacter>(NewObject<UMetaHumanCharacter>(GetTransientPackage()));
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);
				Subsystem->InitializeMetaHumanCharacter(Character.Get());
				TestTrue(TEXT("Add for edit"), Subsystem->TryAddObjectToEdit(Character.Get()));
				Subsystem->RemoveObjectToEdit(Character.Get());
				TestFalse(TEXT("Not added after remove"), Subsystem->IsObjectAddedForEditing(Character.Get()));
			});
		});

		Describe("RemoveObjectToEdit", [this]()
		{
			It("should clean up editor data", [this]()
			{
				Character = TStrongObjectPtr<UMetaHumanCharacter>(NewObject<UMetaHumanCharacter>(GetTransientPackage()));
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);
				Subsystem->InitializeMetaHumanCharacter(Character.Get());
				TestTrue(TEXT("Add for edit"), Subsystem->TryAddObjectToEdit(Character.Get()));

				TestNotNull(TEXT("Data exists before"), Subsystem->GetMetaHumanCharacterEditorData(Character.Get()));
				Subsystem->RemoveObjectToEdit(Character.Get());
				TestNull(TEXT("Data gone after"), Subsystem->GetMetaHumanCharacterEditorData(Character.Get()));
			});

			It("should be safe for non-added character", [this]()
			{
				Character = TStrongObjectPtr<UMetaHumanCharacter>(NewObject<UMetaHumanCharacter>(GetTransientPackage()));
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);
				Subsystem->InitializeMetaHumanCharacter(Character.Get());
				AddExpectedError(TEXT("was not previously opened"), EAutomationExpectedErrorFlags::Contains);
				Subsystem->RemoveObjectToEdit(Character.Get());
			});
		});
	});

	// =========================================================================
	// Face State Tests
	// =========================================================================
	Describe("FaceState", [this]()
	{
		BeforeEach([this]()
		{
			SetupCharacterForEditing();
		});

		AfterEach([this]()
		{
			UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
			if (Subsystem && Character.IsValid() && Subsystem->IsObjectAddedForEditing(Character.Get()))
			{
				Subsystem->RemoveObjectToEdit(Character.Get());
			}
			Character.Reset();
		});

		Describe("GetFaceState and CopyFaceState", [this]()
		{
			It("should return valid face state for editing character", [this]()
			{
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);

				TSharedRef<const FMetaHumanCharacterIdentity::FState> State = Subsystem->GetFaceState(Character.Get());
				FMetaHumanRigEvaluatedState Eval = State->Evaluate();
				TestTrue(TEXT("State has vertices"), Eval.Vertices.Num() > 0);
			});

			It("should return independent mutable copy", [this]()
			{
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);

				TSharedRef<FMetaHumanCharacterIdentity::FState> Copy = Subsystem->CopyFaceState(Character.Get());
				FMetaHumanRigEvaluatedState EvalBefore = Copy->Evaluate();

				Copy->Randomize(1.0f);
				FMetaHumanRigEvaluatedState SubsystemEval = Subsystem->GetFaceState(Character.Get())->Evaluate();

				TestFalse(TEXT("Copy Randomize did not affect subsystem state"), DoVerticesDiffer(EvalBefore.Vertices, SubsystemEval.Vertices));
			});
		});

		Describe("ApplyFaceState", [this]()
		{
			It("should update evaluated vertices and LOD model", [this]()
			{
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);

				const TSharedRef<FMetaHumanCharacterEditorData>* CharacterEditorDataPtr = Subsystem->GetMetaHumanCharacterEditorData(Character.Get());
				TestNotNull(TEXT("Editor data"), CharacterEditorDataPtr);
				if (CharacterEditorDataPtr)
				{
					TArray<FVector3f> LODBefore = SnapshotLOD0Positions(CharacterEditorDataPtr->Get().FaceMesh);

					TSharedRef<FMetaHumanCharacterIdentity::FState> Modified = Subsystem->CopyFaceState(Character.Get());
					Modified->Randomize(1.0f);
					Subsystem->ApplyFaceState(Character.Get(), Modified);

					TArray<FVector3f> LODAfter = SnapshotLOD0Positions(CharacterEditorDataPtr->Get().FaceMesh);
					TestTrue(TEXT("LOD0 has vertices after apply"), LODAfter.Num() > 0);
					TestTrue(TEXT("Face LOD0 vertices changed after apply"), DoVerticesDiffer(LODBefore, LODAfter));
				}
			});

			It("should fire OnFaceStateChanged delegate", [this]()
			{
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);

				bool bDelegateFired = false;
				FDelegateHandle Handle = Subsystem->OnFaceStateChanged(Character.Get()).AddLambda([&bDelegateFired]() { bDelegateFired = true; });

				TSharedRef<FMetaHumanCharacterIdentity::FState> Copy = Subsystem->CopyFaceState(Character.Get());
				Subsystem->ApplyFaceState(Character.Get(), Copy);

				TestTrue(TEXT("Delegate fired"), bDelegateFired);
				Subsystem->OnFaceStateChanged(Character.Get()).Remove(Handle);
			});
		});

		Describe("CommitFaceState", [this]()
		{
			It("should update serialized buffer on character", [this]()
			{
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);

				TSharedRef<FMetaHumanCharacterIdentity::FState> Modified = Subsystem->CopyFaceState(Character.Get());
				Modified->Randomize(1.0f);

				FSharedBuffer BufBefore = Character->GetFaceStateData();
				Subsystem->CommitFaceState(Character.Get(), Modified);
				FSharedBuffer BufAfter = Character->GetFaceStateData();

				TestTrue(TEXT("Buffer size > 0"), BufAfter.GetSize() > 0);
				TestFalse(TEXT("Face state buffer changed after commit"), AreBuffersEqual(BufBefore, BufAfter));
			});
		});

		Describe("Landmarks", [this]()
		{
			It("should return landmark positions", [this]()
			{
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);

				TArray<FVector3f> Landmarks = Subsystem->GetFaceLandmarks(Character.Get());
				TestTrue(TEXT("Has landmarks"), Landmarks.Num() > 0);
			});

			It("should translate a landmark and change vertices", [this]()
			{
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);

				TArray<FVector3f> LandmarksBefore = Subsystem->GetFaceLandmarks(Character.Get());
				if (LandmarksBefore.Num() > 0)
				{
					FMetaHumanRigEvaluatedState EvalBefore = Subsystem->GetFaceState(Character.Get())->Evaluate();

					TSharedRef<const FMetaHumanCharacterIdentity::FState> StateCopy = Subsystem->GetFaceState(Character.Get());
					const FVector3f Delta(1.0f, 0.0f, 0.0f);
					TArray<FVector3f> UpdatedLandmarks = Subsystem->TranslateFaceLandmark(Character.Get(), StateCopy, /*InLandmarkIndex*/ 0, Delta, /*bSymmetric*/ false);

					FMetaHumanRigEvaluatedState EvalAfter = Subsystem->GetFaceState(Character.Get())->Evaluate();
					TestTrue(TEXT("Vertices changed after landmark translate"), DoVerticesDiffer(EvalBefore.Vertices, EvalAfter.Vertices));
				}
			});
		});

		Describe("ModelCoefficients", [this]()
		{
			It("should get face model coefficients", [this]()
			{
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);

				TArray<float> Coefficients;
				Subsystem->GetFaceModelCoefficients(Character.Get(), Coefficients);
				TestTrue(TEXT("Has coefficients"), Coefficients.Num() > 0);
			});
		});
	});

	// =========================================================================
	// Body State Tests
	// =========================================================================
	Describe("BodyState", [this]()
	{
		BeforeEach([this]()
		{
			if (!SetupCharacterForEditing())
			{
				return;
			}
		});

		AfterEach([this]()
		{
			UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
			if (Subsystem && Character.IsValid() && Subsystem->IsObjectAddedForEditing(Character.Get()))
			{
				Subsystem->RemoveObjectToEdit(Character.Get());
			}
			Character.Reset();
		});

		Describe("GetBodyState and CopyBodyState", [this]()
		{
			It("should return valid body state with vertices", [this]()
			{
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);

				TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> State = Subsystem->GetBodyState(Character.Get());
				FMetaHumanRigEvaluatedState Eval = State->GetVerticesAndVertexNormals();
				TestTrue(TEXT("Has body vertices"), Eval.Vertices.Num() > 0);
			});

			It("should return independent mutable copy", [this]()
			{
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);

				TSharedRef<FMetaHumanCharacterBodyIdentity::FState> Copy = Subsystem->CopyBodyState(Character.Get());
				FMetaHumanRigEvaluatedState EvalBefore = Copy->GetVerticesAndVertexNormals();

				Copy->SetGlobalDeltaScale(0.5f);
				FMetaHumanRigEvaluatedState SubsystemEval = Subsystem->GetBodyState(Character.Get())->GetVerticesAndVertexNormals();

				TestFalse(TEXT("Copy state change did not affect subsystem state"), DoVerticesDiffer(EvalBefore.Vertices, SubsystemEval.Vertices));
			});
		});

		Describe("ApplyBodyState", [this]()
		{
			It("should update body vertices with Full mode and update LOD model", [this]()
			{
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);

				const TSharedRef<FMetaHumanCharacterEditorData>* CharacterEditorDataPtr = Subsystem->GetMetaHumanCharacterEditorData(Character.Get());
				TestNotNull(TEXT("Editor data"), CharacterEditorDataPtr);
				if (CharacterEditorDataPtr)
				{
					TArray<FVector3f> LODBefore = SnapshotLOD0Positions(CharacterEditorDataPtr->Get().BodyMesh);

					TSharedRef<FMetaHumanCharacterBodyIdentity::FState> Modified = Subsystem->CopyBodyState(Character.Get());
					Modified->SetGlobalDeltaScale(0.5f);

					Subsystem->ApplyBodyState(Character.Get(), Modified, UMetaHumanCharacterEditorSubsystem::EBodyMeshUpdateMode::Full);

					FMetaHumanRigEvaluatedState EvalAfter = Subsystem->GetBodyState(Character.Get())->GetVerticesAndVertexNormals();
					TestTrue(TEXT("Body has vertices after apply"), EvalAfter.Vertices.Num() > 0);

					TArray<FVector3f> LODAfter = SnapshotLOD0Positions(CharacterEditorDataPtr->Get().BodyMesh);
					TestTrue(TEXT("LOD0 has vertices"), LODAfter.Num() > 0);
					TestTrue(TEXT("Body LOD0 vertices changed after apply"), DoVerticesDiffer(LODBefore, LODAfter));
				}
			});

			It("apply body state with Minimal mode should not fail", [this]()
			{
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);

				TSharedRef<FMetaHumanCharacterBodyIdentity::FState> Modified = Subsystem->CopyBodyState(Character.Get());
				Modified->SetGlobalDeltaScale(0.5f);

				// Smoke test, just run with Minimal as input
				Subsystem->ApplyBodyState(Character.Get(), Modified, UMetaHumanCharacterEditorSubsystem::EBodyMeshUpdateMode::Minimal);
			});

			It("should fire OnBodyStateChanged delegate", [this]()
			{
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);

				bool bDelegateFired = false;
				FDelegateHandle Handle = Subsystem->OnBodyStateChanged(Character.Get()).AddLambda([&bDelegateFired]() { bDelegateFired = true; });

				TSharedRef<FMetaHumanCharacterBodyIdentity::FState> Copy = Subsystem->CopyBodyState(Character.Get());
				Subsystem->ApplyBodyState(Character.Get(), Copy, UMetaHumanCharacterEditorSubsystem::EBodyMeshUpdateMode::Full);

				TestTrue(TEXT("Delegate fired"), bDelegateFired);
				Subsystem->OnBodyStateChanged(Character.Get()).Remove(Handle);
			});
		});

		Describe("CommitBodyState", [this]()
		{
			It("should update serialized buffer on character", [this]()
			{
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);

				FSharedBuffer BufBefore = Character->GetBodyStateData();

				TSharedRef<FMetaHumanCharacterBodyIdentity::FState> Modified = Subsystem->CopyBodyState(Character.Get());
				Modified->SetGlobalDeltaScale(0.5f);
				Subsystem->CommitBodyState(Character.Get(), Modified);

				FSharedBuffer BufAfter = Character->GetBodyStateData();
				TestTrue(TEXT("Buffer size > 0"), BufAfter.GetSize() > 0);
				TestFalse(TEXT("Body state buffer changed after commit"), AreBuffersEqual(BufBefore, BufAfter));
			});
		});

		Describe("BodyConstraints", [this]()
		{
			It("should return valid constraints", [this]()
			{
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);

				TArray<FMetaHumanCharacterBodyConstraint> Constraints = Subsystem->GetBodyConstraints(Character.Get());
				TestTrue(TEXT("Has constraints"), Constraints.Num() > 0);
			});
		});

		Describe("BodyType", [this]()
		{
			It("should report non-fixed body type for default parametric body", [this]()
			{
				TestFalse(TEXT("Default is not fixed body type"), Character->bFixedBodyType);
			});

			It("should set scale body with SetBodyGlobalDeltaScale", [this]()
			{
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);

				Subsystem->SetBodyGlobalDeltaScale(Character.Get(), 2.0f);
				TestEqual(TEXT("Delta scale set"), Subsystem->GetBodyGlobalDeltaScale(Character.Get()), 2.0f);
			});
		});
	});

	// =========================================================================
	// DNA Rigging Tests
	// =========================================================================
	Describe("DNARigging", [this]()
	{
		BeforeEach([this]()
		{
			SetupCharacterForEditing();
		});

		AfterEach([this]()
		{
			UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
			if (Subsystem && Character.IsValid() && Subsystem->IsObjectAddedForEditing(Character.Get()))
			{
				Subsystem->RemoveObjectToEdit(Character.Get());
			}
			Character.Reset();
		});

		Describe("ApplyFaceDNA", [this]()
		{
			It("should apply DNA and update the editor face mesh DNA user data", [this]()
			{
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);

				const TSharedRef<FMetaHumanCharacterEditorData>* CharacterEditorDataPtr = Subsystem->GetMetaHumanCharacterEditorData(Character.Get());
				TestNotNull(TEXT("Editor data"), CharacterEditorDataPtr);
				
				UDNA* ArchetypeDNA = FMetaHumanCharacterSkelMeshUtils::GetArchetypeDNAAsset(EMetaHumanImportDNAType::Face, GetTransientPackage());
				TestNotNull(TEXT("Archetype DNA"), ArchetypeDNA);
				
				if (ArchetypeDNA && CharacterEditorDataPtr)
				{
					UDNA* DefaultFaceDNA = USkelMeshDNAUtils::GetMeshDNAAsset(CharacterEditorDataPtr->Get().FaceMesh);
					TestNotNull(TEXT("Face mesh has DNA asset"), DefaultFaceDNA);

					TSharedPtr<IDNAReader> ArchetypeDNAReader = ArchetypeDNA->GetDNAReader();
					TSharedPtr<IDNAReader> AppliedDNAReader = Subsystem->ApplyFaceDNA(Character.Get(), ArchetypeDNAReader);
					TestTrue(TEXT("ApplyFaceDNA returned valid reader"), AppliedDNAReader.IsValid());
					
					// Pointer comparison, no straightforward way to compare DNAs
					TestNotEqual(TEXT("Applied face DNA is not the same as default"), DefaultFaceDNA->GetDNAReader().Get(), AppliedDNAReader.Get());

					UDNA* AfterFaceDNA = USkelMeshDNAUtils::GetMeshDNAAsset(CharacterEditorDataPtr->Get().FaceMesh);
					TestNotNull(TEXT("Face mesh has DNA asset"), AfterFaceDNA);
					if (AfterFaceDNA)
					{
						TestTrue(TEXT("DNA reader valid on mesh"), AfterFaceDNA->GetDNAReader().IsValid());
					}

					// The DNA reader assigned to the SKM is a deep copy of the DNA reader returned from ApplyFaceDNA() so cannot compare as pointers
					//TestEqual(TEXT("Face mesh DNA matches the one applied to the character"), AppliedDNAReader.Get(), AfterFaceDNA->GetDNAReader().Get());
				}
			});
		});

		Describe("CommitFaceDNA", [this]()
		{
			It("should store DNA buffer in character and set rigging state to Rigged", [this]()
			{
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);

				TestEqual(TEXT("Default state is Unrigged"), Subsystem->GetRiggingState(Character.Get()), EMetaHumanCharacterRigState::Unrigged);
				TestFalse(TEXT("No face DNA before commit"), Character->HasFaceDNA());

				UDNA* ArchetypeDNA = FMetaHumanCharacterSkelMeshUtils::GetArchetypeDNAAsset(EMetaHumanImportDNAType::Face, GetTransientPackage());
				TestNotNull(TEXT("Archetype DNA"), ArchetypeDNA);
				if (ArchetypeDNA)
				{
					Subsystem->CommitFaceDNA(Character.Get(), ArchetypeDNA->GetDNAReader().ToSharedRef());

					TestTrue(TEXT("Has face DNA after commit"), Character->HasFaceDNA());
					TArray<uint8> Buffer = Character->GetFaceDNABuffer();
					TestTrue(TEXT("DNA buffer non-empty"), Buffer.Num() > 0);

					TestEqual(TEXT("State is Rigged"), Subsystem->GetRiggingState(Character.Get()), EMetaHumanCharacterRigState::Rigged);
				}
			});
		});

		Describe("ApplyBodyDNA", [this]()
		{
			It("should apply body DNA and update body mesh DNA user data", [this]()
			{
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);

				const TSharedRef<FMetaHumanCharacterEditorData>* CharacterEditorDataPtr = Subsystem->GetMetaHumanCharacterEditorData(Character.Get());
				TestNotNull(TEXT("Editor data"), CharacterEditorDataPtr);

				UDNA* BodyArchetypeDNA = FMetaHumanCharacterSkelMeshUtils::GetArchetypeDNAAsset(EMetaHumanImportDNAType::Body, GetTransientPackage());
				TestNotNull(TEXT("Body archetype DNA"), BodyArchetypeDNA);
				if (BodyArchetypeDNA && CharacterEditorDataPtr)
				{
					UDNA* DefaultBodyDNA = USkelMeshDNAUtils::GetMeshDNAAsset(CharacterEditorDataPtr->Get().BodyMesh);
					TestNotNull(TEXT("Face mesh has DNA asset"), DefaultBodyDNA);

					TSharedPtr<IDNAReader> AppliedDNAReader = Subsystem->ApplyBodyDNA(Character.Get(), BodyArchetypeDNA->GetDNAReader().ToSharedRef());
					TestTrue(TEXT("ApplyBodyDNA returned valid reader"), AppliedDNAReader.IsValid());

					// Pointer comparison, no straightforward way to compare DNAs
					TestNotEqual(TEXT("Applied body DNA is not the same as default"), DefaultBodyDNA->GetDNAReader().Get(), AppliedDNAReader.Get());

					UDNA* MeshDNA = USkelMeshDNAUtils::GetMeshDNAAsset(CharacterEditorDataPtr->Get().BodyMesh);
					TestNotNull(TEXT("Body mesh has DNA asset"), MeshDNA);
				}
			});
		});

		Describe("CommitBodyDNA", [this]()
		{
			It("should store body DNA buffer in character", [this]()
			{
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);

				TestFalse(TEXT("No body DNA before commit"), Character->HasBodyDNA());

				UDNA* BodyArchetypeDNA = FMetaHumanCharacterSkelMeshUtils::GetArchetypeDNAAsset(EMetaHumanImportDNAType::Body, GetTransientPackage());
				if (BodyArchetypeDNA)
				{
					const bool bFixedBodyType = true;
					Subsystem->CommitBodyDNA(Character.Get(), BodyArchetypeDNA->GetDNAReader().ToSharedRef(), bFixedBodyType);

					TestTrue(TEXT("Has body DNA"), Character->HasBodyDNA());
					TArray<uint8> Buffer = Character->GetBodyDNABuffer();
					TestTrue(TEXT("Body DNA buffer non-empty"), Buffer.Num() > 0);
				}
			});
		});

		Describe("RemoveFaceRig", [this]()
		{
			It("should clear DNA and rigging state to Unrigged", [this]()
			{
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);

				UDNA* ArchetypeDNA = FMetaHumanCharacterSkelMeshUtils::GetArchetypeDNAAsset(EMetaHumanImportDNAType::Face, GetTransientPackage());
				if (ArchetypeDNA)
				{
					Subsystem->CommitFaceDNA(Character.Get(), ArchetypeDNA->GetDNAReader().ToSharedRef());
					TestTrue(TEXT("Has DNA before remove"), Character->HasFaceDNA());

					Subsystem->RemoveFaceRig(Character.Get());

					TestFalse(TEXT("No face DNA after remove"), Character->HasFaceDNA());
					TestTrue(TEXT("DNA buffer cleared"), Character->GetFaceDNABuffer().Num() == 0);
					TestEqual(TEXT("Back to Unrigged"), Subsystem->GetRiggingState(Character.Get()), EMetaHumanCharacterRigState::Unrigged);
				}
			});
		});

		Describe("RemoveBodyRig", [this]()
		{
			It("should clear body DNA and revert mesh", [this]()
			{
				UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
				TestNotNull(TEXT("Subsystem"), Subsystem);

				UDNA* BodyArchetypeDNA = FMetaHumanCharacterSkelMeshUtils::GetArchetypeDNAAsset(EMetaHumanImportDNAType::Body, GetTransientPackage());
				if (BodyArchetypeDNA)
				{
					const bool bFixedBodyType = true;
					Subsystem->CommitBodyDNA(Character.Get(), BodyArchetypeDNA->GetDNAReader().ToSharedRef(), bFixedBodyType);
					TestTrue(TEXT("Has body DNA before remove"), Character->HasBodyDNA());

					Subsystem->RemoveBodyRig(Character.Get());

					TestFalse(TEXT("No body DNA after remove"), Character->HasBodyDNA());
					TestTrue(TEXT("Body DNA buffer cleared"), Character->GetBodyDNABuffer().Num() == 0);
				}
			});
		});
	});
}

#endif
