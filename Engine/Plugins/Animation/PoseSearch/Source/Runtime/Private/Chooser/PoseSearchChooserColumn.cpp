// Copyright Epic Games, Inc. All Rights Reserved.
#include "PoseSearch/Chooser/PoseSearchChooserColumn.h"
#include "Animation/AnimNodeBase.h"
#include "Animation/AnimSequence.h"
#include "Chooser.h"
#include "ChooserIndexArray.h"
#include "ChooserPropertyAccess.h"
#include "ChooserTrace.h"
#include "ChooserTypes.h"
#include "IChooserParameterBool.h"
#include "IChooserParameterFloat.h"
#include "PoseSearch/PoseSearchContext.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/PoseSearchLibrary.h"
#include "PoseSearch/PoseSearchSchema.h"
#if WITH_EDITOR
#include "ScopedTransaction.h"
#include "StructUtils/PropertyBag.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(PoseSearchChooserColumn)

#define LOCTEXT_NAMESPACE "FPoseSearchColumn"

namespace UE::PoseSearch
{
	// @todo: we should rework how to pass temporary data from Filter to SetOutputs, but for now this makes things working
	struct FPoseSearchColumnContextScratchArea : public TThreadSingleton<FPoseSearchColumnContextScratchArea>
	{
		TArray<UE::PoseSearch::FSearchResult> SearchResults;
		const UE::PoseSearch::IPoseHistory* PoseHistory = nullptr;
#if DO_CHECK
		const FPoseSearchColumn* DebugOwner = nullptr;
#endif // DO_CHECK
	};

} // namespace UE::PoseSearch

bool FPoseHistoryContextProperty::GetValue(FChooserEvaluationContext& Context, FPoseHistoryReference& OutResult) const
{
	const FPoseHistoryReference* Reference;
	if (Binding.GetValuePtr(Context, Reference))
	{
		OutResult = *Reference;
		return true;
	}
	return false;
}

FPoseSearchColumn::FPoseSearchColumn()
{
}

void FPoseSearchColumn::CheckConsistency() const
{
#if DO_CHECK && WITH_EDITORONLY_DATA

	check(InternalDatabase);
	UChooserTable* OuterChooser = Cast<UChooserTable>(InternalDatabase->GetOuter());
	check(OuterChooser);

	const int32 NumAnimationAssets = InternalDatabase->GetNumAnimationAssets();
	check(NumAnimationAssets == OuterChooser->ResultsStructs.Num());

	for (int32 AnimationAssetIndex = 0; AnimationAssetIndex < NumAnimationAssets; ++AnimationAssetIndex)
	{
		const FPoseSearchDatabaseAnimationAsset* DatabaseAnimationAsset = InternalDatabase->GetDatabaseAnimationAsset(AnimationAssetIndex);
		check(DatabaseAnimationAsset);

		const UObject* ReferencedObject = OuterChooser->ResultsStructs[AnimationAssetIndex].Get<FObjectChooserBase>().GetReferencedObject();
		const UObject* AnimationAsset = DatabaseAnimationAsset->GetAnimationAsset();
		check(AnimationAsset == ReferencedObject);
	}

#endif // DO_CHECK && WITH_EDITORONLY_DATA
}

#if WITH_EDITOR

UObject* FPoseSearchColumn::GetReferencedObject(int32 RowIndex) const
{
	UChooserTable* OuterChooser = Cast<UChooserTable>(InternalDatabase->GetOuter());
	check(OuterChooser);
	return OuterChooser->ResultsStructs[RowIndex].Get<FObjectChooserBase>().GetReferencedObject();
}

FName FPoseSearchColumn::RowValuesPropertyName()
{
	return "RowValues";
}

