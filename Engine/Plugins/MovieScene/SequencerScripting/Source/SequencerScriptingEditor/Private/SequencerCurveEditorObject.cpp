// Copyright Epic Games, Inc. All Rights Reserved.

#include "SequencerCurveEditorObject.h"
#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "MVVM/CurveEditorExtension.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "MVVM/ViewModels/ChannelModel.h"
#include "MVVM/ViewModels/OutlinerViewModel.h"
#include "MVVM/Extensions/IOutlinerExtension.h"
#include "MVVM/Extensions/ITopLevelChannelHolderExtension.h"
#include "MVVM/ViewModels/TrackModel.h"
#include "Tree/CurveEditorTree.h"
#include "Tree/SCurveEditorTree.h"
#include "ISequencer.h"
#include "CurveEditor.h"
#include "CurveEditorTypes.h"
#include "CurveModel.h"
#include "Channels/MovieSceneChannel.h"
#include "ExtensionLibraries/MovieSceneSectionExtensions.h"
#include "Filters/CurveEditorFilterBase.h"
#include "ScopedTransaction.h"
#include "Modification/Utils/ScopedCurveChange.h"
#include "Modification/Utils/ScopedSelectionChange.h"
#include "Modification/Keys/CurveChangeDiff.h"
#include "Misc/Optional.h"
#include "SCurveEditorPanel.h"
#include "SequencerScriptingAccess.h"

//For custom colors on channels, stored in editor pref's
#include "CurveEditorSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SequencerCurveEditorObject)

TSharedPtr<FCurveEditor> USequencerCurveEditorObject::GetCurveEditorOrRaise(const TCHAR* InOperation, const bool bInRequireOpen) const
{
	using namespace UE::SequencerScripting;

	if (!CurrentSequencer.IsValid())
	{
		RaiseScriptingChannelError(FString::Printf(TEXT("%s requires an active Sequencer"), InOperation));
		return nullptr;
	}

	const TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditor();
	if (!CurveEditor.IsValid() || !CurveEditor->GetPanel().IsValid())
	{
		RaiseScriptingChannelError(FString::Printf(TEXT("%s requires a Sequencer with a Curve Editor"), InOperation));
		return nullptr;
	}

	if (bInRequireOpen && !IsCurveEditorOpen())
	{
		RaiseScriptingChannelError(FString::Printf(TEXT("%s requires the Curve Editor to be open"), InOperation));
		return nullptr;
	}

	return CurveEditor;
}

/** The panel view identifier behind a scripted view mode */
static ECurveEditorViewID ToCurveEditorViewID(const ESequencerCurveEditorViewMode InViewMode)
{
	switch (InViewMode)
	{
	case ESequencerCurveEditorViewMode::Stacked:
		return ECurveEditorViewID::Stacked;
	case ESequencerCurveEditorViewMode::Normalized:
		return ECurveEditorViewID::Normalized;
	default:
		return ECurveEditorViewID::Absolute;
	}
}

/** The scripted view mode behind a panel view identifier, unset for a custom or combined identifier */
static TOptional<ESequencerCurveEditorViewMode> ToSequencerCurveEditorViewMode(const ECurveEditorViewID InViewID)
{
	switch (InViewID)
	{
	case ECurveEditorViewID::Absolute:
		return ESequencerCurveEditorViewMode::Absolute;
	case ECurveEditorViewID::Stacked:
		return ESequencerCurveEditorViewMode::Stacked;
	case ECurveEditorViewID::Normalized:
		return ESequencerCurveEditorViewMode::Normalized;
	default:
		return TOptional<ESequencerCurveEditorViewMode>();
	}
}

TSharedPtr<FCurveEditor> USequencerCurveEditorObject::GetCurveEditor() const
{
	using namespace UE::Sequencer;
	if (CurrentSequencer.IsValid())
	{
		const TSharedPtr<FSequencerEditorViewModel> SequencerViewModel = CurrentSequencer.Pin()->GetViewModel();
		if (FCurveEditorExtension* CurveEditorExtension = SequencerViewModel->CastDynamic<FCurveEditorExtension>())
		{
			return (CurveEditorExtension->GetCurveEditor());
		}
	}
	return nullptr;
}

void USequencerCurveEditorObject::OpenCurveEditor()
{
	using namespace UE::Sequencer;
	if (CurrentSequencer.IsValid())
	{
		const TSharedPtr<FSequencerEditorViewModel> SequencerViewModel = CurrentSequencer.Pin()->GetViewModel();
		if (FCurveEditorExtension* CurveEditorExtension = SequencerViewModel->CastDynamic<FCurveEditorExtension>())
		{
			CurveEditorExtension->OpenCurveEditor();
		}
	}
}

