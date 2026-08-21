//  Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/DetailsItemStatusWidgetBuilder.h"

#include "DetailsDisplayManager.h"
#include "DetailsItemStatusWidget.h"
#include "SSimpleComboButton.h"
#include "StateFilterChain.h"
#include "Styling/SlateBrush.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Framework/MetaData/DriverMetaData.h"
#include "UObject/InstanceDataObjectUtils.h"
#include "Widgets/Layout/SBox.h"
#include "Textures/SlateIcon.h"


#define LOCTEXT_NAMESPACE "DetailsItemStatusWidget"

namespace DetailsItemStatusWidget::Private
{
	static TAutoConsoleVariable<bool> CVarShowUndeterminedPropertyState(
		TEXT("SceneGraph.Debug.ShowUndeterminedPropertyState"),
		false,
		TEXT("Debug setting to show ? icon in details panel when property state has not yet been deteremined\n"),
		ECVF_Default);
	
	struct PropertyState
	{
		EOverriddenState OverriddenPropertyState;
		EPropertyVerseState VerseState;
		bool bInherited;
		bool bOverrideEnabled;
		bool bHasDefaultableValue;
		bool bHasValueSet;
		bool bStateDetermined = false;
		bool bIsPlaceholder = false;
	};

	struct PropertyStateFilter
	{
		using StateType = PropertyState;

		/**
		 * Match Attributes
		 * Unset TOptional = matches all
		 */
		TOptional<EOverriddenState> OverriddenPropertyState;
		TOptional<EPropertyVerseState> VerseState;
		TOptional<bool> bInherited;
		TOptional<bool> bOverrideEnabled;
		TOptional<bool> bHasDefaultableValue;
		TOptional<bool> bHasValueSet;
		TOptional<bool> bStateDetermined;
		TOptional<bool> bIsPlaceholder;
	};

	static bool MatchFilter(const PropertyState& State, const PropertyStateFilter& Filter)
	{
		bool bMatches = true;

		bMatches = bMatches && (Filter.bStateDetermined.IsSet() ? (State.bStateDetermined == *Filter.bStateDetermined) : true);
		bMatches = bMatches && (Filter.OverriddenPropertyState.IsSet() ? (State.OverriddenPropertyState == *Filter.OverriddenPropertyState) : true);
		bMatches = bMatches && (Filter.bInherited.IsSet() ? (State.bInherited == *Filter.bInherited) : true);
		bMatches = bMatches && (Filter.bOverrideEnabled.IsSet() ? (State.bOverrideEnabled == *Filter.bOverrideEnabled) : true);
		bMatches = bMatches && (Filter.bHasDefaultableValue.IsSet() ? (State.bHasDefaultableValue == *Filter.bHasDefaultableValue) : true);
		bMatches = bMatches && (Filter.bHasValueSet.IsSet() ? (State.bHasValueSet == *Filter.bHasValueSet) : true);
		bMatches = bMatches && (Filter.VerseState.IsSet() ? (State.VerseState == *Filter.VerseState) : true);
		bMatches = bMatches && (Filter.bIsPlaceholder.IsSet() ? (State.bIsPlaceholder == *Filter.bIsPlaceholder) : true);

		return bMatches;
	}
	
	struct ObjectState
	{
		EOverriddenState OverriddenState;
		bool bNeedsIDOFixup;
		bool bHasPlaceholder;
	};

	struct ObjectStateFilter
	{
		using StateType = ObjectState;

		/**
		 * Match Attributes
		 * Unset TOptional = matches all
		 */
		
		TOptional<EOverriddenState> OverriddenState;
		TOptional<bool> bNeedsIDOFixup;
		TOptional<bool> bHasPlaceholder;
	};

	static bool MatchFilter(const ObjectState& State, const ObjectStateFilter& Filter)
	{
		bool bMatches = true;

		bMatches = bMatches && (Filter.OverriddenState.IsSet() ? (State.OverriddenState == *Filter.OverriddenState) : true);
		bMatches = bMatches && (Filter.bNeedsIDOFixup.IsSet() ? (State.bNeedsIDOFixup == *Filter.bNeedsIDOFixup) : true);
		bMatches = bMatches && (Filter.bHasPlaceholder.IsSet() ? (State.bHasPlaceholder == *Filter.bHasPlaceholder) : true);

		return bMatches;
	}

	using ObjectToStyleMapType = TStateFilterChain<ObjectStateFilter, FDetailsItemStatusWidgetStyle>;
	using PropertyToStyleMapType = TStateFilterChain<PropertyStateFilter, FDetailsItemStatusWidgetStyle>;

