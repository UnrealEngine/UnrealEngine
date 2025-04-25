// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDefaultEditorPipelineBase.h"

#include "Item/MetaHumanGroomEditorPipeline.h"
#include "Item/MetaHumanGroomPipeline.h"
#include "Item/MetaHumanOutfitEditorPipeline.h"
#include "Item/MetaHumanOutfitPipeline.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCharacterPaletteUnpackHelpers.h"
#include "MetaHumanCharacterPipelineSpecification.h"
#include "MetaHumanCollection.h"
#include "MetaHumanDefaultEditorPipelineLog.h"
#include "MetaHumanDefaultPipelineBase.h"
#include "MetaHumanWardrobeItem.h"
#include "Subsystem/MetaHumanCharacterBuild.h"
#include "ProjectUtilities/MetaHumanProjectUtilities.h"
#include "MetaHumanTypesEditor.h"

#include "ChaosClothAsset/ClothAssetBase.h"
#include "ChaosOutfitAsset/BodyUserData.h"
#include "Dataflow/DataflowObject.h"
#include "Engine/SkeletalMesh.h"
#include "GroomAsset.h"
#include "GroomBindingAsset.h"

#include "Algo/Find.h"
#include "Algo/Contains.h"
#include "Algo/AnyOf.h"
#include "Animation/Skeleton.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Blueprint/TG_AsyncExportTask.h"
#include "Editor/EditorEngine.h"
#include "EditorAssetLibrary.h"
#include "Engine/SkeletalMeshLODSettings.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanCharacterPaletteEditorModule.h"
#include "Misc/ScopedSlowTask.h"
#include "Misc/UObjectToken.h"
#include "Engine/Texture2D.h"
#include "PackageTools.h"
#include "Internationalization/Regex.h"
#include "TG_Material.h"
#include "TextureGraph.h"
#include "UObject/FastReferenceCollector.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/GCObjectScopeGuard.h"
#include "BlueprintCompilationManager.h"
#include "AssetToolsModule.h"
#include "ObjectTools.h"
#include "Misc/MessageDialog.h"
#include "GeometryScript/GeometryScriptTypes.h"

#include "MetaHumanCharacterActorInterface.h"
#include "MetaHumanRigLogicUnpackLibrary.h"

extern UNREALED_API UEditorEngine* GEditor;

#define LOCTEXT_NAMESPACE "MetaHumanDefaultEditorPipelineBase"

namespace UE::MetaHuman::Private
{
	static constexpr TStaticArray<EFaceTextureType, 6> GetAnimatedMapTypes()
	{
		constexpr TStaticArray<EFaceTextureType, 6> AnimatedMapTypes =
		{
			EFaceTextureType::Basecolor_Animated_CM1,
			EFaceTextureType::Basecolor_Animated_CM2,
			EFaceTextureType::Basecolor_Animated_CM3,

			EFaceTextureType::Normal_Animated_WM1,
			EFaceTextureType::Normal_Animated_WM2,
			EFaceTextureType::Normal_Animated_WM3,
		};

		return AnimatedMapTypes;
	}

	/** Reparent the Skin LOD Materials so they form a hierarchy */
	static void ReparentSkinLODMaterials(const FMetaHumanCharacterGeneratedAssets& InGeneratedAssets)
	{
		const FMetaHumanCharacterFaceMaterialSet NewFaceMaterialSet = FMetaHumanCharacterSkinMaterials::GetHeadMaterialsFromMesh(InGeneratedAssets.FaceMesh);

		TArray<TObjectPtr<UMaterialInstance>> SkinMaterialChain;
		NewFaceMaterialSet.Skin.GenerateValueArray(SkinMaterialChain);

		for (int32 Index = 0; Index < SkinMaterialChain.Num() - 1; ++Index)
		{
			UMaterialInstance* NewParent = SkinMaterialChain[Index];
			UMaterialInstanceConstant* Material = Cast<UMaterialInstanceConstant>(SkinMaterialChain[Index + 1]);

			if (Material && NewParent)
			{
				FMetaHumanCharacterSkinMaterials::SetMaterialInstanceParent(Material, NewParent);
			}
		}
	}
}


UMetaHumanDefaultEditorPipelineBase::UMetaHumanDefaultEditorPipelineBase()
{
	Specification = CreateDefaultSubobject<UMetaHumanCharacterEditorPipelineSpecification>("Specification");
	Specification->BuildInputStruct = FMetaHumanBuildInputBase::StaticStruct();

	{
		FMetaHumanCharacterPipelineSlotEditorData& Slot = Specification->SlotEditorData.FindOrAdd("Hair");
		Slot.BuildInputStruct = FMetaHumanGroomPipelineBuildInput::StaticStruct();
	}

	{
		FMetaHumanCharacterPipelineSlotEditorData& Slot = Specification->SlotEditorData.FindOrAdd("Eyebrows");
		Slot.BuildInputStruct = FMetaHumanGroomPipelineBuildInput::StaticStruct();
	}

	{
		FMetaHumanCharacterPipelineSlotEditorData& Slot = Specification->SlotEditorData.FindOrAdd("Beard");
		Slot.BuildInputStruct = FMetaHumanGroomPipelineBuildInput::StaticStruct();
	}
		
	{
		FMetaHumanCharacterPipelineSlotEditorData& Slot = Specification->SlotEditorData.FindOrAdd("Mustache");
		Slot.BuildInputStruct = FMetaHumanGroomPipelineBuildInput::StaticStruct();
	}
		
	{
		FMetaHumanCharacterPipelineSlotEditorData& Slot = Specification->SlotEditorData.FindOrAdd("Eyelashes");
		Slot.BuildInputStruct = FMetaHumanGroomPipelineBuildInput::StaticStruct();
	}
				
	{
		FMetaHumanCharacterPipelineSlotEditorData& Slot = Specification->SlotEditorData.FindOrAdd("Peachfuzz");
		Slot.BuildInputStruct = FMetaHumanGroomPipelineBuildInput::StaticStruct();
	}

	FaceSkeleton = FSoftObjectPath(TEXT("/Script/Engine.Skeleton'/" UE_PLUGIN_NAME "/Face/SKEL_Face.SKEL_Face'"));
	BodySkeleton = FSoftObjectPath(TEXT("/Script/Engine.Skeleton'/" UE_PLUGIN_NAME "/Body/SKEL_MetaHuman_Base.SKEL_MetaHuman_Base'"));
}

void UMetaHumanDefaultEditorPipelineBase::PostEditChangeProperty(struct FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	const FName PropertyName = InPropertyChangedEvent.GetPropertyName();
	if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, CommonAssetsPath))
	{
		ObjectTools::SanitizeInvalidCharsInline(CommonAssetsPath.Path, INVALID_LONGPACKAGE_CHARACTERS);
	}
}

