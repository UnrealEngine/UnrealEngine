// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialUMSLEditorExtensions.h"

#include "MaterialEditor/MaterialNodes/MaterialGraphNodeWidgetFactory.h"
#include "MaterialNodes/SGraphNodeMaterialUMSL.h"
#include "Materials/MaterialExpressionGraphData.h"
#include "MaterialUMSLCodeTabs.h"
#include "MaterialExpressionUMSLDetails.h"
#include "MaterialGraph/MaterialGraphNode.h"
#include "Materials/MaterialExpressionUMSL.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"

namespace UE::MaterialEditor
{

void RegisterUMSLEditorExtensions()
{
	UE::MaterialEditor::RegisterCustomGraphNodeWidgetFactory(UMaterialExpressionUMSL::StaticClass(),
		[](UMaterialExpression* Expression) -> TSharedPtr<SGraphNodeMaterialBase>
		{
			if (UMaterialGraphNode* MaterialGraphNode = Cast<UMaterialGraphNode>(Expression->GetPartial<FMaterialExpressionGraphData>().GraphNode))
			{
				return SNew(SGraphNodeMaterialUMSL, MaterialGraphNode);
			}
			return nullptr;
		});

	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PropertyModule.RegisterCustomClassLayout(UMaterialExpressionUMSL::StaticClass()->GetFName(), FOnGetDetailCustomizationInstance::CreateStatic(&FMaterialExpressionUMSLDetails::MakeInstance));

	UE::MaterialUMSLCodeTabs::RegisterErrorNavigation();
}

void UnregisterUMSLEditorExtensions()
{
	UE::MaterialUMSLCodeTabs::UnregisterErrorNavigation();
	UE::MaterialUMSLCodeTabs::CloseCodeTabs();

	if (FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
	{
		// Refreshes the open details views, which would keep the widgets of the customization.
		FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.UnregisterCustomClassLayout(TEXT("MaterialExpressionUMSL"));
		PropertyModule.NotifyCustomizationModuleChanged();
	}

	if (UObjectInitialized() && !IsEngineExitRequested())
	{
		UE::MaterialEditor::UnregisterCustomGraphNodeWidgetFactory(UMaterialExpressionUMSL::StaticClass());
	}
}

} // namespace UE::MaterialEditor
