// Copyright Epic Games, Inc. All Rights Reserved.
#include "Subsystem/MetaHumanCharacterBuild.h"

#include "MetaHumanCharacterEditorLog.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterTextureSynthesis.h"
#include "MetaHumanCharacterBodyTextureUtils.h"
#include "MetaHumanCharacterSkelMeshUtils.h"
#include "MetaHumanCharacterPaletteEditorModule.h"
#include "MetaHumanCharacterPipelineSpecification.h"
#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCharacterActorInterface.h"
#include "MetaHumanCharacterAnalytics.h"
#include "MetaHumanCollection.h"
#include "MetaHumanCollectionEditorPipeline.h"
#include "MetaHumanCharacterEditorSubsystem.h"

#include "DNACalibDNAReader.h"
#include "Commands/DNACalibSetLODsCommand.h"
#include "Framework/Notifications/NotificationManager.h"
#include "IMessageLogListing.h"
#include "Logging/MessageLog.h"
#include "MessageLogModule.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Engine/AssetManager.h"
#include "PackageTools.h"
#include "Engine/Blueprint.h"
#include "GameFramework/Actor.h"
#include "UObject/GCObjectScopeGuard.h"
#include "Framework/Application/SlateApplication.h"
#include "SkeletalMeshTypes.h"
#include "Rendering/SkeletalMeshModel.h"
#include "TextureSourceDataUtils.h"
#include "TextureImportSettings.h"
#include "LODUtilities.h"
#include "Algo/Transform.h"
#include "Algo/AnyOf.h"
#include "PluginDescriptor.h"
#include "Interfaces/IPluginManager.h"
#include "PluginUtils.h"
#include "Misc/FileHelper.h"
#include "JsonObjectConverter.h"
#include "UDynamicMesh.h"
#include "GeometryScript/MeshAssetFunctions.h"
#include "GeometryScript/MeshBasicEditFunctions.h"
#include "GeometryScript/CreateNewAssetUtilityFunctions.h"
#include "GeometryScript/MeshBoneWeightFunctions.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "TextureCompiler.h"



#define LOCTEXT_NAMESPACE "MetaHumanCharacterBuild"

namespace UE::MetaHuman::Build
{
	static TSharedPtr<SNotificationItem> ShowNotification(const FText& InMessage, SNotificationItem::ECompletionState InState)
	{
		if (!FSlateApplication::IsInitialized())
		{
			return nullptr;
		}

		FNotificationInfo Info{ InMessage };
		Info.FadeInDuration = 0.1f;
		Info.FadeOutDuration = 3.0f;

		if (InState == SNotificationItem::CS_Pending)
		{
			Info.bFireAndForget = false;
			Info.bUseThrobber = true;
		}
		else
		{
			Info.ExpireDuration = 8.0f;
			Info.bFireAndForget = true;
			Info.bUseThrobber = false;
		}

		Info.bUseSuccessFailIcons = true;
		Info.bUseLargeFont = true;

		TSharedPtr<SNotificationItem> NotificationItem = FSlateNotificationManager::Get().AddNotification(Info);
		NotificationItem->SetCompletionState(InState);

		if (InState != SNotificationItem::CS_Pending)
		{
			NotificationItem->ExpireAndFadeout();
		}

		if (InState == SNotificationItem::ECompletionState::CS_Fail)
		{
			UE_LOG(LogMetaHumanCharacterEditor, Error, TEXT("%s"), *InMessage.ToString());
		}
		else
		{
			UE_LOG(LogMetaHumanCharacterEditor, Display, TEXT("%s"), *InMessage.ToString());
		}

		return NotificationItem;
	}

	static UPackage* FindOrCreatePackage(const FString& InAssetRootPath, const FString& InAssetName, UClass* InAssetClass)
	{
		const FString PackagePath = InAssetRootPath / InAssetName;
		return UPackageTools::FindOrCreatePackageForAssetType(FName(*PackagePath), InAssetClass);
	}