bool USequencerCurveEditorObject::IsCurveEditorOpen() const
{
	using namespace UE::Sequencer;
	if (CurrentSequencer.IsValid())
	{
		const TSharedPtr<FSequencerEditorViewModel> SequencerViewModel = CurrentSequencer.Pin()->GetViewModel();
		if (const FCurveEditorExtension* CurveEditorExtension = SequencerViewModel->CastDynamic<FCurveEditorExtension>())
		{
			return CurveEditorExtension->IsCurveEditorOpen();
		}
	}
	return false;
}

void USequencerCurveEditorObject::CloseCurveEditor()
{
	using namespace UE::Sequencer;
	if (CurrentSequencer.IsValid())
	{
		const TSharedPtr<FSequencerEditorViewModel> SequencerViewModel = CurrentSequencer.Pin()->GetViewModel();
		if (FCurveEditorExtension* CurveEditorExtension = SequencerViewModel->CastDynamic<FCurveEditorExtension>())
		{
			CurveEditorExtension->CloseCurveEditor();
		}
	}
}

TArray<FSequencerChannelProxy> USequencerCurveEditorObject::GetChannelsWithSelectedKeys()
{
	TArray<FSequencerChannelProxy> OutSelectedChannels;
	TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditor();
	if (CurrentSequencer.IsValid() && CurveEditor.IsValid())
	{
		const TMap<FCurveModelID, FKeyHandleSet>& SelectionKeyMap = CurveEditor->Selection.GetAll();

		for (const TPair<FCurveModelID, FKeyHandleSet>& Pair : SelectionKeyMap)
		{
			if (const FCurveModel* Curve = CurveEditor->FindCurve(Pair.Key))
			{
				if (UMovieSceneSection* Section = Curve->GetOwningObjectOrOuter<UMovieSceneSection>())
				{
					FName ChannelName = Curve->GetChannelName();
					FSequencerChannelProxy ChannelProxy(ChannelName,Section);
					OutSelectedChannels.Add(ChannelProxy);

				}
			}
		}
	}
	return OutSelectedChannels;
}

TArray<int32> USequencerCurveEditorObject::GetSelectedKeys(const FSequencerChannelProxy& ChannelProxy)
{
	TArray<int32> SelectedKeys;
	TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditor();
	if (CurrentSequencer.IsValid() && CurveEditor.IsValid())
	{
		const TMap<FCurveModelID, FKeyHandleSet>& SelectionKeyMap = CurveEditor->Selection.GetAll();

		for (const TPair<FCurveModelID, FKeyHandleSet>& Pair : SelectionKeyMap)
		{
			if (const FCurveModel* Curve = CurveEditor->FindCurve(Pair.Key))
			{
				if (UMovieSceneSection* Section = Curve->GetOwningObjectOrOuter<UMovieSceneSection>())
				{
					if (Section == ChannelProxy.Section)
					{
						if (FMovieSceneChannel* MovieSceneChannel = UMovieSceneSectionExtensions::GetMovieSceneChannel(Section, ChannelProxy.ChannelName))
						{
							TArrayView<const FKeyHandle> HandleArray = Pair.Value.AsArray();
							for (FKeyHandle Key : HandleArray)
							{
								int32 Index = MovieSceneChannel->GetIndex(Key);
								if (Index != INDEX_NONE)
								{
									SelectedKeys.Add(Index);
								}
							}
						}
					}
				}
			}
		}
	}
	return SelectedKeys;
}

void USequencerCurveEditorObject::EmptySelection()
{
	TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditor();
	if (CurrentSequencer.IsValid() && CurveEditor.IsValid())
	{
		CurveEditor->Selection.Clear();
	}
}

void USequencerCurveEditorObject::SetViewMode(const ESequencerCurveEditorViewMode ViewMode)
{
	if (const TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditorOrRaise(TEXT("SetViewMode"), false))
	{
		CurveEditor->GetPanel()->SetViewMode(ToCurveEditorViewID(ViewMode));
	}
}

