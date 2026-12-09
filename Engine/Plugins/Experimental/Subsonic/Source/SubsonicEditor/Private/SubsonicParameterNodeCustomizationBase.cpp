// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicParameterNodeCustomizationBase.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "EdGraphSchema_K2.h"
#include "Framework/Application/SlateApplication.h"
#include "GraphActionNode.h"
#include "IDetailPropertyRow.h"
#include "IPropertyUtilities.h"
#include "K2Node_SubsonicParameterNodeBase.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "SGraphActionMenu.h"
#include "Styling/AppStyle.h"
#include "SubsonicParameterPinDragDrop.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SubsonicParameterNodeCustomizationBase"


namespace UE::Subsonic::Editor
{
	namespace ParameterNodeCustomizationPrivate
	{
		// Schema action backing one row of the Add Parameter menu. Carries the parameter's pin type so
		// the row can render the matching colorized Blueprint type icon. PerformAction is a no-op --
		// selection routes through SGraphActionMenu::OnActionSelected.
		struct FAddSubsonicParameterPinAction : public FEdGraphSchemaAction
		{
			static FName StaticGetTypeId()
			{
				static const FName Type("FAddSubsonicParameterPinAction");
				return Type;
			}

			FName ParameterName;
			FName TypeId;
			FEdGraphPinType PinType;

			FAddSubsonicParameterPinAction() = default;

			FAddSubsonicParameterPinAction(FText InCategory, FText InMenuDesc, FText InToolTip, int32 InGrouping, FName InParameterName, FName InTypeId, FEdGraphPinType InPinType)
				: FEdGraphSchemaAction(MoveTemp(InCategory), MoveTemp(InMenuDesc), MoveTemp(InToolTip), InGrouping)
				, ParameterName(InParameterName)
				, TypeId(InTypeId)
				, PinType(MoveTemp(InPinType))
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
	} // namespace ParameterNodeCustomizationPrivate

	TSharedRef<SWidget> FSubsonicParameterNodeCustomizationBase::BuildAddParameterMenu()
	{
		return SNew(SBox)
			.WidthOverride(280.f)
			.HeightOverride(360.f)
			[
				SNew(SGraphActionMenu)
				.AutoExpandActionMenu(true)
				.OnActionSelected(SGraphActionMenu::FOnActionSelected::CreateSP(this, &FSubsonicParameterNodeCustomizationBase::OnAddParameterActionSelected))
				.OnCollectAllActions(SGraphActionMenu::FOnCollectAllActions::CreateSP(this, &FSubsonicParameterNodeCustomizationBase::CollectAddParameterActions))
				.OnCreateWidgetForAction(SGraphActionMenu::FOnCreateWidgetForAction::CreateSP(this, &FSubsonicParameterNodeCustomizationBase::CreateAddParameterMenuRow))
			];
	}

	void FSubsonicParameterNodeCustomizationBase::CollectAddParameterActions(FGraphActionListBuilderBase& OutBuilder)
	{
		using namespace ParameterNodeCustomizationPrivate;

		const UK2Node_SubsonicParameterNodeBase* Node = NodeWeak.Get();
		if (!Node)
		{
			return;
		}

		for (const FSubsonicParameterSignature& Sig : Node->GetSelectableParameterSignatures())
		{
			const FText MenuDesc = FText::FromName(Sig.Name);
			const FText TypeText = Sig.TypeId.IsNone() ? FText::GetEmpty() : FText::FromName(Sig.TypeId);
			const FText ToolTip = TypeText.IsEmpty()
				? FText::Format(LOCTEXT("AddParameterActionTooltipFmt", "Expose parameter '{0}' as a pin on this node."), MenuDesc)
				: FText::Format(LOCTEXT("AddParameterActionTooltipTypedFmt", "Expose parameter '{0}' ({1}) as a pin on this node."), MenuDesc, TypeText);

			TSharedPtr<FAddSubsonicParameterPinAction> Action = MakeShared<FAddSubsonicParameterPinAction>(
				/*Category*/ FText::GetEmpty(),
				/*MenuDesc*/ MenuDesc,
				/*ToolTip*/  ToolTip,
				/*Grouping*/ 0,
				Sig.Name,
				Sig.TypeId,
				Sig.PinType);

			OutBuilder.AddAction(StaticCastSharedPtr<FEdGraphSchemaAction>(Action));
		}
	}

