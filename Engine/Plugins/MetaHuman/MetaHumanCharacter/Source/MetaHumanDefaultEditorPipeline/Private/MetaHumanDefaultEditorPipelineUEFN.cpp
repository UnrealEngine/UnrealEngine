// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDefaultEditorPipelineUEFN.h"
#include "MetaHumanDefaultPipelineBase.h"
#include "MetaHumanDefaultEditorPipelineLog.h"
#include "Subsystem/MetaHumanCharacterBuild.h"
#include "MetaHumanCollection.h"
#include "SubobjectDataSubsystem.h"
#include "MetaHumanCharacterPipelineSpecification.h"
#include "MetaHumanCharacterPaletteEditorModule.h"
#include "MetaHumanComponentUE.h"
#include "Logging/StructuredLog.h"
#include "UObject/GCObjectScopeGuard.h"
#include "UObject/SavePackage.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/PackageName.h"
#include "Algo/ForEach.h"
#include "GroomAsset.h"
#include "GroomBindingAsset.h"
#include "ChaosClothAsset/ClothAssetBase.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/ScopedSlowTask.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/Skeleton.h"
#include "Engine/Texture2D.h"
#include "Materials/Material.h"
#include "Materials/MaterialFunction.h"
#include "MaterialEditingLibrary.h"
#include "PluginDescriptor.h"
#include "Interfaces/IPluginManager.h"
#include "PluginUtils.h"
#include "Misc/FileHelper.h"
#include "JsonObjectConverter.h"
#include "Components/SkeletalMeshComponent.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Editor/AssetGuideline.h"

#define LOCTEXT_NAMESPACE "MetaHumanDefaultPipelineUEFN"

namespace UE::MetaHuman::Private
{
	static void SavePackageDirect(TNotNull<UObject*> InObject)
	{
		UPackage* Package = InObject->GetPackage();

		const FString PackageFilename = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());

		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Standalone;

		// Mark package as private to minimize the public API of UEFN projects
		Package->SetPackageFlags(PKG_NotExternallyReferenceable);

