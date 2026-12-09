// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NiagaraTypes.h"
#include "Delegates/Delegate.h"
#include "Templates/SharedPointer.h"
#include "ViewModels/Stack/NiagaraStackEntry.h"

class FNiagaraEmitterHandleViewModel;
class FNiagaraEmitterViewModel;
struct FNiagaraRendererCreationInfo;
class UNiagaraClipboardRenderer;
class UNiagaraEmitter;
class UNiagaraRendererProperties;
class UNiagaraStatelessEmitter;

class INiagaraStackRenderersOwner
{
public:
	virtual ~INiagaraStackRenderersOwner() = default;

	virtual bool IsValid() const = 0;
	virtual UObject* GetOwnerObject() const = 0;
	virtual void GetRenderers(TArray<UNiagaraRendererProperties*>& OutRenderers) const = 0;
	virtual bool SupportsRendererClass(const UClass* RendererClass) const = 0;

	/** These open no transaction; the paste or drop adding the copy owns it. */
	virtual UNiagaraRendererProperties* AddRendererCopy(const UNiagaraRendererProperties& Source, int32 Index = INDEX_NONE) = 0;
	virtual UNiagaraRendererProperties* PasteRenderer(const UNiagaraClipboardRenderer& ClipboardRenderer) = 0;
	virtual UNiagaraRendererProperties* AddNewRenderer(const FNiagaraRendererCreationInfo& CreationInfo) = 0;
	virtual void RemoveRenderer(UNiagaraRendererProperties* Renderer) = 0;
	virtual bool CanMoveRenderer(const UNiagaraRendererProperties* Renderer, int32 NewIndex, bool bIsForDataProcessingOnly = false) const = 0;
	virtual void MoveRenderer(UNiagaraRendererProperties* Renderer, int32 NewIndex, bool bIsForDataProcessingOnly = false) = 0;

	virtual bool HasBaseRenderer(UNiagaraRendererProperties* Renderer) const = 0;
	virtual bool IsRendererDifferentFromBase(UNiagaraRendererProperties* Renderer) const = 0;
	virtual void ResetRendererToBase(UNiagaraRendererProperties* Renderer) const = 0;

	virtual bool ShouldShowRendererItemsInOverview() const = 0;
	virtual UNiagaraStackEntry::EIconMode GetSupportedIconMode() const = 0;
	virtual const FSlateBrush* GetIconBrush() const = 0;
	virtual FText GetIconText() const = 0;

	virtual FSimpleDelegate& OnRenderersChanged() = 0;
};

class FNiagaraStackRenderersOwner : public INiagaraStackRenderersOwner
{
public:
	virtual bool SupportsRendererClass(const UClass* RendererClass) const override;

	virtual bool IsValid() const override;
	virtual UObject* GetOwnerObject() const override;
	virtual void GetRenderers(TArray<UNiagaraRendererProperties*>& OutRenderers) const override;
	virtual UNiagaraRendererProperties* AddRendererCopy(const UNiagaraRendererProperties& Source, int32 Index = INDEX_NONE) override;
	virtual UNiagaraRendererProperties* PasteRenderer(const UNiagaraClipboardRenderer& ClipboardRenderer) override;
	virtual UNiagaraRendererProperties* AddNewRenderer(const FNiagaraRendererCreationInfo& CreationInfo) override;
	virtual void RemoveRenderer(UNiagaraRendererProperties* Renderer) override;
	virtual bool CanMoveRenderer(const UNiagaraRendererProperties* Renderer, int32 NewIndex, bool bIsForDataProcessingOnly = false) const override;
	virtual void MoveRenderer(UNiagaraRendererProperties* Renderer, int32 NewIndex, bool bIsForDataProcessingOnly = false) override;
	virtual bool HasBaseRenderer(UNiagaraRendererProperties* Renderer) const override;
	virtual bool IsRendererDifferentFromBase(UNiagaraRendererProperties* Renderer) const override;
	virtual void ResetRendererToBase(UNiagaraRendererProperties* Renderer) const override;

	virtual bool ShouldShowRendererItemsInOverview() const override { return true; }
	virtual UNiagaraStackEntry::EIconMode GetSupportedIconMode() const override { return UNiagaraStackEntry::EIconMode::None; }
	virtual const FSlateBrush* GetIconBrush() const override { return nullptr; }
	virtual FText GetIconText() const override { return FText(); }

	virtual FSimpleDelegate& OnRenderersChanged() override { return OnRenderersChangedDelegate; }

protected:
	TSharedPtr<FNiagaraEmitterHandleViewModel> PinEmitterHandleViewModel() const;
	TWeakPtr<FNiagaraEmitterHandleViewModel> EmitterHandleViewModelWeak;

private:
	FSimpleDelegate OnRenderersChangedDelegate;
};

class FNiagaraStackRenderersOwnerStandard : public FNiagaraStackRenderersOwner, public TSharedFromThis<FNiagaraStackRenderersOwnerStandard>
{
public:
	static TSharedRef<INiagaraStackRenderersOwner> CreateShared(TSharedRef<FNiagaraEmitterHandleViewModel> EmitterHandleViewModel);
	void Initialize(TSharedRef<FNiagaraEmitterHandleViewModel> EmitterHandleViewModel);

	~FNiagaraStackRenderersOwnerStandard();

private:
	void EmitterRenderersChanged() { OnRenderersChanged().ExecuteIfBound(); }

private:
	TWeakObjectPtr<UNiagaraEmitter> DelegateEmitterWeak;
};

class FNiagaraStackRenderersOwnerStateless : public FNiagaraStackRenderersOwner, public TSharedFromThis<FNiagaraStackRenderersOwnerStateless>
{
public:
	static TSharedRef<INiagaraStackRenderersOwner> CreateShared(TSharedRef<FNiagaraEmitterHandleViewModel> EmitterHandleViewModel);
	void Initialize(TSharedRef<FNiagaraEmitterHandleViewModel> EmitterHandleViewModel);

	~FNiagaraStackRenderersOwnerStateless();

	virtual bool ShouldShowRendererItemsInOverview() const override { return true; }
	virtual UNiagaraStackEntry::EIconMode GetSupportedIconMode() const override { return UNiagaraStackEntry::EIconMode::Brush; }
	virtual const FSlateBrush* GetIconBrush() const override;

private:
	void EmitterRenderersChanged() { OnRenderersChanged().ExecuteIfBound(); }

private:
	TWeakObjectPtr<UNiagaraStatelessEmitter> DelegateEmitterWeak;
};