ESequencerCurveEditorViewMode USequencerCurveEditorObject::GetViewMode() const
{
	const TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditorOrRaise(TEXT("GetViewMode"), false);
	if (!CurveEditor.IsValid())
	{
		return ESequencerCurveEditorViewMode::Absolute;
	}

	const TOptional<ESequencerCurveEditorViewMode> ViewMode = ToSequencerCurveEditorViewMode(CurveEditor->GetPanel()->GetViewMode());
	if (!ViewMode.IsSet())
	{
		UE::SequencerScripting::RaiseScriptingChannelError(TEXT("GetViewMode found a view mode that is not Absolute, Stacked or Normalized"));
		return ESequencerCurveEditorViewMode::Absolute;
	}

	return ViewMode.GetValue();
}

void USequencerCurveEditorObject::FrameAll()
{
	if (const TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditorOrRaise(TEXT("FrameAll"), true))
	{
		CurveEditor->ZoomToFitAll();
	}
}

void USequencerCurveEditorObject::FrameSelection()
{
	const TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditorOrRaise(TEXT("FrameSelection"), true);
	if (!CurveEditor.IsValid())
	{
		return;
	}

	if (CurveEditor->GetSelection().Count() == 0)
	{
		UE::SequencerScripting::RaiseScriptingChannelError(TEXT("FrameSelection requires selected keys"));
		return;
	}

	CurveEditor->ZoomToFitSelection();
}

void USequencerCurveEditorObject::PinCurve(const FSequencerChannelProxy& Channel, const bool bPin)
{
	const TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditorOrRaise(TEXT("PinCurve"), true);
	if (!CurveEditor.IsValid())
	{
		return;
	}

	const FCurveEditorTreeItemID TreeItemID = FindCurveEditorTreeItem(Channel);
	FCurveEditorTreeItem* const TreeItem = TreeItemID != FCurveEditorTreeItemID::Invalid() ? CurveEditor->FindTreeItem(TreeItemID) : nullptr;
	if (!TreeItem)
	{
		UE::SequencerScripting::RaiseScriptingChannelError(FString::Printf(TEXT("PinCurve found no Curve Editor tree item for channel '%s'"), *Channel.ChannelName.ToString()));
		return;
	}

	const TArrayView<const FCurveModelID> Curves = TreeItem->GetCurves();
	const auto IsPinned = [&CurveEditor](const FCurveModelID& InCurveID) { return CurveEditor->IsCurvePinned(InCurveID); };
	const bool bAllPinned = !Curves.IsEmpty() && Algo::AllOf(Curves, IsPinned);
	const bool bAnyPinned = Algo::AnyOf(Curves, IsPinned);
	if (bPin ? bAllPinned : !bAnyPinned)
	{
		return;
	}

	// Pins and unpins as SCurveEditorTreePin does.
	if (bPin)
	{
		const TArrayView<const FCurveModelID> CurvesToPin = TreeItem->GetOrCreateCurves(CurveEditor.Get());
		if (CurvesToPin.IsEmpty())
		{
			UE::SequencerScripting::RaiseScriptingChannelError(FString::Printf(TEXT("PinCurve found no curve to pin for channel '%s'"), *Channel.ChannelName.ToString()));
			return;
		}
		for (const FCurveModelID& CurveID : CurvesToPin)
		{
			CurveEditor->PinCurve(CurveID);
		}
		return;
	}

	if (CurveEditor->GetTreeSelectionState(TreeItemID) == ECurveEditorTreeSelectionState::Explicit)
	{
		for (const FCurveModelID& CurveID : Curves)
		{
			CurveEditor->UnpinCurve(CurveID);
		}
	}
	else
	{
		TreeItem->DestroyCurves(CurveEditor.Get());
	}
	CurveEditor->RemoveFromTreeSelection(MakeArrayView(&TreeItemID, 1));
}

bool USequencerCurveEditorObject::IsCurvePinned(const FSequencerChannelProxy& Channel)
{
	const TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditorOrRaise(TEXT("IsCurvePinned"), false);
	if (!CurveEditor.IsValid() || !Channel.Section)
	{
		return false;
	}

	const TOptional<FCurveModelID> CurveID = GetCurve(Channel.Section, Channel.ChannelName);
	return CurveID.IsSet() && CurveEditor->IsCurvePinned(CurveID.GetValue());
}

