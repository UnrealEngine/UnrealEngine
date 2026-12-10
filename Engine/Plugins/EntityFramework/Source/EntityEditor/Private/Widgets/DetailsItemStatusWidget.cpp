// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DetailsItemStatusWidget.h"

#include "Components/HorizontalBox.h"
#include "SSimpleComboButton.h"
#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "Overrides/PropertyStateChangeMonitor.h"
#include "SceneGraphEditorUtil.h"
#include "StateFilterChain.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "UObject/InstanceDataObjectUtils.h"
#include "UObject/OverridableManager.h"
#include "VerseVM/VVMNames.h"
#include "Widgets/Images/SImage.h"

#define LOCTEXT_NAMESPACE "DetailsItemStatusWidget"

namespace DetailsItemStatusWidget::Private
{	
	// This is broken out to an explicit struct instead of a bound lambda since it is bound to a slate attribute
	// that is used to determine if the widget needs to be repainted.
	// Should show up with more readable debug symbols than a lambda
	// NOTE: The performance could be improved if the WatchHandle could kick the slate widget to invalidate
	// so price is not paid in the slate Prepass
	struct ChangeIdGetter
	{
		const UE::Editor::DataStorage::ICoreProvider* DataStorage;
		UE::Editor::DataStorage::RowHandle Row;
		uint64 operator()() const
		{
			if (const FPropertyState_ChangeId* Column = DataStorage->GetColumn<FPropertyState_ChangeId>(Row))
			{
				return Column->ChangeId;
			}
			return uint64(0);
		}
	};
}

SLATE_IMPLEMENT_WIDGET(SDetailsItemStatusWidget)

void SDetailsItemStatusWidget::PrivateRegisterAttributes(FSlateAttributeInitializer& AttributeInitializer)
{
	// If the Data's ChangeId changes, refresh the child SImage to reflect the new style.
	SLATE_ADD_MEMBER_ATTRIBUTE_DEFINITION(AttributeInitializer, ChangeId, EInvalidateWidgetReason::None)
		.OnValueChanged(FSlateAttributeDescriptor::FAttributeValueChangedDelegate::CreateLambda([](SWidget& Widget)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(ChangeIdChanged)
			SDetailsItemStatusWidget* StatusWidget = static_cast<SDetailsItemStatusWidget*>(&Widget);

			// OnValueChanged runs while the attribute list is locked. Refreshing the SImage inline can
			// touch that locked list, so defer it to a one-shot timer that runs after the lock is released.
			// The IsValid check avoids stacking a new timer each time ChangeId changes.
			if (!StatusWidget->RefreshTimerHandle.IsValid())
			{
				StatusWidget->RefreshTimerHandle = StatusWidget->RegisterActiveTimer(0.0f,
					FWidgetActiveTimerDelegate::CreateSP(StatusWidget, &SDetailsItemStatusWidget::HandleRefreshTimer));
			}
		}));
}


SDetailsItemStatusWidget::SDetailsItemStatusWidget()
	: WidgetStyle(nullptr)
	, ChangeId(*this)
	, DefaultWidgetStyle(nullptr)
{
	SetCanTick(false);
}

SDetailsItemStatusWidget::~SDetailsItemStatusWidget()
{
	// Explicitly destroy the watch token to unregister it
	// Not required - but explicit makes it obvious where this occurs
	WatchToken = FPropertyStateChangeMonitor::FWatchToken();
};

void SDetailsItemStatusWidget::Construct(
	const FArguments& InArgs,
	const FDetailsItemStatusWidgetStyle& DefaultStyle,
	FPropertyStateChangeMonitor::FWatchToken&& InWatchToken,
	const FOnGetContent& InOnGetMenuContent)
{
	OnGetMenuContent = InOnGetMenuContent;
	WatchToken = MoveTemp(InWatchToken);
	DefaultWidgetStyle = &DefaultStyle;
	WidgetStyle = &DefaultStyle;

	LookupStyle = InArgs._LookupStyle;

	using namespace UE::Editor::DataStorage;
	const ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);

	if (WatchToken.GetWatchType() != FPropertyStateChangeMonitor::EWatchType::Invalid && DataStorage && DataStorage->IsRowAvailable(WatchToken.GetRow()))
	{
		using DelegateType = decltype(ChangeId)::FGetter;
		ChangeId.Bind(*this, DelegateType::CreateLambda(DetailsItemStatusWidget::Private::ChangeIdGetter
			{
				.DataStorage = DataStorage,
				.Row = WatchToken.GetRow()
			}));
	}

	ChildSlot
	[
		SAssignNew(Image, SImage)
	];

	RefreshImageState();
}

FReply SDetailsItemStatusWidget::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	return FReply::Handled();
}

void SDetailsItemStatusWidget::OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	SCompoundWidget::OnMouseEnter(MyGeometry, MouseEvent);

	RefreshImageState();
}

void SDetailsItemStatusWidget::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	SCompoundWidget::OnMouseLeave(MouseEvent);

	RefreshImageState();
}

FReply SDetailsItemStatusWidget::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}
	return HandleClick();
}

FReply SDetailsItemStatusWidget::HandleClick()
{
	// Create the overrides menu at the cursor location
	if (OnGetMenuContent.IsBound())
	{
		FSlateApplication::Get().PushMenu(
			SharedThis(this),
			FWidgetPath(),
			OnGetMenuContent.Execute(),
			FSlateApplication::Get().GetCursorPos(),
			FPopupTransitionEffect(FPopupTransitionEffect::TypeInPopup));
		return FReply::Handled();
	}
	
	return FReply::Unhandled();
}