void UMetaHumanDefaultEditorPipelineBase::BuildCollection(
	TNotNull<const UMetaHumanCollection*> CharacterPalette,
	TNotNull<UObject*> OuterForGeneratedAssets,
	const TArray<FMetaHumanPinnedSlotSelection>& SortedPinnedSlotSelections,
	const TArray<FMetaHumanPaletteItemPath>& SortedItemsToExclude,
	const FInstancedStruct& BuildInput,
	EMetaHumanCharacterPaletteBuildQuality Quality,
	ITargetPlatform* TargetPlatform,
	const FOnBuildComplete& OnComplete) const
{
	const FText SlowTaskMessage = Quality == EMetaHumanCharacterPaletteBuildQuality::Preview
		? LOCTEXT("BuildSlowTaskMessage_Preview", "Assembling Character for preview...")
		: LOCTEXT("BuildSlowTaskMessage_Production", "Assembling Character...");
	FScopedSlowTask SlowTask(1, SlowTaskMessage);
	SlowTask.MakeDialog();

	check(CharacterPalette->GetEditorPipeline() == this);

	TSharedRef<FMetaHumanCollectionBuiltData> BuiltData = MakeShared<FMetaHumanCollectionBuiltData>();
	BuiltData->Quality = Quality;

	const UMetaHumanDefaultPipelineBase* RuntimePipeline = Cast<UMetaHumanDefaultPipelineBase>(GetRuntimePipeline());
	if (!RuntimePipeline)
	{
		// Runtime pipeline must inherit from UMetaHumanDefaultPipelineBase
		OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed, nullptr);
		return;
	}

	FMetaHumanBuildInputBase Input;
	{
		const FMetaHumanBuildInputBase* InputPtr = BuildInput.GetPtr<FMetaHumanBuildInputBase>();
		if (InputPtr)
		{
			Input = *InputPtr;
		}
	}

	if (!CharacterPalette->GetPipeline()->GetSpecification()->IsValid())
	{
		FMessageLog(UE::MetaHuman::MessageLogName).Error()
			->AddToken(FTextToken::Create(LOCTEXT("PipelineSpecInvalid", "The MetaHuman Character Pipeline's specification is invalid. This usually means there's an issue with the configuration of the pipeline slots.")));

		OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed, nullptr);
		return;
	}

	// Generate build output struct
	{
		// Process Character and skel mesh slots
		for (const FMetaHumanCharacterPaletteItem& Item : CharacterPalette->GetItems())
		{
			UObject* PrincipalAsset = Item.LoadPrincipalAssetSynchronous();
			const FMetaHumanPaletteItemPath ItemPath(Item.GetItemKey());

			if (Item.SlotName == NAME_None
				|| !PrincipalAsset
				|| SortedItemsToExclude.Contains(ItemPath))
			{
				continue;
			}

			const TOptional<FName> RealSlotName = GetRuntimePipeline()->GetSpecification()->ResolveRealSlotName(Item.SlotName);
			if (!ensure(RealSlotName.IsSet()))
			{
				// Since the spec was validated above, this shouldn't happen.
				//
				// Handle gracefully anyway by skipping this item.
				continue;
			}

			// TODO: More validations on the skeletons?

			if (FaceSkeleton.IsNull())
			{
				FMessageLog(UE::MetaHuman::MessageLogName).Error()
					->AddToken(FTextToken::Create(LOCTEXT("InvalidFaceSkeleton", "A valid Face Skeleton is required to run the pipeline")));

				OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed, nullptr);
				return;
			}


			if (BodySkeleton.IsNull())
			{
				FMessageLog(UE::MetaHuman::MessageLogName).Error()
					->AddToken(FTextToken::Create(LOCTEXT("InvalidBodySkeleton", "A valid Body Skeleton is required to run the pipeline")));

				OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed, nullptr);
				return;
			}

			FMetaHumanPipelineBuiltData ItemBuiltData;
			FInstancedStruct& BuildOutput = ItemBuiltData.BuildOutput;
			ItemBuiltData.SlotName = RealSlotName.GetValue();

			if (Item.SlotName == UE::MetaHuman::CharacterPipelineSlots::Character)
			{
				UMetaHumanCharacter* Character = CastChecked<UMetaHumanCharacter>(PrincipalAsset);

				UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterEditorSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
				FMetaHumanCharacterGeneratedAssets GeneratedAssets;

				if (Quality == EMetaHumanCharacterPaletteBuildQuality::Preview
					&& Input.EditorPreviewCharacter == Item.GetItemKey())
				{
					FMetaHumanCharacterPreviewAssets PreviewAssets;
					if (MetaHumanCharacterEditorSubsystem->TryGetCharacterPreviewAssets(Character, PreviewAssets))
					{
						FMetaHumanCharacterPartOutput& OutputStruct = BuildOutput.InitializeAs<FMetaHumanCharacterPartOutput>();
						OutputStruct.GeneratedAssets.FaceMesh = PreviewAssets.FaceMesh;
						OutputStruct.GeneratedAssets.BodyMesh = PreviewAssets.BodyMesh;
						OutputStruct.GeneratedAssets.BodyMeasurements = PreviewAssets.BodyMeasurements;
					}
				}
				else if (MetaHumanCharacterEditorSubsystem->TryGenerateCharacterAssets(Character, OuterForGeneratedAssets, GeneratedAssets))
				{
					check(GeneratedAssets.FaceMesh);
					check(GeneratedAssets.BodyMesh);

					// Allow the meshes to be persistently referenced from other assets
					// TODO: Is this needed for the other generated assets as well?
					GeneratedAssets.FaceMesh->SetFlags(RF_Public);
					GeneratedAssets.BodyMesh->SetFlags(RF_Public);

					TNotNull<USkeleton*> GeneratedFaceSkeleton = GenerateSkeleton(GeneratedAssets, FaceSkeleton.LoadSynchronous(), TEXT("Face"), OuterForGeneratedAssets);
					TNotNull<USkeleton*> GeneratedBodySkeleton = GenerateSkeleton(GeneratedAssets, BodySkeleton.LoadSynchronous(), TEXT("Body"), OuterForGeneratedAssets);

					GeneratedAssets.FaceMesh->SetSkeleton(GeneratedFaceSkeleton);
					GeneratedAssets.BodyMesh->SetSkeleton(GeneratedBodySkeleton);

					if (bBakeMaterials)
					{
						const FString TextureOutputFolder = FPackageName::GetLongPackagePath(CharacterPalette->GetUnpackFolder() / TEXT("Textures"));

						if (!ProcessBakedMaterials(TextureOutputFolder, GeneratedAssets, OuterForGeneratedAssets))
						{
							OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed, nullptr);
							return;
						}
					}

					RemoveLODsIfNeeded(GeneratedAssets);

					UE::MetaHuman::Private::ReparentSkinLODMaterials(GeneratedAssets);

					// Downsize any textures if specified in the pipeline
					if (!MaxTextureResolutions.Face.IsEmpty())
					{
						for (const TPair<EFaceTextureType, EMetaHumanBuildTextureResolution>& TargetResolutionPair : MaxTextureResolutions.Face)
						{
							EFaceTextureType TextureType = TargetResolutionPair.Key;
							EMetaHumanBuildTextureResolution TargetResolution = TargetResolutionPair.Value;

							if (const TObjectPtr<UTexture2D>* FoundTexture = GeneratedAssets.SynthesizedFaceTextures.Find(TextureType))
							{
								FMetaHumanCharacterEditorBuild::DownsizeTexture(*FoundTexture, static_cast<int32>(TargetResolution), TargetPlatform);
							}
						}
					}

					// Set the post process anim blueprint
					if (IsValid(BodyProperties.PostProcessAnimBp.Get()))
					{
						GeneratedAssets.BodyMesh->SetPostProcessAnimBlueprint(BodyProperties.PostProcessAnimBp.Get());
					}

					if (bCopyCommonAssets)
					{
						UnpackCommonDependencies(GeneratedAssets, CharacterPalette);
					}

					if (BodyProperties.bUnpackRigLogic)
					{
						UAnimBlueprint* BodyPostProcessAnimBP = nullptr;
						if (IsValid(BodyProperties.PostProcessAnimBp.Get()))
						{
							BodyPostProcessAnimBP = Cast<UAnimBlueprint>(UEditorAssetLibrary::LoadAsset(BodyProperties.PostProcessAnimBp->GetPackage()->GetName()));
						}
						
						TArray<uint16> HalfRotationSolvers;
						if (BodyProperties.BodyRigLogicUnpackProperties.bUnpackRbfToPoseAssets)
						{
							TArray<FMetaHumanBodyRigLogicGeneratedAsset> OutGeneratedRigLogicAssets;
							UMetaHumanRigLogicUnpackLibrary::UnpackRBFEvaluation(
								BodyPostProcessAnimBP,
								GeneratedAssets.BodyMesh,
								OuterForGeneratedAssets,
								BodyProperties.BodyRigLogicUnpackProperties.bUnpackFingerHalfRotationsToControlRig,
								HalfRotationSolvers,
								OutGeneratedRigLogicAssets
								);

							for (const FMetaHumanBodyRigLogicGeneratedAsset& GeneratedRiglogicAsset: OutGeneratedRigLogicAssets)
							{
								GeneratedAssets.Metadata.Emplace(GeneratedRiglogicAsset.AnimSequence, "Body/RBF", "AS_"+GeneratedRiglogicAsset.SolverName);
								GeneratedAssets.Metadata.Emplace(GeneratedRiglogicAsset.PoseAsset, "Body/RBF", "PA_"+GeneratedRiglogicAsset.SolverName);
								
							}
							GeneratedAssets.BodyRigLogicAssets = OutGeneratedRigLogicAssets;
						}
						
						if (BodyProperties.BodyRigLogicUnpackProperties.bUnpackSwingTwistToControlRig || (BodyProperties.BodyRigLogicUnpackProperties.bUnpackRbfToPoseAssets && BodyProperties.BodyRigLogicUnpackProperties.bUnpackFingerHalfRotationsToControlRig))
						{
							TObjectPtr<UControlRigBlueprint> BodyControlRig = UMetaHumanRigLogicUnpackLibrary::UnpackControlRigEvaluation(
								BodyPostProcessAnimBP,
								GeneratedAssets.BodyMesh,
								BodyProperties.BodyRigLogicUnpackProperties.ControlRig,
								OuterForGeneratedAssets,
								BodyProperties.BodyRigLogicUnpackProperties.bUnpackFingerHalfRotationsToControlRig,
								HalfRotationSolvers
							);
							if (IsValid(BodyControlRig))
							{
								GeneratedAssets.Metadata.Emplace(BodyControlRig, "Body/Controls", "CR_Body_Procedural");
							}
						}
						// Update the body DNA user asset data to enable/disable rbf and swing twist evaluation
						if (UAssetUserData* UserData = GeneratedAssets.BodyMesh->GetAssetUserDataOfClass(UDNAAsset::StaticClass()))
						{
							UDNAAsset* DNAAsset = CastChecked<UDNAAsset>(UserData);
							if (IsValid(BodyProperties.PostProcessAnimBp.Get()))
							{
								DNAAsset->RigLogicConfiguration.LoadRBFBehavior = !BodyProperties.BodyRigLogicUnpackProperties.bUnpackRbfToPoseAssets;
							}
							DNAAsset->RigLogicConfiguration.LoadTwistSwingBehavior = !BodyProperties.BodyRigLogicUnpackProperties.bUnpackSwingTwistToControlRig;
						}
					}

					FMetaHumanCharacterPartOutput& OutputStruct = BuildOutput.InitializeAs<FMetaHumanCharacterPartOutput>();
					OutputStruct.GeneratedAssets = GeneratedAssets;
				}
			}
			else if (USkeletalMesh* Mesh = Cast<USkeletalMesh>(PrincipalAsset))
			{
				FMetaHumanMeshPartOutput& OutputStruct = BuildOutput.InitializeAs<FMetaHumanMeshPartOutput>();
				OutputStruct.Mesh = Mesh;
			}

			if (BuildOutput.IsValid())
			{
				BuiltData->PaletteBuiltData.ItemBuiltData.Add(FMetaHumanPaletteItemPath(Item.GetItemKey()), MoveTemp(ItemBuiltData));
			}
		}

		// Groom slots are processed in a second pass, so that bindings can be generated for each Character
		ProcessGroomAndClothSlots(CharacterPalette, BuiltData, SortedPinnedSlotSelections, SortedItemsToExclude, Quality, TargetPlatform, OuterForGeneratedAssets);
	}

	OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Succeeded, BuiltData);
}

bool UMetaHumanDefaultEditorPipelineBase::CanBuild() const
{
	using namespace UE::MetaHuman;

	// Check if the pipeline is about to overwrite pre 5.6 MH Common assets
	if (bCopyCommonAssets)
	{
		// Get all MetaHumans installed in the pre 5.6 default folders
		const TArray<FInstalledMetaHuman> DefaultInstalledMetaHumans = FMetaHumanProjectUtilities::GetInstalledMetaHumans();
		if (!DefaultInstalledMetaHumans.IsEmpty())
		{
			const FName VersionTag("MHAssetVersion");
			const FMetaHumanAssetVersion CurrentMetaHumanBPVersion = GetActorBlueprintVersion();

			// Find any pre 5.6 MHs
			TArray<FInstalledMetaHuman> OldMetaHumans;
			for (const FInstalledMetaHuman& InstalledMH : DefaultInstalledMetaHumans)
			{
				if (const UObject* Asset = LoadObject<UObject>(nullptr, *InstalledMH.GetRootAsset()))
				{
					if (const TMap<FName, FString>* Metadata = FMetaData::GetMapForObject(Asset))
					{
						if (const FString* AssetMetaHumanVersionStr = Metadata->Find(VersionTag))
						{
							FMetaHumanAssetVersion AssetMetaHumanVersion(*AssetMetaHumanVersionStr);
							if (AssetMetaHumanVersion < CurrentMetaHumanBPVersion)
							{
								OldMetaHumans.Add(InstalledMH);
							}

						}
					}
				}
			}

			if (!OldMetaHumans.IsEmpty())
			{
				FString OldMetaHumansList;
				for (const FInstalledMetaHuman& OldMetaHuman : OldMetaHumans)
				{
					if (OldMetaHuman.GetCommonAssetPath() == CommonAssetsPath.Path)
					{
						OldMetaHumansList += OldMetaHuman.GetRootPackage().ToString() + TEXT("\n");
					}
				}

				if (!OldMetaHumansList.IsEmpty())
				{
					FFormatNamedArguments Args;
					Args.Add(TEXT("OldMetaHumansList"), FText::FromString(OldMetaHumansList));
					const FText Message = FText::Format(
						LOCTEXT("OldMetaHumanCommonAssetsWarning", "The assembly is about to write over MetaHuman Common assets which have been imported to the project using Quixel Bridge. "
							"Continuing may break functionality on these existing MetaHumans. Do you wish to continue?\n\n{OldMetaHumansList}"),
						Args
					);

					const EAppReturnType::Type Result = FMessageDialog::Open(EAppMsgType::OkCancel, Message);
					return Result == EAppReturnType::Ok;
				}
			}
		}
	}

	return true;
}