		UPackage::SavePackage(Package, nullptr, *PackageFilename, SaveArgs);
	}

	static void ResizeTexture(TNotNull<UTexture2D*> InTexture)
	{
		// Maximum resolution for textures in UEFN is 2048 so make sure all textures are resized before saving
		ITargetPlatform* RunningPlatform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
		FMetaHumanCharacterEditorBuild::DownsizeTexture(InTexture, static_cast<int32>(EMetaHumanBuildTextureResolution::Res2048), RunningPlatform);
	}

	static TArray<UMaterialExpression*> ReconnectPathTracingQualitySwitches(TNotNull<UObject*> InMaterialOrMaterialFunction)
	{
		TConstArrayView<TObjectPtr<UMaterialExpression>> Expressions;

		if (UMaterial* Material = Cast<UMaterial>(InMaterialOrMaterialFunction))
		{
			Expressions = Material->GetExpressions();
		}
		else if (UMaterialFunction* MaterialFunction = Cast<UMaterialFunction>(InMaterialOrMaterialFunction))
		{
			Expressions = MaterialFunction->GetExpressions();
		}
		else
		{
			checkNoEntry();
		}

		TArray<UMaterialExpression*> PathTracingQualitySwitchExpressions = Expressions.FilterByPredicate(
			[](const UMaterialExpression* Expression)
			{
				TArray<FString> Captions;
				Expression->GetCaption(Captions);

				// Expression is a UMaterialExpressionPathTracingQualitySwitch
				return !Captions.IsEmpty() && Captions[0] == TEXT("PathTracingQualitySwitchReplace");
			}
		);

		for (UMaterialExpression* PathTrackingQualitySwitchExpression : PathTracingQualitySwitchExpressions)
		{
			// Get the input expression connected to the Normal input
			FExpressionInput* NormalExpressionInput = PathTrackingQualitySwitchExpression->GetInput(0);

			// Now find all other expressions that have their input as the quality switch
			for (UMaterialExpression* CandidateExpression : Expressions)
			{
				for (FExpressionInputIterator InputIt{ CandidateExpression }; InputIt; ++InputIt)
				{
					if (InputIt->Expression == PathTrackingQualitySwitchExpression)
					{
						// Connect the expression that was connected to the normal input of quality switch
						// to the input of where the output of the quality switch was connected to
						InputIt->Connect(NormalExpressionInput->OutputIndex, NormalExpressionInput->Expression);
					}
				}
			}

			if (UMaterial* Material = Cast<UMaterial>(InMaterialOrMaterialFunction))
			{
				// Check material parameter inputs, to make sure that if the expression is not connected to it
				// the correct link will be made
				for (int32 InputIndex = 0; InputIndex < MP_MAX; InputIndex++)
				{
					FExpressionInput* Input = Material->GetExpressionInputForProperty((EMaterialProperty) InputIndex);
					if (Input && Input->Expression == PathTrackingQualitySwitchExpression)
					{
						Input->Connect(NormalExpressionInput->OutputIndex, NormalExpressionInput->Expression);
					}
				}
			}
		}

		return PathTracingQualitySwitchExpressions;
	}

	static void RemovePathTracingQualitySwitches(TNotNull<UObject*> InMaterialOrMaterialFunction)
	{
		TArray<UMaterialExpression*> ToDelete;

		if (UMaterial* Material = Cast<UMaterial>(InMaterialOrMaterialFunction))
		{
			ToDelete = ReconnectPathTracingQualitySwitches(Material);

			for (UMaterialExpression* Expression : ToDelete)
			{
				UMaterialEditingLibrary::DeleteMaterialExpression(Material, Expression);
			}

			if (!ToDelete.IsEmpty())
			{
				UE_LOGFMT(LogMetaHumanDefaultEditorPipeline, Display, "{NumSwitches} PathTracingQualitySwithces removed from Material {Material}", ToDelete.Num(), Material->GetName());
			}
		}
		else if (UMaterialFunction* MaterialFunction = Cast<UMaterialFunction>(InMaterialOrMaterialFunction))
		{
			ToDelete = ReconnectPathTracingQualitySwitches(MaterialFunction);

			for (UMaterialExpression* Expression : ToDelete)
			{
				UMaterialEditingLibrary::DeleteMaterialExpressionInFunction(MaterialFunction, Expression);
			}

			if (!ToDelete.IsEmpty())
			{
				UE_LOGFMT(LogMetaHumanDefaultEditorPipeline, Display, "{NumSwitches} PathTracingQualitySwithces removed from Material Function {MaterialFunction}", ToDelete.Num(), MaterialFunction->GetName());
			}
		}
	}

	static void RemoveAssetGuidelines(TNotNull<UObject*> InObject)
	{
		if (IInterface_AssetUserData* AssetUserDataInterface = Cast<IInterface_AssetUserData>(InObject))
		{
			// Asset Guidelines are not supported in UEFN
			AssetUserDataInterface->RemoveUserDataOfClass(UAssetGuideline::StaticClass());
		}
	}

	/**
	 * Return the path to the root UEFN plugin for a given UEFN project file
	 *
	 * @param InUEFNProjectFile The .uefnproject file to parse
	 * @param OutUEFNPluginFileName The path to root UEFN plugin found in the project file
	 * @param OutFailReason Error message describing what happens in case of failure
	 * @return true if the root plugin file was found false otherwise
	 */
	static bool GetTargetUEFNRootPluginForProject(const FString& InUEFNProjectFile, FString& OutUEFNPluginFilename, FText& OutFailReason)
	{
		if (!FPaths::FileExists(InUEFNProjectFile))
		{
			OutFailReason = FText::Format(LOCTEXT("UEFNProjectFileDoesntExist", "Can't find UEFN project file '{0}'"), FText::FromString(InUEFNProjectFile));
			return false;
		}

		FString Contents;
		if (!FFileHelper::LoadFileToString(Contents, *InUEFNProjectFile))
		{
			OutFailReason = FText::Format(LOCTEXT("FailedToReadUEFNProjectFile", "Failed to read UEFN project file '{0}'"), FText::FromString(InUEFNProjectFile));
			return false;
		}

		using FJsonReader = TJsonReader<TCHAR>;
		using FJsonReaderFactory = TJsonReaderFactory<TCHAR>;

		TSharedPtr<FJsonObject> JsonObject;

		TSharedRef<FJsonReader> Reader = FJsonReaderFactory::Create(Contents);
		if (!FJsonSerializer::Deserialize(Reader, JsonObject))
		{
			OutFailReason = FText::Format(LOCTEXT("FailedToParseUEFNProjectFile", "Failed to parse UEFN project file '{0}'"), FText::FromString(InUEFNProjectFile));
			return false;
		}

		const TArray<TSharedPtr<FJsonValue>>* Plugins;
		if (!JsonObject->TryGetArrayField(TEXT("plugins"), Plugins))
		{
			OutFailReason = FText::Format(LOCTEXT("FailedToFindPlugins", "Failed to find 'plugins' list in UEFN profile file '{0}'"), FText::FromString(InUEFNProjectFile));
			return false;
		}

		FString FoundPluginName;

		for (const TSharedPtr<FJsonValue>& PluginValue : *Plugins)
		{
			const TSharedPtr<FJsonObject>* PluginObject;
			if (PluginValue->TryGetObject(PluginObject))
			{
				bool bIsRoot = false;
				if ((*PluginObject)->TryGetBoolField(TEXT("bIsRoot"), bIsRoot))
				{
					if (bIsRoot)
					{
						if ((*PluginObject)->TryGetStringField(TEXT("name"), FoundPluginName))
						{
							break;
						}
					}
				}
			}
		}

		if (FoundPluginName.IsEmpty())
		{
			OutFailReason = FText::Format(LOCTEXT("FailedToFindRootPlugin", "Failed to find root plugin for UEFN project '{0}'"), FText::FromString(InUEFNProjectFile));
			return false;
		}

		TArray<FString> PluginFilePaths;
		IPluginManager::Get().FindPluginsUnderDirectory(FPaths::GetPath(InUEFNProjectFile), PluginFilePaths);

		for (const FString& PluginFilePath : PluginFilePaths)
		{
			const FString PluginName = FPluginUtils::GetPluginName(PluginFilePath);
			if (FoundPluginName == PluginName)
			{
				// Make sure the file exists
				if (FPaths::FileExists(PluginFilePath))
				{
					OutUEFNPluginFilename = PluginFilePath;
					return true;
				}
				else
				{
					OutFailReason = FText::Format(LOCTEXT("PluginFileDoesntExist", "Can't find plugin file '{0}'"), FText::FromString(FPaths::ConvertRelativePathToFull(PluginFilePath)));
					return false;
				}
			}
		}

		OutFailReason = FText::Format(LOCTEXT("PluginFileNotFound", "Can't find plugin file for plugin '{0}'"), FText::FromString(FoundPluginName));
		return false;
	}
}

