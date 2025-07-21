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

#if WITH_EDITOR
void FPoseSearchColumn::AutoPopulate(int32 RowIndex, UObject* OutputObject)
{
	if (FPoseSearchDatabaseSequence* Asset = InternalDatabase->GetMutableDatabaseAnimationAsset<FPoseSearchDatabaseSequence>(RowIndex))
	{
		UAnimSequence* AnimSequence = Cast<UAnimSequence>(OutputObject);
		if (Asset->Sequence != AnimSequence)
		{
			FScopedTransaction ScopedTransaction(LOCTEXT("AutoPopulate","AutoPopulate FPoseSearchColumn"));
			InternalDatabase->Modify();
			Asset->Sequence = AnimSequence;
		}
	}
}

FName FPoseSearchColumn::RowValuesPropertyName()
{
	return "RowValues";
}

void FPoseSearchColumn::SetNumRows(int32 NumRows)
{
	if (NumRows == InternalDatabase->GetNumAnimationAssets())
	{
		// nothing to do
	}
	else if (NumRows < InternalDatabase->GetNumAnimationAssets())
	{
		FScopedTransaction ScopedTransaction(LOCTEXT("SetNumRows","SetNumRows FPoseSearchColumn"));
		InternalDatabase->Modify();
		while (InternalDatabase->GetNumAnimationAssets() > 0 && InternalDatabase->GetNumAnimationAssets() > NumRows)
		{
			InternalDatabase->RemoveAnimationAssetAt(InternalDatabase->GetNumAnimationAssets() - 1);
		}
	}
	else
	{
		FScopedTransaction ScopedTransaction(LOCTEXT("SetNumRows","SetNumRows FPoseSearchColumn"));
		InternalDatabase->Modify();
		while (InternalDatabase->GetNumAnimationAssets() < NumRows)
		{
			FPoseSearchDatabaseSequence NewAsset;
			NewAsset.Sequence = nullptr;
			InternalDatabase->AddAnimationAsset(FInstancedStruct::Make(NewAsset));
		}
	}
}

void FPoseSearchColumn::InsertRows(int Index, int Count)
{
	if (Count > 0)
	{
		FScopedTransaction ScopedTransaction(LOCTEXT("InsertRows","InsertRows FPoseSearchColumn"));
		InternalDatabase->Modify();
		for (int i = 0; i < Count; i++)
		{
			FPoseSearchDatabaseSequence NewAsset;
			NewAsset.Sequence = nullptr;
			InternalDatabase->InsertAnimationAssetAt(FInstancedStruct::Make(NewAsset), Index);
		}
	}
}

void FPoseSearchColumn::DeleteRows(const TArray<uint32>& RowIndices)
{
	FScopedTransaction ScopedTransaction(LOCTEXT("DeleteRows","DeleteRows FPoseSearchColumn"));
	InternalDatabase->Modify();
	for(uint32 Index : RowIndices)
	{
		InternalDatabase->RemoveAnimationAssetAt(Index);
	}
}

void FPoseSearchColumn::MoveRow(int SourceRowIndex, int TargetRowIndex)
{
	if (const FPoseSearchDatabaseSequence* SourceAsset = InternalDatabase->GetDatabaseAnimationAsset<FPoseSearchDatabaseSequence>(SourceRowIndex))
	{
		FScopedTransaction ScopedTransaction(LOCTEXT("MoveRow","MoveRow FPoseSearchColumn"));
		InternalDatabase->Modify();

		FPoseSearchDatabaseSequence CopySourceAsset = *SourceAsset;
		InternalDatabase->RemoveAnimationAssetAt(SourceRowIndex);

		if (SourceRowIndex < TargetRowIndex)
		{
			TargetRowIndex--;
		}
		InternalDatabase->InsertAnimationAssetAt(FInstancedStruct::Make(CopySourceAsset), TargetRowIndex);
	}
}

void FPoseSearchColumn::CopyRow(FChooserColumnBase& SourceColumn, int SourceRowIndex, int TargetRowIndex)
{
	if (SourceRowIndex != TargetRowIndex)
	{
		if (const FPoseSearchDatabaseSequence* SourceAsset = InternalDatabase->GetDatabaseAnimationAsset<FPoseSearchDatabaseSequence>(SourceRowIndex))
		{
			if (FPoseSearchDatabaseSequence* TargetAsset = InternalDatabase->GetMutableDatabaseAnimationAsset<FPoseSearchDatabaseSequence>(TargetRowIndex))
			{
				FScopedTransaction ScopedTransaction(LOCTEXT("CopyRow","CopyRow FPoseSearchColumn"));
				InternalDatabase->Modify();
				*TargetAsset = *SourceAsset;
			}
		}
	}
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
	return InputValue.GetMutablePtr<FChooserParameterBase>();
}

bool FPoseSearchColumn::HasFilters() const
{
	return true;
}