bool UMetaHumanDefaultEditorPipelineBase::ProcessBakedMaterials(const FString& TextureOutputFolder, FMetaHumanCharacterGeneratedAssets& GeneratedAssets, TNotNull<UObject*> OuterForGeneratedAssets)  const
{
	// Bake face textures if needed
	if (!FaceMaterialBakingOptions.BakingSettings.IsNull())
	{
		// Output to the unpack folder of defined by palette
		TArray<FSkeletalMaterial> FaceMeshMaterials = GeneratedAssets.FaceMesh->GetMaterials();
		if (!TryBakeMaterials(TextureOutputFolder, FaceMaterialBakingOptions, FaceMeshMaterials, OuterForGeneratedAssets, GeneratedAssets))
		{
			return false;
		}

		GeneratedAssets.FaceMesh->SetMaterials(FaceMeshMaterials);

		// When baking materials is enabled, Basecolor and Normal synthesized textures are not used, so remove them from the list of exported assets
		constexpr TStaticArray<EFaceTextureType, 3> TexturesToRemove =
		{
			EFaceTextureType::Basecolor,
			EFaceTextureType::Normal,
			EFaceTextureType::Cavity,
		};

		for (EFaceTextureType TextureType : TexturesToRemove)
		{
			UTexture2D* TextureToRemove = GeneratedAssets.SynthesizedFaceTextures[TextureType];
			GeneratedAssets.RemoveAssetMetadata(TextureToRemove);
			GeneratedAssets.SynthesizedFaceTextures.Remove(TextureType);
			TextureToRemove->MarkAsGarbage();
		}

		// Apply the animated maps to the baked materials
		const FMetaHumanCharacterFaceMaterialSet BakedFaceMaterialSet = FMetaHumanCharacterSkinMaterials::GetHeadMaterialsFromMesh(GeneratedAssets.FaceMesh);

		TArray<UTexture2D*> BakedNormalsTextures;

		if (FaceMaterialBakingOptions.BakingSettings->LODBakingUtilityClass != nullptr)
		{
			ULODBakingUtility* LODBaking = NewObject<ULODBakingUtility>(GetTransientPackage(), FaceMaterialBakingOptions.BakingSettings->LODBakingUtilityClass);
			UGeometryScriptDebug* DebugObject = NewObject<UGeometryScriptDebug>(LODBaking);
			BakedNormalsTextures = LODBaking->BakeTangentNormals(GeneratedAssets.FaceMesh, DebugObject);

			if (BakedNormalsTextures.IsEmpty())
			{
				// TODO: Log the messages from the Debug Object, if any
				return false;
			}
			else
			{
				GeneratedAssets.Metadata.Emplace(BakedNormalsTextures[0], TEXT("Face/Baked"), TEXT("T_BakedNormal_LOD3"));
				GeneratedAssets.Metadata.Emplace(BakedNormalsTextures[1], TEXT("Face/Baked"), TEXT("T_BakedNormal_LOD4"));
				GeneratedAssets.Metadata.Emplace(BakedNormalsTextures[2], TEXT("Face/Baked"), TEXT("T_BakedNormal_LOD5"));
			}
		}

		BakedFaceMaterialSet.ForEachSkinMaterial<UMaterialInstanceConstant>(
			[&GeneratedAssets, &BakedNormalsTextures](EMetaHumanCharacterSkinMaterialSlot Slot, UMaterialInstanceConstant* BakedSkinMaterial)
			{
				for (EFaceTextureType AnimatedMapType : UE::MetaHuman::Private::GetAnimatedMapTypes())
				{
					if (const TObjectPtr<UTexture2D>* FoundAnimatedMap = GeneratedAssets.SynthesizedFaceTextures.Find(AnimatedMapType))
					{
						const FName FaceTextureParameterName = FMetaHumanCharacterSkinMaterials::GetFaceTextureParameterName(AnimatedMapType);
						BakedSkinMaterial->SetTextureParameterValueEditorOnly(FaceTextureParameterName, *FoundAnimatedMap);
					}
				}

				UTexture2D* BakedLODNormal = nullptr;

				if (Slot == EMetaHumanCharacterSkinMaterialSlot::LOD3 && BakedNormalsTextures.IsValidIndex(0))
				{
					BakedLODNormal = BakedNormalsTextures[0];
				}
				else if (Slot == EMetaHumanCharacterSkinMaterialSlot::LOD4 && BakedNormalsTextures.IsValidIndex(1))
				{
					BakedLODNormal = BakedNormalsTextures[1];
				}
				else if (Slot == EMetaHumanCharacterSkinMaterialSlot::LOD5to7 && BakedNormalsTextures.IsValidIndex(2))
				{
					BakedLODNormal = BakedNormalsTextures[2];
				}

				if (IsValid(BakedLODNormal))
				{
					// TODO: Get this parameter name from FMetaHumanCharacterSkinMaterials
					BakedSkinMaterial->SetTextureParameterValueEditorOnly(TEXT("Normal LOD Baked"), BakedLODNormal);
				}
			}
		);
	}

	// Bake body textures if needed
	if (!BodyMaterialBakingOptions.BakingSettings.IsNull())
	{
		TArray<FSkeletalMaterial> BodyMeshMaterials = GeneratedAssets.BodyMesh->GetMaterials();
		if (!TryBakeMaterials(TextureOutputFolder, BodyMaterialBakingOptions, BodyMeshMaterials, OuterForGeneratedAssets, GeneratedAssets))
		{
			return false;
		}
		GeneratedAssets.BodyMesh->SetMaterials(BodyMeshMaterials);
	}

	return true;
}

void UMetaHumanDefaultEditorPipelineBase::ProcessGroomAndClothSlots(
	TNotNull<const UMetaHumanCollection*> CharacterCollection, 
	TSharedRef<FMetaHumanCollectionBuiltData> BuiltData,
	const TArray<FMetaHumanPinnedSlotSelection>& SortedPinnedSlotSelections,
	const TArray<FMetaHumanPaletteItemPath>& SortedItemsToExclude,
	EMetaHumanCharacterPaletteBuildQuality Quality,
	ITargetPlatform* TargetPlatform,
	TNotNull<UObject*> OuterForGeneratedAssets) const
{
	// Maps from a Character's item key to its merged head and body mesh.
	//
	// The meshes are cached here so that they can be shared between outfits.
	TMap<FMetaHumanPaletteItemKey, USkeletalMesh*> CharacterMergedMeshes;

	for (const FMetaHumanCharacterPaletteItem& Item : CharacterCollection->GetItems())
	{
		const FMetaHumanPaletteItemPath ItemPath(Item.GetItemKey());

		if (Item.SlotName == NAME_None
			|| !Item.WardrobeItem
			|| SortedItemsToExclude.Contains(ItemPath))
		{
			continue;
		}

		const TOptional<FName> RealSlotName = GetRuntimePipeline()->GetSpecification()->ResolveRealSlotName(Item.SlotName);
		if (!ensure(RealSlotName.IsSet())
			|| !ensure(GetRuntimePipeline()->GetSpecification()->Slots.Contains(RealSlotName.GetValue())))
		{
			// Since the spec was validated above, this shouldn't happen.
			//
			// Handle gracefully anyway by skipping this item.
			continue;
		}

		const UMetaHumanItemPipeline* ItemPipeline = nullptr;
		static_cast<void>(CharacterCollection->TryResolveItemPipeline(ItemPath, ItemPipeline));

		UObject* PrincipalAsset = Item.LoadPrincipalAssetSynchronous();

		if (UGroomBindingAsset* GroomBinding = Cast<UGroomBindingAsset>(PrincipalAsset))
		{
			if (!ItemPipeline)
			{
				ItemPipeline = GetDefault<UMetaHumanGroomPipeline>();
			}

			const UMetaHumanItemEditorPipeline* ItemEditorPipeline = ItemPipeline->GetEditorPipeline();
			if (!ItemEditorPipeline)
			{
				// Can't build this item without an editor pipeline

				// TODO: Log
				continue;
			}

			// TODO: Do this validation at the start of the build

			// Ensure the item pipeline produces build output that's compatible with the slot it's
			// assigned to.
			//
			// The item's output must be a superset of the slot's output, so that all the fields 
			// that the slot is expecting will be initialized.
			const UScriptStruct* ItemOutputStruct = ItemPipeline->GetSpecification()->BuildOutputStruct;
			const UScriptStruct* SlotOutputStruct = GetRuntimePipeline()->GetSpecification()->Slots[RealSlotName.GetValue()].BuildOutputStruct;
			if (!ItemOutputStruct)
			{
				// Items must produce build output in order to be valid

				// TODO: Log
				continue;
			}

			if (SlotOutputStruct
				&& ItemOutputStruct
				&& !ItemOutputStruct->IsChildOf(SlotOutputStruct))
			{
				// Item's output doesn't inherit from the slot's expected output, so this 
				// item isn't compatible with this slot.

				// TODO: Log
				continue;
			}

			const UScriptStruct* ItemInputStruct = ItemEditorPipeline->GetSpecification()->BuildInputStruct;
			const UScriptStruct* SlotInputStruct = Specification->SlotEditorData[RealSlotName.GetValue()].BuildInputStruct;
			check(SlotInputStruct == FMetaHumanGroomPipelineBuildInput::StaticStruct());
			if (ItemInputStruct != SlotInputStruct)
			{
				// The item and slot both need to implement the same struct, otherwise there's no
				// guarantee they will be mutually compatible.
				//
				// For example, if a groom pipeline doesn't take an input to say which meshes to 
				// bind to, how is it going to produce useful groom bindings? 
				//
				// Keeping this requirement strict should make it clearer which pipelines are
				// compatible. In future, we could allow items to declare compatibility with 
				// multiple build input structs if there's a need for more flexibility.

				// TODO: Log
				continue;
			}

			FInstancedStruct BuildInput;
			FMetaHumanGroomPipelineBuildInput& GroomBuildInput = BuildInput.InitializeAs<FMetaHumanGroomPipelineBuildInput>();
			for (const TPair<FMetaHumanPaletteItemPath, FMetaHumanPipelineBuiltData>& Pair : BuiltData->PaletteBuiltData.ItemBuiltData)
			{
				if (Pair.Key.IsDirectChildPathOf(FMetaHumanPaletteItemPath::Collection)
					&& Pair.Value.SlotName == UE::MetaHuman::CharacterPipelineSlots::Character)
				{
					const FMetaHumanCharacterPartOutput& CharacterOutputStruct = Pair.Value.BuildOutput.Get<FMetaHumanCharacterPartOutput>();

					if (CharacterOutputStruct.GeneratedAssets.FaceMesh)
					{
						GroomBuildInput.BindingMeshes.Add(CharacterOutputStruct.GeneratedAssets.FaceMesh);
					}
				}
			}

			FMetaHumanPaletteBuildCacheEntry BuildCache;// TODO = CharacterCollection->ItemBuildCache.FindOrAdd(ItemPath);
			FMetaHumanPaletteBuiltData ItemBuiltData;

			const TArrayView<const FMetaHumanPinnedSlotSelection> PinnedSlotSelectionsForItem = 
				UMetaHumanCharacterPipeline::FilterPinnedSlotSelectionsToItem(SortedPinnedSlotSelections, ItemPath);

			const TArrayView<const FMetaHumanPaletteItemPath> ItemsToExcludeForItem = UMetaHumanCharacterPipeline::FilterItemPaths(SortedItemsToExclude, ItemPath);

			ItemEditorPipeline->BuildItemSynchronous(
				ItemPath,
				Item.WardrobeItem,
				BuildInput,
				PinnedSlotSelectionsForItem,
				ItemsToExcludeForItem,
				BuildCache,
				Quality,
				TargetPlatform,
				OuterForGeneratedAssets,
				ItemBuiltData);

			if (ItemBuiltData.ContainsOnlyValidBuildOutputForItem(ItemPath))
			{
				if (!ItemBuiltData.ItemBuiltData[ItemPath].BuildOutput.GetScriptStruct()->IsChildOf(ItemOutputStruct))
				{
					// The item produced a struct that isn't compatible with the struct its 
					// specification said it would produce.
					//
					// This behavior is not permitted, as it can cause downstream errors that are
					// hard to diagnose, therefore we consider this a failed build.

					// TODO: Log
					continue;
				}

				BuiltData->PaletteBuiltData.IntegrateItemBuiltData(ItemPath, Item.SlotName, MoveTemp(ItemBuiltData));
			}
		}
		else if (UChaosOutfitAsset* ClothAsset = Cast<UChaosOutfitAsset>(PrincipalAsset))
		{
			FInstancedStruct PartOutput;
			FMetaHumanOutfitPipelineBuildOutput& OutfitOutputStruct = PartOutput.InitializeAs<FMetaHumanOutfitPipelineBuildOutput>();

			if (!ItemPipeline)
			{
				ItemPipeline = GetDefault<UMetaHumanOutfitPipeline>();
			}

			const UMetaHumanItemEditorPipeline* ItemEditorPipeline = ItemPipeline->GetEditorPipeline();
			if (!ItemEditorPipeline)
			{
				// Can't build this item without an editor pipeline
				UE_LOGFMT(LogMetaHumanDefaultEditorPipeline, Error, "Failed to build item containing {PrincipalAsset}: No item editor pipeline found for {ItemPipeline}", 
					GetFullNameSafe(PrincipalAsset), GetFullNameSafe(ItemPipeline));
				continue;
			}

			// Generate a fitted version of this cloth for each Character
			for (const TPair<FMetaHumanPaletteItemPath, FMetaHumanPipelineBuiltData>& Pair : BuiltData->PaletteBuiltData.ItemBuiltData)
			{
				if (!Pair.Key.IsDirectChildPathOf(FMetaHumanPaletteItemPath::Collection)
					|| Pair.Value.SlotName != UE::MetaHuman::CharacterPipelineSlots::Character)
				{
					continue;
				}

				const FMetaHumanPaletteItemKey CharacterKey = Pair.Key.GetPathEntry(0);
				const FMetaHumanCharacterPartOutput& CharacterOutputStruct = Pair.Value.BuildOutput.Get<FMetaHumanCharacterPartOutput>();
				const UMetaHumanOutfitEditorPipeline* OutfitEditorPipeline = Cast<UMetaHumanOutfitEditorPipeline>(ItemEditorPipeline);

				// Try to fit this cloth to the Character's body
				UChaosOutfitAsset* ClothForCharacter = nullptr;
				USkeletalMesh*& MergedHeadAndBody = CharacterMergedMeshes.FindOrAdd(CharacterKey);
				if (CharacterOutputStruct.GeneratedAssets.FaceMesh
					&& CharacterOutputStruct.GeneratedAssets.BodyMesh
					&& CostumeProperties.OutfitResizeDataflowAsset)
				{
					const FInstancedPropertyBag& SourceVariables = CostumeProperties.OutfitResizeDataflowAsset->Variables;

					static const FName TargetBodyPropertyName("TargetBody");
					const FPropertyBagPropertyDesc* TargetBodyProperty = SourceVariables.FindPropertyDescByName(TargetBodyPropertyName);
					static const FName ResizableOutfitPropertyName("ResizableOutfit");
					const FPropertyBagPropertyDesc* ResizableOutfitProperty = SourceVariables.FindPropertyDescByName(ResizableOutfitPropertyName);

					if (TargetBodyProperty
						&& TargetBodyProperty->IsObjectType()
						&& USkeletalMesh::StaticClass()->IsChildOf(Cast<UClass>(TargetBodyProperty->ValueTypeObject))
						&& ResizableOutfitProperty
						&& ResizableOutfitProperty->IsObjectType()
						&& UChaosOutfitAsset::StaticClass()->IsChildOf(Cast<UClass>(ResizableOutfitProperty->ValueTypeObject)))
					{
						if (!MergedHeadAndBody)
						{
							MergedHeadAndBody = FMetaHumanCharacterEditorBuild::MergeHeadAndBody_CreateTransient(
								CharacterOutputStruct.GeneratedAssets.FaceMesh,
								CharacterOutputStruct.GeneratedAssets.BodyMesh,
								OuterForGeneratedAssets
							);
						}

						if (MergedHeadAndBody)
						{
							// Add body user data for measurements
							{
								UChaosOutfitAssetBodyUserData* BodyUserData = MergedHeadAndBody->GetAssetUserData<UChaosOutfitAssetBodyUserData>();

								if (!BodyUserData)
								{
									BodyUserData = NewObject<UChaosOutfitAssetBodyUserData>(MergedHeadAndBody);
									MergedHeadAndBody->AddAssetUserData(BodyUserData);
								}

								BodyUserData->Measurements = CharacterOutputStruct.GeneratedAssets.BodyMeasurements;
							}
									
							UChaosOutfitAsset* FittedOutfit = NewObject<UChaosOutfitAsset>(OuterForGeneratedAssets);
							FittedOutfit->SetDataflow(CostumeProperties.OutfitResizeDataflowAsset);

							FDataflowVariableOverrides& FittedOutfitVariableOverrides = FittedOutfit->GetDataflowInstance().GetVariableOverrides();

							FittedOutfitVariableOverrides.OverrideVariableObject(TargetBodyPropertyName, MergedHeadAndBody);
							FittedOutfitVariableOverrides.OverrideVariableObject(ResizableOutfitPropertyName, ClothAsset);

							// Some settings we could use in future
							{
								const bool bSkipTransferSkinWeights = false;
								FittedOutfitVariableOverrides.OverrideVariableBool("SkipTransferSkinWeights", bSkipTransferSkinWeights);

								const bool bStripSimMesh = false;
								FittedOutfitVariableOverrides.OverrideVariableBool("StripSimMesh", bStripSimMesh);
							}

							FittedOutfit->GetDataflowInstance().UpdateOwnerAsset(true);

							ClothForCharacter = FittedOutfit;
						}
					}
				}

				if (!ClothForCharacter)
				{
					// Failed to fit the cloth, so pass through the original cloth -- it may not need fitting
					ClothForCharacter = ClothAsset;
				}

				if (Quality == EMetaHumanCharacterPaletteBuildQuality::Production)
				{
					USkeletalMesh* SkeletalMesh = NewObject<USkeletalMesh>(OuterForGeneratedAssets);

					// For Production quality, we bake to meshes, because Outfits can't yet be cooked
					if (ClothForCharacter->ExportToSkeletalMesh(*SkeletalMesh))
					{
						FMetaHumanOutfitGeneratedAssets& OutfitGeneratedAssets = OutfitOutputStruct.CharacterAssets.Add(CharacterKey);
						OutfitGeneratedAssets.OutfitMesh = SkeletalMesh;
					}
				}
				else
				{
					FMetaHumanOutfitGeneratedAssets& OutfitGeneratedAssets = OutfitOutputStruct.CharacterAssets.Add(CharacterKey);
					OutfitGeneratedAssets.Outfit = ClothForCharacter;
					OutfitGeneratedAssets.CombinedBodyMesh = MergedHeadAndBody;
				}
			}

			FMetaHumanPipelineBuiltData& ItemBuildOutput = BuiltData->PaletteBuiltData.ItemBuiltData.Add(FMetaHumanPaletteItemPath(Item.GetItemKey()));
			ItemBuildOutput.SlotName = Item.SlotName;
			ItemBuildOutput.BuildOutput = MoveTemp(PartOutput);
		}
	}
}

