// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/PCGPythonScriptBase.h"

#include "PCGPythonDataProcessor.generated.h"

/**
 * Execute a Python script with direct access to PCG data collections.
 * Dynamic pins accept any PCG data type with multi-connection and multi-data.
 * The user receives an FPCGDataCollection for input and builds one for output.
 */
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGPythonDataProcessorSettings : public UPCGPythonScriptSettingsBase
{
	GENERATED_BODY()

	UPCGPythonDataProcessorSettings();

	static const FString DefaultInlineScript;

public:
#if WITH_EDITOR
	//~Begin UPCGSettings interface
	virtual FName GetDefaultNodeName() const override;
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif // WITH_EDITOR

protected:
	virtual FPCGElementPtr CreateElement() const override;
	//~End UPCGSettings interface

public:
	//~Begin IPCGDynamicPinsProvider interface
	virtual TArray<FPCGPinProperties> GetStaticPinProperties(EPCGPinDirection Direction) const override;
	//~End IPCGDynamicPinsProvider interface

protected:
	//~Begin UPCGPythonScriptSettingsBase interface
	virtual const FString& GetDefaultInlineScript() const override { return DefaultInlineScript; }
	//~End UPCGPythonScriptSettingsBase interface
};

class FPCGPythonDataProcessorElement : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }
	virtual bool IsCacheable(const UPCGSettings* InSettings) const override { return false; }
};
