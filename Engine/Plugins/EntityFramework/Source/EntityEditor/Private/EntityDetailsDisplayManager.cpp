//  Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityDetailsDisplayManager.h"

#include "CardLayoutCvar.h"
#include "Components/AssetComponentHelpers.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "EntityEditorModule.h"
#include "EntityOwnedComponentClassFilter.h"
#include "Editor/PropertyEditor/Private/SDetailsView.h"
#include "Framework/Application/SlateApplication.h"
#include "SceneGraphEditorUtil.h"
#include "ScopedTransaction.h"
#include "SDropTarget.h"
#include "Modules/ModuleManager.h"
#include "Widgets/DetailsItemStatusWidgetBuilder.h"
#include "Widgets/SVerseAssetComponentCombo.h"

#define LOCTEXT_NAMESPACE "EntityDetailsDisplayManager"

static TAutoConsoleVariable<bool> CVarEnableCardLayout(
	TEXT("EnityEditor.DetailsPanel.DetailsPanelEnableCardLayout"),
	true,
	TEXT("Enable the card layout for details panel for entities."));


FEntityDetailsDisplayManager::~FEntityDetailsDisplayManager()
{
	ComponentMap.Empty();
}

bool FEntityDetailsDisplayManager::ShouldHideComponentEditor()
{
	return bIsDisplayingEntity && !GetForceShowSubObjectEditor();
}

bool FEntityDetailsDisplayManager::ShouldShowCategoryMenu()
{
	return false;
}

void FEntityDetailsDisplayManager::SetIsDisplayingEntity( bool bInIsDisplayingEntity )
{
	if (bInIsDisplayingEntity)
	{
		FCoreUObjectDelegates::OnObjectPropertyChanged.AddSPLambda(this, [this](UObject* ObjectBeingModified, FPropertyChangedEvent& PropertyChangedEvent)
			{
				OnObjectPropertyChanged(ObjectBeingModified, PropertyChangedEvent);
			});
	}
	else
	{
		FCoreUObjectDelegates::OnObjectPropertyChanged.RemoveAll(this);
	}
	bIsDisplayingEntity = bInIsDisplayingEntity;
}

void FEntityDetailsDisplayManager::RemoveComponent(const verse::component* InComponent)
{
	if (Entity.IsValid())
	{
		const FName ComponentName = InComponent->GetFName();
		if (const TWeakObjectPtr<verse::component>* ComponentWeakPtr = ComponentMap.Find(ComponentName))
		{
			if (ComponentWeakPtr->IsValid())
			{
				TNotNull<verse::component*> Component = ComponentWeakPtr->Get();
				const FScopedTransaction Transaction(LOCTEXT("RemoveComponent", "Remove Component"));
	
				ComponentMap.Remove(ComponentName);
				OwnedComponentClasses.Remove(Component->GetClass());
				UE::SceneGraphAPI::DestroyComponent(Component->GetEntityChecked(), Component);
				UpdateView();
				OnComponentListModified.Broadcast(this);
			}
		}
	}
}

void FEntityDetailsDisplayManager::ReplaceComponent(TNotNull<const verse::component*> InTargetComponent, const TSubclassOf<verse::component> InNewComponentClass)
{
	if (Entity.IsValid())
	{
		const FName ComponentName = InTargetComponent->GetFName();
		if (const TWeakObjectPtr<verse::component>* ComponentWeakPtr = ComponentMap.Find(ComponentName))
		{
			if (ComponentWeakPtr->IsValid())
			{
				TNotNull<verse::component*> Component = ComponentWeakPtr->Get();
				const FScopedTransaction Transaction(LOCTEXT("ReplaceComponent", "Replace component"));

				ComponentMap.Remove(ComponentName);
				OwnedComponentClasses.Remove(Component->GetClass());
				UE::SceneGraphAPI::DestroyComponent(Component->GetEntityChecked(), Component);

				verse::component* AddedComponent = UE::SceneGraphAPI::CreateComponent(Entity.Get(), InNewComponentClass);
				if (AddedComponent != nullptr)
				{
					AddComponentToDisplay(AddedComponent);
				}

				UpdateView();
				OnComponentListModified.Broadcast(this);
			}
		}
	}
}

