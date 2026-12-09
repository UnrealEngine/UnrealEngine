// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Scripting/ChaosVDScriptingLibrary.h"

#include "Actors/ChaosVDSolverInfoActor.h"
#include "ChaosVDConstraintDataInspectorTab.h"
#include "ChaosVDEngine.h"
#include "ChaosVDObjectDetailsTab.h"
#include "ChaosVDPlaybackController.h"
#include "ChaosVDPlaybackViewportClient.h"
#include "ChaosVDPlaybackViewportTab.h"
#include "ChaosVDScene.h"
#include "ChaosVDSettingsManager.h"
#include "ChaosVDTabsIDs.h"
#include "Framework/Docking/TabManager.h"
#include "IDetailTreeNode.h"
#include "IDetailsView.h"
#include "PropertyHandle.h"
#include "PropertyPath.h"
#include "Settings/ChaosVDCoreSettings.h"
#include "ShowFlags.h"
#include "Widgets/ChaosVDRecordingControls.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SChaosVDConstraintDataInspector.h"
#include "Widgets/SChaosVDDetailsView.h"
#include "Widgets/SChaosVDMainTab.h"
#include "Widgets/SChaosVDPlaybackViewport.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosVDScriptingLibrary)

namespace Chaos::VisualDebugger::Scripting
{
	/** The open CVD window. Does not open one. */
	TSharedPtr<SChaosVDMainTab> FindMainTab()
	{
		const TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->FindExistingLiveTab(FChaosVDTabID::ChaosVisualDebuggerTab);
		if (!Tab.IsValid())
		{
			return nullptr;
		}

		const TSharedRef<SWidget> Content = Tab->GetContent();
		static const FName MainTabType(TEXT("SChaosVDMainTab"));
		return Content->GetType() == MainTabType ? StaticCastSharedRef<SChaosVDMainTab>(Content) : TSharedPtr<SChaosVDMainTab>();
	}

	TSharedPtr<SChaosVDPlaybackViewport> FindPlaybackViewport()
	{
		const TSharedPtr<SChaosVDMainTab> MainTab = FindMainTab();
		if (!MainTab.IsValid())
		{
			return nullptr;
		}

		const TSharedPtr<FChaosVDPlaybackViewportTab> ViewportTab = MainTab->GetTabSpawnerInstance<FChaosVDPlaybackViewportTab>(FChaosVDTabID::PlaybackViewport).Pin();
		return ViewportTab.IsValid() ? ViewportTab->GetPlaybackViewportWidget().Pin() : nullptr;
	}

	TSharedPtr<FChaosVDPlaybackViewportClient> FindViewportClient()
	{
		const TSharedPtr<SChaosVDPlaybackViewport> Viewport = FindPlaybackViewport();
		return Viewport.IsValid() ? StaticCastSharedPtr<FChaosVDPlaybackViewportClient>(Viewport->GetViewportClient()) : nullptr;
	}

	TSharedPtr<FChaosVDRecordingControls> FindRecordingControls()
	{
		const TSharedPtr<SChaosVDMainTab> MainTab = FindMainTab();
		return MainTab.IsValid() ? MainTab->GetRecordingControls() : nullptr;
	}

	/** The main CVD details panel. */
	TSharedPtr<SChaosVDDetailsView> FindMainDetailsPanel()
	{
		const TSharedPtr<SChaosVDMainTab> MainTab = FindMainTab();
		const TSharedPtr<FChaosVDObjectDetailsTab> DetailsTab = MainTab.IsValid() ? MainTab->GetTabSpawnerInstance<FChaosVDObjectDetailsTab>(FChaosVDTabID::DetailsPanel).Pin() : nullptr;
		return DetailsTab.IsValid() ? DetailsTab->GetDetailsPanel() : nullptr;
	}

	/** The CVD Constraint Inspector, when its tab has been opened. */
	TSharedPtr<SChaosVDConstraintDataInspector> FindConstraintInspector()
	{
		const TSharedPtr<SChaosVDMainTab> MainTab = FindMainTab();
		const TSharedPtr<FChaosVDConstraintDataInspectorTab> InspectorTab = MainTab.IsValid() ? MainTab->GetTabSpawnerInstance<FChaosVDConstraintDataInspectorTab>(FChaosVDTabID::ConstraintsInspector).Pin() : nullptr;
		return InspectorTab.IsValid() ? InspectorTab->GetConstraintDataInspectorInstance().Pin() : nullptr;
	}

