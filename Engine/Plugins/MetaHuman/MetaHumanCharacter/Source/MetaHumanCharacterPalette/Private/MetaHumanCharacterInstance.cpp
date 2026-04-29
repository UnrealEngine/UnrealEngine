// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterInstance.h"

#include "MetaHumanCharacterPaletteLog.h"
#include "MetaHumanCollection.h"
#include "MetaHumanCollectionEditorPipeline.h"
#include "MetaHumanCollectionPipeline.h"
#include "MetaHumanPinnedSlotSelection.h"

#include "Algo/Find.h"
#include "Algo/Transform.h"
#include "Logging/StructuredLog.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"

void UMetaHumanCharacterInstance::Assemble(
	const FMetaHumanCharacterAssembled& OnAssembled,
	const FMetaHumanCharacterAssembledNative& OnAssembledNative)
{
	if (!Collection
		|| !Collection->GetPipeline())
	{
		UE_LOGFMT(LogMetaHumanCharacterPalette, Error, "Failed to assemble Instance {Instance}, as it doesn't reference a Collection with a valid pipeline", GetPathName());

		OnAssembled.ExecuteIfBound(EMetaHumanCharacterAssemblyResult::Failed);
		OnAssembledNative.ExecuteIfBound(EMetaHumanCharacterAssemblyResult::Failed);
		return;
	}

	if (!Collection->GetBuiltData().IsValid())
	{
		UE_LOGFMT(LogMetaHumanCharacterPalette, Error, "Failed to assemble Instance {Instance}, as the referenced Collection {Collection} has not been built", 
			GetPathName(), Collection->GetPathName());

		OnAssembled.ExecuteIfBound(EMetaHumanCharacterAssemblyResult::Failed);
		OnAssembledNative.ExecuteIfBound(EMetaHumanCharacterAssemblyResult::Failed);
		return;
	}

	// All selections are propagated to real slots, so the pipeline doesn't have to deal with any
	// virtual slots.
	const TArray<FMetaHumanPipelineSlotSelectionData> RealSlotSelectionData = Collection->PropagateVirtualSlotSelections(SlotSelections);

	// Copy the selections from RealSlotSelectionData into RealSlotSelections
	TArray<FMetaHumanPipelineSlotSelection> RealSlotSelections;
	{
		RealSlotSelections.Reserve(RealSlotSelectionData.Num());
		Algo::Transform(RealSlotSelectionData, RealSlotSelections, [](const FMetaHumanPipelineSlotSelectionData& Data) { return Data.Selection; });
	}

	FText DisallowedReason;
	if (!Collection->GetPipeline()->AreSlotSelectionsAllowed(
		Collection,
		RealSlotSelections,
		DisallowedReason))
	{
		UE_LOGFMT(LogMetaHumanCharacterPalette, Error, "Failed to assemble Instance {Instance} as its slot selections are not allowed by the pipeline. Reason: {Reason}",
			GetPathName(), DisallowedReason.ToString());

		OnAssembled.ExecuteIfBound(EMetaHumanCharacterAssemblyResult::Failed);
		OnAssembledNative.ExecuteIfBound(EMetaHumanCharacterAssemblyResult::Failed);
		return;
	}

	// Not used yet
	const FInstancedStruct AssemblyInput;

	UObject* OuterForGeneratedObjects = this;

	// Construct Assembly Parameters using any overrides on the Instance
	{
		const FMetaHumanCollectionBuiltData& BuiltData = Collection->GetBuiltData();
		
		CurrentOverriddenAssemblyParameters.Edit().Empty(OverriddenInstanceParameters.Num());

		for (const TPair<FMetaHumanPaletteItemPath, FInstancedPropertyBag>& OverriddenItemPair : OverriddenInstanceParameters)
		{
			const FMetaHumanPipelineBuiltData* ItemBuiltData = BuiltData.PaletteBuiltData.ItemBuiltData.View().Find(OverriddenItemPair.Key);

			if (!ItemBuiltData)
			{
				// This item doesn't have any parameters, so none of the overridden parameters for it can be used
				continue;
			}

			// Skip any empty keys in case assets have been force-deleted, leaving empty keys behind
			if (OverriddenItemPair.Key.IsEmpty())
			{
				continue;
			}

			if (OverriddenItemPair.Value.GetPropertyBagStruct() == ItemBuiltData->AssemblyParameters.GetPropertyBagStruct())
			{
				// The override struct is identical to the original struct, so use it directly
				CurrentOverriddenAssemblyParameters.Edit().Add(OverriddenItemPair.Key, OverriddenItemPair.Value);
			}
			else
			{
				// Copy the original parameters first, and then any overrides with matching names.
				//
				// Only properties on the override struct that exist in the original struct will be
				// used.
				//
				// Importantly, this also means we're using the type information from the original, 
				// so an original property that is overridden with a property of the same name but 
				// a different type will be passed into the pipeline with the original type.

				FInstancedPropertyBag& CurrentParams = CurrentOverriddenAssemblyParameters.Edit().Add(OverriddenItemPair.Key, ItemBuiltData->AssemblyParameters);

				CurrentParams.CopyMatchingValuesByName(OverriddenItemPair.Value);
			}
		}

		// Add overrides for the Collection's own Instance Parameters
		if (OverriddenCollectionInstanceParameters.IsValid())
		{
			CurrentOverriddenAssemblyParameters.Edit().Add(FMetaHumanPaletteItemPath::Collection, OverriddenCollectionInstanceParameters);
		}
	}
	
	const UMetaHumanCollectionPipeline::FAssembleCollectionParams Params
	{
		.Collection = Collection,
		.OuterForGeneratedObjects = OuterForGeneratedObjects,
		.SlotSelections = MakeConstArrayView(RealSlotSelectionData),
		.AssemblyParameters = CurrentOverriddenAssemblyParameters.View(),
	};

	TOptional<EMetaHumanCharacterAssemblyResult> AssemblyResult;

	const UMetaHumanCollectionPipeline::FOnAssemblyComplete OnAssemblyComplete = UMetaHumanCollectionPipeline::FOnAssemblyComplete::CreateWeakLambda(
		this,
		[this, OnAssembled, OnAssembledNative, &AssemblyResult](FMetaHumanAssemblyOutput&& NewAssemblyOutput)
		{
			AssemblyOutput = MoveTemp(NewAssemblyOutput.PipelineAssemblyOutput);
			PostAssemblyParametersFromPipeline = MoveTemp(NewAssemblyOutput.PostAssemblyParameters);

#if WITH_EDITORONLY_DATA
			AssemblyAssetMetadata = MoveTemp(NewAssemblyOutput.Metadata);
#endif

			const EMetaHumanCharacterAssemblyResult Status = AssemblyOutput.IsValid()
				? EMetaHumanCharacterAssemblyResult::Succeeded
				: EMetaHumanCharacterAssemblyResult::Failed;

			AssemblyResult = Status;

			if (Status == EMetaHumanCharacterAssemblyResult::Succeeded)
			{
				// Instance Parameters are deprecated. This code will be removed.
PRAGMA_DISABLE_DEPRECATION_WARNINGS
				ItemsUsingDeprecatedInstanceParameters.Empty(NewAssemblyOutput.InstanceParameters.Num());

				// In order to keep the parameter context encapsulated, we have to split the map.
				//
				// It's not ideal, but necessary to prevent the parameter context from becoming an
				// unwanted side channel that will reduce the flexibility we have in future.
				for (TPair<FMetaHumanPaletteItemPath, FMetaHumanInstanceParameterOutput>& Pair : NewAssemblyOutput.InstanceParameters)
				{
					if (PostAssemblyParametersFromPipeline.View().IndexOf(Pair.Key) != INDEX_NONE)
					{
						UE_LOGFMT(LogMetaHumanCharacterPalette, Error, 
							"While assembling MetaHuman Instance {Instance}, item {Item} has produced both PostAssemblyParameters and InstanceParameters. InstanceParameters are deprecated and these will be ignored.",
							GetPathName(), Pair.Key.ToDebugString());

						continue;
					}

					FMetaHumanPostAssemblyParameterOutput PAPOutput
					{
						.Parameters = MoveTemp(Pair.Value.Parameters),
						.ParameterContext = MoveTemp(Pair.Value.ParameterContext)
					};

					PostAssemblyParametersFromPipeline.Edit().Add(Pair.Key, MoveTemp(PAPOutput));

					ItemsUsingDeprecatedInstanceParameters.Add(Pair.Key);

					ApplyOverriddenInstanceParameters(Pair.Key);
				}
PRAGMA_ENABLE_DEPRECATION_WARNINGS
			}
			else
			{
				// Ensure we're not storing partial results if assembly failed
				ClearAssemblyOutput();
			}

			OnAssembled.ExecuteIfBound(Status);
			OnAssembledNative.ExecuteIfBound(Status);

			if (Status == EMetaHumanCharacterAssemblyResult::Succeeded)
			{
				OnInstanceUpdated.Broadcast();
				OnInstanceUpdatedNative.Broadcast();
			}
		});

	Collection->GetPipeline()->AssembleCollection(Params, OnAssemblyComplete);

	// For now we assume assembly is synchronous. 
	//
	// To support async assembly, there need to be guards in place to handle calls to Assemble 
	// while an assembly is already in progress.
	check(AssemblyResult.IsSet());
}