UMetaHumanDefaultEditorPipelineUEFN::UMetaHumanDefaultEditorPipelineUEFN()
{
}

bool UMetaHumanDefaultEditorPipelineUEFN::PreBuildCollection(TNotNull<UMetaHumanCollection*> InCollection, const FString& InCharacterName)
{
	if (Super::PreBuildCollection(InCollection, InCharacterName))
	{
		// Load the UEFN plugin so we can export the assets

		if (UefnProjectFilePath.FilePath.IsEmpty())
		{
			FMessageLog(UE::MetaHuman::MessageLogName).Error(LOCTEXT("UEFNExportFailure_NoCollection", "No UEFN project file set for the UEFN export pipeline."));
			return false;
		}

		FString TargetUEFNPluginFilename;
		FText LoadFailReason;
		if (UE::MetaHuman::Private::GetTargetUEFNRootPluginForProject(UefnProjectFilePath.FilePath, TargetUEFNPluginFilename, LoadFailReason))
		{
			FPluginUtils::FLoadPluginParams LoadParams =
			{
				.bSynchronousAssetsScan = true,
				.OutFailReason = &LoadFailReason
			};

			UEFNPlugin = FPluginUtils::LoadPlugin(TargetUEFNPluginFilename, LoadParams);
		}

		if (!UEFNPlugin.IsValid())
		{
			FMessageLog(UE::MetaHuman::MessageLogName)
				.Error(LOCTEXT("UEFNExportFailure_ErrorLoadingPlugin", "Failed to load UEFN plugin."))
				->AddText(FText::FromString(TargetUEFNPluginFilename))
				->AddText(LoadFailReason);

			return false;
		}

		InCollection->UnpackPathMode = EMetaHumanCharacterUnpackPathMode::Absolute;
		InCollection->UnpackFolderPath = UEFNPlugin->GetMountedAssetPath() / TEXT("MetaHumans") / InCharacterName;
	}

	return true;
}