TSharedPtr<SWidget> FEntityDetailsDisplayManager::GetCategoryMenu(FName InCategoryName)
{
	return nullptr;
}

const FDetailsViewStyleKey& FEntityDetailsDisplayManager::GetDetailsViewStyleKey() const
{
	if ( CVarEnableCardLayout.GetValueOnAnyThread() )
	{
		// if this is an entity, use card type, else use whatever is the default style
		return bIsDisplayingEntity ? FDetailsViewStyleKeys::Card() : SDetailsView::GetPrimaryDetailsViewStyleKey();
	}
	return SDetailsView::GetPrimaryDetailsViewStyleKey();
}

void FEntityDetailsDisplayManager::AddComponentToDisplay(verse::component* Component)
{
	if ( Component )
	{
		ComponentMap.Emplace( Component->GetName(), Component);
		OwnedComponentClasses.Emplace(Component->GetClass());
		OnComponentListModified.Broadcast(this);
	}
}

void FEntityDetailsDisplayManager::AddComponentToEntityAndDisplay(const TSubclassOf<verse::component> InNewComponentClass)
{
	if (Entity.IsValid())
	{
		const FScopedTransaction Transaction(LOCTEXT("AddComponentTransaction", "Add component to entity"));

		verse::component* AddedComponent = UE::SceneGraphAPI::CreateComponent(Entity.Get(), InNewComponentClass);
		if (AddedComponent != nullptr)
		{
			AddComponentToDisplay(AddedComponent);
		}

		UpdateView();
		OnComponentListModified.Broadcast(this);
	}
}

void FEntityDetailsDisplayManager::SetEntity(verse::entity* InEntity)
{
	Entity = InEntity;
	ComponentMap.Empty();
	if (!OwnedComponentClasses.IsEmpty())
	{
		OwnedComponentClasses.Empty();
		OnComponentListModified.Broadcast(this);
	}
}
 

bool FEntityDetailsDisplayManager::ShowEmptyCategoryIfRootUObjectHasNoPropertyData(UObject* InNode) const
{
	if (UE::Editor::SceneGraph::IsCardlayoutEnabled())
	{
		// Card layout needs to generate an empty category node to serve as a visual stand-in for a component
		// Without card layout, the component tree directly displays the component nodes
		return InNode && ComponentMap.Find( InNode->GetFName() );
	}

	return false;
}

bool FEntityDetailsDisplayManager::CanConstructPropertyUpdatedWidgetBuilder() const
{
	return bIsDisplayingEntity;
}

TSharedPtr<FPropertyUpdatedWidgetBuilder> FEntityDetailsDisplayManager::ConstructPropertyUpdatedWidgetBuilder(const FConstructPropertyUpdatedWidgetBuilderArgs& Args)
{
	TSharedPtr<FDetailsItemStatusWidgetBuilder> OverridesComboButtonBuilder;
	if (bIsDisplayingEntity)
	{
		if (Args.InvalidateCachedState.IsBound())
		{
			InvalidateCachedState = Args.InvalidateCachedState;
		}

		OverridesComboButtonBuilder = ConstructOverrideWidgetBuilder( Args );
	}
	return OverridesComboButtonBuilder;
}

namespace EntityDetailsDisplayManager::Private
{
	bool bCVarLegacyTrimPropertyPathImplementation = false;
	FAutoConsoleVariableRef CVarTrimPropertyPath(
		TEXT("EntityDetailsDisplayManager.LegacyTrimPropertyPathImplementation"),
		bCVarLegacyTrimPropertyPathImplementation,
		TEXT(""));
}

