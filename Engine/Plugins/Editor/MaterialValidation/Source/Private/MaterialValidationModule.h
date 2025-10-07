// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logging/LogMacros.h"
#include "Modules/ModuleInterface.h"
#include "UObject/WeakObjectPtr.h"

DECLARE_LOG_CATEGORY_EXTERN(LogMaterialValidation, Log, All);

class FMaterialValidationModule : public IModuleInterface
{
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	void OnEditorInitialized(double Duration);
	void OnEditorPreExit();

	TWeakObjectPtr<class UMaterialEditorValidator_Permutation> MaterialEditorValidator;
	TWeakObjectPtr<class UEditorValidator_MaterialPermutation> EditorValidator;
};