void UMetaHumanDefaultEditorPipelineBase::UnpackCollectionAssets(
	TNotNull<UMetaHumanCollection*> Collection,
	FMetaHumanCollectionBuiltData& CollectionBuiltData,
	const FOnUnpackComplete& OnComplete) const
{
	// TODO: UnpackCollectionAssets should use the existing built data instead of doing its own build

	Collection->Build(
		FInstancedStruct(),
		EMetaHumanCharacterPaletteBuildQuality::Production,
		GetTargetPlatformManagerRef().GetRunningTargetPlatform(),
		UMetaHumanCollection::FOnBuildComplete::CreateUObject(
			this,
			&UMetaHumanDefaultEditorPipelineBase::OnCharacterPaletteAssetsUnpacked,
			TWeakObjectPtr<UMetaHumanCollection>(Collection),
			TNotNull<FMetaHumanCollectionBuiltData*>(&CollectionBuiltData),
			OnComplete),
		Collection->GetDefaultInstance()->ToPinnedSlotSelections());
}

void UMetaHumanDefaultEditorPipelineBase::OnCharacterPaletteAssetsUnpacked(
	EMetaHumanBuildStatus Result,
	TWeakObjectPtr<UMetaHumanCollection> WeakCollection,
	TNotNull<FMetaHumanCollectionBuiltData*> CollectionBuiltData,
	FOnUnpackComplete OnComplete) const
{
	TStrongObjectPtr<UMetaHumanCollection> StrongCollection = WeakCollection.Pin();
	UMetaHumanCollection* Collection = StrongCollection.Get();

	if (!Collection
		|| Result == EMetaHumanBuildStatus::Failed)
	{
		OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
		return;
	}

	const FString UnpackFolder = Collection->GetUnpackFolder();

	// The paths of all unpacked assets, so that we can ensure we don't unpack two different 
	// assets to the same path.
	TSet<FString> UnpackedAssetPaths;

	for (TPair<FMetaHumanPaletteItemPath, FMetaHumanPipelineBuiltData>& Item : CollectionBuiltData->PaletteBuiltData.ItemBuiltData)
	{
		// Only process items directly owned by the collection, i.e. not sub-items
		if (!Item.Key.IsDirectChildPathOf(FMetaHumanPaletteItemPath::Collection))
		{
			continue;
		}

		if (const FMetaHumanCharacterPartOutput* CharacterPart = Item.Value.BuildOutput.GetPtr<FMetaHumanCharacterPartOutput>())
		{
			// TODO: It seems that reporting progress is causing a crash when exporting to UEFN since it causes a redraw
			// FScopedSlowTask UnpackSlowTask(CharacterPart->GeneratedAssets.Metadata.Num(), LOCTEXT("UnpackingCharacterItemsTask", "Unpacking Character Assets"));
			// UnpackSlowTask.MakeDialog();

			for (const FMetaHumanGeneratedAssetMetadata& AssetMetadata : CharacterPart->GeneratedAssets.Metadata)
			{
				// UnpackSlowTask.EnterProgressFrame(1.0f, FText::Format(LOCTEXT("UnpackingItem", "Unpacking '{0}'"), FText::FromName(GetFNameSafe(AssetMetadata.Object))));

				if (!AssetMetadata.Object)
				{
					continue;
				}

				FString AssetPackagePath = UnpackFolder;

				if (!AssetMetadata.PreferredSubfolderPath.IsEmpty())
				{
					if (AssetMetadata.bSubfolderIsAbsolute)
					{
						AssetPackagePath = AssetMetadata.PreferredSubfolderPath;
					}
					else
					{
						AssetPackagePath = AssetPackagePath / AssetMetadata.PreferredSubfolderPath;
					}
				}

				if (!AssetMetadata.PreferredName.IsEmpty())
				{
					AssetPackagePath = AssetPackagePath / AssetMetadata.PreferredName;
				}
				else
				{
					AssetPackagePath = AssetPackagePath / AssetMetadata.Object->GetName();
				}

				// Check for any soft references to the object before unpacking
				FSoftObjectPath SoftReferenceToPaletteObject(AssetMetadata.Object);
				TArray<UObject*> ReferencingObjects;
				TArray<UPackage*> ReferencingPackages;
				FAssetToolsModule& AssetToolsModule = FModuleManager::GetModuleChecked<FAssetToolsModule>(TEXT("AssetTools"));
				AssetToolsModule.Get().FindSoftReferencesToObject(FSoftObjectPath(AssetMetadata.Object), ReferencingObjects);

				for (UObject* ReferencingObject : ReferencingObjects)
				{
					ReferencingPackages.Add(ReferencingObject->GetOutermost());
				}

				if (!TryUnpackObject(AssetMetadata.Object, Collection, AssetPackagePath, UnpackedAssetPaths))
				{
					OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
					return;
				}

				if (!ReferencingPackages.IsEmpty())
				{
					FSoftObjectPath SoftReferenceToUnpackedAsset(AssetMetadata.Object);
					if (SoftReferenceToPaletteObject != SoftReferenceToUnpackedAsset)
					{
						AssetToolsModule.Get().RenameReferencingSoftObjectPaths(ReferencingPackages, { {SoftReferenceToPaletteObject, SoftReferenceToUnpackedAsset} });
					}
				}
			}
		}
		else if (const FMetaHumanOutfitPipelineBuildOutput* OutfitPart = Item.Value.BuildOutput.GetPtr<FMetaHumanOutfitPipelineBuildOutput>())
		{
			FScopedSlowTask UnpackSlowTask(OutfitPart->CharacterAssets.Num(), LOCTEXT("UnpackingClothAssets", "Unpacking Clothing Assets"));
			UnpackSlowTask.MakeDialog();

			for (const TPair<FMetaHumanPaletteItemKey, FMetaHumanOutfitGeneratedAssets>& Pair : OutfitPart->CharacterAssets)
			{
				{
					const FString AssetName = FString::Format(TEXT("{0}_{1}"), { Pair.Key.ToAssetNameString(), Item.Value.SlotName.ToString() }).Replace(TEXT(" "), TEXT(""));
					FString AssetPackagePath = UnpackFolder / TEXT("Clothing") / AssetName;

					UnpackSlowTask.EnterProgressFrame(1.0f, FText::Format(LOCTEXT("UnpackingCloshAsset", "Unpacking Clothing Asset '{0}'"), FText::FromString(AssetName)));

					// There will either be an Outfit or a mesh baked from an Outfit, but not both
					UObject* AssetToUnpack = Pair.Value.Outfit ? static_cast<UObject*>(Pair.Value.Outfit) : static_cast<UObject*>(Pair.Value.OutfitMesh);
					if (AssetToUnpack)
					{
						if (!TryUnpackObject(AssetToUnpack, Collection, AssetPackagePath, UnpackedAssetPaths))
						{
							OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
							return;
						}
					}
				}

				if (Pair.Value.CombinedBodyMesh)
				{
					// There should only be one combined head/body mesh per Character, so the name 
					// only needs to reference the Character name in order to be unique.
					const FString AssetName = FString::Format(TEXT("{0}_CombinedBody"), { Pair.Key.ToAssetNameString() });
					FString AssetPackagePath = UnpackFolder / TEXT("Cloth") / AssetName;

					// If the mesh has already been unpacked for another outfit, this will silently
					// succeed, so there's no need to check this before calling.
					if (!TryUnpackObject(Pair.Value.CombinedBodyMesh, Collection, AssetPackagePath, UnpackedAssetPaths))
					{
						OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
						return;
					}
				}
			}
		}
		else
		{
			const UMetaHumanItemPipeline* ItemPipeline = nullptr;
			if (Collection->TryResolveItemPipeline(Item.Key, ItemPipeline))
			{
				const UMetaHumanCharacterPalette* ContainingPalette = nullptr;
				FMetaHumanCharacterPaletteItem ResolvedItem;
				verify(Collection->TryResolveItem(Item.Key, ContainingPalette, ResolvedItem));

				if (!ResolvedItem.WardrobeItem)
				{
					OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
					return;
				}

				if (!ItemPipeline->GetEditorPipeline()->TryUnpackItemAssets(
					ResolvedItem.WardrobeItem,
					Item.Key,
					// TODO: Filter this to just the built data belonging to this item and its sub-items
					CollectionBuiltData->PaletteBuiltData.ItemBuiltData,
					UnpackFolder,
					FTryUnpackObjectDelegate::CreateWeakLambda(this, 
						[this, Collection, &UnpackedAssetPaths](TNotNull<UObject*> Object, FString& InOutAssetPath)
						{
							return TryUnpackObject(Object, Collection, InOutAssetPath, UnpackedAssetPaths);
						})))
				{
					OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
					return;
				}
			}
		}
	}

	OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Succeeded);
}