// Trims the top part of the given property path to make it relative to the provided class
static TSharedRef<FPropertyPath> TrimPropertyPathRelativeTo(TSharedRef<FPropertyPath>& PropertyPath, UClass* Class)
{
	// Find nearest UObject 
	const int32 PathLength = PropertyPath->GetNumProperties();
	int32 TrimAt = -1;
	bool bFoundUObject = false;
	for (int32 Index = PathLength - 1; Index >= 0; --Index)
	{
		// Walk from leafmost-up looking for the first property whose owner is a UClass
		const FPropertyInfo& PropertyInfo = PropertyPath->GetPropertyInfo(Index);
		
		// Fallback for 38.10 just in case it needs to be disabled
		if (!EntityDetailsDisplayManager::Private::bCVarLegacyTrimPropertyPathImplementation)
		{
			UClass* OwnerClass = PropertyInfo.Property->GetOwnerClass();
			if (OwnerClass && Class->IsChildOf(OwnerClass))
			{
				// Keep walking up until we find a property that is not owned
				// by the object's class
				bFoundUObject = true;
				continue;
			}

			if (bFoundUObject)
			{
				// Stop walking
				TrimAt = Index;
				break;
			}
		}
		else
		{
			if (PropertyInfo.Property->Owner.IsUObject())
			{
				UObject* OwnerObject = PropertyInfo.Property->Owner.ToUObject();
				UClass* OwnerClass = Cast<UClass>(OwnerObject);
				if (!bFoundUObject)
				{								
					if (OwnerClass && Class->IsChildOf(OwnerClass))
					{
						// Keep walking up until we find a property that is not owned
						// by the object's class
						bFoundUObject = true;
					}
				}
				else
				{
					if (OwnerClass && !Class->IsChildOf(OwnerClass))
					{
						// Stop walking
						TrimAt = Index;
						break;
					}
				}
			}
		}
		
	}
	TSharedRef<FPropertyPath> Trimmed = PropertyPath->TrimRoot(TrimAt + 1);
	return Trimmed;
};

TSharedRef<SWidget> FEntityDetailsDisplayManager::ConstructDetailTreeOverlay()
{
	return SNew(SDropTarget)
		.bOnlyRecognizeOnDragEnter(false)
		.Visibility(this, &FEntityDetailsDisplayManager::GetDetailTreeOverlayVisibility)
		.OnAllowDrop(this, &FEntityDetailsDisplayManager::DetailTreeAllowDrop)
		.OnDragEnter(this, &FEntityDetailsDisplayManager::DetailTreeDragEnter)
		.OnDropped(this, &FEntityDetailsDisplayManager::DetailTreeDropped);
}

void FEntityDetailsDisplayManager::OnNewAssetComponentTypeSelected(const verse::component& TargetComponent, const TSubclassOf<verse::component> NewAssetComponentType)
{
	ReplaceComponent(&TargetComponent, NewAssetComponentType);
}

