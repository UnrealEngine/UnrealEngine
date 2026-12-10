// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Materials/MaterialEditorBridge.h"
TFunction<void(UMaterial*)> FMaterialEditorBridge::InitExpressions;
TFunction<void(UMaterial*)> FMaterialEditorBridge::RebuildMaterialInstanceEditors;
TFunction<void(const UMaterial*, UMaterialInstance*, TArray<FMaterialParameterInfo>&)> FMaterialEditorBridge::GetReachableMaterialParameters;