bool UMetaHumanDefaultEditorPipelineBase::TryUnpackObject(
	UObject* Object,
	UObject* UnpackingAsset,
	FString& InOutAssetPath,
	TSet<FString>& OutUnpackedAssetPaths) const
{
	if (Object->GetOuter()->IsA<UPackage>()
		&& Object->GetFName() == FPackageName::GetShortName(CastChecked<UPackage>(Object->GetOuter())))
	{
		// This object is already the principal asset of its package and doesn't need unpacking
		return true;
	}

	if (!Object->IsInPackage(UnpackingAsset->GetPackage()))
	{
		// Can't unpack this object, as the asset being unpacked doesn't own it
		return false;
	}

	if (InOutAssetPath.Len() == 0)
	{
		InOutAssetPath = Object->GetName();
	}

	bool bIsUnpackedPathAlreadyUsed = false;
	OutUnpackedAssetPaths.Add(InOutAssetPath, &bIsUnpackedPathAlreadyUsed);

	if (bIsUnpackedPathAlreadyUsed)
	{
		const FRegexPattern Pattern(TEXT("^(.*)_(\\d+)$"));

		while (bIsUnpackedPathAlreadyUsed)
		{
			FRegexMatcher Matcher(Pattern, InOutAssetPath);

			if (Matcher.FindNext())
			{
				// The asset name is already in the format Name_Index, and so we can simply increment
				// the index
				const int32 ExistingNameIndex = FCString::Atoi(*Matcher.GetCaptureGroup(2));

				InOutAssetPath = FString::Format(TEXT("{0}_{1}"), { Matcher.GetCaptureGroup(1), ExistingNameIndex + 1 });
			}
			else
			{
				// Append a new index to the name, starting at 2
				InOutAssetPath = InOutAssetPath + TEXT("_2");
			}

			// Try to add the new name to see if it's unique
			OutUnpackedAssetPaths.Add(InOutAssetPath, &bIsUnpackedPathAlreadyUsed);
		}
	}

	return TryMoveObjectToAssetPackage(Object, InOutAssetPath);
}

bool UMetaHumanDefaultEditorPipelineBase::TryMoveObjectToAssetPackage(
	UObject* Object,
	FStringView NewAssetPath) const
{
	UPackage* AssetPackage = UPackageTools::FindOrCreatePackageForAssetType(FName(NewAssetPath), Object->GetClass());
	const FString AssetName = FPackageName::GetShortName(AssetPackage);

	// Attempt to load an object from this package to see if one already exists
	const FString AssetPath = AssetPackage->GetName() + TEXT(".") + AssetName;
	UObject* ExistingAsset = LoadObject<UObject>(nullptr, *AssetPath, nullptr, LOAD_NoWarn);

	// Rename any existing object out of the way
	if (ExistingAsset)
	{
		if (UBlueprint* ExistingBlueprintAsset = Cast<UBlueprint>(ExistingAsset))
		{
			if (!ExistingAsset->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_SkipGeneratedClasses))
			{
				return false;
			}
			const FName UniqueName = MakeUniqueObjectName(GetTransientPackage(), ExistingBlueprintAsset->StaticClass()); 
			ExistingBlueprintAsset->RenameGeneratedClasses(*UniqueName.ToString(), GetTransientPackage(), REN_DontCreateRedirectors);
		}
		else if (!ExistingAsset->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors))
		{
			return false;
		}
	}

	if (!Object->Rename(*AssetName, AssetPackage, REN_DontCreateRedirectors))
	{
		return false;
	}

	Object->ClearFlags(RF_Transient);
	Object->SetFlags(RF_Public | RF_Transactional | RF_Standalone);
	Object->MarkPackageDirty();

	// Notify the asset registry so that the asset appears in the Content Browser
	if (!ExistingAsset)
	{
		FAssetRegistryModule::AssetCreated(Object);
	}

	return true;
}

bool UMetaHumanDefaultEditorPipelineBase::TryUnpackInstanceAssets(
	TNotNull<UMetaHumanCharacterInstance*> Instance,
	FInstancedStruct& AssemblyOutput,
	TArray<FMetaHumanGeneratedAssetMetadata>& AssemblyAssetMetadata,
	const FString& TargetFolder) const
{
	// Since this is not shared with the build unpack, technically the assets could clash.
	//
	// The process of unpacking an instance will be reworked in future to deal with this properly.
	TSet<FString> UnpackedAssetPaths;

	for (FMetaHumanGeneratedAssetMetadata& AssetMetadata : AssemblyAssetMetadata)
	{
		if (!AssetMetadata.Object)
		{
			continue;
		}

		FString AssetPackagePath = TargetFolder;

		if (!AssetMetadata.PreferredSubfolderPath.IsEmpty())
		{
			if (AssetMetadata.bSubfolderIsAbsolute)
			{
				AssetPackagePath = AssetMetadata.PreferredSubfolderPath;
			}
			else
			{
				AssetPackagePath = AssetPackagePath / AssetMetadata.PreferredSubfolderPath;
			}
		}

		if (!AssetMetadata.PreferredName.IsEmpty())
		{
			AssetPackagePath = AssetPackagePath / AssetMetadata.PreferredName;
		}
		else
		{
			AssetPackagePath = AssetPackagePath / AssetMetadata.Object->GetName();
		}

		if (const UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(AssetMetadata.Object))
		{
			AssetMetadata.Object = UE::MetaHuman::PaletteUnpackHelpers::CreateMaterialInstanceCopy(MID, MID->GetOuter());

			ReplaceReferencesInAssemblyOutput(AssemblyOutput, MID, AssetMetadata.Object);
		}

		if (!TryUnpackObject(AssetMetadata.Object, Instance, AssetPackagePath, UnpackedAssetPaths))
		{
			return false;
		}
	}

	return true;
}

void UMetaHumanDefaultEditorPipelineBase::ReplaceReferencesInAssemblyOutput(
	FInstancedStruct& AssemblyOutput, 
	TNotNull<const UObject*> OriginalObject, 
	TNotNull<UObject*> ReplacementObject)
{
	FMetaHumanDefaultAssemblyOutput* DefaultOutput = AssemblyOutput.GetMutablePtr<FMetaHumanDefaultAssemblyOutput>();
	if (!ensure(DefaultOutput))
	{
		return;
	}

	// For now this is hardcoded to search properties that are known to need replacing.
	//
	// In future, it will do a generic search over all object properties in the AssemblyOutput.
	auto FindReplaceOverrideMaterials = 
		[OriginalObject, ReplacementObject](FMetaHumanGroomPipelineAssemblyOutput& GroomOutput)
		{
			for (TPair<FName, TObjectPtr<UMaterialInterface>>& Pair : GroomOutput.OverrideMaterials)
			{
				if (Pair.Value == OriginalObject)
				{
					Pair.Value = CastChecked<UMaterialInterface>(ReplacementObject);
				}
			}
		};

	FindReplaceOverrideMaterials(DefaultOutput->Hair);
	FindReplaceOverrideMaterials(DefaultOutput->Eyebrows);
	FindReplaceOverrideMaterials(DefaultOutput->Beard);
	FindReplaceOverrideMaterials(DefaultOutput->Mustache);
	FindReplaceOverrideMaterials(DefaultOutput->Eyelashes);
	FindReplaceOverrideMaterials(DefaultOutput->Peachfuzz);
}

TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> UMetaHumanDefaultEditorPipelineBase::GetSpecification() const
{
	return Specification;
}

TSubclassOf<AActor> UMetaHumanDefaultEditorPipelineBase::GetEditorActorClass() const
{
	return EditorActorClass;
}