	static UObject* CreateNewGeneratedAsset(
		const FString& InAssetRootPath,
		const FString& InAssetName,
		UClass* InAssetClass,
		const UObject* InSourceObject,
		bool bMakePackageTransient)
	{
		UPackage* AssetPackage = bMakePackageTransient ? GetTransientPackage() : FindOrCreatePackage(InAssetRootPath, InAssetName, InAssetClass);

		// Attempt to load an object from this package to see if one already exists
		const FString AssetPath = AssetPackage->GetPathName() + TEXT(".") + InAssetName;
		UObject* ExistingAsset = LoadObject<UObject>(AssetPackage, *AssetPath, nullptr, LOAD_NoWarn);

		// Rename any existing object out of the way
		if (ExistingAsset)
		{
			if (!ExistingAsset->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors))
			{
				return nullptr;
			}
		}

		const EObjectFlags DefaultFlags = bMakePackageTransient ? RF_Transient : (RF_Public | RF_Standalone);

		UObject* NewAsset = nullptr;
		if (InSourceObject)
		{
			check(InSourceObject->GetClass() == InAssetClass);

			NewAsset = DuplicateObject<UObject>(InSourceObject, AssetPackage, *InAssetName);

			NewAsset->ClearFlags(RF_AllFlags);
			NewAsset->SetFlags(DefaultFlags);
		}
		else
		{
			NewAsset = NewObject<UObject>(AssetPackage, InAssetClass, *FPackageName::GetShortName(AssetPackage), DefaultFlags);
		}

		if (!bMakePackageTransient)
		{
			NewAsset->MarkPackageDirty();
		}