TArray<FSequencerChannelProxy> USequencerCurveEditorObject::GetPinnedChannels() const
{
	TArray<FSequencerChannelProxy> Channels;
	const TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditorOrRaise(TEXT("GetPinnedChannels"), false);
	if (!CurveEditor.IsValid())
	{
		return Channels;
	}

	for (const FCurveModelID& CurveID : CurveEditor->GetPinnedCurves())
	{
		const FCurveModel* const Curve = CurveEditor->FindCurve(CurveID);
		if (UMovieSceneSection* const Section = Curve ? Curve->GetOwningObjectOrOuter<UMovieSceneSection>() : nullptr)
		{
			Channels.Emplace(Curve->GetChannelName(), Section);
		}
	}
	Channels.Sort([](const FSequencerChannelProxy& A, const FSequencerChannelProxy& B)
	{
		const FString PathA = A.Section->GetPathName();
		const FString PathB = B.Section->GetPathName();
		return PathA != PathB ? PathA < PathB : A.ChannelName.LexicalLess(B.ChannelName);
	});
	return Channels;
}

void USequencerCurveEditorObject::ExpandAllNodes()
{
	if (const TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditorOrRaise(TEXT("ExpandAllNodes"), true))
	{
		CurveEditor->ExpandAllNodes();
	}
}

void USequencerCurveEditorObject::CollapseAllNodes()
{
	if (const TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditorOrRaise(TEXT("CollapseAllNodes"), true))
	{
		CurveEditor->CollapseAllNodes();
	}
}

void USequencerCurveEditorObject::SortAllNodes()
{
	if (const TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditorOrRaise(TEXT("SortAllNodes"), true))
	{
		CurveEditor->SortAllNodes();
	}
}

FCurveEditorTreeItemID USequencerCurveEditorObject::FindCurveEditorTreeItem(const FSequencerChannelProxy& InChannel) const
{
	using namespace UE::Sequencer;
	const TSharedPtr<ISequencer> Sequencer = CurrentSequencer.Pin();
	if (!Sequencer.IsValid() || !InChannel.Section)
	{
		return FCurveEditorTreeItemID::Invalid();
	}

	const auto IsChannel = [&InChannel](const TSharedPtr<FChannelModel>& InChannelModel)
	{
		return InChannelModel.IsValid() && InChannelModel->GetChannelName() == InChannel.ChannelName;
	};

	const TSharedPtr<FOutlinerViewModel> OutlinerViewModel = Sequencer->GetViewModel()->GetOutliner();
	TParentFirstChildIterator<IOutlinerExtension> OutlinerExtenstionIt = OutlinerViewModel->GetRootItem()->GetDescendantsOfType<IOutlinerExtension>();
	for (; OutlinerExtenstionIt; ++OutlinerExtenstionIt)
	{
		bool bHoldsChannel = false;
		if (TViewModelPtr<FChannelGroupOutlinerModel> ChannelModel = CastViewModel<FChannelGroupOutlinerModel>(OutlinerExtenstionIt.GetCurrentItem()))
		{
			bHoldsChannel = IsChannel(ChannelModel->GetChannel(InChannel.Section));
		}
		// Single-channel tracks, track rows and section items make their curves from their first top-level channel.
		else if (TViewModelPtr<ITopLevelChannelHolderExtension> ChannelHolder = OutlinerExtenstionIt.GetCurrentItem().ImplicitCast())
		{
			FViewModelChildren TopLevelChannels = ChannelHolder->GetTopLevelChannels();
			const auto ChannelIt(TopLevelChannels.IterateSubList<FChannelGroupModel>());
			bHoldsChannel = ChannelIt && IsChannel(ChannelIt->GetChannel(InChannel.Section));
		}

		if (bHoldsChannel)
		{
			if (TViewModelPtr<ICurveEditorTreeItemExtension> CurveEditorItem = OutlinerExtenstionIt.GetCurrentItem().ImplicitCast())
			{
				const FCurveEditorTreeItemID CurveEditorTreeItem = CurveEditorItem->GetCurveEditorItemID();
				if (CurveEditorTreeItem != FCurveEditorTreeItemID::Invalid())
				{
					return CurveEditorTreeItem;
				}
			}
		}
	}
	return FCurveEditorTreeItemID::Invalid();
}