void UMetaHumanDefaultEditorPipelineUEFN::UnpackCollectionAssets(
	TNotNull<UMetaHumanCollection*> InCharacterPalette, 
	FMetaHumanCollectionBuiltData& InCollectionBuiltData,
	const FOnUnpackComplete& InOnComplete) const
{
	ON_SCOPE_EXIT
	{
		if (UEFNPlugin.IsValid())
		{
			// TODO: Disables the verification for assets that are still in memory when unloading a plugin
			// This is a hack to prevent an engine crash until this issue is resolved. 
			// For some reason, the texture graph instances are keeping references to the assets in the UEFN plugin
			IConsoleVariable* CVarVerifyUnload = IConsoleManager::Get().FindConsoleVariable(TEXT("PluginManager.VerifyUnload"));
			check(CVarVerifyUnload);

			const bool bPreviousValue = CVarVerifyUnload->GetBool();

			CVarVerifyUnload->Set(false);

			FText UnloadFailReason;
			if (!FPluginUtils::UnloadPlugin(UEFNPlugin.ToSharedRef(), &UnloadFailReason))
			{
				FMessageLog(UE::MetaHuman::MessageLogName)
					.Error(LOCTEXT("UEFNExportFailure_Unload", "Faled to unload UEFN project"))
					->AddText(UnloadFailReason);
			}

			CVarVerifyUnload->Set(bPreviousValue);

			UEFNPlugin.Reset();
		}
	};

	// Override the common dependencies path for UEFN export
	const bool bWithoutSlashes = false;
	const FString UnpackFolder = InCharacterPalette->GetUnpackFolder();
	MountingPoint = FPackageName::GetPackageMountPoint(UnpackFolder, bWithoutSlashes).ToString();

	Super::UnpackCollectionAssets(InCharacterPalette, InCollectionBuiltData, InOnComplete);

	const FMetaHumanCollectionBuiltData& BuiltData = InCharacterPalette->GetBuiltData(EMetaHumanCharacterPaletteBuildQuality::Production);

	for (const FMetaHumanCharacterPaletteItem& Item : InCharacterPalette->GetItems())
	{
		if (Item.SlotName == NAME_None)
		{
			continue;
		}

		UObject* PrincipalAsset = Item.LoadPrincipalAssetSynchronous();

		const TOptional<FName> RealSlotName = GetRuntimePipeline()->GetSpecification()->ResolveRealSlotName(Item.SlotName);
		if (!ensure(RealSlotName.IsSet()))
		{
			// Since the spec was validated above, this shouldn't happen.
			//
			// Handle gracefully anyway by skipping this item.
			continue;
		}

		const FMetaHumanPipelineBuiltData* ItemBuildOutput = BuiltData.PaletteBuiltData.ItemBuiltData.Find(FMetaHumanPaletteItemPath(Item.GetItemKey()));
		if (!ItemBuildOutput)
		{
			continue;
		}

		if (Item.SlotName == UE::MetaHuman::CharacterPipelineSlots::Character)
		{
			// Save all generated assets since we are targeting UEFN and the plugin will get unloaded
			const FMetaHumanCharacterPartOutput& CharacterOutputStruct = ItemBuildOutput->BuildOutput.Get<FMetaHumanCharacterPartOutput>();
			
			// Copy the Common assets
			UnpackCommonDependencies(CharacterOutputStruct.GeneratedAssets, InCharacterPalette);

			FScopedSlowTask SavingPackagesTask(CharacterOutputStruct.GeneratedAssets.Metadata.Num(), LOCTEXT("SavingAssetsTask", "Saving Assets"));
			SavingPackagesTask.MakeDialog();

			for (const FMetaHumanGeneratedAssetMetadata& Metadata : CharacterOutputStruct.GeneratedAssets.Metadata)
			{
				UObject* Object = Metadata.Object;

				UE::MetaHuman::Private::RemovePathTracingQualitySwitches(Object);

				if (UTexture2D* Texture = Cast<UTexture2D>(Object))
				{
					UE::MetaHuman::Private::ResizeTexture(Texture);
				}
				else if (UMaterialInterface* Material = Cast<UMaterialInterface>(Object))
				{
					// Trying the solution from UE-23902
					// Call PostEditChange to regenerate material proxies
					Material->PostEditChange();
				}

				SavingPackagesTask.EnterProgressFrame(1.0f, FText::Format(LOCTEXT("SavingAsset", "Saving Asset '{0}'"), FText::FromName(GetFNameSafe(Object))));

				UE::MetaHuman::Private::RemoveAssetGuidelines(Metadata.Object);
				UE::MetaHuman::Private::SavePackageDirect(Metadata.Object);
			}
		}
		else if (USkeletalMesh* Mesh = Cast<USkeletalMesh>(PrincipalAsset))
		{
			const FMetaHumanMeshPartOutput& MeshOutputStruct = ItemBuildOutput->BuildOutput.Get<FMetaHumanMeshPartOutput>();
			UE::MetaHuman::Private::RemoveAssetGuidelines(MeshOutputStruct.Mesh);
			UE::MetaHuman::Private::SavePackageDirect(MeshOutputStruct.Mesh);
			Algo::ForEach(MeshOutputStruct.BakedMaterials, UE::MetaHuman::Private::SavePackageDirect);
			Algo::ForEach(MeshOutputStruct.OverrideMaterials, UE::MetaHuman::Private::SavePackageDirect);
		}
		else
		{
			FScopedSlowTask SavingPackagesTask(ItemBuildOutput->Metadata.Num(), LOCTEXT("SavingAssetsTask", "Saving Assets"));
			SavingPackagesTask.MakeDialog();

			for (const FMetaHumanGeneratedAssetMetadata& Metadata : ItemBuildOutput->Metadata)
			{
				UObject* Object = Metadata.Object;

				if (UTexture2D* Texture = Cast<UTexture2D>(Object))
				{
					UE::MetaHuman::Private::ResizeTexture(Texture);
				}
				else if (UMaterialInterface* Material = Cast<UMaterialInterface>(Object))
				{
					// Trying the solution from UE-23902
					// Call PostEditChange to regenerate material proxies
					Material->PostEditChange();
				}

				SavingPackagesTask.EnterProgressFrame(1.0f, FText::Format(LOCTEXT("SavingAsset", "Saving Asset '{0}'"), FText::FromName(GetFNameSafe(Object))));

				UE::MetaHuman::Private::RemoveAssetGuidelines(Metadata.Object);
				UE::MetaHuman::Private::SavePackageDirect(Metadata.Object);
			}
		}
	}
}