void FPoseSearchColumn::SetNumRows(int32 NumRows)
{
	check(InternalDatabase);
	
	if (NumRows == InternalDatabase->GetNumAnimationAssets())
	{
		// nothing to do
	}
	else if (NumRows < InternalDatabase->GetNumAnimationAssets())
	{
		FScopedTransaction ScopedTransaction(LOCTEXT("SetNumRows", "SetNumRows FPoseSearchColumn"));
		InternalDatabase->Modify();
		while (InternalDatabase->GetNumAnimationAssets() > 0 && InternalDatabase->GetNumAnimationAssets() > NumRows)
		{
			InternalDatabase->RemoveAnimationAssetAt(InternalDatabase->GetNumAnimationAssets() - 1);
		}
	}
	else
	{
		FScopedTransaction ScopedTransaction(LOCTEXT("SetNumRows", "SetNumRows FPoseSearchColumn"));
		InternalDatabase->Modify();
		while (InternalDatabase->GetNumAnimationAssets() < NumRows)
		{
			FPoseSearchDatabaseAnimationAsset NewAsset;
			NewAsset.AnimAsset = GetReferencedObject(InternalDatabase->GetNumAnimationAssets());
			InternalDatabase->AddAnimationAsset(NewAsset);
		}
	}

	InternalDatabase->NotifySynchronizeWithExternalDependencies();

	// NumRows == 0 has a special meaning of resetting the column and usually make the column inconsistent with the chooser asset, so we don't CheckConsistency
	if (NumRows != 0)
	{
		CheckConsistency();
	}
}

void FPoseSearchColumn::InsertRows(int Index, int Count)
{
	check(InternalDatabase);
	if (Count > 0)
	{
		FScopedTransaction ScopedTransaction(LOCTEXT("InsertRows","InsertRows FPoseSearchColumn"));
		InternalDatabase->Modify();
		for (int i = 0; i < Count; i++)
		{
			FPoseSearchDatabaseAnimationAsset NewAsset;
			NewAsset.AnimAsset = GetReferencedObject(Index + i);
			InternalDatabase->InsertAnimationAssetAt(NewAsset, Index + i);
		}
	}

	InternalDatabase->NotifySynchronizeWithExternalDependencies();
	CheckConsistency();
}

void FPoseSearchColumn::DeleteRows(const TArray<uint32>& RowIndices)
{
	check(InternalDatabase);
	FScopedTransaction ScopedTransaction(LOCTEXT("DeleteRows","DeleteRows FPoseSearchColumn"));
	InternalDatabase->Modify();
	for(uint32 Index : RowIndices)
	{
		InternalDatabase->RemoveAnimationAssetAt(Index);
	}

	InternalDatabase->NotifySynchronizeWithExternalDependencies();
	CheckConsistency();
}

void FPoseSearchColumn::MoveRow(int SourceRowIndex, int TargetRowIndex)
{
	check(InternalDatabase);
	if (const FPoseSearchDatabaseAnimationAsset* SourceAsset = InternalDatabase->GetDatabaseAnimationAsset(SourceRowIndex))
	{
		FScopedTransaction ScopedTransaction(LOCTEXT("MoveRow","MoveRow FPoseSearchColumn"));
		InternalDatabase->Modify();

		FPoseSearchDatabaseAnimationAsset CopySourceAsset = *SourceAsset;
		InternalDatabase->RemoveAnimationAssetAt(SourceRowIndex);

		if (SourceRowIndex < TargetRowIndex)
		{
			TargetRowIndex--;
		}
		InternalDatabase->InsertAnimationAssetAt(CopySourceAsset, TargetRowIndex);

		InternalDatabase->NotifySynchronizeWithExternalDependencies();
	}

	CheckConsistency();
}

void FPoseSearchColumn::CopyRow(FChooserColumnBase& SourceColumn, int SourceRowIndex, int TargetRowIndex)
{
	check(InternalDatabase);

	const FPoseSearchColumn& SourcePoseSearchColumn = static_cast<FPoseSearchColumn&>(SourceColumn);

	if (const FPoseSearchDatabaseAnimationAsset* SourceAsset = SourcePoseSearchColumn.InternalDatabase->GetDatabaseAnimationAsset(SourceRowIndex))
	{
		if (FPoseSearchDatabaseAnimationAsset* TargetAsset = InternalDatabase->GetMutableDatabaseAnimationAsset(TargetRowIndex))
		{
			FScopedTransaction ScopedTransaction(LOCTEXT("CopyRow","CopyRow FPoseSearchColumn"));
			InternalDatabase->Modify();
			*TargetAsset = *SourceAsset;

			InternalDatabase->NotifySynchronizeWithExternalDependencies();
		}
	}

	CheckConsistency();
}

