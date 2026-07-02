// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

class AActor;
class FEditorViewportClientBase;
class UModeManagerInteractiveToolsContext;
struct FWorldSelectionElementArgs;

#define UE_API EDITORINTERACTIVETOOLSFRAMEWORK_API

class IEditorViewportClientProxy : public TSharedFromThis<IEditorViewportClientProxy>
{
public:
	virtual ~IEditorViewportClientProxy() = default;

	UE_DEPRECATED(5.7, "Please use the version taking UModeManagerInteractiveToolsContext* as argument")
	UE_API static IEditorViewportClientProxy* CreateViewportClientProxy(FEditorViewportClientBase* InViewportClient);
	UE_API static IEditorViewportClientProxy* CreateViewportClientProxy(UModeManagerInteractiveToolsContext* InInteractiveToolsContext);

	virtual bool IsActorVisible(const AActor* InActor) const = 0;

	virtual const TArray<FName> GetHiddenLayers() const = 0;

	virtual FEditorViewportClientBase* GetEditorViewportClient() const = 0;
};

class FEditorViewportClientProxy : public IEditorViewportClientProxy
{
public:
	FEditorViewportClientProxy(UModeManagerInteractiveToolsContext* InInteractiveToolsContext);

	virtual bool IsActorVisible(const AActor* InActor) const override;
	virtual const TArray<FName> GetHiddenLayers() const override;
	virtual FEditorViewportClientBase* GetEditorViewportClient() const override;

private:
	TWeakObjectPtr<UModeManagerInteractiveToolsContext> InteractiveToolsContextWeak;
};

class FLevelEditorViewportClientProxy : public IEditorViewportClientProxy
{
public:
	FLevelEditorViewportClientProxy(UModeManagerInteractiveToolsContext* InInteractiveToolsContext);

	virtual bool IsActorVisible(const AActor* InActor) const override;
	virtual const TArray<FName> GetHiddenLayers() const override;
	virtual FEditorViewportClientBase* GetEditorViewportClient() const override;

private:
	TWeakObjectPtr<UModeManagerInteractiveToolsContext> InteractiveToolsContextWeak;
};

#undef UE_API