UBlueprint* UMetaHumanDefaultEditorPipelineUEFN::WriteActorBlueprint(const FString& InBlueprintPath) const
{
	UBlueprint* Blueprint = Super::WriteActorBlueprint(InBlueprintPath);

	USubobjectDataSubsystem* SubobjectDataSubsystem = USubobjectDataSubsystem::Get();

	TArray<FSubobjectDataHandle> SubobjectHandles;
	SubobjectDataSubsystem->GatherSubobjectData(Blueprint->GeneratedClass->GetDefaultObject(), SubobjectHandles);

	// Search for the UMetaHumanComponentUE handle
	const FSubobjectDataHandle* FoundHandle = SubobjectHandles.FindByPredicate(
		[](const FSubobjectDataHandle& CandidateHandle)
		{
			if (FSubobjectData* SubobjectData = CandidateHandle.GetData())
			{
				if (const UActorComponent* TemplateComponent = SubobjectData->GetComponentTemplate())
				{
					return TemplateComponent->IsA<UMetaHumanComponentUE>();
				}
			}

			return false;
		}
	);

	if (FoundHandle != nullptr)
	{
		FSubobjectDataHandle MetaHumanComponentUEHandle = *FoundHandle;

		if (MetaHumanComponentUEHandle.IsValid())
		{
			// Reference to the MetaHuman Component object to copy properties from
			if (const UMetaHumanComponentBase* MetaHumanComponentBase = MetaHumanComponentUEHandle.GetData()->GetObject<UMetaHumanComponentBase>())
			{
				// Replace the MetaHuman Component UE with the UEFN version

				// First remove the component from the blueprint
				const int32 NumObjectsRemoved = SubobjectDataSubsystem->DeleteSubobject(SubobjectHandles[0], MetaHumanComponentUEHandle, Blueprint);
				check(NumObjectsRemoved == 1);

				// Create a class that replicates the MetaHumanComponent for UEFN. This will then be added to the blueprint to be loaded by UEFN
				UPackage* MetaHumanUEFNRuntimePackage = CreatePackage(TEXT("/Script/MetaHumanUEFNRuntime"));
				UClass* MetaHumanComponentUEFNClass = NewObject<UClass>(MetaHumanUEFNRuntimePackage, TEXT("MetaHumanComponent"), RF_Public);

				// Prevent the object from being deleted while we edit the blueprint
				TGCObjectsScopeGuard GCGuard{ TArray<const UObject*>{ MetaHumanComponentBase, MetaHumanComponentUEFNClass } };

				// The MetaHuman Component Base will be used as the template for the UEFN component class
				UClass* MetaHumanComponentBaseClass = UMetaHumanComponentBase::StaticClass();

				MetaHumanComponentUEFNClass->SetSuperStruct(MetaHumanComponentBaseClass);
				MetaHumanComponentUEFNClass->ClassConfigName = MetaHumanComponentBaseClass->ClassConfigName;
				MetaHumanComponentUEFNClass->ClassWithin = MetaHumanComponentBaseClass->ClassWithin;
				MetaHumanComponentUEFNClass->ClassFlags |= CLASS_Hidden;
				MetaHumanComponentUEFNClass->ClassConstructor = MetaHumanComponentBaseClass->ClassConstructor;
				MetaHumanComponentUEFNClass->ClassVTableHelperCtorCaller = MetaHumanComponentBaseClass->ClassVTableHelperCtorCaller;
				MetaHumanComponentUEFNClass->CppClassStaticFunctions = MetaHumanComponentBaseClass->CppClassStaticFunctions;
				MetaHumanComponentUEFNClass->PropertyLink = MetaHumanComponentBaseClass->PropertyLink;

				// Add an extra property for the BodyLODThreshold that is specific to the MetaHuman Component for UEFN
				FIntProperty* BodyLODThresholdProperty = new FIntProperty(MetaHumanComponentUEFNClass, TEXT("BodyLODThreshold"), EObjectFlags::RF_NoFlags);
				MetaHumanComponentUEFNClass->AddCppProperty(BodyLODThresholdProperty);
				MetaHumanComponentUEFNClass->SetPropertiesSize(MetaHumanComponentBaseClass->PropertiesSize + sizeof(int32));

				// Update the class
				MetaHumanComponentUEFNClass->Bind();

				// This is required for GC to work properly
				MetaHumanComponentUEFNClass->StaticLink(true);
				MetaHumanComponentUEFNClass->AssembleReferenceTokenStream();

				FAddNewSubobjectParams Params;
				Params.ParentHandle = SubobjectHandles[0];
				Params.NewClass = MetaHumanComponentUEFNClass;
				Params.BlueprintContext = Blueprint;

				FText FailReason;
				FSubobjectDataHandle NewHandle = SubobjectDataSubsystem->AddNewSubobject(Params, FailReason);

				if (!NewHandle.IsValid() && !FailReason.IsEmptyOrWhitespace())
				{
					FMessageLog(UE::MetaHuman::MessageLogName).Error(LOCTEXT("FailToAddMetaHumanUEFNComponent", "Failed to add MetaHuman Component for UEFN"))
						->AddToken(FTextToken::Create(FailReason));
				}
				else
				{
					// Copy all the properties to the new object
					const UMetaHumanComponentBase* NewMetaHumanComponent = NewHandle.GetData()->GetObject<UMetaHumanComponentBase>();
					for (TFieldIterator<FProperty> PropertyIt(UMetaHumanComponentBase::StaticClass()); PropertyIt; ++PropertyIt)
					{
						FProperty* Property = *PropertyIt;
						Property->CopyCompleteValue_InContainer((void*) NewMetaHumanComponent, MetaHumanComponentBase);
					}

					BodyLODThresholdProperty->SetValue_InContainer((void*) NewMetaHumanComponent, static_cast<int32>(EMetaHumanBodyType::BlendableBody));
				}
			}
		}

		// Remove all graphs from the blueprint to prevent validation issues in UEFN
		TArray<UEdGraph*> Graphs;
		Blueprint->GetAllGraphs(Graphs);
		FBlueprintEditorUtils::RemoveGraphs(Blueprint, Graphs);

		FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);
	}

	return Blueprint;
}

