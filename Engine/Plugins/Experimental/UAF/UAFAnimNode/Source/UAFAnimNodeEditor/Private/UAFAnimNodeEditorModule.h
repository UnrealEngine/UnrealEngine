// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "UObject/TopLevelAssetPath.h"

struct FGraphPanelNodeFactory;
struct FGraphPanelPinConnectionFactory;
struct FGraphPanelPinFactory;

namespace UE::UAF::AnimNodeEditor
{

class FModule : public IModuleInterface
{
private:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	// Registers the anim tree asset as a graph document, along with the graph's visuals and compile status.
	void RegisterAnimTreeGraphEditor();
	void UnregisterAnimTreeGraphEditor();

	FTopLevelAssetPath AnimSequenceClassPath;
	FTopLevelAssetPath AnimCompositeClassPath;
	FTopLevelAssetPath BlendSpaceClassPath;
	FTopLevelAssetPath UAFAnimTreeClassPath;
	FTopLevelAssetPath UAFAnimTreeAssetPath;
	FTopLevelAssetPath UAFAnimTreeEdGraphPath;
	FTopLevelAssetPath UAFAnimTreeEdGraphNodePath;

	TSharedPtr<FGraphPanelNodeFactory> AnimTreeNodeFactory;
	TSharedPtr<FGraphPanelPinFactory> AnimTreePinFactory;
	TSharedPtr<FGraphPanelPinConnectionFactory> AnimTreeConnectionFactory;

	TArray<FName> PropertiesToUnregisterOnShutdown;
	TArray<FName> ClassesToUnregisterOnShutdown;
};

}
