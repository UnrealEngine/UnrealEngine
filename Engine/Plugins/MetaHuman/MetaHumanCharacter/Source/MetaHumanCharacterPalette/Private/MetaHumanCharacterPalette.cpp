// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterPalette.h"

#include "MetaHumanCharacterEditorPipeline.h"
#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCharacterPaletteLog.h"
#include "MetaHumanCharacterPaletteProjectSettings.h"

#include "Logging/StructuredLog.h"

#if WITH_EDITORONLY_DATA
#include "UObject/Package.h"
#include "Misc/PackageName.h"
#endif

bool FMetaHumanCharacterPaletteBuiltData::IsValid() const
{
	return PaletteBuildOutput.IsValid()
		|| SlotBuildOutput.Num() > 0;
}

UMetaHumanCharacterPalette::UMetaHumanCharacterPalette()
{
#if WITH_EDITORONLY_DATA
	PlatformBuiltDataMutex = new FCriticalSection();
#endif

	DefaultInstance = CreateDefaultSubobject<UMetaHumanCharacterInstance>(TEXT("DefaultInstance"));
	// Allow the Default Instance to be referenced from other packages, such as actors in a level
	DefaultInstance->SetFlags(RF_Public);
	DefaultInstance->SetCharacterPalette(this);
}

#if WITH_EDITOR
void UMetaHumanCharacterPalette::SetDefaultPipeline()
{
	// If this is a blueprint class, the project code should load it at startup to avoid a hitch here.
	TSubclassOf<UMetaHumanCharacterPipeline> PipelineClass = GetDefault<UMetaHumanCharacterPaletteProjectSettings>()->DefaultCharacterPipelineClass.LoadSynchronous();

	if (PipelineClass)
	{
		SetPipeline(NewObject<UMetaHumanCharacterPipeline>(this, PipelineClass));
	}
	else
	{
		UE_LOGFMT(LogMetaHumanCharacterPalette, Error,
			"Failed to load DefaultCharacterPipelineClass: {DefaultClass}", 
			GetDefault<UMetaHumanCharacterPaletteProjectSettings>()->DefaultCharacterPipelineClass.ToString());
	}
}

void UMetaHumanCharacterPalette::SetPipeline(TNotNull<UMetaHumanCharacterPipeline*> InPipeline)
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
#endif // WITH_EDITOR

#if WITH_EDITORONLY_DATA
void UMetaHumanCharacterPalette::FinishDestroy()
{
	Super::FinishDestroy();

	delete PlatformBuiltDataMutex;
	PlatformBuiltDataMutex = nullptr;
}
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
void UMetaHumanCharacterPalette::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterPalette, Pipeline))
	{
		SetPipeline(Pipeline);
	}
}
#endif // WITH_EDITOR

TObjectPtr<UMetaHumanCharacterInstance> UMetaHumanCharacterPalette::GetMutableDefaultInstance()
{
	return DefaultInstance;
}

const TObjectPtr<UMetaHumanCharacterInstance> UMetaHumanCharacterPalette::GetDefaultInstance() const
{
	return DefaultInstance;
}

#if WITH_EDITOR
bool UMetaHumanCharacterPalette::TryAddItem(const FMetaHumanCharacterPaletteItem& NewItem)
{
	if (ContainsItem(NewItem.GetItemKey()))
	{
		return false;
	}

	Items.Add(NewItem);
	return true;
}

bool UMetaHumanCharacterPalette::TryRemoveItem(const FMetaHumanPaletteItemKey& ExistingKey)
{
	const int32 ExistingIndex = Items.IndexOfByPredicate([&ExistingKey](const FMetaHumanCharacterPaletteItem& ExistingItem)
		{
			return ExistingItem.GetItemKey() == ExistingKey;
		});

	if (ExistingIndex == INDEX_NONE)
	{
		// Key not found in items array
		return false;
	}

	Items.RemoveAt(ExistingIndex);

	return true;
}

bool UMetaHumanCharacterPalette::TryReplaceItem(const FMetaHumanPaletteItemKey& ExistingKey, const FMetaHumanCharacterPaletteItem& NewItem)
{
	const int32 ExistingIndex = Items.IndexOfByPredicate([&ExistingKey](const FMetaHumanCharacterPaletteItem& ExistingItem)
		{
			return ExistingItem.GetItemKey() == ExistingKey;
		});

	if (ExistingIndex == INDEX_NONE)
	{
		// Key not found in items array
		return false;
	}

	const FMetaHumanPaletteItemKey NewKey = NewItem.GetItemKey();
	if (NewKey != ExistingKey && ContainsItem(NewKey))
	{
		// Can't change the item key to one that already exists
		return false;
	}

	Items[ExistingIndex] = NewItem;
	return true;
}

int32 UMetaHumanCharacterPalette::RemoveAllItemsForSlot(FName SlotName)
{
	return Items.RemoveAll([SlotName](const FMetaHumanCharacterPaletteItem& Item)
		{
			return Item.SlotName == SlotName;
		});
}