	TSharedRef<SWidget> FSubsonicParameterNodeCustomizationBase::CreateAddParameterMenuRow(FCreateWidgetForActionData* const InActionData)
	{
		using namespace ParameterNodeCustomizationPrivate;

		check(InActionData);
		const TSharedPtr<FEdGraphSchemaAction>& Action = InActionData->Action;

		// The same brush + color pair FBlueprintEditor uses for variable rows, so the dropdown matches
		// the look of standard Blueprint type chips.
		const FSlateBrush* TypeIconBrush = nullptr;
		FSlateColor TypeIconColor = FSlateColor::UseForeground();
		if (Action.IsValid() && Action->GetTypeId() == FAddSubsonicParameterPinAction::StaticGetTypeId())
		{
			const FAddSubsonicParameterPinAction& Add = *static_cast<FAddSubsonicParameterPinAction*>(Action.Get());
			const UEdGraphSchema_K2* K2Schema = GetDefault<UEdGraphSchema_K2>();
			TypeIconBrush = FBlueprintEditorUtils::GetIconFromPin(Add.PinType);
			TypeIconColor = FSlateColor(K2Schema->GetPinTypeColor(Add.PinType));
		}

		return SNew(SHorizontalBox)
			.ToolTipText(Action.IsValid() ? Action->GetTooltipDescription() : FText::GetEmpty())
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0, 0, 6, 0)
			[
				SNew(SImage)
				.Visibility(TypeIconBrush ? EVisibility::Visible : EVisibility::Hidden)
				.Image(TypeIconBrush)
				.ColorAndOpacity(TypeIconColor)
				.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Action.IsValid() ? Action->GetMenuDescription() : FText::GetEmpty())
				.HighlightText(InActionData->HighlightText)
			];
	}

	void FSubsonicParameterNodeCustomizationBase::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
	{
		TArray<TWeakObjectPtr<UObject>> SelectedObjects;
		DetailBuilder.GetObjectsBeingCustomized(SelectedObjects);
		if (SelectedObjects.Num() == 1)
		{
			NodeWeak = Cast<UK2Node_SubsonicParameterNodeBase>(SelectedObjects[0].Get());
		}

		// Multi-select would mean the reset-to-default re-run wouldn't know which node to source from.
		// Fall back to the default behavior in that case by not installing the override.
		if (!NodeWeak.IsValid())
		{
			return;
		}

		PropertyUtilitiesWeak = DetailBuilder.GetPropertyUtilities();

		// The owning class is mandatory here: the layout builder's property map is keyed by the class
		// that declares each property, and it defaults to the class the customization is registered
		// for. Without it the lookup misses, the custom row is dropped, and the stock property row
		// renders in its place at the bottom of the category.
		const TSharedRef<IPropertyHandle> InterfaceCollectionHandle = DetailBuilder.GetProperty(
			GET_MEMBER_NAME_CHECKED(UK2Node_SubsonicParameterNodeBase, InterfaceCollection),
			UK2Node_SubsonicParameterNodeBase::StaticClass());

		// Picking a different Collection changes which parameter rows belong in the panel, and a plain
		// object-property edit does not rebuild the layout on its own.
		InterfaceCollectionHandle->SetOnPropertyValueChanged(
			FSimpleDelegate::CreateSP(this, &FSubsonicParameterNodeCustomizationBase::RequestForceRefresh));

		IDetailCategoryBuilder& Category = DetailBuilder.EditCategory(TEXT("Subsonic"));

		// Interface Collection row: the stock asset picker plus a Refresh button that re-derives the
		// Collection from the graph and re-syncs the node's pins with it.
		IDetailPropertyRow& InterfaceCollectionRow = Category.AddProperty(InterfaceCollectionHandle);
		InterfaceCollectionRow.OverrideResetToDefault(FResetToDefaultOverride::Create(
			FIsResetToDefaultVisible::CreateSP(this, &FSubsonicParameterNodeCustomizationBase::IsResetToDefaultVisible),
			FResetToDefaultHandler::CreateSP(this, &FSubsonicParameterNodeCustomizationBase::OnResetToDefault)));
		InterfaceCollectionRow.CustomWidget()
			.NameContent()
			[
				InterfaceCollectionHandle->CreatePropertyNameWidget()
			]
			.ValueContent()
			.MinDesiredWidth(250.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				.VAlign(VAlign_Center)
				[
					InterfaceCollectionHandle->CreatePropertyValueWidget()
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(4, 0, 0, 0)
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), TEXT("SimpleButton"))
					.ToolTipText(LOCTEXT("RefreshCollectionTooltip", "Derive and set the Interface Collection by tracing back from the Target pin, then sync this node's input pins against it."))
					.OnClicked(FOnClicked::CreateSP(this, &FSubsonicParameterNodeCustomizationBase::OnRefreshCollectionClicked))
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush(TEXT("Icons.Refresh")))
						.ColorAndOpacity(FSlateColor::UseForeground())
					]
				]
			];

		AddParameterSourceRows(DetailBuilder, Category);

		// Add / Add All row -- always above the active-pin rows. Hidden when no candidate parameters
		// remain, or when the node is in the unresolved layout.
		Category.AddCustomRow(LOCTEXT("AddParameterRowFilter", "Add Parameter Pin"))
			.Visibility(TAttribute<EVisibility>::CreateSP(this, &FSubsonicParameterNodeCustomizationBase::GetAddRowVisibility))
			.NameContent()
			[
				SNew(STextBlock)
				.Text(LOCTEXT("AddParameterRowName", "Add Parameter Pin"))
				.Font(IDetailLayoutBuilder::GetDetailFont())
			]
			.ValueContent()
			.MinDesiredWidth(220.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 0, 4, 0)
				[
					SNew(SComboButton)
					.ToolTipText(TAttribute<FText>::CreateSP(this, &FSubsonicParameterNodeCustomizationBase::GetAddParameterComboTooltip))
					.OnGetMenuContent(this, &FSubsonicParameterNodeCustomizationBase::BuildAddParameterMenu)
					.ButtonContent()
					[
						SNew(STextBlock)
						.Text(LOCTEXT("AddParameterComboLabel", "Add..."))
						.Font(IDetailLayoutBuilder::GetDetailFont())
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.ToolTipText(TAttribute<FText>::CreateSP(this, &FSubsonicParameterNodeCustomizationBase::GetAddAllTooltip))
					.OnClicked(FOnClicked::CreateSP(this, &FSubsonicParameterNodeCustomizationBase::OnAddAllParametersClicked))
					[
						SNew(STextBlock)
						.Text(LOCTEXT("AddAllLabel", "Add All"))
						.Font(IDetailLayoutBuilder::GetDetailFont())
					]
				]
			];

		// One row per currently-active parameter pin. Each row is both a drag source and drop target.
		// UseHandleWidget auto-renders the standard grip widget on the row's left edge -- same UX as
		// TArray UPROPERTY rows. The trash button stays on the right for removal.
		if (const UK2Node_SubsonicParameterNodeBase* Node = NodeWeak.Get())
		{
			for (const FName& ParamName : Node->ActiveParameterPinNames)
			{
				Category.AddCustomRow(FText::FromName(ParamName))
					.Visibility(TAttribute<EVisibility>::CreateSP(this, &FSubsonicParameterNodeCustomizationBase::GetParameterRowVisibility))
					.DragDropHandler(MakeShared<FSubsonicParameterPinDragDropHandler>(NodeWeak, ParamName, PropertyUtilitiesWeak))
					.NameContent()
					[
						SNew(STextBlock)
						.Text(FText::FromName(ParamName))
						.Font(IDetailLayoutBuilder::GetDetailFont())
					]
					.ValueContent()
					.HAlign(HAlign_Left)
					[
						SNew(SBox)
						[
							SNew(SButton)
							.ButtonStyle(FAppStyle::Get(), TEXT("SimpleButton"))
							.HAlign(HAlign_Left)
							.VAlign(VAlign_Center)
							.ToolTipText(FText::Format(LOCTEXT("RemoveParameterPinTooltipFmt", "Remove the '{0}' parameter pin from this node."), FText::FromName(ParamName)))
							.OnClicked(FOnClicked::CreateSP(this, &FSubsonicParameterNodeCustomizationBase::OnRemoveParameterClicked, ParamName))
							[
								SNew(SImage)
								.Image(FAppStyle::GetBrush(TEXT("Icons.Delete")))
								.ColorAndOpacity(FSlateColor::UseForeground())
							]
						]
					];
			}
		}

		// Rebuild Node row -- visibility is gated on DiagnosePinSignature so the row only appears when
		// the per-parameter pins no longer match the node's parameter surface.
		Category.AddCustomRow(LOCTEXT("RebuildRowFilter", "Rebuild Node"))
			.Visibility(TAttribute<EVisibility>::CreateSP(this, &FSubsonicParameterNodeCustomizationBase::GetRebuildRowVisibility))
			.NameContent()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0, 0, 4, 0)
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("Icons.Warning"))
				]
				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(TAttribute<FText>::CreateSP(this, &FSubsonicParameterNodeCustomizationBase::GetRebuildRowMessage))
					.ToolTipText(TAttribute<FText>::CreateSP(this, &FSubsonicParameterNodeCustomizationBase::GetRebuildRowMessage))
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.AutoWrapText(true)
				]
			]
			.ValueContent()
			[
				SNew(SButton)
				.ToolTipText(TAttribute<FText>::CreateSP(this, &FSubsonicParameterNodeCustomizationBase::GetRebuildButtonTooltip))
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.OnClicked(FOnClicked::CreateSP(this, &FSubsonicParameterNodeCustomizationBase::OnRebuildClicked))
				[
					SNew(STextBlock)
					.Text(LOCTEXT("RebuildButtonLabel", "Rebuild Node"))
					.Font(IDetailLayoutBuilder::GetDetailFont())
				]
			];
	}

	FText FSubsonicParameterNodeCustomizationBase::GetAddAllTooltip() const
	{
		if (const UK2Node_SubsonicParameterNodeBase* Node = NodeWeak.Get())
		{
			return FText::Format(
				LOCTEXT("AddAllTooltipFmt", "Add a pin for every public parameter on {0}."),
				Node->GetParameterSourceDescription());
		}

		return FText::GetEmpty();
	}

	FText FSubsonicParameterNodeCustomizationBase::GetAddParameterComboTooltip() const
	{
		if (const UK2Node_SubsonicParameterNodeBase* Node = NodeWeak.Get())
		{
			return FText::Format(
				LOCTEXT("AddParameterComboTooltipFmt", "Pick a public parameter from {0} to expose as a pin on this node."),
				Node->GetParameterSourceDescription());
		}

		return FText::GetEmpty();
	}

	EVisibility FSubsonicParameterNodeCustomizationBase::GetAddRowVisibility() const
	{
		if (const UK2Node_SubsonicParameterNodeBase* Node = NodeWeak.Get())
		{
			// Hide once every available parameter has been opted in -- nothing left to add.
			if (!Node->HasParameterSurface() || Node->GetSelectableParameterSignatures().IsEmpty())
			{
				return EVisibility::Collapsed;
			}
			return EVisibility::Visible;
		}

		return EVisibility::Collapsed;
	}

	EVisibility FSubsonicParameterNodeCustomizationBase::GetParameterRowVisibility() const
	{
		if (const UK2Node_SubsonicParameterNodeBase* Node = NodeWeak.Get())
		{
			return Node->IsCollectionResolved() ? EVisibility::Visible : EVisibility::Collapsed;
		}

		return EVisibility::Collapsed;
	}

	FText FSubsonicParameterNodeCustomizationBase::GetRebuildButtonTooltip() const
	{
		if (const UK2Node_SubsonicParameterNodeBase* Node = NodeWeak.Get())
		{
			const FPinSignatureDiagnostic Diagnosis = Node->DiagnosePinSignature();
			if (Diagnosis.bIsStale)
			{
				return FText::Format(
					LOCTEXT("RebuildButtonTooltipFmt",
						"{0}\n\nClick to reconstruct the node and regenerate its pins from the current Interface Collection."),
					Diagnosis.Reason);
			}
		}

		return LOCTEXT("RebuildButtonTooltipDefault",
			"Reconstruct the node and regenerate its pins from the current Interface Collection.");
	}

	FText FSubsonicParameterNodeCustomizationBase::GetRebuildRowMessage() const
	{
		if (const UK2Node_SubsonicParameterNodeBase* Node = NodeWeak.Get())
		{
			const FPinSignatureDiagnostic Diagnosis = Node->DiagnosePinSignature();
			if (Diagnosis.bIsStale)
			{
				return Diagnosis.Reason;
			}
		}

		return FText::GetEmpty();
	}

	EVisibility FSubsonicParameterNodeCustomizationBase::GetRebuildRowVisibility() const
	{
		if (const UK2Node_SubsonicParameterNodeBase* Node = NodeWeak.Get())
		{
			return Node->DiagnosePinSignature().bIsStale ? EVisibility::Visible : EVisibility::Collapsed;
		}

		return EVisibility::Collapsed;
	}

	bool FSubsonicParameterNodeCustomizationBase::IsResetToDefaultVisible(TSharedPtr<IPropertyHandle> /*PropertyHandle*/) const
	{
		if (const UK2Node_SubsonicParameterNodeBase* Node = NodeWeak.Get())
		{
			// Show the reset arrow whenever the graph-derived candidate differs from the current
			// property value -- including the case where the graph yields nullptr but a value was set
			// manually (the arrow then re-derives back to nullptr).
			const USubsonicEventCollection* Traced = Node->ResolveCollectionFromGraph();
			return Traced != Node->InterfaceCollection;
		}

		return false;
	}

	FReply FSubsonicParameterNodeCustomizationBase::OnAddAllParametersClicked()
	{
		if (UK2Node_SubsonicParameterNodeBase* Node = NodeWeak.Get())
		{
			const FScopedTransaction Transaction(LOCTEXT("AddAllParameters", "Add All Subsonic Parameter Pins"));
			Node->AddAllParameterPins();
			RequestForceRefresh();
		}

		return FReply::Handled();
	}

	void FSubsonicParameterNodeCustomizationBase::OnAddParameterActionSelected(const TArray<TSharedPtr<FEdGraphSchemaAction>>& SelectedActions, ESelectInfo::Type SelectionType)
	{
		using namespace ParameterNodeCustomizationPrivate;

		if (SelectionType != ESelectInfo::OnMouseClick && SelectionType != ESelectInfo::OnKeyPress)
		{
			return;
		}

		UK2Node_SubsonicParameterNodeBase* Node = NodeWeak.Get();
		if (!Node)
		{
			return;
		}

		for (const TSharedPtr<FEdGraphSchemaAction>& Action : SelectedActions)
		{
			if (!Action.IsValid() || Action->GetTypeId() != FAddSubsonicParameterPinAction::StaticGetTypeId())
			{
				continue;
			}
			const FAddSubsonicParameterPinAction& AddAction = *static_cast<FAddSubsonicParameterPinAction*>(Action.Get());

			const FScopedTransaction Transaction(FText::Format(
				LOCTEXT("AddParameterFmt", "Add Subsonic Parameter Pin '{0}'"),
				FText::FromName(AddAction.ParameterName)));
			Node->AddParameterPin(AddAction.ParameterName);
		}

		FSlateApplication::Get().DismissAllMenus();
		RequestForceRefresh();
	}

	FReply FSubsonicParameterNodeCustomizationBase::OnRebuildClicked()
	{
		if (UK2Node_SubsonicParameterNodeBase* Node = NodeWeak.Get())
		{
			const FScopedTransaction Transaction(LOCTEXT("RebuildNode", "Rebuild Subsonic Node"));
			Node->RebuildNode();
			RequestForceRefresh();
		}

		return FReply::Handled();
	}

	FReply FSubsonicParameterNodeCustomizationBase::OnRefreshCollectionClicked()
	{
		if (UK2Node_SubsonicParameterNodeBase* Node = NodeWeak.Get())
		{
			const FScopedTransaction Transaction(LOCTEXT("RefreshInterfaceCollection", "Refresh Subsonic Interface Collection"));
			Node->RefreshInterfaceCollection();
			RequestForceRefresh();
		}

		return FReply::Handled();
	}

	FReply FSubsonicParameterNodeCustomizationBase::OnRemoveParameterClicked(FName ParameterName)
	{
		if (UK2Node_SubsonicParameterNodeBase* Node = NodeWeak.Get())
		{
			const FScopedTransaction Transaction(FText::Format(
				LOCTEXT("RemoveParameterFmt", "Remove Subsonic Parameter Pin '{0}'"),
				FText::FromName(ParameterName)));
			Node->RemoveParameterPin(ParameterName);
			RequestForceRefresh();
		}

		return FReply::Handled();
	}

	void FSubsonicParameterNodeCustomizationBase::OnResetToDefault(TSharedPtr<IPropertyHandle> PropertyHandle)
	{
		const UK2Node_SubsonicParameterNodeBase* Node = NodeWeak.Get();
		if (!Node || !PropertyHandle.IsValid())
		{
			return;
		}

		USubsonicEventCollection* Traced = Node->ResolveCollectionFromGraph();

		// Route through the property handle so undo/redo records the change and PostEditChangeProperty
		// fires, which in turn reconstructs the node.
		PropertyHandle->SetValue(Traced);
	}

	void FSubsonicParameterNodeCustomizationBase::RequestForceRefresh()
	{
		// RequestForceRefresh (rather than RequestRefresh) rebuilds the layout on next tick, which is
		// required to materialize / remove rows when the active parameter set changes. Plain
		// RequestRefresh only refreshes values on existing widgets and leaves the row set stale.
		if (TSharedPtr<IPropertyUtilities> Utils = PropertyUtilitiesWeak.Pin())
		{
			Utils->RequestForceRefresh();
		}
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