bool UMetaHumanDefaultEditorPipelineUEFN::UpdateActorBlueprint(const UMetaHumanCharacterInstance* InCharacterInstance, UBlueprint* InBlueprint) const
{
	if (!Super::UpdateActorBlueprint(InCharacterInstance, InBlueprint))
	{
		return false;
	}

	USubobjectDataSubsystem* SubobjectDataSubsystem = USubobjectDataSubsystem::Get();

	TArray<FSubobjectDataHandle> SubobjectDataHandles;
	SubobjectDataSubsystem->GatherSubobjectData(InBlueprint->GeneratedClass->GetDefaultObject(), SubobjectDataHandles);
	FSubobjectDataHandle RootHandle = SubobjectDataHandles[0];

	// Get rid of duplicate data handle objects
	SubobjectDataHandles = TSet(SubobjectDataHandles).Array();

	TArray<TPair<FSubobjectDataHandle, USkeletalMeshComponent*>> SkelMeshClothingHandles;
	TArray<TPair<FSubobjectDataHandle, USkeletalMeshComponent*>> LegacySkelMeshComponentHandles;
	FSubobjectDataHandle BodyHandle = FSubobjectDataHandle::InvalidHandle;

	const TSet<FString> LegacySkelMeshComponentNames = 
	{
		TEXT("Torso"),
		TEXT("Legs"),
		TEXT("Feet")
	};

	TSet<FString> MissingLegacySkelMeshComponentNames = LegacySkelMeshComponentNames;

	for (const FSubobjectDataHandle& Handle : SubobjectDataHandles)
	{
		if (USkeletalMeshComponent* SkelMeshComponent = const_cast<USkeletalMeshComponent*>(Handle.GetData()->GetObjectForBlueprint<USkeletalMeshComponent>(InBlueprint)))
		{
			FString ComponentName = SkelMeshComponent->GetName();
			ComponentName.RemoveFromEnd(UActorComponent::ComponentTemplateNameSuffix);

			if (ComponentName == TEXT("Face"))
			{
				continue;
			}
			else if (ComponentName == TEXT("Body"))
			{
				BodyHandle = Handle;
			}
			else if (LegacySkelMeshComponentNames.Contains(ComponentName))
			{
				LegacySkelMeshComponentHandles.Add({ Handle, SkelMeshComponent });
				MissingLegacySkelMeshComponentNames.Remove(ComponentName);
			}
			else
			{
				// Legacy pipeline will attach a number of skel mesh components to the blueprint
				SkelMeshClothingHandles.Add({ Handle, SkelMeshComponent });
			}
		}
	}

	// Add missing legacy skel mesh components
	if (BodyHandle.IsValid())
	{
		for (const FString& ComponentName : MissingLegacySkelMeshComponentNames)
		{
			FAddNewSubobjectParams Params;
			Params.ParentHandle = BodyHandle;
			Params.NewClass = USkeletalMeshComponent::StaticClass();
			Params.bConformTransformToParent = true;
			Params.BlueprintContext = InBlueprint;
			Params.bSkipMarkBlueprintModified = true;

			FText OutFailText;
			FSubobjectDataHandle NewComponentHandle = SubobjectDataSubsystem->AddNewSubobject(Params, OutFailText);

			if (NewComponentHandle.IsValid())
			{
				SubobjectDataSubsystem->RenameSubobject(NewComponentHandle, FText::FromString(ComponentName));

				if (USkeletalMeshComponent* SkelMeshComponent = const_cast<USkeletalMeshComponent*>(NewComponentHandle.GetData()->GetObjectForBlueprint<USkeletalMeshComponent>(InBlueprint)))
				{
					LegacySkelMeshComponentHandles.Add({ NewComponentHandle, SkelMeshComponent });
				}
			}
		}
	}

	if (LegacySkelMeshComponentHandles.Num() == LegacySkelMeshComponentNames.Num()
		&& !SkelMeshClothingHandles.IsEmpty())
	{
		const int32 ComponentCount = FMath::Min(SkelMeshClothingHandles.Num(), LegacySkelMeshComponentHandles.Num());

		// Reassign skeletal meshes for first N components to legacy components and drop the old components afterwards
		for (int32 i = 0; i < ComponentCount; ++i)
		{
			LegacySkelMeshComponentHandles[i].Value->SetSkeletalMesh(SkelMeshClothingHandles[i].Value->GetSkeletalMeshAsset());
			SubobjectDataSubsystem->DeleteSubobject(RootHandle, SkelMeshClothingHandles[i].Key, InBlueprint);
		}

		FKismetEditorUtilities::CompileBlueprint(InBlueprint, EBlueprintCompileOptions::SkipGarbageCollection);
		InBlueprint->MarkPackageDirty();
	}

	UE::MetaHuman::Private::SavePackageDirect(InBlueprint);

	return true;
}