	/** The details view of the main CVD details panel that shows the current selection. */
	IDetailsView* FindMainDetailsView()
	{
		const TSharedPtr<SChaosVDDetailsView> DetailsPanel = FindMainDetailsPanel();
		return DetailsPanel.IsValid() ? DetailsPanel->GetActiveDetailsView() : nullptr;
	}

	struct FDetailsRowEntry
	{
		FChaosVDScriptingDetailsRow Row;
		TSharedPtr<IPropertyHandle> Handle;
	};

	constexpr int32 MaxDetailsRows = 50000;

	void CollectDetailsRows(const TArray<TSharedRef<IDetailTreeNode>>& Nodes, const FString& ParentPath, TArray<FDetailsRowEntry>& OutRows)
	{
		for (const TSharedRef<IDetailTreeNode>& Node : Nodes)
		{
			if (OutRows.Num() >= MaxDetailsRows)
			{
				return;
			}

			FString Path = ParentPath;
			const TSharedPtr<IPropertyHandle> Handle = Node->CreatePropertyHandle();
			const FProperty* Property = Handle.IsValid() ? Handle->GetProperty() : nullptr;
			if (Property)
			{
				const int32 ArrayIndex = Handle->GetIndexInArray();
				const TSharedPtr<IPropertyHandle> KeyHandle = Handle->GetKeyHandle();
				FString Key;
				if (KeyHandle.IsValid() && KeyHandle->GetValueAsFormattedString(Key) == FPropertyAccess::Success && !Key.IsEmpty())
				{
					// Map elements are named by key, as in series paths: Scalars.SpeedXY.
					Path = ParentPath + TEXT(".") + Key;
				}
				else if (ArrayIndex != INDEX_NONE)
				{
					Path = FString::Printf(TEXT("%s[%d]"), *ParentPath, ArrayIndex);
				}
				else
				{
					Path = ParentPath.IsEmpty() ? Property->GetName() : ParentPath + TEXT(".") + Property->GetName();
				}

				FDetailsRowEntry& Entry = OutRows.AddDefaulted_GetRef();
				Entry.Row.Path = Path;
				Handle->GetValueAsFormattedString(Entry.Row.Value);
				Entry.Handle = Handle;
			}

			TArray<TSharedRef<IDetailTreeNode>> Children;
			Node->GetChildren(Children, /* bInIgnoreVisibility = */ true);
			CollectDetailsRows(Children, Path, OutRows);
		}
	}

	TArray<FDetailsRowEntry> GetDetailsRowEntries(const IDetailsView& DetailsView)
	{
		TArray<FDetailsRowEntry> Rows;
		CollectDetailsRows(DetailsView.GetRootTreeNodes(), FString(), Rows);
		return Rows;
	}

	/** The details tree's path for the row of a property handle: one entry per property up the handle chain. */
	TSharedRef<FPropertyPath> MakePropertyPath(const TSharedPtr<IPropertyHandle>& Handle)
	{
		TArray<TSharedPtr<IPropertyHandle>> Chain;
		for (TSharedPtr<IPropertyHandle> Current = Handle; Current.IsValid(); Current = Current->GetParentHandle())
		{
			if (Current->GetProperty())
			{
				Chain.Insert(Current, 0);
			}
		}

		TSharedRef<FPropertyPath> Path = FPropertyPath::CreateEmpty();
		for (const TSharedPtr<IPropertyHandle>& Link : Chain)
		{
			Path = Path->ExtendPath(FPropertyInfo(Link->GetProperty(), Link->GetIndexInArray()));
		}
		return Path;
	}
}

UObject* UChaosVDScriptingLibrary::GetSettingsObject(UClass* SettingsClass)
{
	if (!SettingsClass || !SettingsClass->IsChildOf(UChaosVDSettingsObjectBase::StaticClass()))
	{
		return nullptr;
	}
	return FChaosVDSettingsManager::Get().GetSettingsObject(SettingsClass);
}

TArray<FString> UChaosVDScriptingLibrary::GetDataChannelNames()
{
	TArray<FString> Names;
	if (const TSharedPtr<FChaosVDRecordingControls> RecordingControls = Chaos::VisualDebugger::Scripting::FindRecordingControls())
	{
		RecordingControls->GetDataChannelStates().GetKeys(Names);
		Names.Sort();
	}
	return Names;
}