		if (!ExistingAsset && !bMakePackageTransient)
		{
			FAssetRegistryModule::AssetCreated(NewAsset);
		}
		return NewAsset;
	}

	static void ReportErrors(bool bWasSuccessful, const FText& InSuccessMessageText, const FText& FailureMessageText)
	{
		FMessageLogModule& MessageLogModule = FModuleManager::LoadModuleChecked<FMessageLogModule>("MessageLog");
		TSharedRef<IMessageLogListing> MetaHumanMessageLog = MessageLogModule.GetLogListing(UE::MetaHuman::MessageLogName);

		// If any errors were logged to the Message Log, consider the build a failure and pop 
		// up a notification with a button to show the Message Log.
		if (MetaHumanMessageLog->NumMessages(EMessageSeverity::Error) > 0)
		{
			MetaHumanMessageLog->NotifyIfAnyMessages(FailureMessageText, EMessageSeverity::Error, true);
			FMessageLog(UE::MetaHuman::MessageLogName).Error(FailureMessageText);
		}
		else if (!bWasSuccessful)
		{
			// The build failed but no errors were logged, so don't prompt the user to view
			// the Message Log.
			ShowNotification(FailureMessageText, SNotificationItem::ECompletionState::CS_Fail);
			FMessageLog(UE::MetaHuman::MessageLogName).Error(FailureMessageText);
		}
		else if (!InSuccessMessageText.IsEmpty())
		{
			ShowNotification(InSuccessMessageText, SNotificationItem::ECompletionState::CS_Success);
			FMessageLog(UE::MetaHuman::MessageLogName).Info(InSuccessMessageText);
		}

		if (!bWasSuccessful)
		{
			MetaHumanMessageLog->Open();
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

void FMetaHumanCharacterEditorBuild::BuildMetaHumanCharacter(TNotNull<UMetaHumanCharacter*> InMetaHumanCharacter, const FMetaHumanCharacterEditorBuildParameters& InParams)
{
	using namespace UE::MetaHuman::Build;

	// Clear the message log to avoid confusion with previous builds, and allow the below code to
	// detect if any errors were logged during this build.
	FMessageLogModule& MessageLogModule = FModuleManager::LoadModuleChecked<FMessageLogModule>("MessageLog");
	MessageLogModule.GetLogListing(UE::MetaHuman::MessageLogName)->ClearMessages();

	const FString CharacterName = InMetaHumanCharacter->GetName();
	const FString CharacterPath = InMetaHumanCharacter->GetPathName();

	// If this is a UEFN export, load the UEFN plugin so we can export the assets
	TSharedPtr<IPlugin> UEFNPlugin = nullptr;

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
				const FText SourceMessageText = FText::GetEmpty();
				ReportErrors(false, SourceMessageText, UnloadFailReason);
			}

			CVarVerifyUnload->Set(bPreviousValue);
		}
	};

	FString TargetBuildPath = InParams.AbsoluteBuildPath.IsEmpty()
		? InMetaHumanCharacter->GetInternalCollection()->GetUnpackFolder()
		: InParams.AbsoluteBuildPath;

	if (!InParams.UefnProjectFilePath.IsEmpty())
	{
		bool bWasLoaded = false;

		FString TargetUEFNPluginFilename;
		FText LoadFailReason;
		if (UE::MetaHuman::Build::GetTargetUEFNRootPluginForProject(InParams.UefnProjectFilePath, TargetUEFNPluginFilename, LoadFailReason))
		{
			FPluginUtils::FLoadPluginParams LoadParams =
			{
				.bSynchronousAssetsScan = true,
				.OutFailReason = &LoadFailReason
			};

			UEFNPlugin = FPluginUtils::LoadPlugin(TargetUEFNPluginFilename, LoadParams);

			bWasLoaded = UEFNPlugin.IsValid();
		}

		if (!bWasLoaded)
		{
			ShowNotification(LOCTEXT("ErrorLoadingPlugin", "Failed to load UEFN plugin"), SNotificationItem::ECompletionState::CS_Fail);

			const FText SourceMessageText = FText::GetEmpty();
			ReportErrors(false, SourceMessageText, LoadFailReason);

			return;
		}

		TargetBuildPath = UEFNPlugin->GetMountedAssetPath() / TEXT("MetaHumans");
	}

	// Path to location the MetaHuman assets will be stored
	const FString AbsBuildPath = TargetBuildPath / CharacterName;

	TSubclassOf<UMetaHumanCollectionPipeline> OverridePipelineClass = InParams.PipelineOverride.LoadSynchronous();

	bool bGenerateCollectionAndInstanceAssets = true;

	if (OverridePipelineClass
		&& OverridePipelineClass.GetDefaultObject()->GetEditorPipeline())
	{
		bGenerateCollectionAndInstanceAssets = OverridePipelineClass.GetDefaultObject()->GetEditorPipeline()->ShouldGenerateCollectionAndInstanceAssets();
	}
	else if (const UMetaHumanCollectionEditorPipeline* InternalPipeline = InMetaHumanCharacter->GetInternalCollection()->GetEditorPipeline())
	{
		bGenerateCollectionAndInstanceAssets = InternalPipeline->ShouldGenerateCollectionAndInstanceAssets();
	}

	const FString CollectionName = FString::Format(TEXT("{0}_Collection"), { CharacterName });
	// We still need to generate collection and instance, but they'll be initialized as transient if we don't want them as assets (they'll be GCed).
	const bool bMakePackageTransient = !bGenerateCollectionAndInstanceAssets;

	UMetaHumanCollection* Collection = Cast<UMetaHumanCollection>(CreateNewGeneratedAsset(
		AbsBuildPath,
		CollectionName,
		UMetaHumanCollection::StaticClass(),
		InMetaHumanCharacter->GetInternalCollection(),
		bMakePackageTransient));

	if (!Collection)
	{
		ShowNotification(LOCTEXT("ErrorCreatingCollection", "Failed to create MetaHuman Character Collection asset"), SNotificationItem::ECompletionState::CS_Fail);
		return;
	}

	if (OverridePipelineClass)
	{
		Collection->SetPipeline(NewObject<UMetaHumanCollectionPipeline>(Collection, OverridePipelineClass));
	}

	if (!Collection->GetPipeline())
	{
		ShowNotification(LOCTEXT("ErrorCollectionWithoutPipeline", "The generated MetaHuman Collection has no Pipeline assigned. Check the DefaultCharacterPipelineClass project setting."), SNotificationItem::ECompletionState::CS_Fail);
		return;
	}

	if (!Collection->GetEditorPipeline())
	{
		ShowNotification(LOCTEXT("ErrorCollectionWithoutEditorPipeline", "The Pipeline assigned to the generated MetaHuman Collection has no Editor Pipeline. Check the properties of the assigned Pipeline."), SNotificationItem::ECompletionState::CS_Fail);
		return;
	}

	if (!Collection->ContainsItem(InMetaHumanCharacter->GetInternalCollectionKey()))
	{
		ShowNotification(LOCTEXT("ErrorCharacterNotInCollection", "The generated MetaHuman Collection has no Character with the expected item key"), SNotificationItem::ECompletionState::CS_Fail);
		return;
	}

	if (!InParams.AbsoluteBuildPath.IsEmpty() || !bGenerateCollectionAndInstanceAssets)
	{
		Collection->UnpackPathMode = EMetaHumanCharacterUnpackPathMode::Absolute;
		Collection->UnpackFolderPath = TargetBuildPath / CharacterName;
	}

	if (Collection->GetEditorPipeline()->GetEditorActorClass())
	{
		const FString InstanceName = FString::Format(TEXT("{0}_Instance"), { CharacterName });

		// This Instance will reference the unpacked assets, so that the actor blueprint can find them
		UMetaHumanCharacterInstance* Instance = Cast<UMetaHumanCharacterInstance>(CreateNewGeneratedAsset(
			AbsBuildPath,
			InstanceName,
			UMetaHumanCharacterInstance::StaticClass(),
			Collection->GetDefaultInstance(),
			bMakePackageTransient));

		if (!Instance)
		{
			ShowNotification(LOCTEXT("ErrorCreatingInstance", "Failed to create MetaHuman Character Instance asset"), SNotificationItem::ECompletionState::CS_Fail);
			return;
		}

		Instance->SetMetaHumanCollection(Collection);

		// Select the character being built as the option for the Character slot
		Instance->SetSingleSlotSelection(UE::MetaHuman::CharacterPipelineSlots::Character, InMetaHumanCharacter->GetInternalCollectionKey());

		// For legacy export, newly created objects (Instance, Collection and Blueprint) and it's packages are marked as
		// transient as we don't want to export them but they'll be targets for the GC. Since BP compilation triggers
		// GC, we need to keep Instance and Collection in memory throughout this process. Currently the build process is
		// synchronous, so we can just reclaim the memory once we leave the scope.
		// In non-legacy export we don't care about GC as we're creating non-transient packages.
		TGCObjectsScopeGuard<UObject> GCGuard_InstanceAndPallete({ Instance, Collection });

		const FString BlueprintShortName = FString::Format(TEXT("BP_{0}"), { CharacterName });
		UBlueprint* GeneratedBlueprint = Collection->GetEditorPipeline()->WriteActorBlueprint(Collection->GetUnpackFolder() / BlueprintShortName);

		if (!GeneratedBlueprint)
		{
			const FText SuccessMessageText = FText::GetEmpty();
			const FText FailureMessageText = LOCTEXT("BlueprintGenerationFailed", "MetaHuman Blueprint generation failed");
			ReportErrors(false, SuccessMessageText, FailureMessageText);

			return;
		}

		// Make sure that BP doesn't get GC'ed
		TGCObjectScopeGuard<UBlueprint> GCGuard_Blueprint(GeneratedBlueprint);

		Collection->UnpackAssets(FOnMetaHumanCharacterAssetsUnpacked::CreateLambda(
			[Instance, Collection, GeneratedBlueprint, InMetaHumanCharacter, OverridePipelineClass](EMetaHumanCharacterAssetsUnpackResult Result)
			{
				const bool bWasSuccessful = Result != EMetaHumanCharacterAssetsUnpackResult::Failed;
				const FText SuccessMessageText = LOCTEXT("CharacterBuildSucceeded", "MetaHuman Character build succeeded");
				const FText FailureMessageText = LOCTEXT("CharacterBuildFailed", "MetaHuman Character build failed");

				ReportErrors(bWasSuccessful, SuccessMessageText, FailureMessageText);

				if (bWasSuccessful)
				{
					UE::MetaHuman::Analytics::RecordBuildPipelineCharacterEvent(InMetaHumanCharacter, OverridePipelineClass);
				}

				Instance->OnInstanceUpdatedNative.AddLambda([Instance, Collection, GeneratedBlueprint]()
					{
						Instance->TryUnpack(Collection->GetUnpackFolder());

						Collection->GetEditorPipeline()->UpdateActorBlueprint(Instance, GeneratedBlueprint);
					});
			}));
	}
	else
	{
		// No Actor class supported by the pipeline, simply run a build of the data (typically the DCC pipeline)
		TGCObjectsScopeGuard<UObject> GCGuard_InstanceAndPallete({ Collection });
		
		Collection->Build(
			TArray<FMetaHumanPaletteItemPath>(),
			FInstancedStruct(),
			EMetaHumanCharacterPaletteBuildQuality::Production,
			GetTargetPlatformManagerRef().GetRunningTargetPlatform(),
			UMetaHumanCollection::FOnBuildComplete::CreateLambda(
				[InMetaHumanCharacter, OverridePipelineClass](EMetaHumanBuildStatus Result)
				{
					const bool bWasSuccessful = Result != EMetaHumanBuildStatus::Failed;
					const FText SuccessMessageText = LOCTEXT("CharacterBuildSucceeded", "MetaHuman Character build succeeded");
					const FText FailureMessageText = LOCTEXT("CharacterBuildFailed", "MetaHuman Character build failed");

					ReportErrors(bWasSuccessful, SuccessMessageText, FailureMessageText);

					if (bWasSuccessful)
					{
						UE::MetaHuman::Analytics::RecordBuildPipelineCharacterEvent(InMetaHumanCharacter, OverridePipelineClass);
					}
				}
			));
	}
}

