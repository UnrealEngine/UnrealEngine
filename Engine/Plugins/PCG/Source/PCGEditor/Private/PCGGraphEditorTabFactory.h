// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGEditorGraph.h"
#include "WorkflowOrientedApp/WorkflowUObjectDocuments.h"

class FPCGEditor;
class SGraphEditor;

struct FPCGGraphEditorDocumentTabFactory : public FDocumentTabFactoryForObjects<UPCGEditorGraph>
{
public:
	DECLARE_DELEGATE_RetVal_TwoParams(TSharedRef<SGraphEditor>, FOnCreateGraphEditorWidget, TSharedPtr<FTabInfo>, UPCGEditorGraph*);
public:
	FPCGGraphEditorDocumentTabFactory(TSharedPtr<FPCGEditor> InEditorPtr, FOnCreateGraphEditorWidget InCreateGraphEditorWidgetCallback);

	virtual void OnTabActivated(TSharedPtr<SDockTab> InTab) const override;
	virtual void OnTabBackgrounded(TSharedPtr<SDockTab> InTab) const override;
	virtual void OnTabRefreshed(TSharedPtr<SDockTab> InTab) const override;
	virtual void SaveState(TSharedPtr<SDockTab> InTab, TSharedPtr<FTabPayload> InPayload) const override;
	virtual bool SupportsObjectType(UObject* InDocumentID) const override;

protected:
	static FText GetTabTitle(TWeakObjectPtr<UPCGEditorGraph> InWeakEditorGraph);

	TSharedPtr<FPCGEditor> GetPCGEditor() const;

	virtual TAttribute<FText> ConstructTabNameForObject(UPCGEditorGraph* InEditorGraph) const override;
	virtual TSharedRef<SWidget> CreateTabBodyForObject(const FWorkflowTabSpawnInfo& InInfo, UPCGEditorGraph* InEditorGraph) const override;
	virtual const FSlateBrush* GetTabIconForObject(const FWorkflowTabSpawnInfo& InInfo, UPCGEditorGraph* InEditorGraph) const override;

protected:
	FOnCreateGraphEditorWidget OnCreateGraphEditorWidget;
};