bool UChaosVDScriptingLibrary::IsDataChannelEnabled(const FString& ChannelName)
{
	const TSharedPtr<FChaosVDRecordingControls> RecordingControls = Chaos::VisualDebugger::Scripting::FindRecordingControls();
	const bool* bEnabled = RecordingControls.IsValid() ? RecordingControls->GetDataChannelStates().Find(ChannelName) : nullptr;
	return bEnabled && *bEnabled;
}

bool UChaosVDScriptingLibrary::SetDataChannelEnabled(const FString& ChannelName, bool bEnabled)
{
	const TSharedPtr<FChaosVDRecordingControls> RecordingControls = Chaos::VisualDebugger::Scripting::FindRecordingControls();
	return RecordingControls.IsValid() && RecordingControls->RequestDataChannelEnabled(ChannelName, bEnabled);
}

TArray<FChaosVDScriptingSolverTrack> UChaosVDScriptingLibrary::GetSolverTracks()
{
	TArray<FChaosVDScriptingSolverTrack> Tracks;
	const TSharedPtr<SChaosVDMainTab> MainTab = Chaos::VisualDebugger::Scripting::FindMainTab();
	if (!MainTab.IsValid())
	{
		return Tracks;
	}

	const TSharedPtr<FChaosVDEngine> Engine = MainTab->GetChaosVDEngineInstance();
	const TSharedPtr<FChaosVDScene> Scene = Engine.IsValid() ? Engine->GetCurrentScene() : nullptr;
	const TSharedPtr<FChaosVDPlaybackController> Controller = Engine.IsValid() ? Engine->GetPlaybackController() : nullptr;
	if (!Scene.IsValid() || !Controller.IsValid())
	{
		return Tracks;
	}

	for (const TPair<int32, AChaosVDSolverInfoActor*>& SolverEntry : Scene->GetSolverInfoActorsMap())
	{
		if (!SolverEntry.Value)
		{
			continue;
		}
		FChaosVDScriptingSolverTrack& Track = Tracks.AddDefaulted_GetRef();
		Track.SolverId = SolverEntry.Key;
		Track.Name = SolverEntry.Value->GetSolverName();
		Track.bIsServer = SolverEntry.Value->GetIsServer();
		Track.bVisible = Controller->IsTrackVisible(EChaosVDTrackType::Solver, SolverEntry.Key);
	}
	Tracks.Sort([](const FChaosVDScriptingSolverTrack& A, const FChaosVDScriptingSolverTrack& B) { return A.SolverId < B.SolverId; });
	return Tracks;
}

TArray<FChaosVDScriptingDetailsRow> UChaosVDScriptingLibrary::GetDetailsRows()
{
	const IDetailsView* DetailsView = Chaos::VisualDebugger::Scripting::FindMainDetailsView();
	return DetailsView ? GetDetailsRowsFromView(*DetailsView) : TArray<FChaosVDScriptingDetailsRow>();
}

TArray<FChaosVDScriptingDetailsRow> UChaosVDScriptingLibrary::GetDetailsRowsFromView(const IDetailsView& DetailsView)
{
	TArray<FChaosVDScriptingDetailsRow> Rows;
	for (const Chaos::VisualDebugger::Scripting::FDetailsRowEntry& Entry : Chaos::VisualDebugger::Scripting::GetDetailsRowEntries(DetailsView))
	{
		Rows.Add(Entry.Row);
	}
	return Rows;
}

bool UChaosVDScriptingLibrary::ShowDetailsProperty(const FString& Property, bool bExpand, FChaosVDScriptingDetailsRow& OutRow)
{
	using namespace Chaos::VisualDebugger::Scripting;

	const TSharedPtr<SChaosVDDetailsView> DetailsPanel = FindMainDetailsPanel();
	if (!DetailsPanel.IsValid())
	{
		return false;
	}
	if (Property.IsEmpty())
	{
		DetailsPanel->ClearPropertyHighlight();
		OutRow = FChaosVDScriptingDetailsRow();
		return true;
	}

	const IDetailsView* DetailsView = DetailsPanel->GetActiveDetailsView();
	if (!DetailsView)
	{
		return false;
	}

	const TArray<FDetailsRowEntry> Entries = GetDetailsRowEntries(*DetailsView);
	TArray<FString> Paths;
	for (const FDetailsRowEntry& Entry : Entries)
	{
		Paths.Add(Entry.Row.Path);
	}

	const int32 RowIndex = FindDetailsRowIndex(Paths, Property);
	if (RowIndex == INDEX_NONE)
	{
		return false;
	}

	const TSharedRef<FPropertyPath> PropertyPath = MakePropertyPath(Entries[RowIndex].Handle);
	DetailsPanel->HighlightPropertyUntilClick(*PropertyPath, bExpand);
	OutRow = Entries[RowIndex].Row;
	return true;
}

