// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EdGraphUtilities.h"

#define UE_API RIGVMEDITOR_API

DECLARE_DELEGATE_RetVal_OneParam(TSharedPtr<class SGraphPin>, FRigVMOnCreateCustomStructPinWidget, class UEdGraphPin* /*InPin*/);

class FRigVMEdGraphPanelPinFactory : public FGraphPanelPinFactory
{
public:
	UE_API virtual FName GetFactoryName() const;

	// FGraphPanelPinFactory interface
	UE_API virtual TSharedPtr<class SGraphPin> CreatePin(class UEdGraphPin* InPin) const override;


	UE_API virtual TSharedPtr<class SGraphPin> CreatePin_Internal(class UEdGraphPin* InPin) const;

	// Game-thread only
	static UE_API void RegisterCustomStructPinWidgetProvider(TNonNullPtr<const UScriptStruct> InPinStruct, FRigVMOnCreateCustomStructPinWidget InProvider);
	
	// Game-thread only
	static UE_API void UnregisterCustomStructPinWidgetProvider(TNonNullPtr<const UScriptStruct> InPinStruct);
};

#undef UE_API
