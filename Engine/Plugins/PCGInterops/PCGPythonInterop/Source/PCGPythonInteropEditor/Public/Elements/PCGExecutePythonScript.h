// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// @todo_pcg: Integrate IPCGCodeEditorTextProvider with SPCGCodeEditor, including a declarations pane that lists the Python names of the pins.
// @todo_pcg: Emit FPCGCompilerDiagnostic from Python traceback line numbers for inline error markers.
// @todo_pcg: Add FPCGPythonSyntaxHighlighter for Python keyword and identifier highlighting.
// @todo_pcg: Support soft object and soft class metadata types as pin values.
// @todo_pcg: Pass multi entry, multi attribute sets to Python as lists or a param data object, so a list output can feed another Python node without losing entries.
// @todo_pcg: Pass input data to Python without a copy once a read only view exists.
// @todo_pcg: Offer the remaining data types in the pin type menu.

#include "Elements/PCGPythonScriptBase.h"

#include "PCGExecutePythonScript.generated.h"

/** Executes a Python script where each dynamic pin is a Python variable of the pin's type. */
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGExecutePythonScriptSettings : public UPCGPythonScriptSettingsBase
{
	GENERATED_BODY()

	UPCGExecutePythonScriptSettings();

	// The default script to employ until replaced by the user's script.
	static const FString DefaultInlineScript;

public:
	//~Begin UPCGSettings interface
	virtual FName GetDefaultNodeName() const override;
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;

protected:
	virtual FPCGElementPtr CreateElement() const override;
	//~End UPCGSettings interface

public:
	//~Begin IPCGDynamicPinsProvider interface
	virtual TArray<FPCGPinProperties> GetStaticPinProperties(EPCGPinDirection Direction) const override;
	virtual FPCGPinProperties CreateDefaultDynamicPin(EPCGPinDirection Direction) const override;
	virtual TArray<FPCGDataTypeIdentifier> GetSelectableDynamicPinTypes(EPCGPinDirection Direction) const override;
	//~End IPCGDynamicPinsProvider interface

protected:
	//~Begin UPCGPythonScriptSettingsBase interface
	virtual const FString& GetDefaultInlineScript() const override { return DefaultInlineScript; }
	virtual bool DynamicPinsSupportDefaultValues() const override { return true; }
	virtual bool DescribesPinsAsVariables() const override { return true; }
	virtual bool IsDynamicPinDefaultValueTypeValid(EPCGMetadataTypes DataType) const override;
	//~End UPCGPythonScriptSettingsBase interface
};

class FPCGExecutePythonScriptElement : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
	// @todo_pcg: To be confirmed that python should be executed on main thread only.
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }
	// @todo_pcg: Could be a user option to run once only, etc
	virtual bool IsCacheable(const UPCGSettings* InSettings) const override { return false; }
};
