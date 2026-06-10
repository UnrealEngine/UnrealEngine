// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "UObject/TopLevelAssetPath.h"

namespace UE::UAF::ControlRig::Editor
{

class FAnimNextControlRigEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	FDelegateHandle OnNodeDblClickDelegateHandle;

	FTopLevelAssetPath ControlRigBPClassPath;
	FTopLevelAssetPath ControlRigAssetClassPath;
};

} // end namespace
