// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"
#include "Input/Reply.h" // IWYU pragma: keep
#include "UObject/WeakObjectPtrTemplates.h"

class UPCGInteractiveToolSettings;
class UPCGGraphInstance;

class FPCGInteractiveToolSettingsDetails : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	FPCGInteractiveToolSettingsDetails();
	virtual ~FPCGInteractiveToolSettingsDetails() override;

	void RegisterDelegates();
	void UnregisterDelegates();
	
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
	virtual void CustomizeDetails(const TSharedPtr<IDetailLayoutBuilder>& DetailBuilder) override;
private:
	void Rebuild(UObject* Object, const FPropertyChangedChainEvent& PropertyChangedChainEvent);

private:
	TWeakObjectPtr<UPCGInteractiveToolSettings> ToolSettings;
	TWeakPtr<IDetailLayoutBuilder> DetailLayoutBuilder;
};