	const FDetailsItemStatusWidgetStyle* GetDefaultStyle()
	{
		static FDetailsItemStatusWidgetStyle DefaultStyle
		{
			.Icon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideNone")),
			.HoveredIcon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideNone.Hovered")),
			.Tooltip = LOCTEXT("NoOverrideToolTip", "No override."),
		};
		return &DefaultStyle;
	}
	
	static const PropertyToStyleMapType* GetPropertyToStyleMap()
	{
		static PropertyToStyleMapType Map(
			{
				.Icon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideNone")),
				.HoveredIcon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideNone.Hovered")),
				.Tooltip = LOCTEXT("NoOverridePropertyToolTip", "No override."),
				.SlateIcon = FSlateIcon(FAppStyle::Get().GetStyleSetName(), "DetailsView.OverrideNone")
			},
			{
				{ // Placeholder — highest precedence: always alert when the value is a placeholder
					.Filter = {
						.bIsPlaceholder = true
					},
					.Result = {
						.Icon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideAlert")),
						.HoveredIcon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideAlert.Hovered")),
						.Tooltip = LOCTEXT("IsPlaceholderToolTip",
							"An error was encountered while loading this subobject and a placeholder was provided instead.\n"
							"This is likely due to a Verse compilation error or a renamed Verse class.\n"
							"To fix this, you can fix your Verse code and/or rename the Verse class back to the original name."),
						.Color = FStyleColors::Error,
						.SlateIcon = FSlateIcon(FAppStyle::Get().GetStyleSetName(), "DetailsView.OverrideAlert")
					},
				},
				{ // Undetermined state debug icon
					.Filter = {
						.bStateDetermined = false
					},
					.Result = {
						.Icon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideUndetermined")),
						.HoveredIcon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideUndetermined")),
						.Tooltip = LOCTEXT("UndeterminedPropertyToolTip", "State has not yet been determined"),
						.SlateIcon = FSlateIcon(FAppStyle::Get().GetStyleSetName(), "DetailsView.OverrideUndetermined")
					},
				},
				{ // Disabled Overrides
					.Filter = {
						.OverriddenPropertyState = TOptional<EOverriddenState>(),
						.bInherited = TOptional<bool>(),
						.bOverrideEnabled = false
					},
					.Result = {
						.Icon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideNone")),
						.HoveredIcon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideNone.Hovered")),
						.Tooltip = LOCTEXT("NoOverridePropertyToolTip", "No override."),
						.SlateIcon = FSlateIcon(FAppStyle::Get().GetStyleSetName(), "DetailsView.OverrideNone")
					},
				},
				{ // uninitialized
					.Filter = {
						.bHasDefaultableValue = false,
						.bHasValueSet = false
					},
					.Result = {
						.Icon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideAlert")),
						.HoveredIcon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideAlert.Hovered")),
						.Tooltip = LOCTEXT("NonConcreteUninitialized", "This property needs a value.\nYou won't be able to test or publish until you set one."),
						.Color = FStyleColors::Error,
						.SlateIcon = FSlateIcon(FAppStyle::Get().GetStyleSetName(), "DetailsView.OverrideAlert")
					}
				},
				{ // Inherited
					.Filter = {
						.OverriddenPropertyState = EOverriddenState::AllOverridden,
						.bInherited = true,
						.bOverrideEnabled = true
					},
					.Result = {
						.Icon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideInherited")),
						.HoveredIcon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideInherited.Hovered")),
						.Tooltip = LOCTEXT("InheritedPropertyToolTip", "This property's parent component has been overridden."),
						.HoveredColor = FColor::White,
						.SlateIcon = FSlateIcon(FAppStyle::Get().GetStyleSetName(), "DetailsView.OverrideInherited")
					}
				},
				{ // Here
					.Filter = {
						.OverriddenPropertyState = EOverriddenState::AllOverridden,
						.bInherited = TOptional<bool>(),
						.bOverrideEnabled = true
					},
					.Result = {
						.Icon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideHere")),
						.HoveredIcon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideHere.Hovered")),
						.Tooltip = LOCTEXT("HerePropertyToolTip", "This property has been overridden."),
						.HoveredColor = FColor::White,
						.SlateIcon = FSlateIcon(FAppStyle::Get().GetStyleSetName(), "DetailsView.OverrideHere")
					}
				},
				{ // Inside
					.Filter = {
						.OverriddenPropertyState = EOverriddenState::HasOverrides,
						.bInherited = TOptional<bool>(),
						.bOverrideEnabled = true
					},
					.Result = {
						.Icon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideInside")),
						.HoveredIcon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideInside.Hovered")),
						.Tooltip = LOCTEXT("InsidePropertyToolTip", "At least one of this property's values has been overridden."),
						.HoveredColor = FColor::White,
						.SlateIcon = FSlateIcon(FAppStyle::Get().GetStyleSetName(), "DetailsView.OverrideInside")
					}
				}
			});
		return &Map;
	}

