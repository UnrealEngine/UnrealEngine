// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "K2Node_ExecuteSubsonicEventCustomization.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Framework/Application/SlateApplication.h"
#include "GraphActionNode.h"
#include "IDetailPropertyRow.h"
#include "K2Node_ExecuteSubsonicEvent.h"
#include "PropertyHandle.h"
#include "SGraphActionMenu.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "K2Node_ExecuteSubsonicEventCustomization"


namespace UE::Subsonic::Editor
{
	namespace ExecuteSubsonicEventCustomizationPrivate
	{
		// Schema action backing one row of the Event picker menu. PerformAction is a no-op -- selection
		// routes through SGraphActionMenu::OnActionSelected.
		struct FSelectSubsonicEventAction : public FEdGraphSchemaAction
		{
			static FName StaticGetTypeId()
			{
				static const FName Type("FSelectSubsonicEventAction");
				return Type;
			}

			FName EventName;

			FSelectSubsonicEventAction() = default;

			FSelectSubsonicEventAction(FText InCategory, FText InMenuDesc, FText InToolTip, int32 InGrouping, FName InEventName)
				: FEdGraphSchemaAction(MoveTemp(InCategory), MoveTemp(InMenuDesc), MoveTemp(InToolTip), InGrouping)
				, EventName(InEventName)
			{
			}

			virtual FName GetTypeId() const override { return StaticGetTypeId(); }

			virtual UEdGraphNode* PerformAction(UEdGraph* /*ParentGraph*/, TArray<UEdGraphPin*>& /*FromPins*/, const FVector2f& /*Location*/, bool /*bSelectNewNode*/) override
			{
				return nullptr;
			}

			virtual UEdGraphNode* PerformAction(UEdGraph* /*ParentGraph*/, UEdGraphPin* /*FromPin*/, const FVector2f& /*Location*/, bool /*bSelectNewNode*/) override
			{
				return nullptr;
			}
		};
	} // namespace ExecuteSubsonicEventCustomizationPrivate

	void FK2Node_ExecuteSubsonicEventCustomization::AddParameterSourceRows(IDetailLayoutBuilder& DetailBuilder, IDetailCategoryBuilder& Category)
	{
		SelectedEventPropertyHandle = DetailBuilder.GetProperty(
			GET_MEMBER_NAME_CHECKED(UK2Node_ExecuteSubsonicEvent, SelectedEvent));

		// The default Name editor is a free-form text box; swap in an SComboButton-driven picker
		// filtered to events defined on the bound Interface Collection.
		Category.AddProperty(SelectedEventPropertyHandle.ToSharedRef())
			.Visibility(TAttribute<EVisibility>::CreateSP(this, &FK2Node_ExecuteSubsonicEventCustomization::GetParameterRowVisibility))
			.CustomWidget()
			.NameContent()
			[
				SelectedEventPropertyHandle->CreatePropertyNameWidget()
			]
			.ValueContent()
			.MinDesiredWidth(220.f)
			[
				SNew(SComboButton)
				.ToolTipText(LOCTEXT("EventPickerTooltip", "Pick an event defined on the bound Interface Collection."))
				.OnGetMenuContent(this, &FK2Node_ExecuteSubsonicEventCustomization::BuildEventSelectorMenu)
				.ButtonContent()
				[
					SNew(STextBlock)
					.Text(TAttribute<FText>::CreateSP(this, &FK2Node_ExecuteSubsonicEventCustomization::GetSelectedEventText))
					.Font(IDetailLayoutBuilder::GetDetailFont())
				]
			];
	}

	TSharedRef<SWidget> FK2Node_ExecuteSubsonicEventCustomization::BuildEventSelectorMenu()
	{
		return SNew(SBox)
			.WidthOverride(280.f)
			.HeightOverride(360.f)
			[
				SNew(SGraphActionMenu)
				.AutoExpandActionMenu(true)
				.OnActionSelected(SGraphActionMenu::FOnActionSelected::CreateSP(this, &FK2Node_ExecuteSubsonicEventCustomization::OnEventActionSelected))
				.OnCollectAllActions(SGraphActionMenu::FOnCollectAllActions::CreateSP(this, &FK2Node_ExecuteSubsonicEventCustomization::CollectEventActions))
				.OnCreateWidgetForAction(SGraphActionMenu::FOnCreateWidgetForAction::CreateSP(this, &FK2Node_ExecuteSubsonicEventCustomization::CreateEventMenuRow))
			];
	}