void UMetaHumanCharacterInstance::Assemble(const FMetaHumanCharacterAssembled& OnAssembled)
{
	Assemble(OnAssembled, FMetaHumanCharacterAssembledNative());
}

void UMetaHumanCharacterInstance::Assemble(const FMetaHumanCharacterAssembledNative& OnAssembledNative)
{
	Assemble(FMetaHumanCharacterAssembled(), OnAssembledNative);
}

void UMetaHumanCharacterInstance::Assemble(EMetaHumanCharacterPaletteBuildQuality Quality, const FMetaHumanCharacterAssembled& OnAssembled)
{
	Assemble(OnAssembled);
}

void UMetaHumanCharacterInstance::Assemble(EMetaHumanCharacterPaletteBuildQuality Quality, const FMetaHumanCharacterAssembledNative& OnAssembledNative)
{
	Assemble(OnAssembledNative);
}

void UMetaHumanCharacterInstance::Assemble(
	EMetaHumanCharacterPaletteBuildQuality Quality,
	const FMetaHumanCharacterAssembled& OnAssembled,
	const FMetaHumanCharacterAssembledNative& OnAssembledNative)
{
	Assemble(OnAssembled, OnAssembledNative);
}

const FInstancedStruct& UMetaHumanCharacterInstance::GetAssemblyOutput() const
{
	return AssemblyOutput;
}