UScriptStruct* FPoseSearchColumn::GetInputBaseType() const
{
	return FChooserParameterPoseHistoryBase::StaticStruct();
}

const UScriptStruct* FPoseSearchColumn::GetInputType() const
{
	return InputValue.IsValid() ? InputValue.GetScriptStruct() : nullptr;
}

void FPoseSearchColumn::SetInputType(const UScriptStruct* Type)
{
	InputValue.InitializeAs(Type);
}

bool FPoseSearchColumn::EditorTestFilter(int32 RowIndex) const
{
	// todo: not sure how to do editor display for pose search weights (might need to make a copy of the pose history struct)
	return true;
}

float FPoseSearchColumn::EditorTestCost(int32 RowIndex) const
{
	// todo: not sure how to do editor display for pose search weights (might need to make a copy of the pose history struct)
	return 0.0f;
}

#endif // WITH_EDITOR

FChooserParameterBase* FPoseSearchColumn::GetInputValue()
{
	if (FChooserParameterBase* ChooserParameterBase = InputValue.GetMutablePtr<FChooserParameterBase>())
	{
		return ChooserParameterBase;
	}

	return &NullInputValue;
}

bool FPoseSearchColumn::HasFilters() const
{
	return true;
}

void FPoseSearchColumn::Filter(FChooserEvaluationContext& Context, const FChooserIndexArray& IndexListIn, FChooserIndexArray& IndexListOut) const
{
	using namespace UE::PoseSearch;

	CheckConsistency();

	FPoseSearchColumnContextScratchArea& ScratchArea = FPoseSearchColumnContextScratchArea::Get();
#if DO_CHECK
	ScratchArea.DebugOwner = this;
#endif // DO_CHECK
	ScratchArea.SearchResults.Reset();

	const UE::PoseSearch::IPoseHistory* PoseHistory = nullptr;
	FPoseHistoryReference PoseHistoryReference;
	if (const FChooserParameterPoseHistoryBase* PoseHistoryParameter = InputValue.GetPtr<FChooserParameterPoseHistoryBase>())
	{
		if (PoseHistoryParameter->GetValue(Context, PoseHistoryReference))
		{
			PoseHistory = PoseHistoryReference.PoseHistory.Get();
		}
	}

	// searching for FChooserPlayerSettings in the Context.Params
	const FChooserPlayerSettings* ChooserPlayerSettings = nullptr;
	for (const FStructView& Param : Context.Params)
	{
		ChooserPlayerSettings = Param.GetPtr<FChooserPlayerSettings>();
		if (ChooserPlayerSettings)
		{
			break;
		}
	}

	if (!PoseHistory && ChooserPlayerSettings && ChooserPlayerSettings->AnimationUpdateContext)
	{
		if (const FPoseHistoryProvider* PoseHistoryProvider = ChooserPlayerSettings->AnimationUpdateContext->GetMessage<FPoseHistoryProvider>())
		{
			PoseHistory = &PoseHistoryProvider->GetPoseHistory();
		}
	}

	if (!PoseHistory)
	{
		UE_LOG(LogPoseSearch, Error, TEXT("FPoseSearchColumn::Filter, missing IPoseHistory"));
	}
	else
	{
		ScratchArea.PoseHistory = PoseHistory;

		TArray<const UObject*, TInlineAllocator<128>> AssetsToConsider;
		for (const FChooserIndexArray::FIndexData& IndexData : IndexListIn)
		{
			const FPoseSearchDatabaseAnimationAsset* Asset = InternalDatabase->GetDatabaseAnimationAsset(IndexData.Index);
			if (ensure(Asset))
			{
				const UObject* AnimationAsset = Asset->GetAnimationAsset();
#if DO_CHECK && WITH_EDITOR
				// making sure InternalDatabase and the OuterChooser are still in synch
				const UObject* ReferencedObject = GetReferencedObject(IndexData.Index);
				check(ReferencedObject == AnimationAsset);
#endif // DO_CHECK && WITH_EDITOR
				AssetsToConsider.Add(AnimationAsset);
			}
		}

		const FFloatInterval PoseJumpThresholdTime(0.f, 0.f);
		const UObject* DatabasesToSearch[] = { InternalDatabase.Get() };
		FSearchContext SearchContext(0.f, PoseJumpThresholdTime, FPoseSearchEvent());

		const FRole Role = InternalDatabase->Schema ? InternalDatabase->Schema->GetDefaultRole() : DefaultRole;
		SearchContext.AddRole(Role, &Context, PoseHistory);
		SearchContext.SetAssetsToConsider(AssetsToConsider);

		FPoseSearchContinuingProperties ContinuingProperties;
		if (ChooserPlayerSettings)
		{
			ContinuingProperties.PlayingAsset = ChooserPlayerSettings->PlayingAsset;
			ContinuingProperties.PlayingAssetAccumulatedTime = ChooserPlayerSettings->PlayingAssetAccumulatedTime;
			ContinuingProperties.bIsPlayingAssetMirrored = ChooserPlayerSettings->bIsPlayingAssetMirrored;
			ContinuingProperties.PlayingAssetBlendParameters = ChooserPlayerSettings->PlayingAssetBlendParameters;
			ContinuingProperties.InterruptMode = InterruptMode;
		}

		FSearchResult BestSearchResult;
		if (MaxNumberOfResults == 1)
		{
			FSearchResults_Single SearchResults;
			UPoseSearchLibrary::MotionMatch(SearchContext, DatabasesToSearch, ContinuingProperties, SearchResults);
			BestSearchResult = SearchResults.GetBestResult();

			if (const FSearchIndexAsset* SearchIndexAsset = BestSearchResult.GetSearchIndexAsset())
			{
				check(BestSearchResult.Database == InternalDatabase);

				// @todo: handle duplicate entries, by providing to the UPoseSearchLibrary::MotionMatch a SourceAssetIdxsToConsider rather than AssetsToConsider
				const int32 SearchResultSourceAssetIdx = SearchIndexAsset->GetSourceAssetIdx();
				check(SearchResultSourceAssetIdx >= 0);
				ScratchArea.SearchResults.Add(BestSearchResult);
				IndexListOut.Push({ static_cast<uint32>(SearchResultSourceAssetIdx), 0.f});
			}
		}
		else
		{
			FSearchResults_AssetBests SearchResults;
			UPoseSearchLibrary::MotionMatch(SearchContext, DatabasesToSearch, ContinuingProperties, SearchResults);
			BestSearchResult = SearchResults.GetBestResult();
			if (MaxNumberOfResults > 0)
			{
				// keeping only up to MaxNumberOfResults results
				SearchResults.Shrink(MaxNumberOfResults);
			}

			for (const FChooserIndexArray::FIndexData& IndexData : IndexListIn)
			{
				if (const FSearchResult* FoundSearchResult = SearchResults.FindSearchResultFor(InternalDatabase.Get(), IndexData.Index))
				{
					ScratchArea.SearchResults.Add(*FoundSearchResult);
					IndexListOut.Push({ IndexData.Index, FoundSearchResult->PoseCost });
				}
			}
		}
	}

	if (IndexListOut.IsEmpty())
	{
		// if nothing passed the pose match, or if PoseHistory was not found, then ignore pose matching and just pass through everything
		IndexListOut = IndexListIn;
	}
}