void USequencerCurveEditorObject::ShowCurve(const FSequencerChannelProxy& ChannelProxy, bool bShowCurve)
{
	using namespace UE::Sequencer;
	TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditor();
	if (CurrentSequencer.IsValid() && CurveEditor.IsValid())
	{
		if (IsCurveShown(ChannelProxy) != bShowCurve)
		{
			const TSharedPtr<FSequencerEditorViewModel> SequencerViewModel = CurrentSequencer.Pin()->GetViewModel();
			const FCurveEditorExtension* CurveEditorExtension = SequencerViewModel->CastDynamic<FCurveEditorExtension>();
			check(CurveEditorExtension);
			const FCurveEditorTreeItemID CurveEditorTreeItem = FindCurveEditorTreeItem(ChannelProxy);
			if (CurveEditorTreeItem != FCurveEditorTreeItemID::Invalid())
			{
				TSharedPtr<SCurveEditorTree> CurveEditorTreeView = CurveEditorExtension->GetCurveEditorTreeView();
				CurveEditorTreeView->SetItemSelection(CurveEditorTreeItem, bShowCurve);
			}
		}
	}
}

bool USequencerCurveEditorObject::IsCurveShown(const FSequencerChannelProxy& ChannelProxy)
{
	TOptional<FCurveModelID> CurveModelID;
	if (UMovieSceneSection* Section = ChannelProxy.Section)
	{
		CurveModelID = USequencerCurveEditorObject::GetCurve(Section, ChannelProxy.ChannelName);
	}
	return CurveModelID.IsSet();
}

TOptional<FCurveModelID> USequencerCurveEditorObject::GetCurve(UMovieSceneSection* InSection, const FName& InName)
{
	TOptional<FCurveModelID> OptCurveModel;
	TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditor();
	if (CurrentSequencer.IsValid() && CurveEditor.IsValid())
	{
		const TMap<FCurveModelID, TUniquePtr<FCurveModel>>& Curves = CurveEditor->GetCurves();
		for (const TPair <FCurveModelID, TUniquePtr<FCurveModel>>& Pair : Curves)
		{
			if (Pair.Value.IsValid() && Pair.Value->GetOwningObjectOrOuter<UMovieSceneSection>() == InSection && Pair.Value->GetChannelName() == InName)
			{
				OptCurveModel = Pair.Key;
				break;
			}
		}
	}
	return OptCurveModel;
}

void USequencerCurveEditorObject::SelectKeys(const FSequencerChannelProxy& ChannelProxy, const TArray<int32>& Indices)
{
	TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditor();
	if (CurrentSequencer.IsValid() && CurveEditor.IsValid())
	{
		if (UMovieSceneSection* Section = ChannelProxy.Section)
		{
			TOptional<FCurveModelID> CurveModelID = USequencerCurveEditorObject::GetCurve(Section, ChannelProxy.ChannelName);
			if(CurveModelID.IsSet())
			{
				if (FMovieSceneChannel* MovieSceneChannel = UMovieSceneSectionExtensions::GetMovieSceneChannel(Section, ChannelProxy.ChannelName))
				{
					TArray<FKeyHandle> Handles;
					for (int32 Index : Indices)
					{
						FKeyHandle Handle = MovieSceneChannel->GetHandle(Index);
						if (Handle != FKeyHandle::Invalid())
						{
							Handles.Add(Handle);
						}
					}
					CurveEditor->Selection.Add(CurveModelID.GetValue(), ECurvePointType::Key, Handles);
				}
			}
		}
	}
}

void USequencerCurveEditorObject::SetSequencer(TSharedPtr<ISequencer>& InSequencer)
{
	using namespace UE::Sequencer;
	CurrentSequencer = TWeakPtr<ISequencer>(InSequencer);
}

bool USequencerCurveEditorObject::HasCustomColorForChannel(UClass* Class, const FString& Identifier)
{
	const UCurveEditorSettings* Settings = GetDefault<UCurveEditorSettings>();
	if (Settings)
	{
		TOptional<FLinearColor> OptColor = Settings->GetCustomColor(Class, Identifier);
		return OptColor.IsSet();
	}
	return false;
}

FLinearColor USequencerCurveEditorObject::GetCustomColorForChannel(UClass* Class, const FString& Identifier)
{
	FLinearColor Color(FColor::White);
	const UCurveEditorSettings* Settings = GetDefault<UCurveEditorSettings>();
	if (Settings)
	{
		TOptional<FLinearColor> OptColor = Settings->GetCustomColor(Class, Identifier);
		if (OptColor.IsSet())
		{
			return OptColor.GetValue();
		}
	}
	return Color;
}

void USequencerCurveEditorObject::SetCustomColorForChannel(UClass* Class, const FString& Identifier, const FLinearColor& NewColor)
{
	UCurveEditorSettings* Settings = GetMutableDefault<UCurveEditorSettings>();
	if (Settings)
	{
		Settings->SetCustomColor(Class, Identifier, NewColor);
	}
}