TSharedPtr<FDetailsItemStatusWidgetBuilder> FEntityDetailsDisplayManager::ConstructOverrideWidgetBuilder( const FConstructPropertyUpdatedWidgetBuilderArgs& Args )
{
	// if we are displaying an entity, create the overrides widget
	if ( bIsDisplayingEntity )
	{
		const bool bIsCategoryUpdateWidget = Args.PropertyPath == nullptr;
		
		TWeakObjectPtr<UObject> Object = Args.Objects && !Args.Objects->IsEmpty() ? Args.Objects->operator[](0) : nullptr;
		if ( Object.IsValid() )
		{
			FPropertyStateChangeMonitor& Watcher = FModuleManager::Get().GetModuleChecked<FEntityEditorModule>(TEXT("EntityEditor")).GetPropertyStateChangeWatcher();
			TSharedRef<FDetailsItemStatusWidgetBuilder> OverridesComboButtonBuilder = MakeShared<FDetailsItemStatusWidgetBuilder>(SharedThis(this), Object, Watcher);

			TSharedPtr<FPropertyPath> PropertyPath = Args.PropertyPath;
			if (PropertyPath != nullptr)
			{
				TSharedRef<FPropertyPath> SharedRef = Args.PropertyPath.ToSharedRef();
				TSharedRef<FPropertyPath> Trimmed = TrimPropertyPathRelativeTo(SharedRef, Object->GetClass());
				if (!Trimmed->IsValid())
				{
					// Don't create a builder - the property path is used for most operations tied to the property
					// Since trimming failed - the caller passed in invalid values.
					return nullptr;
				}
				else
				{
					PropertyPath = Trimmed;
				}
				
				OverridesComboButtonBuilder->SetPropertyPath(PropertyPath.ToSharedRef());
			}
			
			// TODO This is a shared ptr because it holds state that allows the menu items to be executed.
			TSharedPtr<FOverridesMenuBuilder> BuilderThing = MakeShared<FOverridesMenuBuilder>(bIsCategoryUpdateWidget, Object, SharedThis(this)).ToSharedPtr();
			BuilderThing->Set_ResetToDefault( Args.ResetToDefaultAction );
			if (PropertyPath != nullptr)
			{
				BuilderThing->SetPropertyPath(PropertyPath.ToSharedRef());
			}
			
			OverridesComboButtonBuilder
				->Set_OnGetContent(FOnGetContent::CreateLambda([BuilderThing]
					{						
						const TSharedPtr<SWidget> Menu = BuilderThing->GenerateWidget();
						return Menu.IsValid() ? Menu.ToSharedRef() : SNullWidget::NullWidget;
					}));

			if (verse::component* ComponentPtr = Cast<verse::component>(Object))
			{
				if (PropertyPath == nullptr && (FAssetComponentHelpers::IsAssetComponent(ComponentPtr) || FAssetComponentHelpers::IsAssetComponentBaseClass(ComponentPtr->GetClass())))
				{
					OverridesComboButtonBuilder->Set_OnGetAdditionalStatusWidgets(FDetailsItemStatusWidgetBuilder::FOnGetWidget::CreateLambda([ComponentPtr, this]
					{
						return 
							SNew(SBox)
							.Padding(2)
							[
								SNew(SVerseAssetComponentCombo, ComponentPtr)
								.OnNewAssetComponentTypeSelected(this, &FEntityDetailsDisplayManager::OnNewAssetComponentTypeSelected)
							];
					}));
				}
			}
			
			return OverridesComboButtonBuilder;
		}
	}
	// else return nullptr and use the usual reset to default button
	return nullptr;
}

void FEntityDetailsDisplayManager::OnObjectPropertyChanged(UObject* ObjectBeingModified, FPropertyChangedEvent& PropertyChangedEvent)
{
	if (!ObjectBeingModified
		|| !bIsDisplayingEntity
		|| !PropertyChangedEvent.Property
		|| !InvalidateCachedState.IsBound())
	{
		return;
	}

	InvalidateCachedState.Execute();
}

TWeakObjectPtr<verse::component> FEntityDetailsDisplayManager::GetComponent(const FName ComponentName)
{
	if ( const TWeakObjectPtr<verse::component>* OverridableObjectPtr = ComponentMap.Find( ComponentName ) )
	{
		return  *OverridableObjectPtr;
	}
	
	return nullptr;
}

EVisibility FEntityDetailsDisplayManager::GetDetailTreeOverlayVisibility() const
{
	if (bIsDisplayingEntity)
	{
		if (FSlateApplication::Get().IsDragDropping())
		{
			return EVisibility::Visible;
		}
		else
		{
			return EVisibility::HitTestInvisible;
		}
	}
	return EVisibility::Hidden;
}

bool FEntityDetailsDisplayManager::DetailTreeAllowDrop(TSharedPtr<FDragDropOperation> InDragOperation) const
{
	if (InDragOperation->IsOfType<FAssetDragDropOp>() == false)
	{
		return false;
	}

	TSharedPtr<FAssetDragDropOp> AssetDragOperation = StaticCastSharedPtr<FAssetDragDropOp>(InDragOperation);
	if (AssetDragOperation->GetAssets().Num() != 1)
	{
		return false;
	}

	const FAssetData& AssetData = AssetDragOperation->GetAssets()[0];
	return FAssetComponentHelpers::IsAssetComponentAssetClassPath(AssetData.AssetClassPath);
}