bool UMetaHumanDefaultEditorPipelineBase::TryBakeMaterials(
	const FString& BaseOutputFolder,
	const FMetaHumanMaterialBakingOptions& InMaterialBakingOptions,
	TArray<FSkeletalMaterial>& InOutSkelMeshMaterials,
	TNotNull<UObject*> GeneratedAssetOuter,
	FMetaHumanCharacterGeneratedAssets& InOutGeneratedAssets) const
{
	TNotNull<UMetaHumanMaterialBakingSettings*> BakingSettings = InMaterialBakingOptions.BakingSettings.LoadSynchronous();

	FScopedSlowTask BakeTask{ 4, LOCTEXT("BakingFaceMaterialsTaskLabel", "Baking Face Materials") };
	BakeTask.MakeDialog();

	struct FGeneratedMaterialInstance
	{
		TObjectPtr<UMaterialInstanceConstant> MaterialInstance;
		TArray<FName> AdditionalMaterialSlotNames;
	};

	TMap<FName, FGeneratedMaterialInstance> NewMaterialInstances;
	NewMaterialInstances.Reserve(BakingSettings->BakedMaterials.Num());

	BakeTask.EnterProgressFrame(1.0f, LOCTEXT("CreatingMaterialInstances", "Creating Material Instances"));

	// Create a new Material Instance for each of the specified materials
	for (const FMetaHumanBakedMaterialProperties& BakedMaterial : BakingSettings->BakedMaterials)
	{
		UMaterialInstance* BakedMaterialInstance = Cast<UMaterialInstance>(BakedMaterial.Material);
		if (BakedMaterialInstance == nullptr)
		{
			FMessageLog(UE::MetaHuman::MessageLogName).Error()
				->AddToken(FTextToken::Create(LOCTEXT("CreateBakedMaterial_Failed1", "Material baking: ")))
				->AddToken(FUObjectToken::Create(BakedMaterial.Material))
				->AddToken(FTextToken::Create(LOCTEXT("CreateBakedMaterial_Failed2", " must be a Material Instance")));
			return false;
		}

		UMaterialInstanceConstant* NewInstance = UE::MetaHuman::PaletteUnpackHelpers::CreateMaterialInstanceCopy(BakedMaterialInstance, GeneratedAssetOuter);

		FGeneratedMaterialInstance NewEntry;
		NewEntry.MaterialInstance = NewInstance;
		NewEntry.AdditionalMaterialSlotNames = BakedMaterial.AdditionalMaterialSlotNames;

		// Remove metadata for the material we are replacing so it doesn't get unpacked
		if (const FSkeletalMaterial* FoundMaterial = Algo::FindBy(InOutSkelMeshMaterials, BakedMaterial.PrimaryMaterialSlotName, &FSkeletalMaterial::MaterialSlotName))
		{
			InOutGeneratedAssets.RemoveAssetMetadata(FoundMaterial->MaterialInterface);
		}

		// Add the replacement material to the list
		InOutGeneratedAssets.Metadata.Emplace(NewInstance, BakedMaterial.OutputMaterialFolder, BakedMaterial.OutputMaterialName.ToString());

		NewMaterialInstances.Add(BakedMaterial.PrimaryMaterialSlotName, NewEntry);
	}

	struct FGeneratedTexture
	{
		UMaterialInstanceConstant* MaterialInstance = nullptr;
		FName ParameterName;
		TSoftObjectPtr<UTexture> Texture;
	};

	TArray<FGeneratedTexture> GeneratedTextures;

	BakeTask.EnterProgressFrame(1.0f, LOCTEXT("RunningTextureGraphs", "Running Texture Graphs"));

	for (const FMetaHumanTextureGraphOutputProperties& Graph : BakingSettings->TextureGraphs)
	{
		if (!Graph.TextureGraphInstance)
		{
			return false;
		}

		UObject* TextureGraphOuter = BakingSettings->bGenerateTextureGraphInstanceAssets ? GeneratedAssetOuter : GetTransientPackage();
		UTextureGraphInstance* TextureGraphInstance = DuplicateObject<UTextureGraphInstance>(Graph.TextureGraphInstance, TextureGraphOuter);

		// If the user wants to keep the TGIs, generate metadata so that they get unpacked
		if (BakingSettings->bGenerateTextureGraphInstanceAssets)
		{
			FMetaHumanGeneratedAssetMetadata& Metadata = InOutGeneratedAssets.Metadata.AddDefaulted_GetRef();
			Metadata.Object = TextureGraphInstance;
			Metadata.PreferredSubfolderPath = TEXT("TextureGraphs");
			Metadata.PreferredName = TextureGraphInstance->GetName();
		}

		if (!TextureGraphInstance->Graph())
		{
			FMessageLog(UE::MetaHuman::MessageLogName).Error()
				->AddToken(FTextToken::Create(LOCTEXT("BakeFaceMatsFailure_TextureGraphInvalid1", "Material baking: ")))
				->AddToken(FUObjectToken::Create(Graph.TextureGraphInstance))
				->AddToken(FTextToken::Create(LOCTEXT("BakeFaceMatsFailure_TextureGraphInvalid2", " is in an invalid state after being duplicated")));

			return false;
		}

		for (const FMetaHumanInputMaterialProperties& InputMaterial : Graph.InputMaterials)
		{
			FVarArgument* Argument = TextureGraphInstance->InputParams.VarArguments.Find(InputMaterial.InputParameterName);
			if (!Argument)
			{
				const FText Message = FText::Format(
					LOCTEXT("BakeFaceMatsFailure_InputParamNotFound", "Material baking: Failed to find input parameter {0} in "),
					FText::FromName(InputMaterial.InputParameterName));

				FMessageLog(UE::MetaHuman::MessageLogName).Error(Message)
					->AddToken(FUObjectToken::Create(Graph.TextureGraphInstance));

				return false;
			}

			const FSkeletalMaterial* MaterialSlot = Algo::FindBy(InOutSkelMeshMaterials, InputMaterial.SourceMaterialSlotName, &FSkeletalMaterial::MaterialSlotName);
			if (!MaterialSlot
				|| !MaterialSlot->MaterialInterface)
			{
				const FText Message = FText::Format(
					LOCTEXT("BakeFaceMatsFailure_MaterialSlotNotFound", "Material baking: Failed to find material slot {0} on face mesh"),
					FText::FromName(InputMaterial.SourceMaterialSlotName));

				FMessageLog(UE::MetaHuman::MessageLogName).Error(Message);

				return false;
			}

			UMaterialInterface* SourceMaterial = MaterialSlot->MaterialInterface;
			if (SourceMaterial->GetOuter() == GeneratedAssetOuter)
			{
				if (!BakingSettings->bGenerateTextureGraphInstanceAssets)
				{
					// The user doesn't want to keep the source materials, so remove them from the list of assets to unpack
					InOutGeneratedAssets.RemoveAssetMetadata(SourceMaterial);
				}
			}

			FTG_Material MaterialValue;
			MaterialValue.AssetPath = SourceMaterial->GetPathName();
			Argument->Var.SetAs(MaterialValue);
		}

		for (const FMetaHumanOutputTextureProperties& OutputTexture : Graph.OutputTextures)
		{
			FTG_OutputSettings* OutputSettings = nullptr;
			for (TPair<FTG_Id, FTG_OutputSettings>& Pair : TextureGraphInstance->OutputSettingsMap)
			{
				// The Texture Graph team has provided us with this temporary workaround to get the 
				// output parameter name.
				//
				// The hardcoded constant will be removed when a proper solution is available.
				const int32 PinIndex = 3;
				const FTG_Id PinId(Pair.Key.NodeIdx(),  PinIndex);

				if (TextureGraphInstance->Graph()->GetParamName(PinId) == OutputTexture.OutputTextureNameInGraph)
				{
					OutputSettings = &Pair.Value;
					break;
				}
			}

			if (!OutputSettings)
			{
				const FText Message = FText::Format(
					LOCTEXT("BakeFaceMatsFailure_OutputTextureNotFound1", "Material baking: Failed to find output texture {0} in "),
					FText::FromName(OutputTexture.OutputTextureNameInGraph));

				FMessageLog(UE::MetaHuman::MessageLogName).Error(Message)
					->AddToken(FUObjectToken::Create(Graph.TextureGraphInstance));

				return false;
			}

			OutputSettings->FolderPath = *(BaseOutputFolder / OutputTexture.OutputTextureFolder);

			if (OutputTexture.OutputTextureName != NAME_None)
			{
				OutputSettings->BaseName = OutputTexture.OutputTextureName;
			}

			// Override the texture resolution if specified by the pipeline
			if (const EMetaHumanBuildTextureResolution* OverrideResolution = InMaterialBakingOptions.TextureResolutionsOverrides.Find(OutputTexture.OutputTextureName))
			{
				const int32 Resolution = static_cast<int32>(*OverrideResolution);

				if (Resolution <= 0 || Resolution > static_cast<int32>(EMetaHumanBuildTextureResolution::Res8192))
				{
					const FText Message = FText::Format(LOCTEXT("InvalidResolution", "Invalid texture resolution override for texture '{0}': '{1}'"),
														FText::FromName(OutputTexture.OutputTextureName),
														Resolution);
					FMessageLog(UE::MetaHuman::MessageLogName).Error(Message);
				}
				else
				{
					OutputSettings->Width = static_cast<EResolution>(Resolution);
					OutputSettings->Height = static_cast<EResolution>(Resolution);
				}
			}

			for (const FName& OutputMaterialSlotName : OutputTexture.OutputMaterialSlotNames)
			{
				if (NewMaterialInstances.Contains(OutputMaterialSlotName))
				{
					FGeneratedTexture& GeneratedTexture = GeneratedTextures.AddDefaulted_GetRef();
					GeneratedTexture.MaterialInstance = NewMaterialInstances[OutputMaterialSlotName].MaterialInstance;
					GeneratedTexture.ParameterName = OutputTexture.OutputMaterialParameterName;

					const FString PackageName = OutputSettings->FolderPath.ToString() / OutputSettings->BaseName.ToString();
					const FString AssetPath = FString::Format(TEXT("{0}.{1}"), { PackageName, OutputSettings->BaseName.ToString() });
					GeneratedTexture.Texture = TSoftObjectPtr<UTexture>(FSoftObjectPath(AssetPath));
				}
				else
				{
					const FText Message = FText::Format(
						LOCTEXT("BakeFaceMatsFailure_BakedMaterialNotFound", "Failed to find a Baked Material entry with PrimaryMaterialSlotName set to {0}. This is being referenced by an output texture."),
						FText::FromName(OutputMaterialSlotName));

					FMessageLog(UE::MetaHuman::MessageLogName).Error(Message);

					return false;

				}
			}
		}

		const bool bOverwriteTextures = true;
		const bool bSave = false;
		const bool bExportAll = false;
		UTG_AsyncExportTask* Task = UTG_AsyncExportTask::TG_AsyncExportTask(TextureGraphInstance, bOverwriteTextures, bSave, bExportAll);
		Task->ActivateBlocking(nullptr);
		Task->MarkAsGarbage();
	}

	BakeTask.EnterProgressFrame(1.0f, LOCTEXT("AssigningGeneratedTextures", "Assigning baked textures"));

	for (const FGeneratedTexture& GeneratedTexture : GeneratedTextures)
	{
		UTexture* ActualTexture = GeneratedTexture.Texture.Get();
		if (ActualTexture)
		{
			// Texture Graph generated textures are created with RF_MarkAsRootSet, which means they won't be garbage collected, even when not being referenced.
			// This is important when exporting to UEFN as the project is mounted as a plugin and if there are objects that are not garbage collected the plugin
			// will fail to unload. The textures exported here are meant to be referenced by some material so its safe to remove them from root here
			ActualTexture->RemoveFromRoot();

			const bool bAlreadyIncluded = InOutGeneratedAssets.Metadata.ContainsByPredicate([ActualTexture](const FMetaHumanGeneratedAssetMetadata& CandidateMetadata)
																							{
																								return CandidateMetadata.Object == ActualTexture;
																							});

			if (!bAlreadyIncluded)
			{
				// Add the texture metadata to the list of generated assets
				FMetaHumanGeneratedAssetMetadata TextureMetadata;
				TextureMetadata.Object = ActualTexture;
				InOutGeneratedAssets.Metadata.Emplace(TextureMetadata);
			}

			GeneratedTexture.MaterialInstance->SetTextureParameterValueEditorOnly(GeneratedTexture.ParameterName, ActualTexture);
		}
		else
		{
			const FText Message = FText::Format(
				LOCTEXT("BakeFaceMatsFailure_BakedTextureNotFound", "Couldn't find baked texture {0}. This should have been produced by the texture graph."),
				FText::FromString(GeneratedTexture.Texture.ToString()));

			FMessageLog(UE::MetaHuman::MessageLogName).Error(Message);

			return false;
		}
	}

	BakeTask.EnterProgressFrame(1.0f, LOCTEXT("AssigningMaterials", "Assigning materials to Face mesh"));

	for (const TPair<FName, FGeneratedMaterialInstance>& NewMaterialInstance : NewMaterialInstances)
	{
		// Primary slot
		{
			FSkeletalMaterial* MaterialSlot = Algo::FindBy(InOutSkelMeshMaterials, NewMaterialInstance.Key, &FSkeletalMaterial::MaterialSlotName);
			if (MaterialSlot)
			{
				MaterialSlot->MaterialInterface = NewMaterialInstance.Value.MaterialInstance;
			}
			else
			{
				const FText Message = FText::Format(
					LOCTEXT("BakeFaceMatsFailure_MaterialSlotNotFoundForBakedMaterial", "Failed to find material slot {0} on face mesh. This is referenced from the Baked Materials array."),
					FText::FromName(NewMaterialInstance.Key));

				FMessageLog(UE::MetaHuman::MessageLogName).Error(Message);

				return false;
			}
		}

		// Additional slots
		for (const FName AdditionalMaterialSlotName : NewMaterialInstance.Value.AdditionalMaterialSlotNames)
		{
			FSkeletalMaterial* MaterialSlot = Algo::FindBy(InOutSkelMeshMaterials, AdditionalMaterialSlotName, &FSkeletalMaterial::MaterialSlotName);
			if (MaterialSlot)
			{
				MaterialSlot->MaterialInterface = NewMaterialInstance.Value.MaterialInstance;
			}
			else
			{
				const FText Message = FText::Format(
					LOCTEXT("BakeFaceMatsFailure_MaterialSlotNotFoundForBakedMaterial", "Failed to find material slot {0} on face mesh. This is referenced from the Baked Materials array."),
					FText::FromName(AdditionalMaterialSlotName));

				FMessageLog(UE::MetaHuman::MessageLogName).Error(Message);

				return false;
			}
		}
	}

	return true;
}

