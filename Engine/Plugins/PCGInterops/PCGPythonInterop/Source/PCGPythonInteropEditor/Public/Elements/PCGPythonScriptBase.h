// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGDynamicPins.h"
#include "PCGSettings.h"
#include "Metadata/PCGDefaultValueInterface.h"
#include "Metadata/PCGInlineConstantInterface.h"

#include "PCGPythonScriptBase.generated.h"

UENUM()
enum class EPCGPythonScriptInputMethod
{
	Input UMETA(Tooltip = "Execute the Python script from an input data or inline."),
	File UMETA(Tooltip = "Execute the Python script from a selected file.")
};

// @todo_pcg: Move the default value, pin type sync, and variable tooltip policy into the Execute node or a helper. Share one execution path with the Data Processor node.

/** Shared settings for the PCG nodes that run a Python script. Each derived node defines what its pins mean to the script. */
UCLASS(MinimalAPI, Abstract, BlueprintType, ClassGroup = (Procedural))
class UPCGPythonScriptSettingsBase : public UPCGSettings, public IPCGDynamicPinsProvider, public IPCGSettingsDefaultValueProvider
{
	GENERATED_BODY()

public:
	/** Label of the static pin that carries the script text. */
	static PCGPYTHONINTEROPEDITOR_API const FName ScriptSourcePinLabel;

	/** Returns the pin type of an attribute set that holds values of the given metadata type. */
	static PCGPYTHONINTEROPEDITOR_API FPCGDataTypeIdentifier MakeAttributeSetPinType(EPCGMetadataTypes ValueType);

	//~Begin UObject interface
	virtual bool CanEditChange(const FProperty* InProperty) const override;
	virtual EPCGChangeType GetChangeTypeForProperty(const FName& InPropertyName) const override;
	//~End UObject interface

	//~Begin UPCGSettings interface
	virtual EPCGSettingsType GetType() const override;
	virtual FString GetAdditionalTitleInformation() const override;
	virtual bool CanCullTaskIfUnwired() const override { return false; }

	virtual bool HasDynamicPins() const override { return true; }
	virtual bool IsEditorOnlySettings() const override { return true; }
	virtual EPCGNodeCapabilities GetNodeCapabilities() const override { return EPCGNodeCapabilities::ExecutesArbitraryCode | EPCGNodeCapabilities::EditorOnly; }
	virtual bool IsInputPinRequiredByExecution(const UPCGPin* InPin) const override;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	//~End UPCGSettings interface

public:
	//~Begin IPCGDynamicPinsProvider interface
	virtual const FPCGDynamicPinContainer* GetDynamicPinContainer(EPCGPinDirection Direction) const override;
	virtual FPCGDynamicPinContainer* GetMutableDynamicPinContainer(EPCGPinDirection Direction) override;
	// Derived nodes declare their own static pins.
	virtual TArray<FPCGPinProperties> GetStaticPinProperties(EPCGPinDirection Direction) const override { return {}; }
	virtual FPCGPinProperties CreateDefaultDynamicPin(EPCGPinDirection Direction) const override;
	virtual bool CanUserRenameDynamicPin(EPCGPinDirection Direction) const override { return true; }
	virtual bool IsDynamicPinLabelReserved(FName Label) const override;
	virtual void OnPinRenamed(FName OldLabel, FName NewLabel, EPCGPinDirection Direction) override;
	virtual void OnPinRemoved(FName RemovedLabel, EPCGPinDirection Direction) override;
	virtual void OnPinTypeChanged(FName Label, const FPCGDataTypeIdentifier& NewType, EPCGPinDirection Direction) override;
	//~End IPCGDynamicPinsProvider interface

	//~Begin IPCGSettingsDefaultValueProvider interface
	virtual bool DefaultValuesAreEnabled() const override;
	virtual bool IsPinDefaultValueEnabled(FName PinLabel) const override;
	virtual bool IsPinDefaultValueActivated(FName PinLabel) const override;
	virtual EPCGMetadataTypes GetPinDefaultValueType(FName PinLabel) const override;
	virtual bool CreateInitialDefaultValueAttribute(FName PinLabel, UPCGMetadata* OutMetadata) const override;