TNotNull<USkeleton*> UMetaHumanDefaultEditorPipelineUEFN::GenerateSkeleton(FMetaHumanCharacterGeneratedAssets& InGeneratedAssets,
																		   TNotNull<USkeleton*> InBaseSkeleton,
																		   const FString& InTargetFolderName,
																		   TNotNull<UObject*> InOuterForGeneratedAssets) const
{
	if (IsPluginAsset(InBaseSkeleton))
	{
		// Same logic as default base pipeline, skeleton will be unpacked in common folder
		return Super::GenerateSkeleton(InGeneratedAssets, InBaseSkeleton, InTargetFolderName, InOuterForGeneratedAssets);
	}
	else
	{
		// Custom logic for UEFN, keep project folder structure when unpacking
		FString RelativePath;
		FPackageName::SplitPackageNameRoot(*InBaseSkeleton->GetPackage()->GetName(), &RelativePath);

		USkeleton* BaseSkeleton = InBaseSkeleton;
		USkeleton* NewSkeleton = DuplicateObject<USkeleton>(BaseSkeleton, InOuterForGeneratedAssets);

		const bool bIsAbsolutePath = true;
		InGeneratedAssets.Metadata.Emplace(NewSkeleton, MountingPoint / RelativePath, FaceSkeleton->GetName(), bIsAbsolutePath);

		return NewSkeleton;
	}
}