	static const ObjectToStyleMapType* GetObjectToStyleMap()
	{
		static ObjectToStyleMapType Map(
			{
				.Icon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideNone")),
				.HoveredIcon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideNone.Hovered")),
				.Tooltip = LOCTEXT("AddedCategoryToolTip", "No override."),
			},
			{
				{
					.Filter = {
						.bHasPlaceholder = true
					},
					.Result = {
						.Icon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideAlert")),
						.HoveredIcon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideAlert.Hovered")),
						.Tooltip = LOCTEXT("HasPlaceholder",
							"An error was encountered while loading this component or one of its subobjects, and a placeholder was provided instead.\n"
							"This is likely due to a Verse compilation error, or a renamed Verse class.\n"
							"To fix this, you can fix your Verse code and/or rename the Verse class back to the original name."),
						.Color = FStyleColors::Error
					},
				},
				{
					.Filter = {
						.bNeedsIDOFixup = true
					},
					.Result = {
						.Icon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideAlert")),
						.HoveredIcon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideAlert.Hovered")),
						.Tooltip = LOCTEXT("NeedFixup", "This component has saved data that doesn't match its current properties.\nYou may re-add those properties to your verse code to recover the lost data."),
						.Color = FStyleColors::Warning
					},
				},
				{ // Here
					.Filter = {
						.OverriddenState = EOverriddenState::AllOverridden
					},
					.Result = {
						.Icon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideHere")),
						.HoveredIcon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideHere.Hovered")),
						.Tooltip = LOCTEXT("HerePropertyAllOverriddenToolTip", "This component has been overridden.")
					}
				},
				{ // Inside
					.Filter = {
						.OverriddenState = EOverriddenState::HasOverrides
					},
					.Result = {
						.Icon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideInside")),
						.HoveredIcon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideInside.Hovered")),
						.Tooltip = LOCTEXT("HerePropertyHasOverridesToolTip", "At least one of this component's properties has been overridden.")
					}
				},
				{ // Added
					.Filter = {
						.OverriddenState = EOverriddenState::Added
					},
					.Result = {
						.Icon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideAdded")),
						.HoveredIcon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideAdded.Hovered")),
						.Tooltip = LOCTEXT("HerePropertyAddedToolTip", "This component has been added.")
					}
				},
			}
		);
		return &Map;
	}
}

#undef LOCTEXT_NAMESPACE

FDetailsItemStatusWidgetBuilder::FDetailsItemStatusWidgetBuilder(
	const TSharedRef<FDetailsDisplayManager>& InDetailsDisplayManager,
	const TWeakObjectPtr<UObject>& InObject,
	FPropertyStateChangeMonitor& InWatcher)
	: FPropertyUpdatedWidgetBuilder()
	, DisplayManager(InDetailsDisplayManager)
	, Object(InObject)
	, Watcher(InWatcher)
{
}

FDetailsItemStatusWidgetBuilder& FDetailsItemStatusWidgetBuilder::Set_OnGetContent(FOnGetContent InOnGetContent)
{
	OnGetContent.Unbind();
	OnGetContent = InOnGetContent;
	return *this;
}

FDetailsItemStatusWidgetBuilder& FDetailsItemStatusWidgetBuilder::Set_OnGetAdditionalStatusWidgets(FOnGetWidget InOnGetAdditionalStatusWidgets)
{
	OnGetAdditionalStatusWidgets.Unbind();
	OnGetAdditionalStatusWidgets = InOnGetAdditionalStatusWidgets;
	return *this;
}

namespace DetailsItemStatusWidget::Private
{
	using namespace UE::Editor::DataStorage;
	const FDetailsItemStatusWidgetStyle* MatchObjectState(const FPropertyStateChangeMonitor::FWatchToken& Token)
	{
		const FDetailsItemStatusWidgetStyle* Style = nullptr;
		const ICoreProvider* DataStorage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (DataStorage)
		{
			const FPropertyState_ObjectState* StateColumn = DataStorage->GetColumn<FPropertyState_ObjectState>(Token.GetRow());
			if (StateColumn)
			{
				ObjectState State;
				State.OverriddenState = StateColumn->OverriddenState;
				State.bNeedsIDOFixup = StateColumn->bNeedsIDOFixup;
				State.bHasPlaceholder = StateColumn->bHasPlaceholder;

				Style = &GetObjectToStyleMap()->Match(State);
			}
		}
		return Style;
	}

