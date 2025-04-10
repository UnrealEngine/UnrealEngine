// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCollection.h"

#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCharacterPaletteLog.h"
#include "MetaHumanCharacterPaletteProjectSettings.h"
#include "MetaHumanCharacterPipelineSpecification.h"
#include "MetaHumanCollectionEditorPipeline.h"
#include "MetaHumanCollectionPipeline.h"
#include "MetaHumanItemPipeline.h"
#include "MetaHumanWardrobeItem.h"

#include "Logging/StructuredLog.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

bool FMetaHumanCollectionBuiltData::IsValid() const
{
	return CollectionBuildOutput.IsValid()
		|| SlotBuildOutput.Num() > 0;
}

UMetaHumanCollection::UMetaHumanCollection()
{
	DefaultInstance = CreateDefaultSubobject<UMetaHumanCharacterInstance>(TEXT("DefaultInstance"));
	// Allow the Default Instance to be referenced from other packages, such as actors in a level
	DefaultInstance->SetFlags(RF_Public);
	DefaultInstance->SetMetaHumanCollection(this);

#if WITH_EDITORONLY_DATA
	PlatformBuiltDataMutex = new FCriticalSection();
#endif
}


#if WITH_EDITOR
void UMetaHumanCollection::Build(
	const TArray<FMetaHumanPaletteItemPath>& ItemsToExclude,
	const FInstancedStruct& BuildInput,
	EMetaHumanCharacterPaletteBuildQuality Quality,
	ITargetPlatform* TargetPlatform,
	const FOnBuildComplete& OnComplete)
{
	if (!Pipeline
		|| !Pipeline->GetEditorPipeline())
	{
		OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
	}

	Pipeline->GetEditorPipeline()->BuildCollection(
		this,
		this,
		ItemsToExclude,
		BuildInput,
		Quality,
		TargetPlatform,
		UMetaHumanCollectionEditorPipeline::FOnBuildComplete::CreateWeakLambda(this, 
			[this, OnComplete, TargetPlatform](EMetaHumanBuildStatus Status, TSharedPtr<FMetaHumanCollectionBuiltData> BuiltData)
			{
				if (BuiltData.IsValid())
				{
					SetPlatformBuiltData(TargetPlatform, BuiltData.ToSharedRef());
				}

				OnComplete.ExecuteIfBound(Status);

				if (Status == EMetaHumanBuildStatus::Succeeded)
				{
					OnPaletteBuilt.Broadcast();
				}
			}));
}

void UMetaHumanCollection::UnpackAssets(const FOnMetaHumanCharacterAssetsUnpacked& OnComplete)
{
	if (!Pipeline
		|| !Pipeline->GetEditorPipeline())
	{
		OnComplete.ExecuteIfBound(EMetaHumanCharacterAssetsUnpackResult::Failed);
		return;
	}

	Pipeline->GetEditorPipeline()->UnpackCharacterPaletteAssets(this, UMetaHumanCharacterEditorPipeline::FOnUnpackComplete::CreateWeakLambda(
		this,
		[OnComplete, this](EMetaHumanBuildStatus Result)
		{
			if (Result == EMetaHumanBuildStatus::Failed)
			{
				OnComplete.ExecuteIfBound(EMetaHumanCharacterAssetsUnpackResult::Failed);
				return;
			}

			bIsUnpacked = true;

			OnComplete.ExecuteIfBound(EMetaHumanCharacterAssetsUnpackResult::Succeeded);
		}));
}

void UMetaHumanCollection::SetDefaultPipeline()
{
	// If this is a blueprint class, the project code should load it at startup to avoid a hitch here.
	TSubclassOf<UMetaHumanCollectionPipeline> PipelineClass = GetDefault<UMetaHumanCharacterPaletteProjectSettings>()->DefaultCharacterPipelineClass.LoadSynchronous();

	if (PipelineClass)
	{
		SetPipeline(NewObject<UMetaHumanCollectionPipeline>(this, PipelineClass));
	}
	else
	{
		UE_LOGFMT(LogMetaHumanCharacterPalette, Error,
			"Failed to load DefaultCharacterPipelineClass: {DefaultClass}", 
			GetDefault<UMetaHumanCharacterPaletteProjectSettings>()->DefaultCharacterPipelineClass.ToString());
	}
}

