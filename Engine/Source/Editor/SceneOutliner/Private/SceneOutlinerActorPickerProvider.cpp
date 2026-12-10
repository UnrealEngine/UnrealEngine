// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SceneOutlinerActorPickerProvider.h"

#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"

#include "SceneOutlinerModule.h"
#include "SceneOutlinerPublicTypes.h"
#include "SceneOutlinerFilters.h"
#include "ActorTreeItem.h"
#include "ComponentTreeItem.h"
#include "ISceneOutliner.h"

namespace SceneOutlinerActorPickerProvider
{
	// Matches the historical PropertyEditorAssetConstants::SceneOutlinerWindowSize.
	static const FVector2D ActorPickerWindowSize(350.0f, 300.0f);
}

TSharedRef<SWidget> FSceneOutlinerActorPickerProvider::CreateActorPickerTree(
	AActor* CurrentActor,
	bool bAllowPickingLevelInstanceContent,
	bool bShowTransient,
	FOnShouldFilterActor ActorFilter,
	FOnActorSelected OnActorSelected) const
{
	FSceneOutlinerModule& SceneOutlinerModule = FModuleManager::Get().LoadModuleChecked<FSceneOutlinerModule>(TEXT("SceneOutliner"));

	FSceneOutlinerInitializationOptions InitOptions;
	InitOptions.Filters->AddFilterPredicate<FActorTreeItem>(FActorTreeItem::FFilterPredicate::CreateLambda([ActorFilter](const AActor* Actor)
	{
		return !ActorFilter.IsBound() || ActorFilter.Execute(Actor);
	}));
	InitOptions.bFocusSearchBoxWhenOpened = true;
	InitOptions.bShowTransient = bShowTransient;

	InitOptions.ColumnMap.Add(FSceneOutlinerBuiltInColumnTypes::Label(), FSceneOutlinerColumnInfo(ESceneOutlinerColumnVisibility::Visible, 0));
	InitOptions.ColumnMap.Add(FSceneOutlinerBuiltInColumnTypes::ActorInfo(), FSceneOutlinerColumnInfo(ESceneOutlinerColumnVisibility::Visible, 10));

	TSharedRef<ISceneOutliner> SceneOutliner = SceneOutlinerModule.CreateActorPicker(
		InitOptions,
		FOnActorPicked::CreateLambda([OnActorSelected](AActor* InActor)
		{
			OnActorSelected.ExecuteIfBound(InActor);
		}),
		nullptr,
		!bAllowPickingLevelInstanceContent);

	if (CurrentActor)
	{
		SceneOutliner->SetSelection([CurrentActor](ISceneOutlinerTreeItem& Item)
		{
			if (const FActorTreeItem* ActorItem = Item.CastTo<FActorTreeItem>())
			{
				return ActorItem->Actor == CurrentActor;
			}

			return false;
		});

		SceneOutliner->FrameSelectedItems();
	}

	return SNew(SBox)
		.WidthOverride(static_cast<float>(SceneOutlinerActorPickerProvider::ActorPickerWindowSize.X))
		.HeightOverride(static_cast<float>(SceneOutlinerActorPickerProvider::ActorPickerWindowSize.Y))
		[
			MoveTemp(SceneOutliner)
		];
}

TSharedRef<SWidget> FSceneOutlinerActorPickerProvider::CreateComponentPickerTree(
	UWorld* PickerWorld,
	bool bShowTransient,
	FOnShouldFilterActor ActorFilter,
	FOnShouldFilterComponent ComponentFilter,
	FOnComponentSelected OnComponentSelected) const
{
	FSceneOutlinerModule& SceneOutlinerModule = FModuleManager::Get().LoadModuleChecked<FSceneOutlinerModule>(TEXT("SceneOutliner"));

	FSceneOutlinerInitializationOptions InitOptions;
	InitOptions.bFocusSearchBoxWhenOpened = true;
	InitOptions.bShowTransient = bShowTransient;

	struct FPickerFilter : public FSceneOutlinerFilter
	{
		FPickerFilter(const FOnShouldFilterActor& InActorFilter, const FOnShouldFilterComponent& InComponentFilter)
			: FSceneOutlinerFilter(FSceneOutlinerFilter::EDefaultBehaviour::Fail)
			, ActorFilter(InActorFilter)
			, ComponentFilter(InComponentFilter)
		{}

		virtual bool PassesFilter(const ISceneOutlinerTreeItem& InItem) const override
		{
			if (const FActorTreeItem* ActorItem = InItem.CastTo<FActorTreeItem>())
			{
				return ActorItem->IsValid() && (!ActorFilter.IsBound() || ActorFilter.Execute(ActorItem->Actor.Get()));
			}
			else if (const FComponentTreeItem* ComponentItem = InItem.CastTo<FComponentTreeItem>())
			{
				return ComponentItem->IsValid() && (!ComponentFilter.IsBound() || ComponentFilter.Execute(ComponentItem->Component.Get()));
			}

			return DefaultBehaviour == FSceneOutlinerFilter::EDefaultBehaviour::Pass;
		}

		virtual bool GetInteractiveState(const ISceneOutlinerTreeItem& InItem) const override
		{
			// All components which pass the filter are interactive
			if (const FComponentTreeItem* ComponentItem = InItem.CastTo<FComponentTreeItem>())
			{
				return true;
			}
			return DefaultBehaviour == FSceneOutlinerFilter::EDefaultBehaviour::Pass;
		}

		FOnShouldFilterActor ActorFilter;
		FOnShouldFilterComponent ComponentFilter;
	};

	TSharedRef<FSceneOutlinerFilter> Filter = MakeShared<FPickerFilter>(ActorFilter, ComponentFilter);
	InitOptions.Filters->Add(Filter);

	InitOptions.ColumnMap.Add(FSceneOutlinerBuiltInColumnTypes::Label(), FSceneOutlinerColumnInfo(ESceneOutlinerColumnVisibility::Visible, 0));

	return SNew(SBox)
		.WidthOverride(static_cast<float>(SceneOutlinerActorPickerProvider::ActorPickerWindowSize.X))
		.HeightOverride(static_cast<float>(SceneOutlinerActorPickerProvider::ActorPickerWindowSize.Y))
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Menu.Background"))
			[
				SceneOutlinerModule.CreateComponentPicker(
					InitOptions,
					FOnComponentPicked::CreateLambda([OnComponentSelected](UActorComponent* Component)
					{
						OnComponentSelected.ExecuteIfBound(Component);
					}),
					PickerWorld)
			]
		];
}

TSharedRef<SWidget> FSceneOutlinerActorPickerProvider::CreateActorPickerPopup(
	FOnShouldFilterActor ActorFilter,
	FOnActorSelected OnActorSelected) const
{
	FSceneOutlinerModule& SceneOutlinerModule = FModuleManager::Get().LoadModuleChecked<FSceneOutlinerModule>(TEXT("SceneOutliner"));

	FSceneOutlinerInitializationOptions InitOptions;
	if (ActorFilter.IsBound())
	{
		InitOptions.Filters->AddFilterPredicate<FActorTreeItem>(FActorTreeItem::FFilterPredicate::CreateLambda([ActorFilter](const AActor* Actor)
		{
			return ActorFilter.Execute(Actor);
		}));
	}

	return SNew(SBox)
		.HeightOverride(300.0f)
		.WidthOverride(300.0f)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Menu.Background"))
			[
				SceneOutlinerModule.CreateActorPicker(
					InitOptions,
					FOnActorPicked::CreateLambda([OnActorSelected](AActor* InActor)
					{
						OnActorSelected.ExecuteIfBound(InActor);
					}))
			]
		];
}
