// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IModelContextProtocolModule.h"

#include "UObject/GCObject.h"

struct IModelContextProtocolResourceProvider;
struct IModelContextProtocolTool;

class FModelContextProtocolModule : public IModelContextProtocolModule, FGCObject
{
public:
	//~ Begin IModelContextProtocolModule implementation
	virtual const TArray<TSharedRef<IModelContextProtocolTool>>& GetTools() const override;
	[[nodiscard]] virtual TSharedPtr<IModelContextProtocolTool> FindTool(const FString& ToolName) const override;
	virtual bool AddTool(const TSharedRef<IModelContextProtocolTool>& Tool) override;
	virtual bool RemoveTool(const TSharedRef<IModelContextProtocolTool>& Tool) override;
	virtual FOnRefreshTools& OnRefreshTools() override { return OnRefreshToolsDelegate; }
	virtual void RefreshTools() override;
	
	virtual const TArray<TSharedRef<IModelContextProtocolResourceProvider>>& GetResourceProviders() const override;
	virtual void AddResourceProvider(const TSharedRef<IModelContextProtocolResourceProvider>& ResourceProvider) override;
	virtual bool RemoveResourceProvider(const TSharedRef<IModelContextProtocolResourceProvider>& ResourceProvider) override;
	//~ End IModelContextProtocolModule implementation
	
	//~ Begin IModuleInterface implementation
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	//~ End IModuleInterface implementation

	//~ Begin FGCObject implementation
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override;
	//~ End FGCObject implementation
protected:

	FOnRefreshTools OnRefreshToolsDelegate;
	TArray<TSharedRef<IModelContextProtocolTool>> Tools;
	TArray<TSharedRef<IModelContextProtocolResourceProvider>> ResourceProviders;
};