void USequencerCurveEditorObject::SetCustomColorForChannels(UClass* Class, const TArray<FString>& Identifiers, const TArray<FLinearColor>& NewColors)
{
	if (Identifiers.Num() != NewColors.Num())
	{
		return;
	}
	UCurveEditorSettings* Settings = GetMutableDefault<UCurveEditorSettings>();
	if (Settings)
	{
		for (int32 Index = 0; Index < Identifiers.Num(); ++Index)
		{
			const FString& Identifier = Identifiers[Index];
			const FLinearColor& NewColor = NewColors[Index];
			Settings->SetCustomColor(Class, Identifier, NewColor);
		}
	}
}

void USequencerCurveEditorObject::DeleteColorForChannels(UClass* Class, const FString& Identifier)
{
	UCurveEditorSettings* Settings = GetMutableDefault<UCurveEditorSettings>();
	if (Settings)
	{
		Settings->DeleteCustomColor(Class, Identifier);
	}
}

void USequencerCurveEditorObject::SetRandomColorForChannels(UClass* Class, const TArray<FString>& Identifiers)
{
	UCurveEditorSettings* Settings = GetMutableDefault<UCurveEditorSettings>();
	if (Settings)
	{
		for (int32 Index = 0; Index < Identifiers.Num(); ++Index)
		{
			const FString& Identifier = Identifiers[Index];
			FLinearColor NewColor = UCurveEditorSettings::GetNextRandomColor();
			Settings->SetCustomColor(Class, Identifier, NewColor);
		}
	}
}

void USequencerCurveEditorObject::ApplyFilter(UCurveEditorFilterBase* Filter)
{
	const TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditor();
	if (!Filter || !CurveEditor.IsValid())
	{
		return;
	}

	Filter->InitializeFilter(CurveEditor.ToSharedRef());
	ApplyInitializedFilter(Filter);
}

void USequencerCurveEditorObject::ApplyInitializedFilter(UCurveEditorFilterBase* Filter)
{
	using namespace UE::CurveEditor;

	TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditor();

	if (!Filter || !CurveEditor.IsValid())
	{
		return;
	}

	const TMap<FCurveModelID, FKeyHandleSet>& SelectedKeys = CurveEditor->GetSelection().GetAll();

	// Build working key set: selection if non-empty, else all visible curves
	TMap<FCurveModelID, FKeyHandleSet> AllCurveKeys;
	const TMap<FCurveModelID, FKeyHandleSet>* KeysToOperateOn = &SelectedKeys;
	const bool bSelectionEmpty = SelectedKeys.IsEmpty();
	if (bSelectionEmpty)
	{
		for (const TTuple<FCurveModelID, TUniquePtr<FCurveModel>>& CurvePair : CurveEditor->GetCurves())
		{
			FKeyHandleSet& HandleSet = AllCurveKeys.Add(CurvePair.Key);
			for (const FKeyHandle& Handle : CurvePair.Value->GetAllKeys())
			{
				HandleSet.Add(Handle, ECurvePointType::Key);
			}
		}
		KeysToOperateOn = &AllCurveKeys;
	}

	const int32 SelectionCount = CurveEditor->GetSelection().Count();
	const FText TransactionText = SelectionCount > 0
		? FText::Format(NSLOCTEXT("CurveEditorFilterApply", "Filter Curves", "Filtered {0}|plural(one=Curve, other=Curves)"), SelectionCount)
		: NSLOCTEXT("CurveEditorFilterApply", "Filter All Visible Curves", "Filtered All Visible Curves");

	const FScopedTransaction Transaction(TransactionText);

	TMap<FCurveModelID, FKeyHandleSet> OutKeysToSelect;
	{
		const FScopedCurveChange KeyChange(FCurvesSnapshotBuilder(CurveEditor, *KeysToOperateOn));
		Filter->ApplyFilter(CurveEditor.ToSharedRef(), *KeysToOperateOn, OutKeysToSelect);
	}

	if (bSelectionEmpty == false) //only reselect if we had selection
	{
		const FScopedSelectionChange SelectionTransaction(CurveEditor);

		CurveEditor->GetSelection().Clear();
		for (const TTuple<FCurveModelID, FKeyHandleSet>& OutSet : OutKeysToSelect)
		{
			CurveEditor->GetSelection().Add(OutSet.Key, ECurvePointType::Key, OutSet.Value.AsArray());
		}
	}
}





