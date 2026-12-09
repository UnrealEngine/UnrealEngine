// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundExampleNodeDetailsCustomization.h" 

#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "InstancedStructDetails.h"
#include "MetasoundEditorGraphNode.h"
#include "MetasoundBuilderBase.h"
#include "MetasoundExampleNodeConfiguration.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundNodeConfigurationCustomization.h"
#include "MetasoundNodeConfigurationInline.h"
#include "PropertyEditorModule.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MetasoundExperimentalEditor"

namespace MetasoundExampleNodeDetailsCustomizationPrivate
{
	const FString StructIdentifierWithDelimiters =  TEXT(".Struct.");
}

FExampleWidgetNodeConfigurationCustomization::FExampleWidgetNodeConfigurationCustomization(TSharedPtr<IPropertyHandle> InStructProperty, TWeakObjectPtr<UMetasoundEditorGraphNode> InNode)
	: Metasound::Editor::FMetaSoundNodeConfigurationCustomization(InStructProperty, InNode)
{
	if (InStructProperty && InStructProperty->IsValidHandle())
	{
		StructPropertyPath = InStructProperty->GeneratePathToProperty();
	}
}

void FExampleWidgetNodeConfigurationCustomization::OnChildRowAdded(IDetailPropertyRow& ChildRow)
{
	TSharedPtr<IPropertyHandle> ChildHandle = ChildRow.GetPropertyHandle();
	if (!ChildHandle || !ChildHandle->IsValidHandle())
	{
		return;
	}

	const FString PropertyPath = ChildHandle->GeneratePathToProperty();
	// Customize a specific member
	using namespace MetasoundExampleNodeDetailsCustomizationPrivate;
	if (PropertyPath == StructPropertyPath + StructIdentifierWithDelimiters + GET_MEMBER_NAME_CHECKED(FMetaSoundWidgetExampleNodeConfiguration, MyFloat).ToString())
	{
		MyFloatPropertyHandle = ChildHandle;

		TSharedPtr<SWidget> NameWidget;
		TSharedPtr<SWidget> ValueWidget;
		FDetailWidgetRow Row;

		ChildRow.GetDefaultWidgets(NameWidget, ValueWidget, Row);

		ChildRow.CustomWidget(true)
			.NameContent()
			[
				NameWidget.ToSharedRef()
			]
			.ValueContent()
			[
				SNew(SSlider)
				.MinValue(0.0f)
				.MaxValue(1.0f)
				.Value_Lambda([Handle=ChildRow.GetPropertyHandle()]{
					float Value = 0.0f;
					if (Handle.IsValid() && Handle->IsValidHandle())
					{
						Handle->GetValue(Value);
					}
					return Value;
				})
				.OnValueChanged_Lambda([Handle = ChildRow.GetPropertyHandle()](float Value)
				{
					if (Handle.IsValid() && Handle->IsValidHandle())
					{
						Handle->SetValue(Value);
					}
				})
			];
	}
	// Add custom onvalue changed
	TDelegate<void(const FPropertyChangedEvent&)> OnValueChangedDelegate = TDelegate<void(const FPropertyChangedEvent&)>::CreateSP(this, &FExampleWidgetNodeConfigurationCustomization::OnChildPropertyChanged);
	ChildHandle->SetOnPropertyValueChangedWithData(OnValueChangedDelegate);

	// Add base class on value changed
	Metasound::Editor::FMetaSoundNodeConfigurationCustomization::OnChildRowAdded(ChildRow);
}

void FExampleWidgetNodeConfigurationCustomization::OnChildPropertyChanged(const FPropertyChangedEvent& InPropertyChangedEvent)
{
	if (InPropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(FMetaSoundWidgetExampleNodeConfiguration, MyFloat))
	{
		if (GraphNode.IsValid() && MyFloatPropertyHandle.IsValid() && MyFloatPropertyHandle->IsValidHandle())
		{
			const FMetaSoundFrontendDocumentBuilder& DocBuilder = GraphNode->GetBuilderChecked().GetBuilder();
			const FGuid& NodeID = GraphNode->GetNodeID();

			// Update the operator data value from the configuration property handle value
			// Node configuration operator data API is experimental
			// so this code will be made cleaner in the future 
			const TConstStructView<FMetaSoundFrontendNodeConfiguration>& Config = DocBuilder.FindNodeConfiguration(NodeID);
			if (!Config.IsValid())
			{
				return;
			}
			TSharedPtr<const Metasound::IOperatorData> OperatorData = Config.Get().GetOperatorData();
			// Safe downcast because this operator data type is associated with the node config type associated with this customization type
			const TSharedPtr<const Metasound::Experimental::FWidgetExampleOperatorData> WidgetOperatorData = StaticCastSharedPtr<const Metasound::Experimental::FWidgetExampleOperatorData>(OperatorData);
			// Const cast because operator data getter is currently only const
			TSharedPtr<Metasound::Experimental::FWidgetExampleOperatorData> MutableWidgetOperatorData = ConstCastSharedPtr<Metasound::Experimental::FWidgetExampleOperatorData>(WidgetOperatorData);
			MyFloatPropertyHandle->GetValue(MutableWidgetOperatorData->MyFloat);
		}
	}
}