FName UMetaHumanCharacterPalette::GenerateUniqueVariationName(const FMetaHumanPaletteItemKey& SourceKey) const
{
	// Items that have the same principal asset as the passed in key
	TArray<FName, TInlineAllocator<8>> MatchingItemVariations;

	bool bFoundExactMatch = false;
	for (const FMetaHumanCharacterPaletteItem& ExistingItem : Items)
	{
		const FMetaHumanPaletteItemKey ExistingKey = ExistingItem.GetItemKey();
		if (ExistingKey.PrincipalAsset == SourceKey.PrincipalAsset)
		{
			MatchingItemVariations.Add(ExistingKey.Variation);

			if (ExistingKey == SourceKey)
			{
				bFoundExactMatch = true;
			}
		}
	}

	if (!bFoundExactMatch)
	{
		// SourceKey doesn't match any existing items
		return SourceKey.Variation;
	}

	// Find a variation name that doesn't conflict with an existing item

	// Start generating variations at 2, so that we get "Asset", "Asset 2", "Asset 3", etc as 
	// generated names, without using "Asset 1".
	FName NewVariation = SourceKey.Variation;
	if (NewVariation.GetNumber() == 0)
	{
		NewVariation.SetNumber(1);
	}

	const int32 OriginalVariationNumber = FMath::Clamp(NewVariation.GetNumber(), 0, MAX_int32);
	int32 VariationNumber = OriginalVariationNumber;
	while (true)
	{
		// Keep the number non-negative
		if (VariationNumber == MAX_int32)
		{
			VariationNumber = 0;
		}

		VariationNumber++;

		if (VariationNumber == OriginalVariationNumber)
		{
			// We have tried all possible variations and failed to find an unused one.
			//
			// Given that the variation number is 32 bits, this should never happen in practice.
			checkNoEntry();

			// If continuing past the assert, return the original name just to avoid an infinite 
			// loop.
			return SourceKey.Variation;
		}

		NewVariation.SetNumber(VariationNumber);

		if (!MatchingItemVariations.Contains(NewVariation))
		{
			break;
		}
	}

	return NewVariation;
}
#endif // WITH_EDITOR

bool UMetaHumanCharacterPalette::ContainsItem(const FMetaHumanPaletteItemKey& Key) const
{
	return Items.ContainsByPredicate([&Key](const FMetaHumanCharacterPaletteItem& Item)
	{
		return Item.GetItemKey() == Key;
	});
}

bool UMetaHumanCharacterPalette::TryFindItem(const FMetaHumanPaletteItemKey& Key, FMetaHumanCharacterPaletteItem& OutItem) const
{
	const FMetaHumanCharacterPaletteItem* FoundItem = Items.FindByPredicate([&Key](const FMetaHumanCharacterPaletteItem& Item)
		{
			return Item.GetItemKey() == Key;
		});

	if (FoundItem == nullptr)
	{
		// Item not found in items array
		return false;
	}

	OutItem = *FoundItem;
	return true;
}

#if WITH_EDITOR
void UMetaHumanCharacterPalette::UnpackAssets(const FOnMetaHumanCharacterAssetsUnpacked& OnComplete)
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
#endif // WITH_EDITOR

#if WITH_EDITORONLY_DATA

void UMetaHumanCharacterPalette::SetPlatformBuiltData(ITargetPlatform* TargetPlatform, const TSharedRef<FMetaHumanCharacterPaletteBuiltData>& Data)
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

TSharedPtr<const FMetaHumanCharacterPaletteBuiltData> UMetaHumanCharacterPalette::GetPlatformBuiltData(FTargetPlatform TargetPlatform) const
{
	FScopeLock Lock(PlatformBuiltDataMutex);

	const TSharedRef<FMetaHumanCharacterPaletteBuiltData>* DataPtr = PlatformBuiltData.Find(TargetPlatform);
	if (DataPtr != nullptr)
	{
		return *DataPtr;
	}

	return TSharedPtr<const FMetaHumanCharacterPaletteBuiltData>();
}

void UMetaHumanCharacterPalette::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);

	UMetaHumanCharacterPalette* This = CastChecked<UMetaHumanCharacterPalette>(InThis);

	// Even though PlatformBuiltDataMutex is set in the constructor, it can somehow be null here during hot reload
	if (!This->PlatformBuiltDataMutex)
	{
		return;
	}

	TObjectPtr<const UScriptStruct> BuiltDataStruct = FMetaHumanCharacterPaletteBuiltData::StaticStruct();

	FScopeLock Lock(This->PlatformBuiltDataMutex);
	for (TPair<FTargetPlatform, TSharedRef<FMetaHumanCharacterPaletteBuiltData>>& Pair : This->PlatformBuiltData)
	{
		FMetaHumanCharacterPaletteBuiltData* Data = &Pair.Value.Get();
		Collector.AddReferencedObjects(BuiltDataStruct, Data, This);
	}
}

FString UMetaHumanCharacterPalette::GetUnpackFolder() const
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