void FEntityDetailsDisplayManager::DetailTreeDragEnter(const FDragDropEvent& InDragEvent) const
{
	TSharedPtr<FAssetDragDropOp> AssetDragOperation = InDragEvent.GetOperationAs<FAssetDragDropOp>();
	if (AssetDragOperation.IsValid() == false || AssetDragOperation->GetAssets().Num() != 1)
	{
		return;
	}

	const FAssetData& AssetData = AssetDragOperation->GetAssets()[0];
	if (FAssetComponentHelpers::IsAssetComponentAssetClassPath(AssetData.AssetClassPath) == false)
	{
		return;
	}

	TSubclassOf<verse::component> AssetComponentBaseClass = FAssetComponentHelpers::GetAssetComponentBaseClassForAssetClassPath(AssetData.AssetClassPath);
	if (AssetComponentBaseClass == nullptr)
	{
		return;
	}

	TSubclassOf<verse::component> AssetComponentClass = FAssetComponentHelpers::FindAssetComponentChildClassForAssetData(AssetData);
	if (AssetComponentClass.Get() != nullptr)
	{
		verse::component* TargetComponent = Entity->GetComponentByType(AssetComponentBaseClass);

		FEntityOwnedComponentClassFilter ClassFilter =
			TargetComponent != nullptr ? FEntityOwnedComponentClassFilter(TargetComponent) : FEntityOwnedComponentClassFilter(Entity.Get());
		FText FailureReason;
		if (!ClassFilter.IsClassAllowed(AssetComponentClass, &FailureReason))
		{
			AssetDragOperation->SetToolTip(FailureReason, FAppStyle::Get().GetBrush("Icons.ErrorWithColor"));
		}
		else if (TargetComponent != nullptr)
		{
			AssetDragOperation->SetToolTip(FText::Format(LOCTEXT("DragReplaceToolTipFormat", "Replace the {0} on this entity."), UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(AssetComponentBaseClass)), FAppStyle::Get().GetBrush("Icons.Convert"));
		}
		else
		{
			AssetDragOperation->SetToolTip(FText::Format(LOCTEXT("DragAddToolTipFormat", "Add a {0} to this entity."), UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(AssetComponentBaseClass)), FAppStyle::Get().GetBrush("Icons.Plus"));
		}
	}
	else
	{
		AssetDragOperation->SetToolTip(FText::Format(LOCTEXT("DragNotFoundToolTipFormat", "A component of type {0} for asset {1} could not be found. \nConsider Building Verse and attempting the operation again."),
			UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(AssetComponentBaseClass), FText::FromName(AssetData.AssetName)), FAppStyle::Get().GetBrush("Icons.ErrorWithColor"));
	}
}

FReply FEntityDetailsDisplayManager::DetailTreeDropped(const FGeometry& InGeometry, const FDragDropEvent& InDropEvent)
{
	TSharedPtr<FAssetDragDropOp> AssetDragOperation = InDropEvent.GetOperationAs<FAssetDragDropOp>();
	if (AssetDragOperation.IsValid() == false || AssetDragOperation->GetAssets().Num() != 1)
	{
		return FReply::Unhandled();
	}

	const FAssetData& AssetData = AssetDragOperation->GetAssets()[0];
	if (FAssetComponentHelpers::IsAssetComponentAssetClassPath(AssetData.AssetClassPath) == false)
	{
		return FReply::Unhandled();
	}

	TSubclassOf<verse::component> AssetComponentBaseClass = FAssetComponentHelpers::GetAssetComponentBaseClassForAssetClassPath(AssetData.AssetClassPath);
	if (AssetComponentBaseClass == nullptr)
	{
		return FReply::Unhandled();
	}

	TSubclassOf<verse::component> AssetComponentClass = FAssetComponentHelpers::FindAssetComponentChildClassForAssetData(AssetData);
	if (AssetComponentClass.Get() != nullptr)
	{
		verse::component* TargetComponent = Entity->GetComponentByType(AssetComponentBaseClass);

		FEntityOwnedComponentClassFilter ClassFilter =
			TargetComponent != nullptr ? FEntityOwnedComponentClassFilter(TargetComponent) : FEntityOwnedComponentClassFilter(Entity.Get());
		if (!ClassFilter.IsClassAllowed(AssetComponentClass))
		{
			return FReply::Unhandled();
		}
		else if (TargetComponent != nullptr)
		{
			ReplaceComponent(TargetComponent, AssetComponentClass);
			return FReply::Handled();
		}
		else
		{
			AddComponentToEntityAndDisplay(AssetComponentClass);
			return FReply::Handled();
		}
	}
	return FReply::Unhandled();
}

#undef LOCTEXT_NAMESPACE
