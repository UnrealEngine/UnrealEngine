// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialEditor/MaterialNodes/MaterialGraphNodeWidgetFactory.h"

#include "MaterialEditor/MaterialNodes/SGraphNodeMaterialBase.h"
#include "Materials/MaterialExpression.h"

namespace UE::MaterialEditor
{
	static TMap<TObjectPtr<UClass>, FCustomGraphNodeWidgetFactory> GCustomGraphNodeWidgetFactories;

	void RegisterCustomGraphNodeWidgetFactory(UClass* ExpressionClass, FCustomGraphNodeWidgetFactory Factory)
	{
		if (ExpressionClass)
		{
			GCustomGraphNodeWidgetFactories.Add(ExpressionClass, MoveTemp(Factory));
		}
	}

	void UnregisterCustomGraphNodeWidgetFactory(UClass* ExpressionClass)
	{
		if (ExpressionClass)
		{
			GCustomGraphNodeWidgetFactories.Remove(ExpressionClass);
		}
	}

	TSharedPtr<SGraphNodeMaterialBase> CreateCustomGraphNodeWidget(UMaterialExpression& Expression)
	{
		// Subclasses use their parent's widget unless they register their own
		for (UClass* Class = Expression.GetClass(); Class; Class = Class->GetSuperClass())
		{
			if (FCustomGraphNodeWidgetFactory* Factory = GCustomGraphNodeWidgetFactories.Find(Class))
			{
				return (*Factory)(&Expression);
			}
		}
		return nullptr;
	}
}