void UMetaHumanCollection::SetPipeline(TNotNull<UMetaHumanCollectionPipeline*> InPipeline)
{		
	Pipeline = InPipeline;

	// It's not always possible for a pipeline to initialize its own editor pipeline when it's 
	// constructed, e.g. if it's in an editor module that the runtime pipeline can't depend on,
	// so we create a default editor pipeline here if one isn't already set.
	//
	// We could require callers to do this instead, but that is more error prone and doesn't have
	// any benefits other than being conceptually more correct.
	if (!Pipeline->GetEditorPipeline())
	{
		Pipeline->SetDefaultEditorPipeline();
	}

	// TODO: Delete any items belonging to slots that don't exist on the new pipeline

	OnPipelineChanged.Broadcast();
}

void UMetaHumanCollection::SetPipelineFromClass(TSubclassOf<UMetaHumanCollectionPipeline> InPipelineClass)
{
	if (InPipelineClass)
	{
		SetPipeline(NewObject<UMetaHumanCollectionPipeline>(this, InPipelineClass));
	}
}

const UMetaHumanCollectionEditorPipeline* UMetaHumanCollection::GetEditorPipeline() const
{
	return Pipeline ? Pipeline->GetEditorPipeline() : nullptr;
}

const UMetaHumanCharacterEditorPipeline* UMetaHumanCollection::GetPaletteEditorPipeline() const
{
	return GetEditorPipeline();
}

#endif // WITH_EDITOR

UMetaHumanCollectionPipeline* UMetaHumanCollection::GetMutablePipeline()
{
	return Pipeline;
}
	
const UMetaHumanCollectionPipeline* UMetaHumanCollection::GetPipeline() const
{
	return Pipeline;
}

const UMetaHumanCharacterPipeline* UMetaHumanCollection::GetPalettePipeline() const
{
	return GetPipeline();
}

const FMetaHumanCollectionBuiltData& UMetaHumanCollection::GetRunningPlatformBuiltData() const
{
	return RunningPlatformBuiltData;
}

TNotNull<UMetaHumanCharacterInstance*> UMetaHumanCollection::GetMutableDefaultInstance()
{
	return DefaultInstance;
}

TNotNull<const UMetaHumanCharacterInstance*> UMetaHumanCollection::GetDefaultInstance() const
{
	return DefaultInstance;
}

#if WITH_EDITORONLY_DATA
void UMetaHumanCollection::SetPlatformBuiltData(ITargetPlatform* TargetPlatform, const TSharedRef<FMetaHumanCollectionBuiltData>& Data)
{
	check(TargetPlatform);

	if (TargetPlatform->IsRunningPlatform())
	{
		// TODO: Refactor to avoid this copy
		RunningPlatformBuiltData = *Data;
	}

	FScopeLock Lock(PlatformBuiltDataMutex);
	PlatformBuiltData.Add(FTargetPlatform(*TargetPlatform), Data);
}

TSharedPtr<const FMetaHumanCollectionBuiltData> UMetaHumanCollection::GetPlatformBuiltData(FTargetPlatform TargetPlatform) const
{
	FScopeLock Lock(PlatformBuiltDataMutex);

	const TSharedRef<FMetaHumanCollectionBuiltData>* DataPtr = PlatformBuiltData.Find(TargetPlatform);
	if (DataPtr != nullptr)
	{
		return *DataPtr;
	}

	return TSharedPtr<const FMetaHumanCollectionBuiltData>();
}

void UMetaHumanCollection::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);

	UMetaHumanCollection* This = CastChecked<UMetaHumanCollection>(InThis);

	// Even though PlatformBuiltDataMutex is set in the constructor, it can somehow be null here during hot reload
	if (!This->PlatformBuiltDataMutex)
	{
		return;
	}

	TObjectPtr<const UScriptStruct> BuiltDataStruct = FMetaHumanCollectionBuiltData::StaticStruct();

	FScopeLock Lock(This->PlatformBuiltDataMutex);
	for (TPair<FTargetPlatform, TSharedRef<FMetaHumanCollectionBuiltData>>& Pair : This->PlatformBuiltData)
	{
		FMetaHumanCollectionBuiltData* Data = &Pair.Value.Get();
		Collector.AddReferencedObjects(BuiltDataStruct, Data, This);
	}
}

void UMetaHumanCollection::FinishDestroy()
{
	Super::FinishDestroy();

	delete PlatformBuiltDataMutex;
	PlatformBuiltDataMutex = nullptr;
}
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR

void UMetaHumanCollection::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCollection, Pipeline))
	{
		SetPipeline(Pipeline);
	}
}

#endif // WITH_EDITOR