void UMetaHumanDefaultEditorPipelineUEFN::OnCommonDependenciesUnpacked(const TMap<UObject*, UObject*>& InDuplicatedDependencies) const
{
	FScopedSlowTask SavingPackagesTask(InDuplicatedDependencies.Num(), LOCTEXT("SavingCommonAssetsTask", "Saving Common Assets"));
	SavingPackagesTask.MakeDialog();

	for (const TPair<UObject*, UObject*>& It : InDuplicatedDependencies)
	{
		SavingPackagesTask.EnterProgressFrame(1.0f, FText::Format(LOCTEXT("SavingCommonAsset", "Saving Common Asset '{0}'"), FText::FromName(GetFNameSafe(It.Value))));

		if (UObject* TargetObject = It.Value)
		{
			if (UTexture2D* Texture = Cast<UTexture2D>(TargetObject))
			{
				UE::MetaHuman::Private::ResizeTexture(Texture);
			}

			UE::MetaHuman::Private::RemoveAssetGuidelines(TargetObject);
			UE::MetaHuman::Private::RemovePathTracingQualitySwitches(TargetObject);
			UE::MetaHuman::Private::SavePackageDirect(TargetObject);
		}
	}
}

void UMetaHumanDefaultEditorPipelineUEFN::UnpackCommonDependencies(const FMetaHumanCharacterGeneratedAssets& InGeneratedAssets, TNotNull<const UMetaHumanCollection*> InCollection) const
{
	// Garbage collection may run while duplicating dependencies (when duplicating blueprints for example),
	// so prevent assets there were already generated from being GC'ed
	TArray<const UObject*> GeneratedAssetPointers;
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

	// Make a set of all object pointers so we can replace references within the set
	TSet<UObject*> ObjectsToReplaceWithin;
	Algo::Transform(InGeneratedAssets.Metadata, ObjectsToReplaceWithin, [](const FMetaHumanGeneratedAssetMetadata& Metadata)
		{
			return Metadata.Object;
		});

	// Get the common dependencies path for UEFN export
	const FString CommonFolderPath = MountingPoint / TEXT("MetaHumans/Common");

	// Keep track of dependencies already duplicated
	TMap<UObject*, UObject*> DuplicatedDependencies;
	FMetaHumanCharacterEditorBuild::DuplicateDepedenciesToNewRoot(CollectedDependencies, CommonFolderPath, ObjectsToReplaceWithin, DuplicatedDependencies, 
		[](const UObject* InObject)
		{
			// AnimBlueprints are not supported in UEFN
			if (InObject->IsA<UAnimBlueprint>())
			{
				return false;
			}

			return true;
		});

	// Notify the pipeline that the common dependencies have been unpacked for further processing
	OnCommonDependenciesUnpacked(DuplicatedDependencies);
}

#undef LOCTEXT_NAMESPACE