UBlueprint* UMetaHumanDefaultEditorPipelineBase::WriteActorBlueprintHelper(
	TSubclassOf<AActor> InBaseActorClass,
	const FString& InBlueprintPath,
	const TFunction<bool(UBlueprint*)> CanReuseBlueprintFunc,
	const TFunction<UBlueprint*(UPackage*)> GenerateBlueprintFunc) const
{
	if (!InBaseActorClass)
	{
		return nullptr;
	}

	UPackage* BPPackage = UPackageTools::FindOrCreatePackageForAssetType(FName(InBlueprintPath), UBlueprint::StaticClass());
	const FString BlueprintShortName = FPackageName::GetShortName(InBlueprintPath);

	const FString AssetPath = BPPackage->GetPathName() + TEXT(".") + FPackageName::GetShortName(BPPackage);
	UBlueprint* GeneratedBP = LoadObject<UBlueprint>(nullptr, *AssetPath, nullptr, LOAD_NoWarn);

	const bool bAssetAlreadyExisted = GeneratedBP != nullptr;

	if (GeneratedBP)
	{
		// Check BP MH version
		if (const TMap<FName, FString>* Metadata = FMetaData::GetMapForObject(GeneratedBP))
		{
			const FName VersionTag("MHAssetVersion");
			if (const FString* AssetMetaHumanVersionStr = Metadata->Find(VersionTag))
			{
				const UE::MetaHuman::FMetaHumanAssetVersion CurrentMetaHumanBPVersion = GetActorBlueprintVersion();
				UE::MetaHuman::FMetaHumanAssetVersion AssetMetaHumanVersion(*AssetMetaHumanVersionStr);
				if (AssetMetaHumanVersion < CurrentMetaHumanBPVersion)
				{
					FFormatNamedArguments Args;
					Args.Add(TEXT("AssetPath"), FText::FromString(AssetPath));
					Args.Add(TEXT("AssetMetaHumanVersion"), FText::FromString(*AssetMetaHumanVersionStr));
					const FText Message = FText::Format(
						LOCTEXT("AssemblyOldBPOverwriteWarning", "The assembly is about to write over a MetaHuman Actor Blueprint imported with Quixel Bridge. "
																 "Continuing may break functionality on this MetaHuman. Do you wish to continue?\n\n"
																"{AssetPath} - Version: {AssetMetaHumanVersion}"),
						Args
					);

					EAppReturnType::Type Result = FMessageDialog::Open(EAppMsgType::OkCancel, Message);
					if (Result == EAppReturnType::Cancel)
					{
						return nullptr;
					}
				}
			}
		}

		if (!CanReuseBlueprintFunc(GeneratedBP))
		{
			FFormatNamedArguments FormatArguments;
			FormatArguments.Add(TEXT("TargetAssetName"), FText::FromString(BPPackage->GetPathName()));
			FormatArguments.Add(TEXT("BaseActorClass"), FText::FromString(InBaseActorClass->GetPathName()));

			const FText Message = FText::Format(
				LOCTEXT("ExistingBlueprintDifferentParentClass",
					"The generated actor blueprint can't be written to {TargetAssetName}, because the existing blueprint "
					"is not based on the actor class specified by the MetaHuman Character Pipeline, {BaseActorClass}.\n\n"
					"If you wish to overwrite the existing blueprint, delete it from the Content Browser and try again."),
				FormatArguments);

			FMessageLog(UE::MetaHuman::MessageLogName).Error(Message)
				->AddToken(FUObjectToken::Create(InBaseActorClass));

			return nullptr;
		}
	}
	else
	{
		GeneratedBP = GenerateBlueprintFunc(BPPackage);

		if (!GeneratedBP)
		{
			FMessageLog(UE::MetaHuman::MessageLogName).Error(LOCTEXT("FailedToGenerateBlueprint", "Failed to generate the MetaHuman actor blueprint."));
			return nullptr;
		}

		GeneratedBP->SetFlags(RF_Public | RF_Transactional | RF_Standalone);
	}

	GeneratedBP->MarkPackageDirty();

	const FBPCompileRequest Request(GeneratedBP, EBlueprintCompileOptions::None, nullptr);
	FBlueprintCompilationManager::CompileSynchronously(Request);

	// Check if compile was successful
	if (!GeneratedBP->IsUpToDate() || !GeneratedBP->GeneratedClass)
	{
		// Warn user but continue anyway
		FMessageLog(UE::MetaHuman::MessageLogName).Warning(LOCTEXT("NewBlueprintCompileError", "Generated blueprint failed to compile"))
			->AddToken(FUObjectToken::Create(GeneratedBP));
	}

	// Notify the asset registry so that the asset appears in the Content Browser
	if (!bAssetAlreadyExisted)
	{
		FAssetRegistryModule::AssetCreated(GeneratedBP);
	}

	return GeneratedBP;
}

bool UMetaHumanDefaultEditorPipelineBase::IsPluginAsset(TNotNull<UObject*> InObject)
{
	return FPackageName::GetPackageMountPoint(InObject->GetPackage()->GetName()) == UE_PLUGIN_NAME;
}

TNotNull<USkeleton*> UMetaHumanDefaultEditorPipelineBase::GenerateSkeleton(FMetaHumanCharacterGeneratedAssets& InGeneratedAssets,
																		   TNotNull<USkeleton*> InBaseSkeleton,
																		   const FString& InTargetFolderName,
																		   TNotNull<UObject*> InOuterForGeneratedAssets) const
{
	if (IsPluginAsset(InBaseSkeleton))
	{
		USkeleton* BaseSkeleton = InBaseSkeleton;
		USkeleton* NewSkeleton = DuplicateObject<USkeleton>(BaseSkeleton, InOuterForGeneratedAssets);

		const bool bIsAbsolutePath = true;
		InGeneratedAssets.Metadata.Emplace(NewSkeleton, CommonAssetsPath.Path / InTargetFolderName, InBaseSkeleton->GetName(), bIsAbsolutePath);

		return NewSkeleton;
	}
	else
	{
		// If not a plugin asset use the base skeleton as is
		return InBaseSkeleton;
	}
}

bool UMetaHumanDefaultEditorPipelineBase::IsAssetSupported(UObject* InObject) const
{
	return true;
}

void UMetaHumanDefaultEditorPipelineBase::OnCommonDependenciesUnpacked(const TMap<const UObject*, UObject*>& InDuplicatedDependencies) const
{
}

UE::MetaHuman::FMetaHumanAssetVersion UMetaHumanDefaultEditorPipelineBase::GetActorBlueprintVersion() const
{
	return UE::MetaHuman::FMetaHumanAssetVersion(2, 0);
}