void FMetaHumanCharacterEditorBuild::StripLODsFromMesh(TNotNull<USkeletalMesh*> InSkeletalMesh, const TArray<int32>& InLODsToKeep)
{
	if (InLODsToKeep.IsEmpty())
	{
		return;
	}

	int32 MaxLOD = InSkeletalMesh->GetLODNum();

	// Check to see if there are any invalid LOD index to remove
	const bool bHasInvalidLOD = Algo::AnyOf(InLODsToKeep, [MaxLOD](int32 LODIndexToCheck)
	{
		return LODIndexToCheck >= MaxLOD;
	});

	if (bHasInvalidLOD)
	{
		return;
	}

	TArray<int32> LODsToRemove;
	USkeletalMeshLODSettings* LODSettings = InSkeletalMesh->GetLODSettings();

	// Find which LODs to remove
	for (int32 LODIndex = 0; LODIndex < MaxLOD; ++LODIndex)
	{
		const FSkeletalMeshLODInfo* LODInfo = InSkeletalMesh->GetLODInfo(LODIndex);
		if (!InLODsToKeep.Contains(LODIndex))
		{
			LODsToRemove.Add(LODIndex);
		}
	}

	if (LODsToRemove.IsEmpty())
	{
		return;
	}

	LODsToRemove.Sort();

	InSkeletalMesh->Modify();
	{
		// Scope the LOD removal so we can remove the materials after.
		// This forces a build of the skeletal mesh at the end of the scope
		// which allows materials to be changed without issues
		FScopedSkeletalMeshPostEditChange ScopedPostEditChange{ InSkeletalMesh };
		FSkeletalMeshUpdateContext UpdateContext;
		UpdateContext.SkeletalMesh = InSkeletalMesh;

		if (UDNAAsset* DNAAsset = InSkeletalMesh->GetAssetUserData<UDNAAsset>())
		{
			// Remove LDOs from the attached DNA using DNACalib SetLODs command

			TArray<uint16> LODsToSet;
			Algo::Transform(InLODsToKeep, LODsToSet, [](int32 LODIndex)
							{
								return static_cast<uint16>(LODIndex);
							});
			FDNACalibSetLODsCommand SetLODsCommand{ LODsToSet };

			TSharedPtr<FDNACalibDNAReader> OutputDNABehaviourReader = MakeShared<FDNACalibDNAReader>(DNAAsset->GetBehaviorReader().Get());
			SetLODsCommand.Run(OutputDNABehaviourReader.Get());
			DNAAsset->SetBehaviorReader(OutputDNABehaviourReader);

			TSharedPtr<FDNACalibDNAReader> OutputDNAGeometryReader = MakeShared<FDNACalibDNAReader>(DNAAsset->GetGeometryReader().Get());
			SetLODsCommand.Run(OutputDNAGeometryReader.Get());
			DNAAsset->SetGeometryReader(OutputDNAGeometryReader);
		}

		// Finally remove the LODs from the skeletal mesh
		for (int32 LODIndex = LODsToRemove.Num() - 1; LODIndex >= 0; LODIndex--)
		{
			const int32 LODToRemove = LODsToRemove[LODIndex];
			FLODUtilities::RemoveLOD(UpdateContext, LODToRemove);
		}
	}

	// now LODs are removed, we have to see if those materials are all used
	// max LOD has been modified, so update it
	MaxLOD = InSkeletalMesh->GetLODNum();

	const int32 MaterialCount = InSkeletalMesh->GetMaterials().Num();
	TBitArray<> UsedFlags(false, MaterialCount);

	for (int32 LODIndex = 0; LODIndex < MaxLOD; ++LODIndex)
	{
		const FSkeletalMeshLODInfo* LODInfo = InSkeletalMesh->GetLODInfo(LODIndex);

		if (LODInfo->LODMaterialMap.IsEmpty())
		{
			// If the LODMaterialMap is empty it means this LOD uses all materials from the skeletal mesh
			// Set all materials as being used and break
			UsedFlags.Init(true, MaterialCount);
			break;
		}
		else
		{
			for (int32 MaterialIndex : LODInfo->LODMaterialMap)
			{
				if (UsedFlags.IsValidIndex(MaterialIndex))
				{
					UsedFlags[MaterialIndex] = true;
				}
			}
		}
	}

	if (UsedFlags.CountSetBits() < MaterialCount)
	{
		// iterate from back and remove materials that are not used
		for (TBitArray<>::FConstReverseIterator BitIter(UsedFlags); BitIter; ++BitIter)
		{
			// if it's not used
			if (!BitIter.GetValue())
			{
				const int32 MaterialIndexToRemove = BitIter.GetIndex();

				// remove from end
				InSkeletalMesh->GetMaterials().RemoveAt(MaterialIndexToRemove);

				const int32 NumLODInfos = InSkeletalMesh->GetLODNum();

				// When we delete a material slot we need to fix all MaterialIndex after the deleted index
				for (int32 LODInfoIdx = 0; LODInfoIdx < NumLODInfos; LODInfoIdx++)
				{
					const FSkeletalMeshLODModel& LODModel = InSkeletalMesh->GetImportedModel()->LODModels[LODInfoIdx];

					TArray<int32>& LODMaterialMap = InSkeletalMesh->GetLODInfo(LODInfoIdx)->LODMaterialMap;
					for (int32 SectionIndex = 0; SectionIndex < LODModel.Sections.Num(); ++SectionIndex)
					{
						if (LODMaterialMap.IsValidIndex(SectionIndex) && LODMaterialMap[SectionIndex] != INDEX_NONE)
						{
							if (LODMaterialMap[SectionIndex] > MaterialIndexToRemove)
							{
								--LODMaterialMap[SectionIndex];
							}
						}
					}
				}
			}
		}
	}
}