bool UMetaHumanCollection::TryResolveItem(const FMetaHumanPaletteItemPath& ItemPath, const UMetaHumanCharacterPalette*& OutContainingPalette, FMetaHumanCharacterPaletteItem& OutItem) const
{
	OutContainingPalette = nullptr;
	OutItem = FMetaHumanCharacterPaletteItem();

	if (ItemPath.IsEmpty())
	{
		return false;
	}

	if (ItemPath.GetNumPathEntries() > 1)
	{
		// TODO: Support nested palettes
		unimplemented();
		return false;
	}

	const FMetaHumanPaletteItemKey ItemKey = ItemPath.GetPathEntry(0);
	if (!TryFindItem(ItemKey, OutItem))
	{
		return false;
	}

	OutContainingPalette = this;
	return true;
}

bool UMetaHumanCollection::TryResolvePipeline(const FMetaHumanPaletteItemPath& ItemPath, const UMetaHumanCharacterPipeline*& OutPipeline) const
{
	OutPipeline = nullptr;

	if (ItemPath.IsEmpty())
	{
		if (!Pipeline)
		{
			return false;
		}

		OutPipeline = Pipeline;
		return true;
	}

	const UMetaHumanCharacterPalette* ContainingPalette = nullptr;
	FMetaHumanCharacterPaletteItem Item;
	if (!TryResolveItem(ItemPath, ContainingPalette, Item))
	{
		return false;
	}

	if (!Item.WardrobeItem)
	{
		return false;
	}

	OutPipeline = Item.WardrobeItem->GetPipeline();
	return OutPipeline != nullptr;
}

bool UMetaHumanCollection::TryResolveItemPipeline(const FMetaHumanPaletteItemPath& ItemPath, const UMetaHumanItemPipeline*& OutPipeline) const
{
	const UMetaHumanCharacterPipeline* CharacterPipeline = nullptr;
	if (!TryResolvePipeline(ItemPath, CharacterPipeline))
	{
		return false;
	}

	OutPipeline = Cast<UMetaHumanItemPipeline>(CharacterPipeline);
	return OutPipeline != nullptr;
}

TArray<FMetaHumanPipelineSlotSelectionData> UMetaHumanCollection::PropagateVirtualSlotSelections(const TArray<FMetaHumanPipelineSlotSelectionData>& Selections) const
{
	TArray<FMetaHumanPipelineSlotSelectionData> Result;
	Result.Reserve(Selections.Num());

	for (const FMetaHumanPipelineSlotSelectionData& SelectionData : Selections)
	{
		const UMetaHumanCharacterPipeline* ParentItemPipeline = nullptr;
		if (!TryResolvePipeline(SelectionData.Selection.ParentItemPath, ParentItemPipeline))
		{
			// This selection will be dropped from the result and only the valid selections will be returned
			continue;
		}
		
		TNotNull<const UMetaHumanCharacterPipelineSpecification*> PipelineSpec = ParentItemPipeline->GetSpecification();

		TOptional<FName> ResolvedSlotName = PipelineSpec->ResolveRealSlotName(SelectionData.Selection.SlotName);
		if (!ResolvedSlotName.IsSet())
		{
			UE_LOGFMT(LogMetaHumanCharacterPalette, Error, "Failed to resolve virtual slot {VirtualSlot} to a real slot on specification {PipelineSpec}",
				SelectionData.Selection.SlotName.ToString(), PipelineSpec->GetPathName());

			continue;
		}

		FMetaHumanPipelineSlotSelectionData& NewSelection = Result.Add_GetRef(SelectionData);
		NewSelection.Selection.SlotName = ResolvedSlotName.GetValue();
	}

	return Result;
}

#if WITH_EDITORONLY_DATA

FString UMetaHumanCollection::GetUnpackFolder() const
{
	switch (UnpackPathMode)
	{
		case EMetaHumanCharacterUnpackPathMode::SubfolderNamedForPalette:
		{
			return GetPackage()->GetName();
		}
		case EMetaHumanCharacterUnpackPathMode::Relative:
		{
			FString UnpackFolder = FPackageName::GetLongPackagePath(GetPackage()->GetName());

			if (UnpackFolderPath.Len() > 0)
			{
				UnpackFolder /= UnpackFolderPath;
			}

			return UnpackFolder;
		}
		case EMetaHumanCharacterUnpackPathMode::Absolute:
		{
			return UnpackFolderPath;
		}
		default:
		{
			checkNoEntry();
			return FString(TEXT(""));
		}
	}
}

#endif // WITH_EDITORONLY_DATA
