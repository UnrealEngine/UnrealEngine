// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDefaultEditorPipelineBase.h"

#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCharacterPalette.h"
#include "MetaHumanCharacterPipelineSpecification.h"
#include "Subsystem/MetaHumanCharacterBuild.h"
#include "MetaHumanDefaultPipelineBase.h"

#include "ChaosClothAsset/ClothAssetBase.h"
#include "Engine/SkeletalMesh.h"
#include "GroomAsset.h"
#include "GroomBindingAsset.h"

#include "Algo/Find.h"
#include "Algo/Contains.h"
#include "Algo/AnyOf.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Blueprint/TG_AsyncExportTask.h"
#include "Editor/EditorEngine.h"
#include "Engine/SkeletalMeshLODSettings.h"
#include "Materials/MaterialInstanceConstant.h"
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
#include "BlueprintCompilationManager.h"
#include "AssetToolsModule.h"

#include "MetaHumanCharacterActorInterface.h"

extern UNREALED_API UEditorEngine* GEditor;

#define LOCTEXT_NAMESPACE "MetaHumanDefaultEditorPipelineBase"

void UMetaHumanDefaultEditorPipelineBase::BuildCharacterPaletteForPlatform(
	UMetaHumanCharacterPalette* CharacterPalette,
	EMetaHumanCharacterPaletteBuildQuality Quality,
	ITargetPlatform* TargetPlatform,
	const FOnBuildComplete& OnComplete) const
{
	const FText SlowTaskMessage = Quality == EMetaHumanCharacterPaletteBuildQuality::Preview
		? LOCTEXT("BuildSlowTaskMessage_Preview", "Building Character for preview...")
		: LOCTEXT("BuildSlowTaskMessage_Production", "Building Character...");
	FScopedSlowTask SlowTask(1, SlowTaskMessage);
	SlowTask.MakeDialog();

	check(CharacterPalette->GetEditorPipeline() == this);

	TSharedRef<FMetaHumanCharacterPaletteBuiltData> BuiltData = MakeShared<FMetaHumanCharacterPaletteBuiltData>();
	BuiltData->Quality = Quality;

	const UMetaHumanDefaultPipelineBase* RuntimePipeline = Cast<UMetaHumanDefaultPipelineBase>(GetRuntimePipeline());
	if (!RuntimePipeline)
	{
		// Runtime pipeline must inherit from UMetaHumanDefaultPipelineBase
		OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
		return;
	}

	TMap<FName, FMetaHumanParameterValue> ConstantParameters;
	// TODO: Populate constant parameters here

	TMap<FName, TArray<FMetaHumanParameterValue>> PossibleParameterValues;

	if (RuntimePipeline->ParameterMappingTable.IsValid())
	{
		if (!RuntimePipeline->ParameterMappingTable.TryCompile(
			ConstantParameters,
			TargetPlatform,
			BuiltData->ParameterMappingTable,
			PossibleParameterValues))
		{
			OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
			return;
		}
	}
	else
	{
		// Assume the user doesn't want a Parameter Mapping Table and continue without one
	}

	if (!CharacterPalette->GetPipeline()->GetSpecification()->IsValid())
	{
		FMessageLog(UE::MetaHuman::MessageLogName).Error()
			->AddToken(FTextToken::Create(LOCTEXT("PipelineSpecInvalid", "The MetaHuman Character Pipeline's specification is invalid. This usually means there's an issue with the configuration of the pipeline slots.")));

		OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
		return;
	}

	// Generate build output struct
	{
		// Process Character and skel mesh slots
		for (const FMetaHumanCharacterPaletteItem& Item : CharacterPalette->GetItems())
		{
			UObject* PrincipalAsset = Item.PrincipalAsset.LoadSynchronous();

			if (Item.SlotName == NAME_None
				|| !PrincipalAsset)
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

			FMetaHumanPartSlotBuildOutput& SlotOutput = BuiltData->SlotBuildOutput.FindOrAdd(RealSlotName.GetValue());
			FInstancedStruct PartOutput;

			if (Item.SlotName == UE::MetaHuman::CharacterPipelineSlots::Character)
			{
				UMetaHumanCharacter* Character = CastChecked<UMetaHumanCharacter>(PrincipalAsset);

				UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterEditorSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();

				FMetaHumanCharacterGeneratedAssets GeneratedAssets;
				if (MetaHumanCharacterEditorSubsystem->TryGenerateCharacterAssets(Character, CharacterPalette, GeneratedAssets))
				{
					check(GeneratedAssets.FaceMesh);
					check(GeneratedAssets.BodyMesh);

					// Allow the meshes to be persistently referenced from other assets
					// TODO: Is this needed for the other generated assets as well?
					GeneratedAssets.FaceMesh->SetFlags(RF_Public);
					GeneratedAssets.BodyMesh->SetFlags(RF_Public);

					if (bBakeMaterials)
					{
						// Output to the folder where the Palette asset is, under the "Textures" subfolder
						const FString TextureOutputFolder = FPackageName::GetLongPackagePath(CharacterPalette->GetPackage()->GetName()) / TEXT("Textures");
						if (!TryBakeFaceMaterials(GeneratedAssets.FaceMesh, TextureOutputFolder, CharacterPalette, GeneratedAssets.Metadata))
						{
							OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
							return;
						}
					}

					bool bFaceLODsModified = false;
					bool bBodyLODsModified = false;

					const int32 NumFaceLODs = GeneratedAssets.FaceMesh->GetLODNum();

					// Configure the LODs of the exported character
					if (!LODProperties.FaceLODs.IsEmpty() && (LODProperties.FaceLODs.Num() < NumFaceLODs))
					{
						FMetaHumanCharacterEditorBuild::StripLODsFromMesh(GeneratedAssets.FaceMesh, LODProperties.FaceLODs);
						bFaceLODsModified = true;
					}

					if (!LODProperties.BodyLODs.IsEmpty() && (LODProperties.BodyLODs.Num() < GeneratedAssets.BodyMesh->GetLODNum()))
					{
						FMetaHumanCharacterEditorBuild::StripLODsFromMesh(GeneratedAssets.BodyMesh, LODProperties.BodyLODs);
						bBodyLODsModified = true;
					}

					if (LODProperties.bOverrideFaceLODSettings)
					{
						GeneratedAssets.FaceMesh->SetLODSettings(LODProperties.FaceLODSettings.LoadSynchronous());
						bFaceLODsModified = true;
					}

					if (LODProperties.bOverrideBodyLODSettings)
					{
						GeneratedAssets.BodyMesh->SetLODSettings(LODProperties.BodyLODSettings.LoadSynchronous());
						bBodyLODsModified = true;
					}

					// Call PostEditChange to build the skeletal mesh in case LODs were modified
					if (bFaceLODsModified)
					{
						GeneratedAssets.FaceMesh->PostEditChange();
					}

					if (bBodyLODsModified)
					{
						GeneratedAssets.BodyMesh->PostEditChange();
					}

					// Remove all unused materials from the list of generated assets
					for (TMap<EMetaHumanCharacterSkinMaterialSlot, TObjectPtr<UMaterialInstance>>::TIterator It = GeneratedAssets.FaceMaterials.Skin.CreateIterator(); It; ++It)
					{
						const FName SlotName = FMetaHumanCharacterSkinMaterials::GetSkinMaterialSlotName(It.Key());
						if (!Algo::ContainsBy(GeneratedAssets.FaceMesh->GetMaterials(), SlotName, &FSkeletalMaterial::MaterialSlotName))
						{
							It.RemoveCurrent();
							GeneratedAssets.RemoveAssetMetadata(It.Value());
						}
					}

					// Reparent the Skin LOD Materials to they form a hierarchy
					TArray<TObjectPtr<UMaterialInstance>> SkinMaterialChain;
					GeneratedAssets.FaceMaterials.Skin.GenerateValueArray(SkinMaterialChain);

					for (int32 Index = 0; Index < SkinMaterialChain.Num() - 1; ++Index)
					{
						UMaterialInstance* NewParent = SkinMaterialChain[Index];
						UMaterialInstanceConstant* Material = Cast<UMaterialInstanceConstant>(SkinMaterialChain[Index + 1]);

						if (Material && NewParent)
						{
							// Save the static switches of the material so they can be reset after the material
							TMap<FMaterialParameterInfo, FMaterialParameterMetadata> StaticSwitches;
							Material->GetAllParametersOfType(EMaterialParameterType::StaticSwitch, StaticSwitches);

							TMap<FMaterialParameterInfo, FMaterialParameterMetadata> ScalarParams;
							Material->GetAllParametersOfType(EMaterialParameterType::Scalar, ScalarParams);

							TMap<FMaterialParameterInfo, FMaterialParameterMetadata> ParentStaticSwitches;
							NewParent->GetAllParametersOfType(EMaterialParameterType::StaticSwitch, ParentStaticSwitches);

							Material->SetParentEditorOnly(NewParent);

							// Reapply all static switches
							for (const TPair<FMaterialParameterInfo, FMaterialParameterMetadata>& StaticSwitchPair : StaticSwitches)
							{
								const FMaterialParameterInfo& Info = StaticSwitchPair.Key;
								const FMaterialParameterMetadata& Param = StaticSwitchPair.Value;
								const FMaterialParameterMetadata& ParentParam = ParentStaticSwitches[Info];

								const bool bIsEnabled = Param.Value.AsStaticSwitch();
								const bool bIsParentEnabled = ParentParam.Value.AsStaticSwitch();

								if (bIsEnabled != bIsParentEnabled)
								{
									Material->SetStaticSwitchParameterValueEditorOnly(Info, bIsEnabled);
								}
							}

							// Need to be called after SetParentEditorOnly
							Material->PostEditChange();
						}
					}

					// Remove Textures that are not used based on features enabled in the remaining materials
					auto IsStaticSwitchEnabled = [](const TArray<FSkeletalMaterial>& Materials, FName ParamName)
					{
						return Algo::AnyOf(Materials, [ParamName](const FSkeletalMaterial& Material)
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

					if (!IsStaticSwitchEnabled(GeneratedAssets.FaceMesh->GetMaterials(), FMetaHumanCharacterSkinMaterials::UseAnimatedMapsParamName))
					{
						// Remove the animated maps if they are not being used by any of the face materials

						const TStaticArray<ESynthesisedTextureType, 6> AnimatedMapTypes =
						{
							ESynthesisedTextureType::Basecolor_Animated_CM1,
							ESynthesisedTextureType::Basecolor_Animated_CM2,
							ESynthesisedTextureType::Basecolor_Animated_CM3,

							ESynthesisedTextureType::Normal_Animated_WM1,
							ESynthesisedTextureType::Normal_Animated_WM2,
							ESynthesisedTextureType::Normal_Animated_WM3,
						};

						for (ESynthesisedTextureType AnimatedMap : AnimatedMapTypes)
						{
							GeneratedAssets.RemoveAssetMetadata(GeneratedAssets.SynthesizedFaceTextures[AnimatedMap]);
							GeneratedAssets.SynthesizedFaceTextures.Remove(AnimatedMap);
						}
					}

					// Remove the cavity map if not being used by any of the face materials
					if (!IsStaticSwitchEnabled(GeneratedAssets.FaceMesh->GetMaterials(), FMetaHumanCharacterSkinMaterials::UseCavityParamName))
					{
						GeneratedAssets.RemoveAssetMetadata(GeneratedAssets.SynthesizedFaceTextures[ESynthesisedTextureType::Cavity]);
						GeneratedAssets.SynthesizedFaceTextures.Remove(ESynthesisedTextureType::Cavity);
					}

					FMetaHumanCharacterPartOutput& OutputStruct = PartOutput.InitializeAs<FMetaHumanCharacterPartOutput>();

					OutputStruct.GeneratedAssets = GeneratedAssets;
				}

				// Downsize any textures if specified in the pipeline
				if (!MaxTextureResolutions.Face.IsEmpty())
				{
					for (const TPair<ESynthesisedTextureType, EMetaHumanBuildTextureResolution>& TargetResolutionPair : MaxTextureResolutions.Face)
					{
						ESynthesisedTextureType TextureType = TargetResolutionPair.Key;
						EMetaHumanBuildTextureResolution TargetResolution = TargetResolutionPair.Value;

						if (const TObjectPtr<UTexture2D>* FoundTexture = GeneratedAssets.SynthesizedFaceTextures.Find(TextureType))
						{
							FMetaHumanCharacterEditorBuild::DownsizeTexture(*FoundTexture, static_cast<int32>(TargetResolution), TargetPlatform);
						}
					}
				}
			}
			else if (USkeletalMesh* Mesh = Cast<USkeletalMesh>(PrincipalAsset))
			{
				FMetaHumanMeshPartOutput& OutputStruct = PartOutput.InitializeAs<FMetaHumanMeshPartOutput>();
				OutputStruct.Mesh = Mesh;
			}

			if (PartOutput.IsValid())
			{
				SlotOutput.Items.Add(Item.GetItemKey(), MoveTemp(PartOutput));
			}
		}

		// Groom slots are processed in a second pass, so that bindings can be generated for each Character
		for (const FMetaHumanCharacterPaletteItem& Item : CharacterPalette->GetItems())
		{
			if (Item.SlotName == NAME_None)
			{
				continue;
			}
			
			UObject* PrincipalAsset = Item.PrincipalAsset.LoadSynchronous();

			const TOptional<FName> RealSlotName = GetRuntimePipeline()->GetSpecification()->ResolveRealSlotName(Item.SlotName);
			if (!ensure(RealSlotName.IsSet()))
			{
				// Since the spec was validated above, this shouldn't happen.
				//
				// Handle gracefully anyway by skipping this item.
				continue;
			}

			if (UGroomBindingAsset* GroomBinding = Cast<UGroomBindingAsset>(PrincipalAsset))
			{
				FMetaHumanPartSlotBuildOutput& GroomSlotOutput = BuiltData->SlotBuildOutput.FindOrAdd(RealSlotName.GetValue());
				FInstancedStruct PartOutput;

				FMetaHumanGroomPartOutput& GroomOutputStruct = PartOutput.InitializeAs<FMetaHumanGroomPartOutput>();

				const FMetaHumanPartSlotBuildOutput* CharacterSlotOutput = BuiltData->SlotBuildOutput.Find(UE::MetaHuman::CharacterPipelineSlots::Character);
				if (CharacterSlotOutput)
				{
					for (const TPair<FMetaHumanPaletteItemKey, FInstancedStruct>& CharacterItem : CharacterSlotOutput->Items)
					{
						const FMetaHumanCharacterPartOutput& CharacterOutputStruct = CharacterItem.Value.Get<FMetaHumanCharacterPartOutput>();

						if (CharacterOutputStruct.GeneratedAssets.FaceMesh)
						{
							UGroomBindingAsset* CharacterBinding = DuplicateObject<UGroomBindingAsset>(GroomBinding, CharacterPalette);
							CharacterBinding->SetTargetSkeletalMesh(CharacterOutputStruct.GeneratedAssets.FaceMesh);
							
							// Kick off the async binding build.
							//
							// Currently there's no reason to wait until this completes, as the 
							// binding asset can still be set on a Groom Component while it's 
							// building. The groom just won't appear on any actors using it until
							// the build is finished.
							CharacterBinding->Build();

							GroomOutputStruct.CharacterGroomBindings.Add(CharacterItem.Key, CharacterBinding);
						}
					}
				}

				GroomSlotOutput.Items.Add(Item.GetItemKey(), MoveTemp(PartOutput));
			}
			else if (UChaosClothAssetBase* ClothAsset = Cast<UChaosClothAssetBase>(PrincipalAsset))
			{
				FMetaHumanPartSlotBuildOutput& ClothSlotOutput = BuiltData->SlotBuildOutput.FindOrAdd(RealSlotName.GetValue());
				
				FInstancedStruct PartOutput;
				FMetaHumanClothPartOutput& ClothOutputStruct = PartOutput.InitializeAs<FMetaHumanClothPartOutput>();

				const FMetaHumanPartSlotBuildOutput* CharacterSlotOutput = BuiltData->SlotBuildOutput.Find(UE::MetaHuman::CharacterPipelineSlots::Character);
				if (CharacterSlotOutput)
				{
					// Generate a fitted version of this cloth for each Character
					for (const TPair<FMetaHumanPaletteItemKey, FInstancedStruct>& CharacterItem : CharacterSlotOutput->Items)
					{
						const FMetaHumanCharacterPartOutput& CharacterOutputStruct = CharacterItem.Value.Get<FMetaHumanCharacterPartOutput>();

						// Try to fit this cloth to the Character's body
						UChaosClothAssetBase* ClothForCharacter = nullptr;
						if (CharacterOutputStruct.GeneratedAssets.BodyMesh)
						{
							const FInstancedPropertyBag& SourceVariables = ClothAsset->GetDataflowInstance().GetVariables();
							
							static const FName TargetBodyPropertyName("TargetBody");
							const FPropertyBagPropertyDesc* TargetBodyProperty = SourceVariables.FindPropertyDescByName(TargetBodyPropertyName);
							if (TargetBodyProperty)
							{
								UChaosClothAssetBase* FittedCloth = DuplicateObject<UChaosClothAssetBase>(ClothAsset, CharacterPalette);

								FInstancedPropertyBag& FittedClothVariables = FittedCloth->GetDataflowInstance().GetVariableOverrides().GetVariables();
								FittedClothVariables.SetValueObject(TargetBodyPropertyName, CharacterOutputStruct.GeneratedAssets.BodyMesh);
							
								FittedCloth->GetDataflowInstance().UpdateOwnerAsset();

								ClothForCharacter = FittedCloth;
							}
						}
						
						if (!ClothForCharacter)
						{
							// Failed to fit the cloth, so pass through the original cloth -- it may not need fitting
							ClothForCharacter = ClothAsset;
						}

						ClothOutputStruct.CharacterFittedCloth.Add(CharacterItem.Key, ClothForCharacter);
					}
				}

				ClothSlotOutput.Items.Add(Item.GetItemKey(), MoveTemp(PartOutput));
			}
		}
	}

	CharacterPalette->SetPlatformBuiltData(TargetPlatform, BuiltData);

	OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Succeeded);
	CharacterPalette->OnPaletteBuilt.Broadcast();
}

void UMetaHumanDefaultEditorPipelineBase::UnpackCharacterPaletteAssets(
	UMetaHumanCharacterPalette* CharacterPalette,
	const FOnUnpackComplete& OnComplete) const
{
	BuildCharacterPaletteForPlatform(
		CharacterPalette,
		EMetaHumanCharacterPaletteBuildQuality::Production,
		GetTargetPlatformManagerRef().GetRunningTargetPlatform(),
		FOnBuildComplete::CreateUObject(
			this,
			&UMetaHumanDefaultEditorPipelineBase::OnCharacterPaletteAssetsUnpacked,
			TWeakObjectPtr(CharacterPalette),
			OnComplete));
}

void UMetaHumanDefaultEditorPipelineBase::OnCharacterPaletteAssetsUnpacked(
	EMetaHumanBuildStatus Result,
	TWeakObjectPtr<UMetaHumanCharacterPalette> Palette,
	FOnUnpackComplete OnComplete) const
{
	TStrongObjectPtr<UMetaHumanCharacterPalette> StrongPalette = Palette.Pin();
	UMetaHumanCharacterPalette* CharacterPalette = StrongPalette.Get();

	if (!CharacterPalette
		|| Result == EMetaHumanBuildStatus::Failed)
	{
		OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
		return;
	}

	const FString UnpackFolder = CharacterPalette->GetUnpackFolder();

	const FMetaHumanCharacterPaletteBuiltData& BuiltData = CharacterPalette->GetRunningPlatformBuiltData();

	// The paths of all unpacked assets, so that we can ensure we don't unpack two different 
	// assets to the same path.
	TSet<FString> UnpackedAssetPaths;

	for (const TPair<FName, FMetaHumanPartSlotBuildOutput>& SlotBuildOutput : BuiltData.SlotBuildOutput)
	{
		for (const TPair<FMetaHumanPaletteItemKey, FInstancedStruct>& Item : SlotBuildOutput.Value.Items)
		{
			if (const FMetaHumanCharacterPartOutput* CharacterPart = Item.Value.GetPtr<FMetaHumanCharacterPartOutput>())
			{
				for (const FMetaHumanGeneratedAssetMetadata& AssetMetadata : CharacterPart->GeneratedAssets.Metadata)
				{
					if (!AssetMetadata.Object)
					{
						continue;
					}

					FString AssetPackagePath = UnpackFolder;
					{
						if (AssetMetadata.PreferredSubfolderPath.Len() > 0)
						{
							AssetPackagePath = AssetPackagePath / AssetMetadata.PreferredSubfolderPath;
						}

						if (AssetMetadata.PreferredName.Len() > 0)
						{
							AssetPackagePath = AssetPackagePath / AssetMetadata.PreferredName;
						}
						else
						{
							AssetPackagePath = AssetPackagePath / AssetMetadata.Object->GetName();
						}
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

					if (!TryUnpackObject(AssetMetadata.Object, CharacterPalette, AssetPackagePath, UnpackedAssetPaths))
					{
						OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
						return;
					}

					// Rename any soft references paths to the unpacked asset
					FSoftObjectPath SoftReferenceToUnpackedAsset(AssetMetadata.Object);
					AssetToolsModule.Get().RenameReferencingSoftObjectPaths(ReferencingPackages, {{SoftReferenceToPaletteObject, SoftReferenceToUnpackedAsset}});
				}
			}
			else if (const FMetaHumanGroomPartOutput* GroomPart = Item.Value.GetPtr<FMetaHumanGroomPartOutput>())
			{
				for (const TPair<FMetaHumanPaletteItemKey, TObjectPtr<UGroomBindingAsset>>& CharacterBinding : GroomPart->CharacterGroomBindings)
				{
					const FString BindingAssetName = FString::Format(TEXT("{0}_{1}"), { CharacterBinding.Key.ToAssetNameString(), SlotBuildOutput.Key.ToString() });
					FString AssetPackagePath = UnpackFolder / TEXT("Grooms") / BindingAssetName;

					if (!TryUnpackObject(CharacterBinding.Value, CharacterPalette, AssetPackagePath, UnpackedAssetPaths))
					{
						OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
						return;
					}
				}
			}
			else if (const FMetaHumanClothPartOutput* ClothPart = Item.Value.GetPtr<FMetaHumanClothPartOutput>())
			{
				for (const TPair<FMetaHumanPaletteItemKey, TObjectPtr<UChaosClothAssetBase>>& FittedCloth : ClothPart->CharacterFittedCloth)
				{
					const FString ClothAssetName = FString::Format(TEXT("{0}_{1}"), { FittedCloth.Key.ToAssetNameString(), SlotBuildOutput.Key.ToString() });
					FString AssetPackagePath = UnpackFolder / TEXT("Cloth") / ClothAssetName;

					if (!TryUnpackObject(FittedCloth.Value, CharacterPalette, AssetPackagePath, UnpackedAssetPaths))
					{
						OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
						return;
					}
				}
			}
		}
	}

	OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Succeeded);
}

bool UMetaHumanDefaultEditorPipelineBase::TryUnpackObject(
	UObject* Object,
	UObject* UnpackingAsset,
	FString& OutAssetPath,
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

	if (OutAssetPath.Len() == 0)
	{
		OutAssetPath = Object->GetName();
	}

	bool bIsUnpackedPathAlreadyUsed = false;
	OutUnpackedAssetPaths.Add(OutAssetPath, &bIsUnpackedPathAlreadyUsed);

	if (bIsUnpackedPathAlreadyUsed)
	{
		const FRegexPattern Pattern(TEXT("^(.*)_(\\d+)$"));

		while (bIsUnpackedPathAlreadyUsed)
		{
			FRegexMatcher Matcher(Pattern, OutAssetPath);

			if (Matcher.FindNext())
			{
				// The asset name is already in the format Name_Index, and so we can simply increment
				// the index
				const int32 ExistingNameIndex = FCString::Atoi(*Matcher.GetCaptureGroup(2));

				OutAssetPath = FString::Format(TEXT("{0}_{1}"), { Matcher.GetCaptureGroup(1), ExistingNameIndex + 1 });
			}
			else
			{
				// Append a new index to the name, starting at 2
				OutAssetPath = OutAssetPath + TEXT("_2");
			}

			// Try to add the new name to see if it's unique
			OutUnpackedAssetPaths.Add(OutAssetPath, &bIsUnpackedPathAlreadyUsed);
		}
	}

	return TryMoveObjectToAssetPackage(Object, OutAssetPath);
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
		if (!ExistingAsset->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors))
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

TSharedRef<FMetaHumanCharacterPaletteItem> UMetaHumanDefaultEditorPipelineBase::MakePartFromAsset(FName SlotName, const FAssetData& Asset) const
{
	TSharedRef<FMetaHumanCharacterPaletteItem> NewItem = MakeShared<FMetaHumanCharacterPaletteItem>();
	NewItem->SlotName = SlotName;
	NewItem->PrincipalAsset = Asset.GetAsset();

	// Ensure the named slot supports this asset type
	check(GetRuntimePipeline()->GetSpecification()->Slots[SlotName].SupportsAsset(Asset));

	return NewItem;
}

TSubclassOf<AActor> UMetaHumanDefaultEditorPipelineBase::GetEditorActorClass() const
{
	return EditorActorClass;
}

bool UMetaHumanDefaultEditorPipelineBase::TryBakeFaceMaterials(
	TNotNull<USkeletalMesh*> FaceMesh,
	const FString& BaseOutputFolder,
	TNotNull<UObject*> GeneratedAssetOuter,
	TArray<FMetaHumanGeneratedAssetMetadata>& OutGeneratedAssetMetadata) const
{
	struct FGeneratedMaterialInstance
	{
		TObjectPtr<UMaterialInstanceConstant> MaterialInstance;
		TArray<FName> AdditionalMaterialSlotNames;
	};

	TMap<FName, FGeneratedMaterialInstance> NewMaterialInstances;
	NewMaterialInstances.Reserve(MaterialBakingProperties.BakedMaterials.Num());

	// Create a new Material Instance for each of the specified materials
	for (const FMetaHumanBakedMaterialProperties& BakedMaterial : MaterialBakingProperties.BakedMaterials)
	{
		UMaterialInstanceConstant* NewInstance = NewObject<UMaterialInstanceConstant>(GeneratedAssetOuter);
		NewInstance->SetParentEditorOnly(BakedMaterial.Material);

		OutGeneratedAssetMetadata.Emplace(NewInstance, BakedMaterial.OutputMaterialFolder, BakedMaterial.OutputMaterialName.ToString());

		FGeneratedMaterialInstance NewEntry;
		NewEntry.MaterialInstance = NewInstance;
		NewEntry.AdditionalMaterialSlotNames = BakedMaterial.AdditionalMaterialSlotNames;

		NewMaterialInstances.Add(BakedMaterial.PrimaryMaterialSlotName, NewEntry);
	}
	
	TArray<FSkeletalMaterial> FaceMeshMaterials = FaceMesh->GetMaterials();

	struct FGeneratedTexture
	{
		UMaterialInstanceConstant* MaterialInstance = nullptr;
		FName ParameterName;
		TSoftObjectPtr<UTexture> Texture;
	};

	TArray<FGeneratedTexture> GeneratedTextures;

	for (const FMetaHumanTextureGraphOutputProperties& Graph : MaterialBakingProperties.TextureGraphs)
	{
		if (!Graph.TextureGraphInstance)
		{
			return false;
		}

		UTextureGraphInstance* TextureGraphInstance = DuplicateObject<UTextureGraphInstance>(Graph.TextureGraphInstance, GeneratedAssetOuter);
		// If the user wants to keep the TGIs, generate metadata so that they get unpacked
		if (MaterialBakingProperties.bGenerateTextureGraphInstanceAssets)
		{
			FMetaHumanGeneratedAssetMetadata& Metadata = OutGeneratedAssetMetadata.AddDefaulted_GetRef();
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

			const FSkeletalMaterial* MaterialSlot = Algo::FindBy(FaceMeshMaterials, InputMaterial.SourceMaterialSlotName, &FSkeletalMaterial::MaterialSlotName);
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
				if (!MaterialBakingProperties.bGenerateTextureGraphInstanceAssets)
				{
					// The user doesn't want to keep the source materials, so remove them from the list of assets to unpack

					const int32 MetadataIndex = OutGeneratedAssetMetadata.IndexOfByPredicate([SourceMaterial](const FMetaHumanGeneratedAssetMetadata& Metadata)
						{
							return Metadata.Object == SourceMaterial;
						});

					if (MetadataIndex != INDEX_NONE)
					{
						OutGeneratedAssetMetadata.RemoveAt(MetadataIndex);
					}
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

			if (NewMaterialInstances.Contains(OutputTexture.OutputMaterialSlotName))
			{
				FGeneratedTexture& GeneratedTexture = GeneratedTextures.AddDefaulted_GetRef();
				GeneratedTexture.MaterialInstance = NewMaterialInstances[OutputTexture.OutputMaterialSlotName].MaterialInstance;
				GeneratedTexture.ParameterName = OutputTexture.OutputMaterialParameterName;
						
				const FString PackageName = OutputSettings->FolderPath.ToString() / OutputSettings->BaseName.ToString();
				const FString AssetPath = FString::Format(TEXT("{0}.{1}"), { PackageName, OutputSettings->BaseName.ToString() });
				GeneratedTexture.Texture = TSoftObjectPtr<UTexture>(FSoftObjectPath(AssetPath));
			}
			else
			{
				const FText Message = FText::Format(
					LOCTEXT("BakeFaceMatsFailure_BakedMaterialNotFound", "Failed to find a Baked Material entry with PrimaryMaterialSlotName set to {0}. This is being referenced by an output texture."),
					FText::FromName(OutputTexture.OutputMaterialSlotName));

				FMessageLog(UE::MetaHuman::MessageLogName).Error(Message);

				return false;
			}
		}

		const bool bOverwriteTextures = true;
		const bool bSave = false;
		const bool bExportAll = false;
		UTG_AsyncExportTask* Task = UTG_AsyncExportTask::TG_AsyncExportTask(TextureGraphInstance, bOverwriteTextures, bSave, bExportAll);
		Task->ActivateBlocking(nullptr);
	}

	for (const FGeneratedTexture& GeneratedTexture : GeneratedTextures)
	{
		UTexture* ActualTexture = GeneratedTexture.Texture.Get();
		if (ActualTexture)
		{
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

	for (const TPair<FName, FGeneratedMaterialInstance>& NewMaterialInstance : NewMaterialInstances)
	{
		// Primary slot
		{
			FSkeletalMaterial* MaterialSlot = Algo::FindBy(FaceMeshMaterials, NewMaterialInstance.Key, &FSkeletalMaterial::MaterialSlotName);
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
			FSkeletalMaterial* MaterialSlot = Algo::FindBy(FaceMeshMaterials, AdditionalMaterialSlotName, &FSkeletalMaterial::MaterialSlotName);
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
	}

	FaceMesh->SetMaterials(FaceMeshMaterials);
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

#undef LOCTEXT_NAMESPACE