	void FK2Node_ExecuteSubsonicEventCustomization::CollectEventActions(FGraphActionListBuilderBase& OutBuilder)
	{
		using namespace ExecuteSubsonicEventCustomizationPrivate;

		const UK2Node_ExecuteSubsonicEvent* Node = GetExecuteNode();
		if (!Node)
		{
			return;
		}

		for (const FSubsonicEventSignature& EventSig : Node->GetResolvedEvents())
		{
			const FText MenuDesc = FText::FromName(EventSig.DisplayName);
			const FText ToolTip = FText::Format(
				LOCTEXT("EventActionTooltipFmt", "Select event '{0}'."),
				FText::FromName(EventSig.EventName));

			TSharedPtr<FSelectSubsonicEventAction> Action = MakeShared<FSelectSubsonicEventAction>(
				/*Category*/ FText::GetEmpty(),
				/*MenuDesc*/ MenuDesc,
				/*ToolTip*/  ToolTip,
				/*Grouping*/ 0,
				EventSig.EventName);

			OutBuilder.AddAction(StaticCastSharedPtr<FEdGraphSchemaAction>(Action));
		}
	}

	TSharedRef<SWidget> FK2Node_ExecuteSubsonicEventCustomization::CreateEventMenuRow(FCreateWidgetForActionData* const InActionData)
	{
		check(InActionData);
		const TSharedPtr<FEdGraphSchemaAction>& Action = InActionData->Action;

		return SNew(SHorizontalBox)
			.ToolTipText(Action.IsValid() ? Action->GetTooltipDescription() : FText::GetEmpty())
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Action.IsValid() ? Action->GetMenuDescription() : FText::GetEmpty())
				.HighlightText(InActionData->HighlightText)
			];
	}

	const UK2Node_ExecuteSubsonicEvent* FK2Node_ExecuteSubsonicEventCustomization::GetExecuteNode() const
	{
		return Cast<UK2Node_ExecuteSubsonicEvent>(NodeWeak.Get());
	}

	FText FK2Node_ExecuteSubsonicEventCustomization::GetSelectedEventText() const
	{
#if WITH_EDITORONLY_DATA
		if (const UK2Node_ExecuteSubsonicEvent* Node = GetExecuteNode())
		{
			if (!Node->SelectedEvent.IsNone())
			{
				return FText::FromName(Node->SelectedEvent);
			}
		}
#endif // WITH_EDITORONLY_DATA

		return LOCTEXT("EventPickerEmpty", "Select Event...");
	}

	TSharedRef<IDetailCustomization> FK2Node_ExecuteSubsonicEventCustomization::MakeInstance()
	{
		return MakeShared<FK2Node_ExecuteSubsonicEventCustomization>();
	}

	void FK2Node_ExecuteSubsonicEventCustomization::OnEventActionSelected(const TArray<TSharedPtr<FEdGraphSchemaAction>>& SelectedActions, ESelectInfo::Type SelectionType)
	{
		using namespace ExecuteSubsonicEventCustomizationPrivate;

		if (SelectionType != ESelectInfo::OnMouseClick && SelectionType != ESelectInfo::OnKeyPress)
		{
			return;
		}

		for (const TSharedPtr<FEdGraphSchemaAction>& Action : SelectedActions)
		{
			if (!Action.IsValid() || Action->GetTypeId() != FSelectSubsonicEventAction::StaticGetTypeId())
			{
				continue;
			}
			const FSelectSubsonicEventAction& SelectAction = *static_cast<FSelectSubsonicEventAction*>(Action.Get());

			if (SelectedEventPropertyHandle.IsValid())
			{
				// Route the new name through the property handle so undo/redo records the change and
				// PostEditChangeProperty fires.
				SelectedEventPropertyHandle->SetValueFromFormattedString(SelectAction.EventName.ToString());
			}
			break;
		}

		FSlateApplication::Get().DismissAllMenus();
		RequestForceRefresh();
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