void UMetaHumanCharacterInstance::ClearAssemblyOutput()
{
	AssemblyOutput.Reset();
	PostAssemblyParametersFromPipeline.Edit().Empty();
	CurrentOverriddenAssemblyParameters.Edit().Empty();
#if WITH_EDITORONLY_DATA
	AssemblyAssetMetadata.Reset();
#endif

PRAGMA_DISABLE_DEPRECATION_WARNINGS
	ItemsUsingDeprecatedInstanceParameters.Empty();
PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

void UMetaHumanCharacterInstance::SetMetaHumanCollection(UMetaHumanCollection* InCollection)
{
	if (Collection == InCollection)
	{
		// No-op
		return;
	}

	// Ensure we don't keep stale assembly output from a different Collection.
	//
	// This allows code to safely assume that any Instance belonging to a Collection contains
	// assembly output compatible with that Collection.
	ClearAssemblyOutput();

	Collection = InCollection;
}

UMetaHumanCollection* UMetaHumanCharacterInstance::GetMetaHumanCollection() const
{
	return Collection;
}

void UMetaHumanCharacterInstance::CopyContentsFrom(TNotNull<const UMetaHumanCharacterInstance*> Other)
{
	ClearAssemblyOutput();
	
#if WITH_EDITOR
	// Save this collection into the transaction buffer after clearing assembly output.
	//
	// Assembly output may be large and it's safest to regenerate it after an undo.
	Modify();
#endif // WITH_EDITOR

	SetMetaHumanCollection(Other->GetMetaHumanCollection());

	// All of the data contained in these properties should be portable to another Instance. 
	//
	// There aren't any subobjects under here that would need to be duplicated to a new Outer, for
	// example.
	OverriddenInstanceParameters = Other->OverriddenInstanceParameters;
	OverriddenCollectionInstanceParameters = Other->OverriddenCollectionInstanceParameters;
	SlotSelections = Other->SlotSelections;
}

void UMetaHumanCharacterInstance::SetSingleSlotSelection(FName SlotName, const FMetaHumanPaletteItemKey& ItemKey)
{
	SetSingleSlotSelection(FMetaHumanPaletteItemPath::Collection, SlotName, ItemKey);
}

void UMetaHumanCharacterInstance::SetSingleSlotSelection(const FMetaHumanPaletteItemPath& ParentItemPath, FName SlotName, const FMetaHumanPaletteItemKey& ItemKey)
{
	// This is not the most efficient implementation, but it is very simple and this is not a 
	// performance critical function.

	// Remove all existing entries for this slot
	SlotSelections.RemoveAllSwap([&ParentItemPath, SlotName](const FMetaHumanPipelineSlotSelectionData& Element)
		{
			return Element.Selection.ParentItemPath == ParentItemPath
				&& Element.Selection.SlotName == SlotName;
		});

	if (!ItemKey.IsNull())
	{
		// Add a new entry at the end
		SlotSelections.Emplace(FMetaHumanPipelineSlotSelectionData(FMetaHumanPipelineSlotSelection(ParentItemPath, SlotName, ItemKey)));
	}
}

bool UMetaHumanCharacterInstance::TryAddSlotSelection(const FMetaHumanPipelineSlotSelection& Selection)
{
	// TODO: Validation

	FMetaHumanPipelineSlotSelectionData NewSelectionData;
	NewSelectionData.Selection = Selection;

	SlotSelections.Add(NewSelectionData);

	return true;
}

bool UMetaHumanCharacterInstance::TryGetAnySlotSelection(FName SlotName, FMetaHumanPaletteItemKey& OutItemKey) const
{
	return TryGetAnySlotSelection(SlotSelections, FMetaHumanPaletteItemPath::Collection, SlotName, OutItemKey);
}

bool UMetaHumanCharacterInstance::TryGetAnySlotSelection(const FMetaHumanPaletteItemPath& ParentItemPath, FName SlotName, FMetaHumanPaletteItemKey& OutItemKey) const
{
	return TryGetAnySlotSelection(SlotSelections, ParentItemPath, SlotName, OutItemKey);
}

bool UMetaHumanCharacterInstance::TryGetAnySlotSelection(
	TConstArrayView<FMetaHumanPipelineSlotSelectionData> SlotSelections, 
	FName SlotName, 
	FMetaHumanPaletteItemKey& OutItemKey)
{
	return TryGetAnySlotSelection(SlotSelections, FMetaHumanPaletteItemPath::Collection, SlotName, OutItemKey);
}

bool UMetaHumanCharacterInstance::TryGetAnySlotSelection(
	TConstArrayView<FMetaHumanPipelineSlotSelectionData> SlotSelections, 
	const FMetaHumanPaletteItemPath& ParentItemPath, 
	FName SlotName, 
	FMetaHumanPaletteItemKey& OutItemKey)
{
	const FMetaHumanPipelineSlotSelectionData* Selection = Algo::FindByPredicate(SlotSelections,
		[&ParentItemPath, SlotName](const FMetaHumanPipelineSlotSelectionData& Element)
		{
			return Element.Selection.ParentItemPath == ParentItemPath
				&& Element.Selection.SlotName == SlotName;
		});

	if (!Selection)
	{
		// Initialize this to the null item in case the caller tries to read it
		OutItemKey = FMetaHumanPaletteItemKey();
		return false;
	}

	OutItemKey = Selection->Selection.SelectedItem;
	return true;
}

bool UMetaHumanCharacterInstance::TryGetAnySlotSelection(
	TConstArrayView<FMetaHumanPipelineSlotSelection> SlotSelections, 
	FName SlotName, 
	FMetaHumanPaletteItemKey& OutItemKey)
{
	return TryGetAnySlotSelection(SlotSelections, FMetaHumanPaletteItemPath(), SlotName, OutItemKey);
}

bool UMetaHumanCharacterInstance::TryGetAnySlotSelection(
	TConstArrayView<FMetaHumanPipelineSlotSelection> SlotSelections, 
	const FMetaHumanPaletteItemPath& ParentItemPath, 
	FName SlotName, 
	FMetaHumanPaletteItemKey& OutItemKey)
{
	const FMetaHumanPipelineSlotSelection* Selection = Algo::FindByPredicate(SlotSelections,
		[&ParentItemPath, SlotName](const FMetaHumanPipelineSlotSelection& Element)
		{
			return Element.ParentItemPath == ParentItemPath
				&& Element.SlotName == SlotName;
		});

	if (!Selection)
	{
		// Initialize this to the null item in case the caller tries to read it
		OutItemKey = FMetaHumanPaletteItemKey();
		return false;
	}

	OutItemKey = Selection->SelectedItem;
	return true;
}

bool UMetaHumanCharacterInstance::ContainsSlotSelection(const FMetaHumanPipelineSlotSelection& Selection) const
{
	return SlotSelections.ContainsByPredicate(
		[&Selection](const FMetaHumanPipelineSlotSelectionData& Element)
		{
			return Element.Selection == Selection;
		});
}

bool UMetaHumanCharacterInstance::TryRemoveSlotSelection(const FMetaHumanPipelineSlotSelection& Selection)
{
	const int32 Index = SlotSelections.IndexOfByPredicate(
		[&Selection](const FMetaHumanPipelineSlotSelectionData& Element)
		{
			return Element.Selection == Selection;
		});

	if (Index == INDEX_NONE)
	{
		return false;
	}

	SlotSelections.RemoveAtSwap(Index);
	return true;
}

const TArray<FMetaHumanPipelineSlotSelectionData>& UMetaHumanCharacterInstance::GetSlotSelectionData() const
{
	return SlotSelections;
}

TArray<FMetaHumanPinnedSlotSelection> UMetaHumanCharacterInstance::ToPinnedSlotSelections(EMetaHumanUnusedSlotBehavior UnusedSlotBehavior) const
{
	TArray<FMetaHumanPinnedSlotSelection> Result;
	Result.Reserve(SlotSelections.Num());

	TArray<FName> UnusedSlotsToPin;
	if (UnusedSlotBehavior == EMetaHumanUnusedSlotBehavior::PinnedToEmpty)
	{
		if (!Collection
			|| !Collection->GetPipeline())
		{
			UE_LOGFMT(LogMetaHumanCharacterPalette, Error, 
				"ToPinnedSlotSelections: Can't generate empty pinned slot selections for {Instance}, because there is no Collection Pipeline", 
				GetPathName());

			return Result;
		}

		Collection->GetPipeline()->GetSpecification()->Slots.GenerateKeyArray(UnusedSlotsToPin);
	}

	for (const FMetaHumanPipelineSlotSelectionData& SelectionData : SlotSelections)
	{
		FMetaHumanPinnedSlotSelection& PinnedSelection = Result.AddDefaulted_GetRef();
		PinnedSelection.Selection = SelectionData.Selection;

		const FInstancedPropertyBag* Params = OverriddenInstanceParameters.Find(SelectionData.Selection.GetSelectedItemPath());
		if (Params)
		{
			PinnedSelection.AssemblyParameters = *Params;
		}

		// TODO: Handle sub-items
		if (SelectionData.Selection.ParentItemPath.IsEmpty())
		{
			// This slot is used, so remove it from the unused list
			UnusedSlotsToPin.Remove(SelectionData.Selection.SlotName);
		}
	}

	// Create empty selections for any unused slots
	for (const FName UnusedSlotName : UnusedSlotsToPin)
	{
		FMetaHumanPinnedSlotSelection& PinnedSelection = Result.AddDefaulted_GetRef();
		PinnedSelection.Selection.SlotName = UnusedSlotName;
	}

	return Result;
}

TMap<FMetaHumanPaletteItemPath, FInstancedPropertyBag> UMetaHumanCharacterInstance::GetAssemblyInstanceParameters() const
{
	return GetPostAssemblyParameters();
}

TMap<FMetaHumanPaletteItemPath, FInstancedPropertyBag> UMetaHumanCharacterInstance::GetAssemblyParameters() const
{
	TMap<FMetaHumanPaletteItemPath, FInstancedPropertyBag> Result;

	if (!Collection)
	{
		UE_LOGFMT(LogMetaHumanCharacterPalette, Error, "GetAssemblyParameters failed on MetaHuman Instance {Instance} because no Collection is set", GetPathName());
		return Result;
	}

	const FMetaHumanCollectionBuiltData& BuiltData = Collection->GetBuiltData();
	if (!BuiltData.IsValid())
	{
		UE_LOGFMT(LogMetaHumanCharacterPalette, Error, "GetAssemblyParameters failed on MetaHuman Instance {Instance} because the Collection is not built", GetPathName());
		return Result;
	}

	Result.Reserve(BuiltData.PaletteBuiltData.ItemBuiltData.View().SortedElements.Num());

	for (const FMetaHumanPipelineBuiltDataCollectionPair& Pair : BuiltData.PaletteBuiltData.ItemBuiltData.View().SortedElements)
	{
		if (Pair.Value.AssemblyParameters.IsValid())
		{
			Result.Add(Pair.Key, Pair.Value.AssemblyParameters);
		}
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		else if (ItemsUsingDeprecatedInstanceParameters.Contains(Pair.Key))
		{
			// In the deprecated Instance Parameters system, the parameters come with the Assembly Output
		
			const FMetaHumanPostAssemblyParameterOutput* PAPOutput = PostAssemblyParametersFromPipeline.View().Find(Pair.Key);
			if (PAPOutput)
			{
				Result.Add(Pair.Key, PAPOutput->Parameters);
			}
		}
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	return Result;
}

TMap<FMetaHumanPaletteItemPath, FInstancedPropertyBag> UMetaHumanCharacterInstance::GetPostAssemblyParameters() const
{
	TMap<FMetaHumanPaletteItemPath, FInstancedPropertyBag> Result;
	
	const FMetaHumanPostAssemblyParameterOutputCollectionView PostAssemblyParameterView = PostAssemblyParametersFromPipeline.View();
	Result.Reserve(PostAssemblyParameterView.SortedElements.Num());

	for (const FMetaHumanPostAssemblyParameterOutputCollectionPair& ParamWithContext : PostAssemblyParameterView.SortedElements)
	{
		Result.Add(ParamWithContext.Key, ParamWithContext.Value.Parameters);
	}

	return Result;
}

TMap<FMetaHumanPaletteItemPath, FInstancedPropertyBag> UMetaHumanCharacterInstance::GetOverriddenInstanceParameters() const
{
	TMap<FMetaHumanPaletteItemPath, FInstancedPropertyBag> Result = OverriddenInstanceParameters;
	
	if (OverriddenCollectionInstanceParameters.IsValid())
	{
		Result.Add(FMetaHumanPaletteItemPath::Collection, OverriddenCollectionInstanceParameters);
	}

	return Result;
}

FInstancedPropertyBag UMetaHumanCharacterInstance::GetCurrentInstanceParametersForItem(const FMetaHumanPaletteItemPath& ItemPath) const
{
	if (!Collection)
	{
		UE_LOGFMT(LogMetaHumanCharacterPalette, Error, "GetCurrentInstanceParametersForItem failed on MetaHuman Instance {Instance} because no Collection is set", GetPathName());
		return FInstancedPropertyBag();
	}

	const FMetaHumanCollectionBuiltData& BuiltData = Collection->GetBuiltData();
	if (!BuiltData.IsValid())
	{
		UE_LOGFMT(LogMetaHumanCharacterPalette, Error, "GetCurrentInstanceParametersForItem failed on MetaHuman Instance {Instance} because the Collection is not built", GetPathName());
		return FInstancedPropertyBag();
	}

	const FInstancedPropertyBag* OriginalParameters = nullptr;

PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (ItemsUsingDeprecatedInstanceParameters.Contains(ItemPath))
	{
		// In the deprecated Instance Parameters system, the parameters come with the Assembly Output
		
		const FMetaHumanPostAssemblyParameterOutput* PAPOutput = PostAssemblyParametersFromPipeline.View().Find(ItemPath);
		if (PAPOutput)
		{
			OriginalParameters = &PAPOutput->Parameters;
		}
	}
	else
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	{
		// In the current system, the parameters come from the built data

		const FMetaHumanPipelineBuiltData* ItemBuiltData = BuiltData.PaletteBuiltData.ItemBuiltData.View().Find(ItemPath);
		if (ItemBuiltData && ItemBuiltData->AssemblyParameters.IsValid())
		{
			OriginalParameters = &ItemBuiltData->AssemblyParameters;
		}
	}

	if (!OriginalParameters)
	{
		return FInstancedPropertyBag();
	}

	const FInstancedPropertyBag* OverriddenParameters = ItemPath.IsEmpty() ? &OverriddenCollectionInstanceParameters : OverriddenInstanceParameters.Find(ItemPath);
	if (!OverriddenParameters || !OverriddenParameters->IsValid())
	{
		return *OriginalParameters;
	}

	FInstancedPropertyBag Result = *OriginalParameters;
	Result.CopyMatchingValuesByName(*OverriddenParameters);
	return Result;
}

EMetaHumanInstanceParameterOverrideResult UMetaHumanCharacterInstance::OverrideInstanceParameters(const FMetaHumanPaletteItemPath& ItemPath, const FInstancedPropertyBag& NewParameters)
{
	EMetaHumanInstanceParameterOverrideResult Result = EMetaHumanInstanceParameterOverrideResult::NoParametersWereModified;

	if (!NewParameters.GetPropertyBagStruct()
		|| NewParameters.GetPropertyBagStruct()->GetPropertyDescs().Num() == 0)
	{
		return Result;
	}
	
	FInstancedPropertyBag& OverriddenParameters = ItemPath.IsEmpty() ? OverriddenCollectionInstanceParameters : OverriddenInstanceParameters.FindOrAdd(ItemPath);

	// Merge new parameter values into any existing ones
	if (OverriddenParameters.IsValid())
	{
		if (NewParameters.GetPropertyBagStruct() == OverriddenParameters.GetPropertyBagStruct())
		{
			// The property bags use the exact same struct, so simply copy the data over
			NewParameters.GetPropertyBagStruct()->CopyScriptStruct(
				OverriddenParameters.GetMutableValue().GetMemory(),
				NewParameters.GetValue().GetMemory());
		}
		else
		{
			// Add any properties from NewParameters that don't already exist.
			//
			// Note that any existing properties with the same name but of a different type will be 
			// changed to the new type.
			const EPropertyBagAlterationResult AddResult = OverriddenParameters.AddProperties(NewParameters.GetPropertyBagStruct()->GetPropertyDescs());
			if (AddResult != EPropertyBagAlterationResult::Success)
			{
				UE_LOGFMT(LogMetaHumanCharacterPalette, Error, 
					"OverrideInstanceParameters: Failed to merge the provided parameters with the existing parameters for {ItemPath}: {Reason}", 
					ItemPath.ToDebugString(), 
					StaticEnum<EPropertyBagAlterationResult>()->GetNameStringByValue(static_cast<int64>(AddResult)));

				return Result;
			}

			// Copy over the property values
			OverriddenParameters.CopyMatchingValuesByName(NewParameters);
		}
	}
	else
	{
		// There is no property bag yet, so just copy the passed-in one
		OverriddenParameters = NewParameters;
	}

	// Don't allow Post-Assembly Parameters to be set for items with no built data, even if 
	// Assembly Output is valid.
	//
	// This helps to prevent unexpected behavior when the Instance is in an invalid state.

	if (!Collection
		|| !Collection->GetBuiltData().IsValid())
	{
		Result |= EMetaHumanInstanceParameterOverrideResult::UnrecognizedParametersWereStored;
		return Result;
	}

	// Note that if ItemPath is empty, this will fetch the Collection's own built data, which is a
	// valid case.
	const FMetaHumanPipelineBuiltData* ItemBuiltData = Collection->GetBuiltData().PaletteBuiltData.ItemBuiltData.View().Find(ItemPath);
	if (!ItemBuiltData)
	{
		Result |= EMetaHumanInstanceParameterOverrideResult::UnrecognizedParametersWereStored;
		return Result;
	}

	if (!ItemPath.IsEmpty())
	{
		// In theory, if there is built data for an item, that item should definitely exist in 
		// the Collection, because built data should be cleared any time an item is modified.
		//
		// As a failsafe, we look up the item here to make sure it exists, so that individual
		// pipelines don't have to handle this case.

		const UMetaHumanCharacterPalette* ContainingPalette = nullptr;
		FMetaHumanCharacterPaletteItem Item;
		if (!ensure(Collection->TryResolveItem(ItemPath, ContainingPalette, Item)))
		{
			Result |= EMetaHumanInstanceParameterOverrideResult::UnrecognizedParametersWereStored;
			return Result;
		}
	}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (ItemsUsingDeprecatedInstanceParameters.Contains(ItemPath))
	{
		Result |= ApplyOverriddenInstanceParameters(ItemPath);
		return Result;
	}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

	auto IsPropertyCompatibleWithPipeline = [](const FInstancedPropertyBag& PipelinePropertyBag, const FPropertyBagPropertyDesc& Property)
	{
		const FPropertyBagPropertyDesc* PipelineProperty = PipelinePropertyBag.FindPropertyDescByName(Property.Name);
		return PipelineProperty
			&& PipelineProperty->CompatibleType(Property);
	};

	bool bAreAllNewParamsPostAssemblyParams = false;

	const FMetaHumanPostAssemblyParameterOutput* PostAssemblyParam = PostAssemblyParametersFromPipeline.View().Find(ItemPath);
	if (PostAssemblyParam)
	{
		check(AssemblyOutput.IsValid());

		bAreAllNewParamsPostAssemblyParams = true;
		for (const FPropertyBagPropertyDesc& NewProperty : NewParameters.GetPropertyBagStruct()->GetPropertyDescs())
		{
			if (!IsPropertyCompatibleWithPipeline(PostAssemblyParam->Parameters, NewProperty))
			{
				bAreAllNewParamsPostAssemblyParams = false;
				break;
			}
		}

		if (bAreAllNewParamsPostAssemblyParams)
		{
			// Fast path for the most common case

			Collection->GetPipeline()->SetPostAssemblyParameters(
				Collection,
				PostAssemblyParametersFromPipeline.View(),
				ItemPath,
				NewParameters,
				AssemblyOutput);

			Result |= EMetaHumanInstanceParameterOverrideResult::PostAssemblyParametersWereModified;
		}
		else
		{
			// Not all params are compatible (or perhaps not all can be set Post-Assembly), so 
			// copy only the compatible ones into a temporary structure.
				
			TArray<FPropertyBagPropertyDesc> CompatibleNewParameterProperties;
			CompatibleNewParameterProperties.Reserve(NewParameters.GetPropertyBagStruct()->GetPropertyDescs().Num());

			for (const FPropertyBagPropertyDesc& NewProperty : NewParameters.GetPropertyBagStruct()->GetPropertyDescs())
			{
				if (IsPropertyCompatibleWithPipeline(PostAssemblyParam->Parameters, NewProperty))
				{
					CompatibleNewParameterProperties.Add(NewProperty);
				}
			}

			if (CompatibleNewParameterProperties.Num() > 0)
			{
				FInstancedPropertyBag CompatibleNewParameters;
				verify(CompatibleNewParameters.AddProperties(CompatibleNewParameterProperties) == EPropertyBagAlterationResult::Success);
				CompatibleNewParameters.CopyMatchingValuesByName(NewParameters);

				Collection->GetPipeline()->SetPostAssemblyParameters(
					Collection,
					PostAssemblyParametersFromPipeline.View(),
					ItemPath,
					CompatibleNewParameters,
					AssemblyOutput);

				Result |= EMetaHumanInstanceParameterOverrideResult::PostAssemblyParametersWereModified;
			}
		}
	}

	if (!bAreAllNewParamsPostAssemblyParams)
	{
		// Not all of the parameters being set were Post-Assembly Parameters. 
		//
		// We now check them against the built data to see if they're Assembly Parameters. This 
		// gives the caller useful feedback without them having to do their own lookups.

		for (const FPropertyBagPropertyDesc& NewProperty : NewParameters.GetPropertyBagStruct()->GetPropertyDescs())
		{
			if (PostAssemblyParam && IsPropertyCompatibleWithPipeline(PostAssemblyParam->Parameters, NewProperty))
			{
				// This is a Post-Assembly Parameter
				check(Result & EMetaHumanInstanceParameterOverrideResult::PostAssemblyParametersWereModified);
				continue;
			}
					
			if (IsPropertyCompatibleWithPipeline(ItemBuiltData->AssemblyParameters, NewProperty))
			{
				// This is an Assembly Parameter
				Result |= EMetaHumanInstanceParameterOverrideResult::ReassemblyRequiredToApplyNewParameters;
			}
			else
			{
				// This isn't any known parameter, but it was stored in the Instance anyway
				Result |= EMetaHumanInstanceParameterOverrideResult::UnrecognizedParametersWereStored;
			}

			const EMetaHumanInstanceParameterOverrideResult BothPossibleResults = 
				EMetaHumanInstanceParameterOverrideResult::ReassemblyRequiredToApplyNewParameters
				| EMetaHumanInstanceParameterOverrideResult::UnrecognizedParametersWereStored;

			// The remaining properties can't affect the result
			if ((Result & BothPossibleResults) == BothPossibleResults)
			{
				break;
			}
		}
	}

	return Result;
}

void UMetaHumanCharacterInstance::ClearAllOverriddenInstanceParameters()
{
	OverriddenInstanceParameters.Reset();
	OverriddenCollectionInstanceParameters.Reset();
}

void UMetaHumanCharacterInstance::ClearOverriddenInstanceParameters(const FMetaHumanPaletteItemPath& ItemPath)
{
	if (ItemPath == FMetaHumanPaletteItemPath::Collection)
	{
		OverriddenCollectionInstanceParameters.Reset();
	}
	else
	{
		OverriddenInstanceParameters.Remove(ItemPath);
	}
}

#if WITH_EDITOR
bool UMetaHumanCharacterInstance::TryUnpack(const FString& TargetFolder)
{
	if (!Collection)
	{
		return false;
	}

	const UMetaHumanCollectionEditorPipeline* Pipeline = Collection->GetEditorPipeline();
	if (!Pipeline)
	{
		return false;
	}

	return Pipeline->TryUnpackInstanceAssets(this, AssemblyOutput, AssemblyAssetMetadata, TargetFolder);
}

void UMetaHumanCharacterInstance::PostLoad()
{
	Super::PostLoad();

	RemoveStaleOverriddenInstanceParameters();
}

void UMetaHumanCharacterInstance::PreSave(FObjectPreSaveContext ObjectSaveContext)
{
	Super::PreSave(ObjectSaveContext);

	RemoveStaleOverriddenInstanceParameters();
}

void UMetaHumanCharacterInstance::RemoveStaleOverriddenInstanceParameters()
{
	if (!Collection)
	{
		return;
	}

	for (TMap<FMetaHumanPaletteItemPath, FInstancedPropertyBag>::TIterator It = OverriddenInstanceParameters.CreateIterator(); It; ++It)
	{
		const UMetaHumanCharacterPalette* ContainingPalette = nullptr;
		FMetaHumanCharacterPaletteItem Item;

		// Find out if the item these overrides belong to is still in the Collection.
		//
		// Note that this will also fail for entries with an empty item path as the key.
		//
		// This is by design, because the Collection's parameters are stored in 
		// OverriddenCollectionInstanceParameters, so any empty keys in here must be due to 
		// force-deleted assets.
		if (!Collection->TryResolveItem(It.Key(), ContainingPalette, Item))
		{
			It.RemoveCurrent();
		}
	}
}
#endif // WITH_EDITOR

EMetaHumanInstanceParameterOverrideResult UMetaHumanCharacterInstance::ApplyOverriddenInstanceParameters(const FMetaHumanPaletteItemPath& ItemPath) const
{
	const FInstancedPropertyBag* OverriddenParameters = ItemPath.IsEmpty() ? &OverriddenCollectionInstanceParameters : OverriddenInstanceParameters.Find(ItemPath);

	if (!OverriddenParameters
		|| !OverriddenParameters->IsValid()
		|| !Collection
		|| !AssemblyOutput.IsValid())
	{
		return EMetaHumanInstanceParameterOverrideResult::NoParametersWereModified;
	}

	const FMetaHumanPostAssemblyParameterOutput* PostAssemblyParameters = PostAssemblyParametersFromPipeline.View().Find(ItemPath);
	if (!PostAssemblyParameters)
	{
		// This item doesn't have any instance parameters.
		return EMetaHumanInstanceParameterOverrideResult::NoParametersWereModified;
	}
	
	const UMetaHumanCharacterPipeline* ParameterPipeline = nullptr;
	if (!Collection->TryResolvePipeline(ItemPath, ParameterPipeline))
	{
		UE_LOGFMT(LogMetaHumanCharacterPalette, Error, 
			"ItemPath {ItemPath} couldn't be resolved to an item in Collection {Collection} while applying overridden Instance Parameters", 
			ItemPath.ToDebugString(), 
			GetPathNameSafe(Collection));

		return EMetaHumanInstanceParameterOverrideResult::NoParametersWereModified;
	}

	// Notify the pipeline that instance parameters have been set, so that it can apply them to
	// whatever it is that they control, e.g. set material parameters from the parameter values.
	if (PostAssemblyParameters->Parameters.GetPropertyBagStruct() == OverriddenParameters->GetPropertyBagStruct())
	{
		// Can pass OverriddenParameters directly, as it's the same struct type
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		ParameterPipeline->SetInstanceParameters(PostAssemblyParameters->ParameterContext, *OverriddenParameters);
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}
	else
	{
		// The overridden parameters struct is different from the struct that the pipeline is 
		// expecting, so we need to create a temporary property bag and copy the parameters over.

		// If this path gets hit a lot, we could cache this on a transient member variable.
		FInstancedPropertyBag TempParameters = PostAssemblyParameters->Parameters;

		TempParameters.CopyMatchingValuesByName(*OverriddenParameters);
		
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		ParameterPipeline->SetInstanceParameters(PostAssemblyParameters->ParameterContext, TempParameters);
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	return EMetaHumanInstanceParameterOverrideResult::PostAssemblyParametersWereModified;
}

void UMetaHumanCharacterInstance::RegisterOnInstanceUpdated(const FMetaHumanCharacterInstanceUpdated_Unicast& Delegate)
{
	OnInstanceUpdated.Add(Delegate);
}

void UMetaHumanCharacterInstance::UnregisterOnInstanceUpdated(UObject* Object)
{
	OnInstanceUpdated.RemoveAll(Object);
}
