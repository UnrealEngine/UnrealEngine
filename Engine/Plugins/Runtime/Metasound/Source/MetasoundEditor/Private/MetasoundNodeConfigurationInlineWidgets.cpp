// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundNodeConfigurationInlineWidgets.h"

#include "MetasoundBuilderBase.h"
#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetasoundEditorGraphNode.h"
#include "MetasoundEditorGraphNodeVisualization.h"
#include "MetasoundEditorModule.h"
#include "MetasoundEditorSettings.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundNodeConfigurationInline.h"
#include "Modules/ModuleManager.h"
#include "SGraphPin.h"
#include "SMetasoundDataTypePicker.h"
#include "Styling/AppStyle.h"
#include "Types/ISlateMetaData.h"
#include "UObject/UnrealType.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MetasoundEditor"

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Metasound::Editor::NodeConfigurationInlineWidgets
{
	namespace NodeConfigurationInlineWidgetsPrivate
	{
		using FWeakNode = TWeakObjectPtr<UMetasoundEditorGraphNode>;

		const FMetaSoundDynamicInterfaceNodeConfiguration* FindDynamicConfiguration(const UMetasoundEditorGraphNode& InNode)
		{
			const FMetasoundFrontendNode* Node = InNode.GetBuilderChecked().GetConstBuilder().FindNode(InNode.GetNodeID());
			return Node ? Node->Configuration.GetPtr<FMetaSoundDynamicInterfaceNodeConfiguration>() : nullptr;
		}

		FName GetVariantSelection(const FWeakNode& InNode, FName InVariantName)
		{
			const FMetaSoundDynamicInterfaceNodeConfiguration* Configuration = InNode.IsValid() ? FindDynamicConfiguration(*InNode) : nullptr;
			const FName* Selection = Configuration ? Configuration->VariantSelections.Find(InVariantName) : nullptr;
			return Selection ? *Selection : FName();
		}

		bool IsEditable(const FWeakNode& InNode)
		{
			return InNode.IsValid() && InNode->GetBuilderChecked().GetConstBuilder().GetIsGraphEditable();
		}

		// The editor setting decides whether node configuration shows on graph nodes. The Details panel always shows it.
		EVisibility GetShownVisibility()
		{
			return GetDefault<UMetasoundEditorSettings>()->NodeConfigurationDisplay == EMetaSoundNodeConfigurationDisplay::Inline
				? EVisibility::Visible
				: EVisibility::Collapsed;
		}

		bool HasEditableProperty(const UScriptStruct& InStruct)
		{
			for (TFieldIterator<FProperty> It(&InStruct); It; ++It)
			{
				if (It->HasAnyPropertyFlags(CPF_Edit))
				{
					return true;
				}
			}
			return false;
		}

		FName MakeTag(FName InName, const TCHAR* InSuffix)
		{
			return FName(*FString::Printf(TEXT("NodeConfigInline.%s.%s"), *InName.ToString(), InSuffix));
		}

		FSlateFontInfo GetLabelFont()
		{
			return FAppStyle::GetFontStyle("SmallFont");
		}

		TSharedRef<SWidget> MakeIconButton(FName InIconName, const FText& InToolTip, FName InTag, TAttribute<bool> InIsEnabled, FOnClicked InOnClicked)
		{
			return SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ContentPadding(FMargin(2.0f, 1.0f))
				.VAlign(VAlign_Center)
				.ToolTipText(InToolTip)
				.IsEnabled(MoveTemp(InIsEnabled))
				.OnClicked(MoveTemp(InOnClicked))
				.AddMetaData<FTagMetaData>(FTagMetaData(InTag))
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush(InIconName))
					.ColorAndOpacity(FSlateColor::UseForeground())
					.DesiredSizeOverride(FVector2D(12.0f, 12.0f))
				];
		}

		// A count change changes the pins, which rebuilds the node widget, so the count is fixed for the row's lifetime.
		TSharedRef<SWidget> MakeSubInterfaceFooter(const FWeakNode& InNode, const FSubInterfaceDescription& InDescription, int32 InCount, bool bInIsInputSide)
		{
			const FName Name = InDescription.SubInterfaceName;
			const FText NameText = FText::FromName(Name);
			const uint32 Count = static_cast<uint32>(InCount);

			TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox)
				.Visibility_Lambda([]() { return GetShownVisibility(); })
				.ToolTipText(FText::Format(LOCTEXT("SubInterfaceFooterToolTip", "{0}: {1} (min {2}, max {3})"),
					NameText, Count, InDescription.Min, InDescription.Max));

			auto AddLabel = [&Row, &NameText, Count]()
			{
				Row->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(2.0f, 0.0f)
				[
					SNew(STextBlock)
					.Font(GetLabelFont())
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Text(FText::Format(LOCTEXT("SubInterfaceFooterLabel", "{0} ({1})"), NameText, Count))
				];
			};

			auto AddButtons = [&Row, &NameText, InNode, InDescription, Name, Count]()
			{
				Row->AddSlot()
				.AutoWidth()
				[
					MakeIconButton("Icons.Minus",
						FText::Format(LOCTEXT("RemoveSubInterfaceToolTip", "Remove the last {0} pin group"), NameText),
						MakeTag(Name, TEXT("Remove")),
						TAttribute<bool>::CreateLambda([InNode, Min = InDescription.Min, Count]() { return IsEditable(InNode) && Count > Min; }),
						FOnClicked::CreateLambda([InNode, Name]()
						{
							if (UMetasoundEditorGraphNode* Node = InNode.Get())
							{
								NodeConfigurationInline::RemoveSubInterfaceInstance(*Node, Name);
							}
							return FReply::Handled();
						}))
				];

				Row->AddSlot()
				.AutoWidth()
				[
					MakeIconButton("Icons.Plus",
						FText::Format(LOCTEXT("AddSubInterfaceToolTip", "Add a {0} pin group"), NameText),
						MakeTag(Name, TEXT("Add")),
						TAttribute<bool>::CreateLambda([InNode, Max = InDescription.Max, Count]() { return IsEditable(InNode) && Count < Max; }),
						FOnClicked::CreateLambda([InNode, Name]()
						{
							if (UMetasoundEditorGraphNode* Node = InNode.Get())
							{
								NodeConfigurationInline::AddSubInterfaceInstance(*Node, Name);
							}
							return FReply::Handled();
						}))
				];
			};

			// The label sits toward the node's center: after the buttons on the input side, before them on the output side.
			if (bInIsInputSide)
			{
				AddButtons();
				AddLabel();
			}
			else
			{
				AddLabel();
				AddButtons();
			}
			return Row;
		}

				TSharedRef<SWidget> MakeVariantTypeChip(const FWeakNode& InNode, const FVariantDescription& InDescription)
		{
			const FName VariantName = InDescription.VariantName;
			auto GetSelectionText = [InNode, VariantName]()
			{
				const FName Selection = GetVariantSelection(InNode, VariantName);
				return Selection.IsNone() ? LOCTEXT("VariantUnset", "Unset") : FText::FromName(Selection);
			};

			TSharedRef<SComboButton> ComboButton = SNew(SComboButton)
				.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButton")
				.HasDownArrow(false)
				.ContentPadding(FMargin(4.0f, 0.0f))
				.IsEnabled_Lambda([InNode]() { return IsEditable(InNode); })
				.ToolTipText_Lambda([VariantName, GetSelectionText]()
				{
					return FText::Format(LOCTEXT("VariantChipToolTip", "{0} type: {1}. Click to change."), FText::FromName(VariantName), GetSelectionText());
				})
				.AddMetaData<FTagMetaData>(FTagMetaData(MakeTag(VariantName, TEXT("Type"))))
				.ButtonContent()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.0f, 0.0f, 4.0f, 0.0f)
					[
						SMetaSoundDataTypePicker::MakeDataTypeDot(TAttribute<FName>::CreateLambda([InNode, VariantName]() { return GetVariantSelection(InNode, VariantName); }))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Font(FAppStyle::GetFontStyle("NormalFont"))
						.Text_Lambda(GetSelectionText)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(2.0f, 0.0f, 0.0f, 0.0f)
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush("Icons.ChevronDown"))
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
						.DesiredSizeOverride(FVector2D(10.0f, 10.0f))
					]
				];

			TWeakPtr<SComboButton> WeakComboButton = ComboButton;
			ComboButton->SetOnGetMenuContent(FOnGetContent::CreateLambda([InNode, InDescription, WeakComboButton]() -> TSharedRef<SWidget>
			{
				const UMetasoundEditorGraphNode* MenuNode = InNode.Get();
				if (!MenuNode)
				{
					return SNullWidget::NullWidget;
				}

				// The configuration may allow fewer data types than the class declares.
				TArray<FName> DataTypes;
				for (const FName& DataType : InDescription.DataTypes)
				{
					if (NodeConfigurationInline::CanSetVariantSelection(*MenuNode, InDescription.VariantName, DataType))
					{
						DataTypes.Add(DataType);
					}
				}

				TSharedRef<SMetaSoundDataTypePicker> Picker = SNew(SMetaSoundDataTypePicker)
					.DataTypes(MoveTemp(DataTypes))
					.SelectedDataType_Lambda([InNode, VariantName = InDescription.VariantName]() { return GetVariantSelection(InNode, VariantName); })
					.OnDataTypePicked_Lambda([InNode, VariantName = InDescription.VariantName, WeakComboButton](FName InDataType)
					{
						// Close first: the edit rebuilds the node widget and destroys this combo button.
						if (TSharedPtr<SComboButton> Combo = WeakComboButton.Pin())
						{
							Combo->SetIsOpen(false);
						}
						if (UMetasoundEditorGraphNode* Node = InNode.Get())
						{
							NodeConfigurationInline::SetVariantSelection(*Node, VariantName, InDataType);
						}
					});

				if (TSharedPtr<SComboButton> Combo = WeakComboButton.Pin())
				{
					Combo->SetMenuContentWidgetToFocus(Picker->GetWidgetToFocus());
				}
				return Picker;
			}));
			return ComboButton;
		}

		TSharedRef<SWidget> MakeDetailsShortcut(FSimpleDelegate InOnShowDetails)
		{
			return SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ContentPadding(FMargin(2.0f, 1.0f))
				.ToolTipText(LOCTEXT("DetailsShortcutToolTip", "This configuration is edited in the Details panel. Click to select the node and show it there."))
				.OnClicked_Lambda([InOnShowDetails]()
				{
					InOnShowDetails.ExecuteIfBound();
					return FReply::Handled();
				})
				.AddMetaData<FTagMetaData>(FTagMetaData("NodeConfigInline.DetailsShortcut"))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.0f, 0.0f, 4.0f, 0.0f)
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush("Icons.Settings"))
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
						.DesiredSizeOverride(FVector2D(12.0f, 12.0f))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Font(GetLabelFont())
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
						.Text(LOCTEXT("DetailsShortcutLabel", "Settings in Details"))
					]
				];
		}
	} // namespace NodeConfigurationInlineWidgetsPrivate

	bool FContent::IsEmpty() const
	{
		return !ClassInterface.IsSet() && !bShowDetailsShortcut;
	}

	FContent FindContent(const UMetasoundEditorGraphNode& InNode)
	{
		using namespace NodeConfigurationInlineWidgetsPrivate;

		FContent Content;
		const FMetaSoundFrontendDocumentBuilder& Builder = InNode.GetBuilderChecked().GetConstBuilder();
		const FMetasoundFrontendNode* Node = Builder.FindNode(InNode.GetNodeID());
		const FMetasoundFrontendClass* Class = Node ? Builder.FindDependency(Node->ClassID) : nullptr;
		const UScriptStruct* Struct = Node ? Node->Configuration.GetScriptStruct() : nullptr;
		if (!Class || !Struct)
		{
			return Content;
		}

		if (Node->Configuration.GetPtr<FMetaSoundDynamicInterfaceNodeConfiguration>())
		{
			FClassInterface ClassInterface;
			if (Frontend::INodeClassRegistry::GetChecked().FindClassInterface(Frontend::FNodeClassRegistryKey(Class->Metadata), ClassInterface)
				&& (ClassInterface.ContainsSubInterfaces() || ClassInterface.ContainsVariants()))
			{
				Content.ClassInterface = MoveTemp(ClassInterface);
			}
		}

		// A node with a visualization shows its own in-node widget, so it does not also need the shortcut.
		const FName NodeClassName = InNode.GetBreadcrumb().ClassName.GetFullName();
		if (FGraphNodeVisualizationRegistry::Get().HasVisualization(NodeClassName))
		{
			return Content;
		}

		// The built-in dynamic interface configuration registers a details customization too, but the inline
		// sub-interface and variant widgets cover it.
		const IMetasoundEditorModule& EditorModule = FModuleManager::GetModuleChecked<IMetasoundEditorModule>(IMetasoundEditorModule::ModuleName);
		const bool bHasCustomDetails = Struct != FMetaSoundDynamicInterfaceNodeConfiguration::StaticStruct()
			&& EditorModule.FindCreateCustomNodeConfigurationDetailsCustomization(Struct->GetFName()) != nullptr;
		Content.bShowDetailsShortcut = bHasCustomDetails || HasEditableProperty(*Struct);
		return Content;
	}

	void AddSubInterfaceFooters(UMetasoundEditorGraphNode& InNode, const FClassInterface& InClassInterface,
		TConstArrayView<TSharedRef<SGraphPin>> InInputPins, SVerticalBox& InInputBox,
		TConstArrayView<TSharedRef<SGraphPin>> InOutputPins, SVerticalBox& InOutputBox)
	{
		using namespace NodeConfigurationInlineWidgetsPrivate;

		const FMetaSoundDynamicInterfaceNodeConfiguration* Configuration = FindDynamicConfiguration(InNode);
		if (!Configuration)
		{
			return;
		}

		// The pins come from this vertex interface, so it says which sub-interface instance holds each pin.
		const FVertexInterface VertexInterface = InClassInterface.CreateVertexInterface(Configuration->SubInterfaceCounts, Configuration->VariantSelections);

		auto FindLastSlotIndex = [&VertexInterface](FName InSubInterfaceName, TConstArrayView<TSharedRef<SGraphPin>> InPins, SVerticalBox& InBox, EVertexDirection InDirection)
		{
			int32 LastSlotIndex = INDEX_NONE;
			FChildren* Children = InBox.GetChildren();
			for (const TSharedRef<SGraphPin>& PinWidget : InPins)
			{
				const UEdGraphPin* Pin = PinWidget->GetPinObj();
				if (!Pin)
				{
					continue;
				}

				const int32 InstanceIndex = InDirection == EVertexDirection::Input
					? VertexInterface.GetInputInterface().FindSubInterfaceInstanceIndex(InSubInterfaceName, Pin->GetFName())
					: VertexInterface.GetOutputInterface().FindSubInterfaceInstanceIndex(InSubInterfaceName, Pin->GetFName());
				if (InstanceIndex == INDEX_NONE)
				{
					continue;
				}

				for (int32 SlotIndex = 0; SlotIndex < Children->Num(); ++SlotIndex)
				{
					if (&Children->GetChildAt(SlotIndex).Get() == &PinWidget.Get())
					{
						LastSlotIndex = FMath::Max(LastSlotIndex, SlotIndex);
						break;
					}
				}
			}
			return LastSlotIndex;
		};

		struct FFooter
		{
			const FSubInterfaceDescription* Description = nullptr;
			int32 AfterSlotIndex = INDEX_NONE;
			bool bIsInputSide = true;
		};

		TArray<FFooter> Footers;
		for (const FSubInterfaceDescription& Description : InClassInterface.GetSubInterfaceDescriptions())
		{
			// Outputs-only sub-interfaces grow on the output side. All others, including those at a count of zero, use the inputs.
			const int32 InputSlotIndex = FindLastSlotIndex(Description.SubInterfaceName, InInputPins, InInputBox, EVertexDirection::Input);
			const int32 OutputSlotIndex = InputSlotIndex == INDEX_NONE
				? FindLastSlotIndex(Description.SubInterfaceName, InOutputPins, InOutputBox, EVertexDirection::Output)
				: INDEX_NONE;
			const bool bIsInputSide = OutputSlotIndex == INDEX_NONE;
			Footers.Add(FFooter { &Description, bIsInputSide ? InputSlotIndex : OutputSlotIndex, bIsInputSide });
		}

		// Insert from the bottom up so earlier slot indices stay valid. Footers with no visible pin go last, in declaration order.
		Footers.StableSort([](const FFooter& A, const FFooter& B) { return A.AfterSlotIndex > B.AfterSlotIndex; });

		const FWeakNode WeakNode(&InNode);
		for (const FFooter& Footer : Footers)
		{
			SVerticalBox& Box = Footer.bIsInputSide ? InInputBox : InOutputBox;
			const int32 InsertIndex = Footer.AfterSlotIndex == INDEX_NONE ? INDEX_NONE : Footer.AfterSlotIndex + 1;
			const int32 Count = VertexInterface.GetNumSubInterfaceInstances(Footer.Description->SubInterfaceName);
			Box.InsertSlot(InsertIndex)
			.AutoHeight()
			.HAlign(Footer.bIsInputSide ? HAlign_Left : HAlign_Right)
			.Padding(Footer.bIsInputSide ? FMargin(8.0f, 0.0f, 2.0f, 4.0f) : FMargin(2.0f, 0.0f, 8.0f, 4.0f))
			[
				MakeSubInterfaceFooter(WeakNode, *Footer.Description, Count, Footer.bIsInputSide)
			];
		}
	}

	TSharedPtr<SWidget> MakeVariantTypeChips(UMetasoundEditorGraphNode& InNode, const FContent& InContent)
	{
		using namespace NodeConfigurationInlineWidgetsPrivate;

		if (!InContent.ClassInterface.IsSet() || !InContent.ClassInterface->ContainsVariants())
		{
			return nullptr;
		}

		const FWeakNode WeakNode(&InNode);
		TSharedRef<SHorizontalBox> Chips = SNew(SHorizontalBox)
			.Visibility_Lambda([]() { return GetShownVisibility(); });
		for (const FVariantDescription& Variant : InContent.ClassInterface->GetVariantDescriptions())
		{
			Chips->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			[
				MakeVariantTypeChip(WeakNode, Variant)
			];
		}
		return Chips;
	}

	TSharedPtr<SWidget> MakeConfigurationPanel(UMetasoundEditorGraphNode& InNode, const FContent& InContent, FSimpleDelegate InOnShowDetails)
	{
		using namespace NodeConfigurationInlineWidgetsPrivate;

		const FWeakNode WeakNode(&InNode);
		TSharedRef<SVerticalBox> Panel = SNew(SVerticalBox);

		if (InContent.bShowDetailsShortcut)
		{
			Panel->AddSlot()
			.AutoHeight()
			.HAlign(HAlign_Left)
			.Padding(4.0f, 1.0f)
			[
				MakeDetailsShortcut(MoveTemp(InOnShowDetails))
			];
		}

		if (Panel->NumSlots() == 0)
		{
			return nullptr;
		}

		return SNew(SBox)
			.Visibility_Lambda([]() { return GetShownVisibility(); })
			.Padding(0.0f, 2.0f, 0.0f, 4.0f)
			[
				Panel
			];
	}
} // namespace Metasound::Editor::NodeConfigurationInlineWidgets

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#undef LOCTEXT_NAMESPACE
