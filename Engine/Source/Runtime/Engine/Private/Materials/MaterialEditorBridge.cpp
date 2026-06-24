// Copyright Epic Games, Inc. All Rights Reserved.
#include "Materials/MaterialEditorBridge.h"
TFunction<void(UMaterial*)> FMaterialEditorBridge::InitExpressions;
TFunction<void(UMaterial*)> FMaterialEditorBridge::RebuildMaterialInstanceEditors;