void FPoseSearchColumn::Filter(FChooserEvaluationContext& Context, const FChooserIndexArray& IndexListIn, FChooserIndexArray& IndexListOut) const
{
	using namespace UE::PoseSearch;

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

	if (PoseHistory)
	{
		TArray<const UObject*, TInlineAllocator<128>> AssetsToConsider;
		for (const FChooserIndexArray::FIndexData& IndexData : IndexListIn)
		{
			if (const FPoseSearchDatabaseSequence* Asset = InternalDatabase->GetDatabaseAnimationAsset<FPoseSearchDatabaseSequence>(IndexData.Index))
			{
				AssetsToConsider.Add(Asset->GetAnimationAsset());
			}
		}

		const FFloatInterval PoseJumpThresholdTime(0.f, 0.f);
		const UObject* DatabasesToSearch[] = { InternalDatabase.Get() };
		FSearchContext SearchContext(0.f, nullptr /*&MotionMatchingState.PoseIndicesHistory*/, PoseJumpThresholdTime, FPoseSearchEvent());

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
		}
		const UE::PoseSearch::FSearchResult SearchResult = UPoseSearchLibrary::MotionMatch(SearchContext, DatabasesToSearch, ContinuingProperties);

		if (const UE::PoseSearch::FSearchIndexAsset* SearchIndexAsset = SearchResult.GetSearchIndexAsset())
		{
			if (const FPoseSearchDatabaseAnimationAssetBase* DatabaseAnimationAssetBase = SearchResult.Database->GetDatabaseAnimationAsset<FPoseSearchDatabaseAnimationAssetBase>(*SearchIndexAsset))
			{
				const UObject* Result = DatabaseAnimationAssetBase->GetAnimationAsset();
				int Index;
				if (AssetsToConsider.Find(Result, Index))
				{
				 	IndexListOut.Push(IndexListIn[Index]);

				 	if (const FChooserParameterFloatBase* StartTime = OutputStartTime.GetPtr<FChooserParameterFloatBase>())
				 	{
				 		StartTime->SetValue(Context, SearchResult.AssetTime);
				 	}
				 			
				 	if (const FChooserParameterFloatBase* Cost = OutputCost.GetPtr<FChooserParameterFloatBase>())
                    {
						Cost->SetValue(Context, SearchResult.PoseCost);
                    }

				 	if (const FChooserParameterBoolBase* Mirror = OutputMirror.GetPtr<FChooserParameterBoolBase>())
				 	{
				 		Mirror->SetValue(Context, SearchIndexAsset->IsMirrored());
				 	}
				}
			}
		}
	}

	if (IndexListOut.IsEmpty())
	{
		// if nothing passed the pose match, or if PoseHistory was not found, then ignore pose matching and just pass through everything
		IndexListOut = IndexListIn;

		// set some reasonable defaults for our other outputs in the passthrough  case
		if (const FChooserParameterFloatBase* StartTime = OutputStartTime.GetPtr<FChooserParameterFloatBase>())
		{
			StartTime->SetValue(Context, 0.0);
		}
		
		if (const FChooserParameterFloatBase* Cost = OutputCost.GetPtr<FChooserParameterFloatBase>())
		{
			// set an arbitrary "high" cost value so that cost threshold implementations can still wait for the pose search to find a good match
			Cost->SetValue(Context, 100.0);
		}

		if (const FChooserParameterBoolBase* Mirror = OutputMirror.GetPtr<FChooserParameterBoolBase>())
		{
			Mirror->SetValue(Context, false);
		}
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
	FText DisplayName = NSLOCTEXT("PoseSearchColumn","Pose Search", "Pose Search");
	FName PropertyName("RowData", ColumnIndex);
	FPropertyBagPropertyDesc PropertyDesc(PropertyName,  EPropertyBagPropertyType::Struct, FPoseSearchDatabaseSequence::StaticStruct());
	PropertyDesc.MetaData.Add(FPropertyBagPropertyDescMetaData("DisplayName", DisplayName.ToString()));
	PropertyBag.AddProperties({PropertyDesc});
		
	if (FPoseSearchDatabaseSequence* Asset = InternalDatabase->GetMutableDatabaseAnimationAsset<FPoseSearchDatabaseSequence>(RowIndex))
	{
		PropertyBag.SetValueStruct(PropertyName, *Asset);
	}
}

void FPoseSearchColumn::SetFromDetails(FInstancedPropertyBag& PropertyBag, int32 ColumnIndex, int32 RowIndex)
{
	FName PropertyName("RowData", ColumnIndex);
		
   	TValueOrError<FStructView, EPropertyBagResult> Result = PropertyBag.GetValueStruct(PropertyName, FPoseSearchDatabaseSequence::StaticStruct());
	if (FStructView* StructView = Result.TryGetValue())
	{
		if (FPoseSearchDatabaseSequence* Asset = InternalDatabase->GetMutableDatabaseAnimationAsset<FPoseSearchDatabaseSequence>(RowIndex))
		{
			*Asset = StructView->Get<FPoseSearchDatabaseSequence>();
		}
	}
}
#endif

#undef LOCTEXT_NAMESPACE