TArray<FChaosVDScriptingDetailsRow> UChaosVDScriptingLibrary::GetConstraintDetailsRows()
{
	TArray<FChaosVDScriptingDetailsRow> Rows;
	if (const TSharedPtr<SChaosVDConstraintDataInspector> Inspector = Chaos::VisualDebugger::Scripting::FindConstraintInspector())
	{
		for (const IDetailsView* View : Inspector->GetDetailsViews())
		{
			Rows.Append(GetDetailsRowsFromView(*View));
		}
	}
	return Rows;
}

bool UChaosVDScriptingLibrary::ShowConstraintDetailsProperty(const FString& Property, bool bExpand, FChaosVDScriptingDetailsRow& OutRow)
{
	using namespace Chaos::VisualDebugger::Scripting;

	const TSharedPtr<SChaosVDConstraintDataInspector> Inspector = FindConstraintInspector();
	if (!Inspector.IsValid())
	{
		return false;
	}
	if (Property.IsEmpty())
	{
		Inspector->ClearPropertyHighlight();
		OutRow = FChaosVDScriptingDetailsRow();
		return true;
	}

	struct FViewEntry
	{
		IDetailsView* View;
		FDetailsRowEntry Entry;
	};
	TArray<FViewEntry> Entries;
	TArray<FString> Paths;
	for (IDetailsView* View : Inspector->GetDetailsViews())
	{
		for (FDetailsRowEntry& Entry : GetDetailsRowEntries(*View))
		{
			Paths.Add(Entry.Row.Path);
			Entries.Add({ View, MoveTemp(Entry) });
		}
	}

	const int32 RowIndex = FindDetailsRowIndex(Paths, Property);
	if (RowIndex == INDEX_NONE)
	{
		return false;
	}

	const TSharedRef<FPropertyPath> PropertyPath = MakePropertyPath(Entries[RowIndex].Entry.Handle);
	Inspector->HighlightPropertyUntilClick(*Entries[RowIndex].View, *PropertyPath, bExpand);
	OutRow = Entries[RowIndex].Entry.Row;
	return true;
}

int32 UChaosVDScriptingLibrary::FindDetailsRowIndex(TConstArrayView<FString> Paths, const FString& Property)
{
	if (Property.IsEmpty())
	{
		return INDEX_NONE;
	}

	const FString Suffix = TEXT(".") + Property;
	int32 BestIndex = INDEX_NONE;
	for (int32 Index = 0; Index < Paths.Num(); ++Index)
	{
		const FString& Path = Paths[Index];
		const bool bMatches = Path.Equals(Property, ESearchCase::IgnoreCase) || Path.EndsWith(Suffix, ESearchCase::IgnoreCase);
		if (bMatches && (BestIndex == INDEX_NONE || Path.Len() < Paths[BestIndex].Len()))
		{
			BestIndex = Index;
		}
	}
	return BestIndex;
}

bool UChaosVDScriptingLibrary::SetSolverTrackVisible(int32 SolverId, bool bVisible)
{
	const TSharedPtr<SChaosVDMainTab> MainTab = Chaos::VisualDebugger::Scripting::FindMainTab();
	if (!MainTab.IsValid())
	{
		return false;
	}

	const TSharedPtr<FChaosVDPlaybackController>& Controller = MainTab->GetChaosVDEngineInstance()->GetPlaybackController();
	if (!Controller.IsValid() || !Controller->GetTrackInfo(EChaosVDTrackType::Solver, SolverId).IsValid())
	{
		return false;
	}
	Controller->UpdateTrackVisibility(EChaosVDTrackType::Solver, SolverId, bVisible);
	return true;
}

bool UChaosVDScriptingLibrary::SetViewportCamera(const FVector& Location, const FVector& LookAt)
{
	const FVector Direction = LookAt - Location;
	const TSharedPtr<FChaosVDPlaybackViewportClient> Client = Chaos::VisualDebugger::Scripting::FindViewportClient();
	if (!Client.IsValid() || Direction.IsNearlyZero())
	{
		return false;
	}
	Client->SetViewLocation(Location);
	Client->SetViewRotation(Direction.Rotation());
	Client->Invalidate();
	return true;
}

