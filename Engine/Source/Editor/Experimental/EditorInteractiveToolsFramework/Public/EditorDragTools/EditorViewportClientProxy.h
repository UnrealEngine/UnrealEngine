// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

class AActor;
class FEditorViewportClientBase;
class UInteractiveToolsContext;
struct FWorldSelectionElementArgs;

#define UE_API EDITORINTERACTIVETOOLSFRAMEWORK_API

class IEditorViewportClientProxy : public TSharedFromThis<IEditorViewportClientProxy>
{
public:
	virtual ~IEditorViewportClientProxy() = default;

	UE_DEPRECATED(5.7, "Please use the version taking UInteractiveToolsContext* as argument")
	UE_API static IEditorViewportClientProxy* CreateViewportClientProxy(FEditorViewportClientBase* InViewportClient);
	UE_API static IEditorViewportClientProxy* CreateViewportClientProxy(UInteractiveToolsContext* InInteractiveToolsContext);

	virtual bool IsActorVisible(const AActor* InActor) const = 0;

	virtual const TArray<FName> GetHiddenLayers() const = 0;

	virtual FEditorViewportClientBase* GetEditorViewportClient() const = 0;
};

class FEditorViewportClientProxy : public IEditorViewportClientProxy
{
public:
	FEditorViewportClientProxy(UInteractiveToolsContext* InInteractiveToolsContext);

	virtual bool IsActorVisible(const AActor* InActor) const override;
	virtual const TArray<FName> GetHiddenLayers() const override;
	virtual FEditorViewportClientBase* GetEditorViewportClient() const override;

private:
	TWeakObjectPtr<UInteractiveToolsContext> InteractiveToolsContextWeak;
};

class FLevelEditorViewportClientProxy : public IEditorViewportClientProxy
{
public:
	FLevelEditorViewportClientProxy(UInteractiveToolsContext* InInteractiveToolsContext);

	virtual bool IsActorVisible(const AActor* InActor) const override;
	virtual const TArray<FName> GetHiddenLayers() const override;
	virtual FEditorViewportClientBase* GetEditorViewportClient() const override;

private:
	TWeakObjectPtr<UInteractiveToolsContext> InteractiveToolsContextWeak;
};

#undef UE_API