void FPoseSearchColumn::SetOutputs(FChooserEvaluationContext& Context, int RowIndex) const
{
	using namespace UE::PoseSearch;

	// set an arbitrary "high" cost value so that cost threshold implementations can still wait for the pose search to find a good match
	float CostValue = 100.f;
	float StartTimeValue = 0.f;
	bool bMirrorValue = false;

	FPoseSearchColumnContextScratchArea& ScratchArea = FPoseSearchColumnContextScratchArea::Get();
#if DO_CHECK
	check(ScratchArea.DebugOwner == this);
#endif // DO_CHECK

	for (const FSearchResult& SearchResult : ScratchArea.SearchResults)
	{
		if (const FSearchIndexAsset* SearchIndexAsset = SearchResult.GetSearchIndexAsset())
		{
			const int32 SearchResultSourceAssetIdx = SearchIndexAsset->GetSourceAssetIdx();
			if (SearchResultSourceAssetIdx == RowIndex)
			{
				StartTimeValue = SearchResult.GetAssetTime();
				CostValue = SearchResult.PoseCost;
				bMirrorValue = SearchIndexAsset->IsMirrored();

				if (ScratchArea.PoseHistory)
				{
					if (const FPoseIndicesHistory* PoseIndicesHistory = ScratchArea.PoseHistory->GetPoseIndicesHistory())
					{
						// @todo: integrate DeltaTime into SearchContext, and implement it for UAF as well
						float DeltaTime = FiniteDelta;
						if (const UAnimInstance* AnimInstance = Cast<UAnimInstance>(Context.GetFirstObjectParam()))
						{
							DeltaTime = AnimInstance->GetDeltaSeconds();
						}

						// const casting here is safe since we're in the thread owning the pose history, and it's the correct place to update the previously selected poses
						const_cast<FPoseIndicesHistory*>(PoseIndicesHistory)->Update(SearchResult, DeltaTime, PoseReselectHistory);
					}
				}
				break;
			}
		}
	}
	
#if DO_CHECK
	ScratchArea.DebugOwner = nullptr;
#endif // DO_CHECK
	ScratchArea.SearchResults.Reset();
	ScratchArea.PoseHistory = nullptr;

	if (const FChooserParameterFloatBase* StartTime = OutputStartTime.GetPtr<FChooserParameterFloatBase>())
	{
		StartTime->SetValue(Context, StartTimeValue);
	}
		
	if (const FChooserParameterFloatBase* Cost = OutputCost.GetPtr<FChooserParameterFloatBase>())
	{
		Cost->SetValue(Context, CostValue);
	}

	if (const FChooserParameterBoolBase* Mirror = OutputMirror.GetPtr<FChooserParameterBoolBase>())
	{
		Mirror->SetValue(Context, bMirrorValue);
	}
}