bool UChaosVDScriptingLibrary::GetViewportCamera(FVector& OutLocation, FRotator& OutRotation)
{
	const TSharedPtr<FChaosVDPlaybackViewportClient> Client = Chaos::VisualDebugger::Scripting::FindViewportClient();
	if (!Client.IsValid())
	{
		return false;
	}
	OutLocation = Client->GetViewLocation();
	OutRotation = Client->GetViewRotation();
	return true;
}

bool UChaosVDScriptingLibrary::SetFollowSelectedObject(bool bFollow)
{
	const TSharedPtr<FChaosVDPlaybackViewportClient> Client = Chaos::VisualDebugger::Scripting::FindViewportClient();
	if (!Client.IsValid())
	{
		return false;
	}
	if (Client->IsAutoTrackingSelectedObject() != bFollow)
	{
		Client->ToggleObjectTrackingIfSelected();
	}
	return Client->IsAutoTrackingSelectedObject() == bFollow;
}

bool UChaosVDScriptingLibrary::IsFollowingSelectedObject()
{
	const TSharedPtr<FChaosVDPlaybackViewportClient> Client = Chaos::VisualDebugger::Scripting::FindViewportClient();
	return Client.IsValid() && Client->IsAutoTrackingSelectedObject();
}

bool UChaosVDScriptingLibrary::SetAllowTranslucentSelection(bool bAllow)
{
	const TSharedPtr<FChaosVDPlaybackViewportClient> Client = Chaos::VisualDebugger::Scripting::FindViewportClient();
	if (!Client.IsValid())
	{
		return false;
	}
	if (Client->GetCanSelectTranslucentGeometry() != bAllow)
	{
		Client->ToggleCanSelectTranslucentGeometry();
	}
	return true;
}

bool UChaosVDScriptingLibrary::IsTranslucentSelectionAllowed()
{
	const TSharedPtr<FChaosVDPlaybackViewportClient> Client = Chaos::VisualDebugger::Scripting::FindViewportClient();
	return Client.IsValid() && Client->GetCanSelectTranslucentGeometry();
}

bool UChaosVDScriptingLibrary::SetPlaybackFrameRateOverride(bool bEnabled, int32 TargetFrameRate)
{
	const TSharedPtr<SChaosVDPlaybackViewport> Viewport = Chaos::VisualDebugger::Scripting::FindPlaybackViewport();
	if (!Viewport.IsValid())
	{
		return false;
	}
	if (TargetFrameRate > 0)
	{
		Viewport->SetCurrentTargetFrameRateOverride(TargetFrameRate);
	}
	if (Viewport->IsUsingFrameRateOverride() != bEnabled)
	{
		Viewport->ToggleUseFrameRateOverride();
	}
	return true;
}

bool UChaosVDScriptingLibrary::IsPlaybackFrameRateOverridden()
{
	const TSharedPtr<SChaosVDPlaybackViewport> Viewport = Chaos::VisualDebugger::Scripting::FindPlaybackViewport();
	return Viewport.IsValid() && Viewport->IsUsingFrameRateOverride();
}

int32 UChaosVDScriptingLibrary::GetPlaybackFrameRateOverride()
{
	const TSharedPtr<SChaosVDPlaybackViewport> Viewport = Chaos::VisualDebugger::Scripting::FindPlaybackViewport();
	return Viewport.IsValid() ? Viewport->GetCurrentTargetFrameRateOverride() : 0;
}

bool UChaosVDScriptingLibrary::SetViewportShowFlag(const FString& FlagName, bool bEnabled)
{
	const TSharedPtr<FChaosVDPlaybackViewportClient> Client = Chaos::VisualDebugger::Scripting::FindViewportClient();
	const int32 FlagIndex = FEngineShowFlags::FindIndexByName(*FlagName);
	if (!Client.IsValid() || FlagIndex == INDEX_NONE)
	{
		return false;
	}
	Client->EngineShowFlags.SetSingleFlag(FlagIndex, bEnabled);
	Client->Invalidate();
	return true;
}

bool UChaosVDScriptingLibrary::IsViewportShowFlagEnabled(const FString& FlagName)
{
	const TSharedPtr<FChaosVDPlaybackViewportClient> Client = Chaos::VisualDebugger::Scripting::FindViewportClient();
	const int32 FlagIndex = FEngineShowFlags::FindIndexByName(*FlagName);
	return Client.IsValid() && FlagIndex != INDEX_NONE && Client->EngineShowFlags.GetSingleFlag(FlagIndex);
}