void UMetaHumanDefaultEditorPipelineBase::UnpackCommonDependencies(FMetaHumanCharacterGeneratedAssets& InGeneratedAssets, TNotNull<const UMetaHumanCollection*> InCollection) const
{
	// Garbage collection may run while duplicating dependencies (when duplicating blueprints for example),
	// so prevent assets there were already generated from being GC'ed
	TArray<UObject*> GeneratedAssetPointers;
	Algo::Transform(InGeneratedAssets.Metadata, GeneratedAssetPointers, [](const FMetaHumanGeneratedAssetMetadata& Metadata)
					{
						return Metadata.Object;
					});

	const TGCObjectsScopeGuard GCGuard{ GeneratedAssetPointers };

	// Build a list of dependencies to check
	TSet<UObject*> CollectedDependencies;

	// Assets are generated in memory, which means they won't report dependencies through the asset registry
	// Do a first pass on all object projects
	for (const FMetaHumanGeneratedAssetMetadata& Metadata : InGeneratedAssets.Metadata)
	{
		UObject* Object = Metadata.Object;

		if (UMaterialInterface* Material = Cast<UMaterialInterface>(Object))
		{
			// Material parameters of generated assets need special treatment since they are not properties
			// and won't be reported back as dependencies by the asset registry
			TArray<FMaterialParameterInfo> TextureParams;
			TArray<FGuid> Guids;
			Material->GetAllTextureParameterInfo(TextureParams, Guids);

			for (const FMaterialParameterInfo& TextureParam : TextureParams)
			{
				UTexture* Texture = nullptr;
				const bool bOverrideOnly = true;
				if (Material->GetTextureParameterValue(TextureParam, Texture, bOverrideOnly))
				{
					if (FPackageName::GetPackageMountPoint(Texture->GetPackage()->GetName()) == UE_PLUGIN_NAME)
					{
						CollectedDependencies.Add(Texture);
					}
				}
			}
		}

		for (TFieldIterator<FProperty> PropertyIt{ Object->GetClass() }; PropertyIt; ++PropertyIt)
		{
			FProperty* Property = *PropertyIt;
			if (FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property))
			{
				if (UObject* Dependency = ObjectProperty->GetObjectPropertyValue_InContainer(Object))
				{
					UPackage* DependencyPackage = Dependency->GetPackage();

					if (FPackageName::GetPackageMountPoint(DependencyPackage->GetName()) == UE_PLUGIN_NAME)
					{
						if (ObjectProperty->IsA<FClassProperty>())
						{
							CollectedDependencies.Add(DependencyPackage->FindAssetInPackage());
						}
						else
						{
							CollectedDependencies.Add(Dependency);
						}
					}
				}
			}
			else if (FSoftObjectProperty* SoftObjectProperty = CastField<FSoftObjectProperty>(Property))
			{
				if (UObject* Dependency = SoftObjectProperty->GetObjectPropertyValue_InContainer(Object))
				{
					UPackage* DependencyPackage = Dependency->GetPackage();

					if (FPackageName::GetPackageMountPoint(DependencyPackage->GetName()) == UE_PLUGIN_NAME)
					{
						if (SoftObjectProperty->IsA(FSoftClassProperty::StaticClass()))
						{
							CollectedDependencies.Add(DependencyPackage->FindAssetInPackage());
						}
						else
						{
							CollectedDependencies.Add(Dependency);
						}
					}
				}
			}
			else if (FWeakObjectProperty* WeakObjectProperty = CastField<FWeakObjectProperty>(Property))
			{
				if (UObject* Dependency = WeakObjectProperty->GetObjectPtrPropertyValue_InContainer(Object))
				{
					if (FPackageName::GetPackageMountPoint(Dependency->GetPackage()->GetName()) == UE_PLUGIN_NAME)
					{
						CollectedDependencies.Add(Dependency);
					}
				}
			}
		}
	}

	// Now do a pass checking dependencies as reported by the asset registry

	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();

	// Collect all dependencies recursively
	TArray<UObject*> DependenciesStack = CollectedDependencies.Array(); 
	while (!DependenciesStack.IsEmpty())
	{
		UObject* Object = DependenciesStack.Pop();

		TArray<FAssetIdentifier> AssetDependencyIdentifiers;
		AssetRegistry.GetDependencies(Object->GetPackage()->GetFName(), AssetDependencyIdentifiers, UE::AssetRegistry::EDependencyCategory::Package);

		for (const FAssetIdentifier& AssetDependencyIdentifier : AssetDependencyIdentifiers)
		{
			TArray<FAssetData> AssetsInPackage;
			AssetRegistry.GetAssetsByPackageName(AssetDependencyIdentifier.PackageName, AssetsInPackage);

			if (!AssetsInPackage.IsEmpty())
			{
				const FAssetData& PrimaryAssetData = AssetsInPackage[0];

				const FName PackageRoot = FPackageName::GetPackageMountPoint(PrimaryAssetData.PackageName.ToString());

				// Skip dependencies that are not in the plugin
				if (PackageRoot == UE_PLUGIN_NAME)
				{
					if (UObject* DependencyAsset = PrimaryAssetData.GetAsset())
					{
						if (DependencyAsset->IsAsset() && !CollectedDependencies.Contains(DependencyAsset))
						{
							CollectedDependencies.Add(DependencyAsset);
							DependenciesStack.Add(DependencyAsset);
						}
					}
				}
			}
		}
	}

	FScopedSlowTask DuplicatingDependenciesSlowTask{ CollectedDependencies.Num() * 2.0f, LOCTEXT("DuplicatingDependenciesTask", "Duplicating Dependencies") };
	DuplicatingDependenciesSlowTask.MakeDialog();

	// Keep track of dependencies already duplicated
	TMap<UObject*, UObject*> DuplicatedDependencies;

	// Perform the duplication of each collected dependency
	for (UObject* DependencyAsset : CollectedDependencies)
	{
		if (!IsAssetSupported(DependencyAsset))
		{
			// If the asset is not supported by the pipeline, set the duplicated dependency to nullptr so any references to it can be updated in unpacked assets
			DuplicatedDependencies.Emplace(DependencyAsset, nullptr);

			continue;
		}

		DuplicatingDependenciesSlowTask.EnterProgressFrame(1.0f, FText::Format(LOCTEXT("DuplicatingDependency", "Duplicating '{0}'"), FText::FromName(DependencyAsset->GetFName())));

		FString RelativePath;
		const FString PackageRoot = FPackageName::SplitPackageNameRoot(DependencyAsset->GetPackage()->GetFName(), &RelativePath);

		// Build the path to the destination package
		// TODO: Read CommonDependenciesPath this from the Collection
		const FString AssetPackagePath = CommonAssetsPath.Path / RelativePath;

		UPackage* TargetPackage = UPackageTools::FindOrCreatePackageForAssetType(FName{ AssetPackagePath }, DependencyAsset->GetClass());

		if (UObject* FoundObject = FindObject<UObject>(TargetPackage, *DependencyAsset->GetName()))
		{
			DuplicatedDependencies.Emplace(DependencyAsset, FoundObject);

			// TODO: Perform a version check to decide if we should override the asset
			continue;
		}

		// Duplicate the dependency to the target package so it becomes its new principal asset
		UObject* DuplicatedDependency = DuplicateObject(DependencyAsset, TargetPackage, NAME_None);

		DuplicatedDependency->MarkPackageDirty();

		AssetRegistry.AssetCreated(DuplicatedDependency);

		DuplicatedDependencies.Emplace(DependencyAsset, DuplicatedDependency);
	}

	// Make a set of all object pointers so we can replace references within the set
	TSet<UObject*> ObjectsToReplaceWithin;
	Algo::Transform(InGeneratedAssets.Metadata, ObjectsToReplaceWithin, [](const FMetaHumanGeneratedAssetMetadata& Metadata)
					{
						return Metadata.Object;
					});

	TArray<UObject*> DuplicatedDependenciesArray;
	DuplicatedDependencies.GenerateValueArray(DuplicatedDependenciesArray);
	ObjectsToReplaceWithin.Append(DuplicatedDependenciesArray);

	TArray<ObjectTools::FReplaceRequest> ReplaceRequests;
	
	TArray<TArray<UObject*>> Storage;

	// Perform the actual reference placement
	for (const TPair<UObject*, UObject*>& DependencyPair : DuplicatedDependencies)
	{
		UObject* OldObject = DependencyPair.Key;
		UObject* ObjectToReplaceWith = DependencyPair.Value;

		DuplicatingDependenciesSlowTask.EnterProgressFrame(1.0f, FText::Format(LOCTEXT("UpdatingReferences", "Updating references for '{0}'"), FText::FromName(OldObject->GetFName())));

		TArray<UObject*>& OldObjectArray = Storage.AddDefaulted_GetRef();
		OldObjectArray.Add(OldObject);

		ReplaceRequests.Emplace(ObjectTools::FReplaceRequest
								{
									.New = ObjectToReplaceWith,
									.Old = MakeArrayView(OldObjectArray)
								});

		if (UBlueprint* OldBlueprint = Cast<UBlueprint>(OldObject))
		{
			UClass* OldClass = OldBlueprint->GeneratedClass;
			UClass* ClassToReplaceWith = ObjectToReplaceWith ? CastChecked<UBlueprint>(ObjectToReplaceWith)->GeneratedClass : nullptr;

			TArray<UObject*>& OldClassArray = Storage.AddDefaulted_GetRef();
			OldClassArray.Add(OldClass);

			// Replace any references to the blueprint generated classes
			ReplaceRequests.Emplace(ObjectTools::FReplaceRequest
									{
										.New = ClassToReplaceWith,
										.Old = MakeArrayView(OldClassArray)
									});
		}
	}

	ObjectTools::ForceReplaceReferences(ReplaceRequests, ObjectsToReplaceWithin);

	// Notify the pipeline that the common dependencies have been unpacked for further processing
	// Convert the map to have const pointers as keys
	TMap<const UObject*, UObject*> DuplicatedDependenciesParam;
	for (const TPair<UObject*, UObject*>& It : DuplicatedDependencies)
	{
		DuplicatedDependenciesParam.Emplace(It.Key, It.Value);
	}
	OnCommonDependenciesUnpacked(DuplicatedDependenciesParam);
}

void UMetaHumanDefaultEditorPipelineBase::RemoveLODsIfNeeded(FMetaHumanCharacterGeneratedAssets& InGeneratedAssets) const
{
	// Get the face material set before removing LODs so unused materials can be removed later
	const FMetaHumanCharacterFaceMaterialSet OldFaceMaterialSet = FMetaHumanCharacterSkinMaterials::GetHeadMaterialsFromMesh(InGeneratedAssets.FaceMesh);

	bool bFaceLODsModified = false;
	bool bBodyLODsModified = false;

	const int32 NumFaceLODs = InGeneratedAssets.FaceMesh->GetLODNum();

	// Configure the LODs of the exported character
	if (!LODProperties.FaceLODs.IsEmpty() && (LODProperties.FaceLODs.Num() < NumFaceLODs))
	{
		FMetaHumanCharacterEditorBuild::StripLODsFromMesh(InGeneratedAssets.FaceMesh, LODProperties.FaceLODs);
		bFaceLODsModified = true;
	}

	if (!LODProperties.BodyLODs.IsEmpty() && (LODProperties.BodyLODs.Num() < InGeneratedAssets.BodyMesh->GetLODNum()))
	{
		FMetaHumanCharacterEditorBuild::StripLODsFromMesh(InGeneratedAssets.BodyMesh, LODProperties.BodyLODs);
		bBodyLODsModified = true;
	}

	if (LODProperties.bOverrideFaceLODSettings)
	{
		InGeneratedAssets.FaceMesh->SetLODSettings(LODProperties.FaceLODSettings.LoadSynchronous());
		bFaceLODsModified = true;
	}

	if (LODProperties.bOverrideBodyLODSettings)
	{
		InGeneratedAssets.BodyMesh->SetLODSettings(LODProperties.BodyLODSettings.LoadSynchronous());
		bBodyLODsModified = true;
	}

	// Call PostEditChange to build the skeletal mesh in case LODs were modified
	if (bFaceLODsModified)
	{
		InGeneratedAssets.FaceMesh->PostEditChange();
	}

	if (bBodyLODsModified)
	{
		InGeneratedAssets.BodyMesh->PostEditChange();
	}

	// Get the new face material set from the face mesh after removing LODs and unused materials
	const FMetaHumanCharacterFaceMaterialSet NewFaceMaterialSet = FMetaHumanCharacterSkinMaterials::GetHeadMaterialsFromMesh(InGeneratedAssets.FaceMesh);

	if (bFaceLODsModified)
	{
		// Remove all unused materials from the list of generated assets if they are no longer used by the face mesh
		OldFaceMaterialSet.ForEachSkinMaterial<UMaterialInstance>(
			[&NewFaceMaterialSet, &InGeneratedAssets](EMetaHumanCharacterSkinMaterialSlot SkinMaterialSlot, UMaterialInstance* OldMaterialInstance)
			{
				if (!NewFaceMaterialSet.Skin.Contains(SkinMaterialSlot))
				{
					InGeneratedAssets.RemoveAssetMetadata(OldMaterialInstance);
				}
			}
		);

		if (NewFaceMaterialSet.EyeLeft == nullptr && OldFaceMaterialSet.EyeLeft != nullptr)
		{
			InGeneratedAssets.RemoveAssetMetadata(OldFaceMaterialSet.EyeLeft);
		}

		if (NewFaceMaterialSet.EyeRight == nullptr && OldFaceMaterialSet.EyeRight != nullptr)
		{
			InGeneratedAssets.RemoveAssetMetadata(OldFaceMaterialSet.EyeRight);
		}

		if (NewFaceMaterialSet.Eyelashes == nullptr && OldFaceMaterialSet.Eyelashes != nullptr)
		{
			InGeneratedAssets.RemoveAssetMetadata(OldFaceMaterialSet.Eyelashes);
		}

		if (NewFaceMaterialSet.EyelashesHiLods == nullptr && OldFaceMaterialSet.EyelashesHiLods != nullptr)
		{
			InGeneratedAssets.RemoveAssetMetadata(OldFaceMaterialSet.EyelashesHiLods);
		}
	}

	// Remove Textures that are not used based on features enabled in the remaining materials
	auto IsStaticSwitchEnabled = [](const TArray<FSkeletalMaterial>& Materials, FName ParamName)
	{
		return Algo::AnyOf(Materials,
						   [ParamName](const FSkeletalMaterial& Material)
						   {
							   bool bIsEnabled = false;

							   if (UMaterialInterface* MaterialInterface = Material.MaterialInterface)
							   {
								   FGuid Guid;
								   const bool bOverridenOnly = false;
								   Material.MaterialInterface->GetStaticSwitchParameterValue(ParamName, bIsEnabled, Guid, bOverridenOnly);
							   }

							   return bIsEnabled;
						   });
	};

	if (!IsStaticSwitchEnabled(InGeneratedAssets.FaceMesh->GetMaterials(), FMetaHumanCharacterSkinMaterials::UseAnimatedMapsParamName))
	{
		// Remove the animated maps if they are not being used by any of the face materials

		for (EFaceTextureType AnimatedMap : UE::MetaHuman::Private::GetAnimatedMapTypes())
		{
			UTexture2D* AnimatedMapToRemove = InGeneratedAssets.SynthesizedFaceTextures[AnimatedMap];
			InGeneratedAssets.RemoveAssetMetadata(AnimatedMapToRemove);
			InGeneratedAssets.SynthesizedFaceTextures.Remove(AnimatedMap);
			AnimatedMapToRemove->MarkAsGarbage();
		}
	}

	// Remove the cavity map if not being used by any of the face materials
	if (!IsStaticSwitchEnabled(InGeneratedAssets.FaceMesh->GetMaterials(), FMetaHumanCharacterSkinMaterials::UseCavityParamName))
	{
		if (const TObjectPtr<UTexture2D>* FoundCavityMap = InGeneratedAssets.SynthesizedFaceTextures.Find(EFaceTextureType::Cavity))
		{
			UTexture2D* CavityMap = *FoundCavityMap;
			InGeneratedAssets.RemoveAssetMetadata(CavityMap);
			InGeneratedAssets.SynthesizedFaceTextures.Remove(EFaceTextureType::Cavity);
			CavityMap->MarkAsGarbage();
		}
	}
}

#undef LOCTEXT_NAMESPACE