#if WITH_EDITOR
void FPoseSearchColumn::Initialize(UChooserTable* OuterChooser)
{
	FChooserColumnBase::Initialize(OuterChooser);
	InternalDatabase = NewObject<UPoseSearchDatabase>(OuterChooser, OuterChooser->GetFName(), RF_Transactional);
}

void FPoseSearchColumn::AddToDetails(FInstancedPropertyBag& PropertyBag, int32 ColumnIndex, int32 RowIndex)
{
	check(InternalDatabase);

	FText DisplayName = NSLOCTEXT("PoseSearchColumn","Pose Search", "Pose Search");
	FName PropertyName("RowData", ColumnIndex);
	FPropertyBagPropertyDesc PropertyDesc(PropertyName,  EPropertyBagPropertyType::Struct, FPoseSearchDatabaseAnimationAsset::StaticStruct());
	PropertyDesc.MetaData.Add(FPropertyBagPropertyDescMetaData("DisplayName", DisplayName.ToString()));
	PropertyBag.AddProperties({PropertyDesc});
		
	if (const FPoseSearchDatabaseAnimationAsset* Asset = InternalDatabase->GetDatabaseAnimationAsset(RowIndex))
	{
		PropertyBag.SetValueStruct(PropertyName, *Asset);
	}
}

void FPoseSearchColumn::SetFromDetails(FInstancedPropertyBag& PropertyBag, int32 ColumnIndex, int32 RowIndex)
{
	check(InternalDatabase);

	FName PropertyName("RowData", ColumnIndex);
		
   	TValueOrError<FStructView, EPropertyBagResult> Result = PropertyBag.GetValueStruct(PropertyName, FPoseSearchDatabaseAnimationAsset::StaticStruct());
	if (FStructView* StructView = Result.TryGetValue())
	{
		if (FPoseSearchDatabaseAnimationAsset* Asset = InternalDatabase->GetMutableDatabaseAnimationAsset(RowIndex))
		{
			InternalDatabase->Modify();
			*Asset = StructView->Get<FPoseSearchDatabaseAnimationAsset>();
			InternalDatabase->NotifySynchronizeWithExternalDependencies();
		}
	}

	CheckConsistency();
}
#endif

#undef LOCTEXT_NAMESPACE