EActiveTimerReturnType SDetailsItemStatusWidget::HandleRefreshTimer(double InCurrentTime, float InDeltaTime)
{
	RefreshTimerHandle.Reset();
	RefreshImageState();
	return EActiveTimerReturnType::Stop;
}

void SDetailsItemStatusWidget::RefreshImageState()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SDetailsItemStatusWidget::RefreshImageState);

	// Figure out what type of Icon we need
	const FDetailsItemStatusWidgetStyle* Style = nullptr;
	if (LookupStyle.IsBound())
	{
		Style = LookupStyle.Execute(WatchToken);
	}

	WidgetStyle = Style ? Style : DefaultWidgetStyle;

	if (IsHovered())
	{
		Image->SetImage(WidgetStyle->HoveredIcon);
		Image->SetColorAndOpacity(WidgetStyle->HoveredColor);
	}
	else
	{
		Image->SetImage(WidgetStyle->Icon);
		Image->SetColorAndOpacity(WidgetStyle->Color);
	}

	Image->SetToolTipText(DetailsItemStatusWidget::Private::GetTooltip(*WidgetStyle, WatchToken));
}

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
		bool bTypeCannotBeCreated = false;
		bool bHasIncompleteValue = false;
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
		TOptional<bool> bTypeCannotBeCreated;
		TOptional<bool> bHasIncompleteValue;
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
		bMatches = bMatches && (Filter.bTypeCannotBeCreated.IsSet() ? (State.bTypeCannotBeCreated == *Filter.bTypeCannotBeCreated) : true);
		bMatches = bMatches && (Filter.bHasIncompleteValue.IsSet() ? (State.bHasIncompleteValue == *Filter.bHasIncompleteValue) : true);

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
				{ // Placeholder - highest precedence: always alert when the value is a placeholder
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
				{ // Incomplete value: an object (e.g. one "+" just created) has a required field that isn't set and can't be edited
					.Filter = {
						.bHasIncompleteValue = true
					},
					.Result = {
						.Icon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideAlert")),
						.HoveredIcon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideAlert.Hovered")),
						.Tooltip = LOCTEXT("IncompleteValueToolTip",
							"This value can't be completed in the editor: {Field} isn't set and can't be edited.\n"
							"Replace it with an existing value or remove it."),
						.Color = FStyleColors::Error,
						.SlateIcon = FSlateIcon(FAppStyle::Get().GetStyleSetName(), "DetailsView.OverrideAlert"),
						.bTooltipNamesFields = true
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
				{ // uninitialized, and no class the property accepts can be created in the editor
					.Filter = {
						.bHasDefaultableValue = false,
						.bHasValueSet = false,
						.bTypeCannotBeCreated = true
					},
					.Result = {
						.Icon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideAlert")),
						.HoveredIcon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideAlert.Hovered")),
						.Tooltip = LOCTEXT("UncreatableTypeUninitialized",
							"This property needs a value.\n"
							"{Type} can't be created in the editor because {Field} has no default and isn't @editable.\n"
							"Pick an existing value, or change the Verse code."),
						.Color = FStyleColors::Error,
						.SlateIcon = FSlateIcon(FAppStyle::Get().GetStyleSetName(), "DetailsView.OverrideAlert"),
						.bTooltipNamesFields = true
					}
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

	const FDetailsItemStatusWidgetStyle* MatchObjectState(const FPropertyStateChangeMonitor::FWatchToken& Token)
	{
		using namespace UE::Editor::DataStorage;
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
		using namespace UE::Editor::DataStorage;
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
				State.bTypeCannotBeCreated = StateColumn->UncreatableType != nullptr;
				State.bHasIncompleteValue = !StateColumn->IncompleteValueProperty.IsNone();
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

	FText GetTooltip(const FDetailsItemStatusWidgetStyle& Style, const FPropertyStateChangeMonitor::FWatchToken& Token)
	{
		if (!Style.bTooltipNamesFields)
		{
			return Style.Tooltip;
		}

		using namespace UE::Editor::DataStorage;
		const ICoreProvider* DataStorage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
		const FPropertyState_PropertyState* StateColumn = DataStorage ? DataStorage->GetColumn<FPropertyState_PropertyState>(Token.GetRow()) : nullptr;
		if (!StateColumn)
		{
			return Style.Tooltip;
		}

		const auto ToVerseName = [](FName Name)
		{
			return Name.IsNone() ? LOCTEXT("UnknownFieldName", "a field") : FText::FromString(Verse::Names::UEPropToVerseName(Name));
		};

		// An incomplete value names a field of the value; an uncreatable type names the field that blocks the type
		const FName Field = StateColumn->IncompleteValueProperty.IsNone() ? StateColumn->UncreatableTypeBlockingProperty : StateColumn->IncompleteValueProperty;

		FFormatNamedArguments Args;
		Args.Add(TEXT("Type"), UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(StateColumn->UncreatableType));
		Args.Add(TEXT("Field"), ToVerseName(Field));
		return FText::Format(Style.Tooltip, Args);
	}
}

#undef LOCTEXT_NAMESPACE