	const FDetailsItemStatusWidgetStyle* MatchPropertyState(const FPropertyStateChangeMonitor::FWatchToken& Token)
	{
		const FDetailsItemStatusWidgetStyle* Style = nullptr;
		const ICoreProvider* DataStorage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (DataStorage)
		{
			const FPropertyState_PropertyState* StateColumn = DataStorage->GetColumn<FPropertyState_PropertyState>(Token.GetRow());
			if (StateColumn)
			{
				PropertyState State;
				State.OverriddenPropertyState = StateColumn->State;
				State.VerseState = UE::IsUninitializedAlertUIEnabled() ? StateColumn->VerseState : EPropertyVerseState::None;
				State.bInherited = StateColumn->bInherited;
				State.bOverrideEnabled = StateColumn->bOverrideEnabled;
				State.bHasDefaultableValue = StateColumn->bHasDefaultableValue;
				State.bHasValueSet = StateColumn->bHasValueSet;
				State.bIsPlaceholder = StateColumn->bIsPlaceholder;
				if (!CVarShowUndeterminedPropertyState.GetValueOnAnyThread())
				{
					State.bStateDetermined = true;
				}
				else
				{
					State.bStateDetermined = StateColumn->bStateDetermined;
				}
		
				Style = &GetPropertyToStyleMap()->Match(State);
			}
		}
		return Style;
	}
}

TSharedPtr<SWidget> FDetailsItemStatusWidgetBuilder::GenerateWidget()
{
	TSharedPtr<SWidget> StatusWidgets;
	
	if (Object.Get())
	{
		TSharedPtr<SBox> Box;
		TSharedPtr<SDetailsItemStatusWidget> Button;

		FPropertyStateChangeMonitor::FWatchToken WatchToken;
		if (PropertyPath)
		{
			WatchToken = Watcher.RegisterPropertyWatch(Object.Get(), PropertyPath.ToSharedRef());

			SAssignNew(Button, SDetailsItemStatusWidget, *DetailsItemStatusWidget::Private::GetDefaultStyle(), MoveTemp(WatchToken), OnGetContent)
				.LookupStyle_Static(&DetailsItemStatusWidget::Private::MatchPropertyState);
		}
		else
		{
			WatchToken = Watcher.RegisterObjectWatch(Object.Get());
			SAssignNew(Button, SDetailsItemStatusWidget, *DetailsItemStatusWidget::Private::GetDefaultStyle(), MoveTemp(WatchToken), OnGetContent)
				.LookupStyle_Static(&DetailsItemStatusWidget::Private::MatchObjectState);
		}

		auto GenerateStatusWidgetTagName = [](TNotNull<const UObject*> InObject, const FPropertyPath* PropertyChain)->FName
		{
			// TODO Only generate tags for widgets that are for components
			if (PropertyChain)
			{
				return NAME_None;
			}
			const FString& DisplayName = InObject->GetClass()->GetMetaData(TEXT("DisplayName"));
			if (DisplayName.IsEmpty())
			{
				return NAME_None;
			}
			TStringBuilder<256> Builder;
			Builder.Append(TEXT("DetailsView."));
			Builder.Append(DisplayName);
			Builder.Append(TEXT("."));

			Builder.Append(TEXT("StatusButton"));
			
			return FName(Builder.ToView());
		};
		FName StatusWidgetTagName = GenerateStatusWidgetTagName(Object.Get(), PropertyPath.Get());

		if (StatusWidgetTagName != NAME_None)
		{
			Button->AddMetadata(FDriverMetaData::Id(StatusWidgetTagName));
		}
		
		SAssignNew(Box, SBox)
			.WidthOverride(20.0f)
			.HeightOverride(20.0f)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center);
		Box->SetContent(Button.ToSharedRef());

		if (OnGetAdditionalStatusWidgets.IsBound())
		{
			StatusWidgets = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0, 0, 5, 0)
			[
				OnGetAdditionalStatusWidgets.Execute()
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				Box.ToSharedRef()
			];
		}
		else
		{
			StatusWidgets = Box;
		}
	}
	
	return StatusWidgets;
}

TSharedRef<SWidget> FDetailsItemStatusWidgetBuilder::operator*()
{
	return GenerateWidget().ToSharedRef();
}

FDetailsItemStatusWidgetBuilder::~FDetailsItemStatusWidgetBuilder()
{
	OnGetContent.Unbind();
}

void FDetailsItemStatusWidgetBuilder::SetPropertyPath(const TSharedRef<FPropertyPath>& InPropertyPath)
{
	PropertyPath = InPropertyPath;
	bIsCategory = false;
}