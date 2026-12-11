// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"

#define UE_API MATERIALEDITOR_API

class SGraphNodeMaterialBase;
class UClass;
class UMaterialExpression;

// Custom graph-node widgets for expression classes. Editor modules register a factory per class at startup; a class
// uses its own factory or its nearest parent's, and classes with neither get the default SGraphNodeMaterialBase.
namespace UE::MaterialEditor
{
	using FCustomGraphNodeWidgetFactory = TFunction<TSharedPtr<SGraphNodeMaterialBase>(UMaterialExpression*)>;

	/** Registers the widget factory for ExpressionClass, replacing any earlier one. */
	UE_API void RegisterCustomGraphNodeWidgetFactory(UClass* ExpressionClass, FCustomGraphNodeWidgetFactory Factory);

	/** Removes the widget factory for ExpressionClass. Call it on module shutdown so the factory doesn't outlive its module. */
	UE_API void UnregisterCustomGraphNodeWidgetFactory(UClass* ExpressionClass);

	/** The custom widget from the factory of Expression's class or its nearest parent that has one, or null when none does. */
	UE_API TSharedPtr<SGraphNodeMaterialBase> CreateCustomGraphNodeWidget(UMaterialExpression& Expression);
}

#undef UE_API