	virtual bool IsPinDefaultValueMetadataTypeValid(FName PinLabel, EPCGMetadataTypes DataType) const override;
	virtual void ResetDefaultValues() override;
	virtual void ResetDefaultValue(FName PinLabel) override;
	virtual void SetPinDefaultValue(FName PinLabel, const FString& DefaultValue, bool bCreateIfNeeded = false) override;
	virtual void ConvertPinDefaultValueMetadataType(FName PinLabel, EPCGMetadataTypes DataType) override;
	virtual void SetPinDefaultValueIsActivated(FName PinLabel, bool bIsActivated, bool bDirtySettings = true) override;
	virtual FString GetPinDefaultValueAsString(FName PinLabel) const override;
	virtual FString GetPinInitialDefaultValueString(FName PinLabel) const override;
	virtual EPCGSettingDefaultValueExtraFlags GetDefaultValueExtraFlags(FName PinLabel) const override;

protected:
	virtual EPCGMetadataTypes GetPinInitialDefaultValueType(FName PinLabel) const override;
	//~End IPCGSettingsDefaultValueProvider interface

public:
	/** Creates a Param Data holding the inline constant currently set on the given dynamic input pin. */
	const UPCGParamData* CreateDynamicPinDefaultValueParamData(FPCGContext* InContext, FName PinLabel) const;

	/**
	 * Resolves the script text from the Source pin, its inline constant, or the configured .py file.
	 * Logs the reason on the graph and returns false when the configured source cannot be read.
	 */
	bool ResolveScript(FPCGContext* InContext, FString& OutScript) const;

	/** The method for receiving the intended Python source. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings)
	EPCGPythonScriptInputMethod ScriptInputMethod = EPCGPythonScriptInputMethod::Input;

	/** Which attribute to use as a script source. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings, meta = (PCG_Overridable, EditCondition = "ScriptInputMethod == EPCGPythonScriptInputMethod::Input", EditConditionHides))
	FPCGAttributePropertyInputSelector ScriptSource;

	/** The path to the .py file that will be executed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings, meta = (PCG_Overridable, EditCondition = "ScriptInputMethod == EPCGPythonScriptInputMethod::File", EditConditionHides, FilePathFilter = "Python files (*.py)|*.py"))
	FFilePath ScriptPath;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings, AdvancedDisplay, meta = (PCG_Overridable))
	bool bMuteEditorToast = false;

	/** Logs the full Python script this node generates each time it runs. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings, AdvancedDisplay)
	bool bLogGeneratedScript = false;

	UFUNCTION()
	static bool SupportsComposition() { return true; }

	UPROPERTY()
	FPCGDynamicPinContainer InputDynamicPins;

	UPROPERTY()
	FPCGDynamicPinContainer OutputDynamicPins;

	UPROPERTY()
	FPCGInlineConstantState DynamicPinInlineConstants;

protected:
	/** The script this node starts with, before the user edits it. Derived nodes supply their own. */
	virtual const FString& GetDefaultInlineScript() const;

	/** Returns true if the dynamic input pins accept an inline constant when left unconnected. */
	virtual bool DynamicPinsSupportDefaultValues() const { return false; }

	/** Returns the metadata type a dynamic input pin's inline constant starts out as. */
	virtual EPCGMetadataTypes GetDynamicPinInitialDefaultValueType() const { return EPCGMetadataTypes::Double; }

	/** Returns true if the tooltip of a dynamic pin should name the Python variable the pin becomes. */
	virtual bool DescribesPinsAsVariables() const { return false; }

	/** Returns true if the dynamic input pin's inline constant can hold this metadata type. */
	virtual bool IsDynamicPinDefaultValueTypeValid(EPCGMetadataTypes DataType) const { return false; }

	/**
	 * Registers a dynamic input pin for inline constants the first time the user touches it, activated so that
	 * ConvertPinDefaultValueMetadataType can run on it. Unknown falls back to the node's initial type.
	 */
	void RegisterDynamicPinDefaultValue(FName PinLabel, EPCGMetadataTypes InitialType = EPCGMetadataTypes::Unknown);

	/** Converts the inline constant of a dynamic input pin to the given type, whether or not the constant is activated. */
	void ConvertDynamicPinConstantType(FName PinLabel, EPCGMetadataTypes ValueType);

	/** Gives the inline constant of a dynamic input pin the value type its pin has. Returns true if the constant type changed. */
	bool SyncConstantTypeToDynamicPin(FName PinLabel);

	/** Derived constructors seed this with their own default script. */
	UPROPERTY()
	FString InlineScript;

private:
	UPROPERTY()
	bool bIsDefaultValueActivated = true;
};
