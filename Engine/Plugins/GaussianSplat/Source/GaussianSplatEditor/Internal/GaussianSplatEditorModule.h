// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"
#include "Toolkits/IToolkit.h"

class IToolkitHost;
class UGaussianSplat;

class GAUSSIANSPLATEDITOR_API FGaussianSplatEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	// Opens a UGaussianSplat asset in a bespoke splat editor. Bound by a plugin that supplies one
	// (NiagaraGaussianSplatEditor does) because such an editor needs that plugin's dependencies, which this
	// module deliberately does not take. Left unbound the asset opens in the generic property editor, so the
	// core plugin remains usable on its own.
	DECLARE_DELEGATE_ThreeParams(FOpenToolkit, EToolkitMode::Type /*Mode*/, const TSharedPtr<IToolkitHost>& /*InitToolkitHost*/, UGaussianSplat* /*Asset*/);
	FOpenToolkit OnOpenToolkit;
};
