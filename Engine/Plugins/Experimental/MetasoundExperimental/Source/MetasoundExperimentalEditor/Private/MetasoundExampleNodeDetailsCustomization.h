// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "MetasoundNodeConfigurationCustomization.h"
#include "MetasoundEditorModule.h"

class FExampleWidgetNodeConfigurationCustomization : public Metasound::Editor::FMetaSoundNodeConfigurationCustomization
{
public:
	FExampleWidgetNodeConfigurationCustomization(TSharedPtr<IPropertyHandle> InStructProperty, TWeakObjectPtr<UMetasoundEditorGraphNode> InNode);

	virtual void OnChildRowAdded(IDetailPropertyRow& ChildRow) override;

private:
	void OnChildPropertyChanged(const FPropertyChangedEvent& InPropertyChangedEvent);

	FString StructPropertyPath;
	TSharedPtr<IPropertyHandle> MyFloatPropertyHandle;
};

/** Graph node visualization for the WidgetExample node: a spin box for its configuration's MyFloat. */
TSharedRef<SWidget> CreateExampleWidgetGraphNodeVisualizationWidget(const Metasound::Editor::FCreateGraphNodeVisualizationWidgetParams& InParams);