void FMetaHumanCharacterEditorBuild::DownsizeTexture(TNotNull<class UTexture*> InTexture, int32 InTargetResolution, TNotNull<const ITargetPlatform*> InTargetPlatform)
{
	if (InTargetResolution <= 0)
	{
		return;
	}

	// Update the texture resources to make sure they are valid before the actual Downsize
	InTexture->UpdateResource();

	int32 BeforeSizeX;
	int32 BeforeSizeY;
	InTexture->GetBuiltTextureSize(InTargetPlatform, BeforeSizeX, BeforeSizeY);

	const FIntPoint BeforeSourceSize = InTexture->Source.GetLogicalSize();

	if (BeforeSizeX > InTargetResolution && BeforeSizeY > InTargetResolution)
	{
		const bool bWasResized = UE::TextureUtilitiesCommon::Experimental::DownsizeTextureSourceData(InTexture, InTargetResolution, InTargetPlatform);

		if (bWasResized)
		{
			// this counts as a re-import so defaults need to be applied
			const bool bIsReimport = true;
			UE::TextureUtilitiesCommon::ApplyDefaultsForNewlyImportedTextures(InTexture, bIsReimport);

			// DownsizeTextureSourceData did the PreEditChange
			InTexture->PostEditChange();

			FTextureCompilingManager::Get().FinishCompilation({ InTexture });
		}
	}
}