namespace MetasoundExampleNodeDetailsCustomizationPrivate
{
	// Pushes MyFloat to the running operator. The operator reads the shared operator data, not the configuration.
	// The audio render thread reads MyFloat without synchronization. The Details customization writes it the same way.
	void UpdateOperatorData(const UMetasoundEditorGraphNode& InNode, float InValue)
	{
		const TConstStructView<FMetaSoundFrontendNodeConfiguration> Config = InNode.GetBuilderChecked().GetConstBuilder().FindNodeConfiguration(InNode.GetNodeID());
		if (!Config.IsValid())
		{
			return;
		}
		const TSharedPtr<const Metasound::Experimental::FWidgetExampleOperatorData> OperatorData = StaticCastSharedPtr<const Metasound::Experimental::FWidgetExampleOperatorData>(Config.Get().GetOperatorData());
		if (OperatorData.IsValid())
		{
			ConstCastSharedPtr<Metasound::Experimental::FWidgetExampleOperatorData>(OperatorData)->MyFloat = InValue;
		}
	}

	float GetMyFloat(const TWeakObjectPtr<UMetasoundEditorGraphNode>& InNode)
	{
		if (!InNode.IsValid())
		{
			return 0.0f;
		}
		const TConstStructView<FMetaSoundFrontendNodeConfiguration> Config = InNode->GetBuilderChecked().GetConstBuilder().FindNodeConfiguration(InNode->GetNodeID());
		const FMetaSoundWidgetExampleNodeConfiguration* WidgetConfig = Config.GetPtr<FMetaSoundWidgetExampleNodeConfiguration>();
		return WidgetConfig ? WidgetConfig->MyFloat : 0.0f;
	}
}

TSharedRef<SWidget> CreateExampleWidgetGraphNodeVisualizationWidget(const Metasound::Editor::FCreateGraphNodeVisualizationWidgetParams& InParams)
{
	using namespace MetasoundExampleNodeDetailsCustomizationPrivate;

	const TWeakObjectPtr<UMetasoundEditorGraphNode> WeakNode = InParams.MetaSoundNode;
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.0f, 0.0f, 6.0f, 0.0f)
		[
			SNew(STextBlock)
			.Font(FAppStyle::GetFontStyle("SmallFont"))
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Text(LOCTEXT("ExampleWidgetInlineLabel", "My Float"))
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SBox)
			.WidthOverride(80.0f)
			[
				SNew(SSpinBox<float>)
				.MinValue(0.0f)
				.MaxValue(1.0f)
				.Delta(0.01f)
				.Font(FAppStyle::GetFontStyle("SmallFont"))
				.IsEnabled_Lambda([WeakNode]() { return WeakNode.IsValid() && WeakNode->GetBuilderChecked().GetConstBuilder().GetIsGraphEditable(); })
				.Value_Lambda([WeakNode]() { return GetMyFloat(WeakNode); })
				.OnValueChanged_Lambda([WeakNode](float InValue)
				{
					if (const UMetasoundEditorGraphNode* Node = WeakNode.Get())
					{
						UpdateOperatorData(*Node, InValue);
					}
				})
				.OnValueCommitted_Lambda([WeakNode](float InValue, ETextCommit::Type)
				{
					UMetasoundEditorGraphNode* Node = WeakNode.Get();
					if (!Node || FMath::IsNearlyEqual(GetMyFloat(WeakNode), InValue))
					{
						return;
					}
					PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
					const bool bApplied = Metasound::Editor::NodeConfigurationInline::EditConfiguration(*Node, LOCTEXT("SetExampleWidgetMyFloat", "Set My Float"),
						[InValue](TInstancedStruct<FMetaSoundFrontendNodeConfiguration>& InOutConfiguration)
						{
							FMetaSoundWidgetExampleNodeConfiguration* WidgetConfig = InOutConfiguration.GetMutablePtr<FMetaSoundWidgetExampleNodeConfiguration>();
							if (!WidgetConfig)
							{
								return false;
							}
							WidgetConfig->MyFloat = InValue;
							return true;
						});
					PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

					// A rejected edit puts the dragged value back to the stored one.
					UpdateOperatorData(*Node, bApplied ? InValue : GetMyFloat(WeakNode));
				})
			]
		];
}

#undef LOCTEXT_NAMESPACE
