// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FeatureSpaceLayout.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace UE::Editor::DataStorage::FeatureOrchestrator::SpaceLayout
{

namespace Private
{
	// The names FLayout's JSON form gives the tab states.
	const TCHAR* OpenedTabString = TEXT("OpenedTab");
	const TCHAR* ClosedTabString = TEXT("ClosedTab");
	const TCHAR* SidebarTabString = TEXT("SidebarTab");

	ETabState::Type StateFromString(const FString& State)
	{
		if (State == OpenedTabString)
		{
			return ETabState::OpenedTab;
		}
		if (State == ClosedTabString)
		{
			return ETabState::ClosedTab;
		}
		if (State == SidebarTabString)
		{
			return ETabState::SidebarTab;
		}
		return ETabState::InvalidTab;
	}

	const TCHAR* StringFromState(ETabState::Type State)
	{
		switch (State)
		{
		case ETabState::OpenedTab:
			return OpenedTabString;
		case ETabState::ClosedTab:
			return ClosedTabString;
		case ETabState::SidebarTab:
			return SidebarTabString;
		default:
			return TEXT("InvalidTab");
		}
	}

	bool IsOpen(ETabState::Type State)
	{
		return State == ETabState::OpenedTab || State == ETabState::SidebarTab;
	}

	void CollectTabStates(const TSharedRef<FTabManager::FLayoutNode>& Node, TMap<FName, ETabState::Type>& OutStates)
	{
		if (const TSharedPtr<FTabManager::FStack> Stack = Node->AsStack())
		{
			for (const FTabManager::FTab& Tab : Stack->GetTabs())
			{
				OutStates.FindOrAdd(Tab.TabId.TabType, Tab.TabState);
			}
		}
		else if (const TSharedPtr<FTabManager::FSplitter> Splitter = Node->AsSplitter())
		{
			for (const TSharedRef<FTabManager::FLayoutNode>& Child : Splitter->GetChildNodes())
			{
				CollectTabStates(Child, OutStates);
			}
		}
	}

	/** Visits the tabs of a layout node's JSON form, wherever they are below it. */
	void RewriteTabStates(const TSharedPtr<FJsonObject>& Node, TFunctionRef<ETabState::Type(FName, ETabState::Type)> GetState)
	{
		if (!Node.IsValid())
		{
			return;
		}

		const TArray<TSharedPtr<FJsonValue>>* Tabs = nullptr;
		if (Node->TryGetArrayField(TEXT("Tabs"), Tabs))
		{
			for (const TSharedPtr<FJsonValue>& TabValue : *Tabs)
			{
				const TSharedPtr<FJsonObject>* Tab = nullptr;
				FString TabId;
				if (TabValue.IsValid() && TabValue->TryGetObject(Tab) && (*Tab)->TryGetStringField(TEXT("TabId"), TabId))
				{
					const ETabState::Type State = StateFromString((*Tab)->GetStringField(TEXT("TabState")));
					(*Tab)->SetStringField(TEXT("TabState"), StringFromState(GetState(FName(*TabId), State)));
				}
			}
		}

		for (const TCHAR* ChildrenField : { TEXT("Areas"), TEXT("Nodes") })
		{
			const TArray<TSharedPtr<FJsonValue>>* Children = nullptr;
			if (Node->TryGetArrayField(ChildrenField, Children))
			{
				for (const TSharedPtr<FJsonValue>& Child : *Children)
				{
					const TSharedPtr<FJsonObject>* ChildObject = nullptr;
					if (Child.IsValid() && Child->TryGetObject(ChildObject))
					{
						RewriteTabStates(*ChildObject, GetState);
					}
				}
			}
		}
	}
}

TMap<FName, ETabState::Type> GetTabStates(const FTabManager::FLayout& Layout)
{
	TMap<FName, ETabState::Type> States;
	for (const TSharedRef<FTabManager::FArea>& Area : Layout.GetAreas())
	{
		Private::CollectTabStates(Area, States);
	}
	return States;
}

bool IsAvailable(const FFeatureSpaceDefinition& Space, const TSet<FName>& RegisteredTabs)
{
	if (!Space.Layout.IsValid())
	{
		return false;
	}

	for (const TPair<FName, ETabState::Type>& Tab : GetTabStates(*Space.Layout))
	{
		if (Private::IsOpen(Tab.Value)
			&& !Space.OptionalTabs.Contains(Tab.Key)
			&& !Space.ContextualTabs.Contains(Tab.Key)
			&& !RegisteredTabs.Contains(Tab.Key))
		{
			return false;
		}
	}
	return true;
}

TSharedRef<FTabManager::FLayout> WithTabStates(const FTabManager::FLayout& Layout, TFunctionRef<ETabState::Type(FName TabId, ETabState::Type State)> GetState)
{
	const TSharedRef<FJsonObject> Json = Layout.ToJson();
	Private::RewriteTabStates(Json, GetState);

	const TSharedPtr<FTabManager::FLayout> Copy = FTabManager::FLayout::NewFromJson(Json);
	return Copy.IsValid() ? Copy.ToSharedRef() : FTabManager::NewLayout(Layout.GetLayoutName());
}

TSharedRef<FTabManager::FLayout> MakeAppliedLayout(const FFeatureSpaceDefinition& Space, const TSet<FName>& RegisteredTabs)
{
	if (!Space.Layout.IsValid())
	{
		return FTabManager::NewLayout("FeatureSpaceLayout");
	}

	// Spawning a tab nothing registered would show an error in its place, so it waits there closed.
	return WithTabStates(*Space.Layout, [&Space, &RegisteredTabs](FName TabId, ETabState::Type State)
	{
		const bool bOpenable = RegisteredTabs.Contains(TabId) && !Space.ContextualTabs.Contains(TabId);
		return Private::IsOpen(State) && !bOpenable ? ETabState::ClosedTab : State;
	});
}

TSharedRef<FTabManager::FLayout> MakeUpdatedLayout(const FTabManager::FLayout& Live, const FFeatureSpaceDefinition& Space, const TSet<FName>& RegisteredTabs)
{
	const TMap<FName, ETabState::Type> SpaceStates = Space.Layout.IsValid() ? GetTabStates(*Space.Layout) : TMap<FName, ETabState::Type>();

	return WithTabStates(Live, [&Space, &RegisteredTabs, &SpaceStates](FName TabId, ETabState::Type State)
	{
		if (!RegisteredTabs.Contains(TabId) || Space.ContextualTabs.Contains(TabId))
		{
			if (const ETabState::Type* SpaceState = SpaceStates.Find(TabId))
			{
				return *SpaceState;
			}
		}
		return State;
	});
}

TSet<FName> GetRequiredTabs(const FFeatureSpaceDefinition& Space)
{
	TSet<FName> Required;
	if (Space.Layout.IsValid())
	{
		for (const TPair<FName, ETabState::Type>& Tab : GetTabStates(*Space.Layout))
		{
			if (Private::IsOpen(Tab.Value) && !Space.OptionalTabs.Contains(Tab.Key) && !Space.ContextualTabs.Contains(Tab.Key))
			{
				Required.Add(Tab.Key);
			}
		}
	}
	return Required;
}

TSet<FName> MakeSavedOptionalTabs(const FTabManager::FLayout& Saved, const FFeatureSpaceDefinition& SavedOver)
{
	const TSet<FName> Required = GetRequiredTabs(SavedOver);

	TSet<FName> Optional;
	for (const TPair<FName, ETabState::Type>& Tab : GetTabStates(Saved))
	{
		if (Private::IsOpen(Tab.Value) && !Required.Contains(Tab.Key) && !SavedOver.ContextualTabs.Contains(Tab.Key))
		{
			Optional.Add(Tab.Key);
		}
	}
	return Optional;
}

bool HasSameLayout(const FFeatureSpaceDefinition& A, const FFeatureSpaceDefinition& B)
{
	if (A.Layout.IsValid() != B.Layout.IsValid())
	{
		return false;
	}

	return A.OptionalTabs.Num() == B.OptionalTabs.Num() && A.OptionalTabs.Includes(B.OptionalTabs)
		&& A.ContextualTabs.Num() == B.ContextualTabs.Num() && A.ContextualTabs.Includes(B.ContextualTabs)
		&& (!A.Layout.IsValid() || A.Layout->ToString() == B.Layout->ToString());
}

}