USkeletalMesh* FMetaHumanCharacterEditorBuild::MergeHeadAndBody(
	TNotNull<USkeletalMesh*> InFaceMesh,
	TNotNull<USkeletalMesh*> InBodyMesh,
	UObject* InOuter)
{
	const TArray<TPair<int32, int32>> BodyFaceLodPairing =
	{
		{ 0, 1 },
		{ 1, 3 },
		{ 2, 5 },
		{ 3, 7 },
	};

	const int32 FaceLODCount = InFaceMesh->GetLODNum();
	const int32 BodyLODCount = InBodyMesh->GetLODNum();

	// Quick check if LOD pairing is applicable
	for (const TPair<int32, int32>& Pair : BodyFaceLodPairing)
	{
		if (Pair.Key >= BodyLODCount || Pair.Value >= FaceLODCount)
		{
			return nullptr;
		}
	}

	// Creates dynamic from a skeletal mesh
	auto SkelMeshToDynamic = [](TNotNull<USkeletalMesh*> SkelMesh, int32 LOD) -> UDynamicMesh*
	{
		UDynamicMesh* DynamicMesh = NewObject<UDynamicMesh>();
		
		FGeometryScriptCopyMeshFromAssetOptions AssetOptions;

		FGeometryScriptMeshReadLOD RequestedLOD;
		RequestedLOD.LODType = EGeometryScriptLODType::SourceModel;
		RequestedLOD.LODIndex = LOD;
		
		EGeometryScriptOutcomePins Result;

		UGeometryScriptLibrary_StaticMeshFunctions::CopyMeshFromSkeletalMesh(
			SkelMesh,
			DynamicMesh,
			AssetOptions,
			RequestedLOD,
			Result
		);

		if (Result != EGeometryScriptOutcomePins::Success)
		{
			return nullptr;
		}

		return DynamicMesh;
	};

	// Use body skeleton as target skeleton
	USkeleton* TargetSkeleton = InBodyMesh->GetSkeleton();

	// List of merged dynamic meshes per LOD
	TArray<UDynamicMesh*> MergedLODs;

	const FName HeadJoint = FName("head");

	// Create merged dynamic mesh for each face - body LOD pair
	for (const TPair<int32, int32>& Pair : BodyFaceLodPairing)
	{
		// Body mesh for this LOD
		UDynamicMesh* BodyMeshLOD = SkelMeshToDynamic(InBodyMesh, Pair.Key);

		if (!BodyMeshLOD)
		{
			return nullptr;
		}

		// Face mesh for this LOD
		UDynamicMesh* FaceMeshLOD = SkelMeshToDynamic(InFaceMesh, Pair.Value);

		if (!FaceMeshLOD)
		{
			return nullptr;
		}

		FGeometryScriptBoneInfo HeadJointInfo;
		bool bValidJoint = false;

		// HACK: When we copy over face mesh to the body, we'll copy joints as well. Both face
		// and body have the "head" joint, but under different indices - as joints are indexed
		// by numbers, in order to preserve the joint in the merged mesh we need the index of
		// the head joint in the body, not the face, when applying the skin weights on the face.
		BodyMeshLOD = UGeometryScriptLibrary_MeshBoneWeightFunctions::GetBoneInfo(
			BodyMeshLOD,
			HeadJoint,
			bValidJoint,
			HeadJointInfo);

		// Abort if there is no head joint
		if (!bValidJoint)
		{
			return nullptr;
		}

		// Face vertices have skinning for only one joint
		TArray<FGeometryScriptBoneWeight> Weights
		{
			FGeometryScriptBoneWeight(HeadJointInfo.Index, 1.0f)
		};
		// Update face skinning
		FaceMeshLOD = UGeometryScriptLibrary_MeshBoneWeightFunctions::SetAllVertexBoneWeights(
			FaceMeshLOD,
			Weights);

		// Remove joints from the face mesh
		FaceMeshLOD = UGeometryScriptLibrary_MeshBoneWeightFunctions::DiscardBonesFromMesh(FaceMeshLOD);
		
		FGeometryScriptAppendMeshOptions AppendOptions;

		// Combine body and face meshes
		UDynamicMesh* MergedLOD = UGeometryScriptLibrary_MeshBasicEditFunctions::AppendMesh(
			BodyMeshLOD,
			FaceMeshLOD,
			FTransform::Identity,
			false,
			AppendOptions);

		MergedLODs.Add(MergedLOD);
	}

	// Resulting skel mesh
	USkeletalMesh* MergedSkelMesh = nullptr;

	// Create skel mesh
	{
		FString AssetPathAndName;

		// Generate unique path for the skeletal mesh
		{
			EGeometryScriptOutcomePins Result;
			FGeometryScriptUniqueAssetNameOptions Options;
			FString UniqueAssetName;

			UGeometryScriptLibrary_CreateNewAssetFunctions::CreateUniqueNewAssetPathName(
				FPackageName::GetLongPackagePath(InBodyMesh->GetPathName()),
				TEXT("MergedMesh"),
				AssetPathAndName,
				UniqueAssetName,
				Options,
				Result);
			
			if (Result != EGeometryScriptOutcomePins::Success)
			{
				return nullptr;
			}
		}

		// Create skel mesh asset
		{
			FGeometryScriptCreateNewSkeletalMeshAssetOptions Options;
			Options.bUseOriginalVertexOrder = true;
			Options.bUseMeshBoneProportions = true;

			EGeometryScriptOutcomePins Result;

			MergedSkelMesh = UGeometryScriptLibrary_CreateNewAssetFunctions::CreateNewSkeletalMeshAssetFromMeshLODs(
				MergedLODs,
				TargetSkeleton,
				AssetPathAndName,
				Options,
				Result);

			if (Result != EGeometryScriptOutcomePins::Success)
			{
				return nullptr;
			}

			// TODO: We need any material on the skel mesh to avoid raising exceptions, so this will suffice for now.
			MergedSkelMesh->SetMaterials(InBodyMesh->GetMaterials());
		}
	}

	// We don't actually want to create the skeletal mesh asset here, but only assets can
	// be created with the GeometryScript. UEMHC will update the needed flags and make it
	// a proper asset under a package, but we want to be able GC it if something goes wrong.
	MergedSkelMesh->ClearFlags(RF_Public | RF_Standalone);
	MergedSkelMesh->SetFlags(RF_Transient);
	MergedSkelMesh->Rename(nullptr, InOuter);

	return MergedSkelMesh;
}

#undef LOCTEXT_NAMESPACE
