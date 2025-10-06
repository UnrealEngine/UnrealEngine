// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGControlFlow.h"

#include "PCGPlatformSwitch.generated.h"

namespace ERHIFeatureLevel { enum Type : int; }

/** Statically activates/deactivates output pins based on the current platform/platform group. */
UCLASS(BlueprintType, ClassGroup = (Procedural), meta=(Keywords = "if branch platform"))
class UPCGPlatformSwitchSettings : public UPCGControlFlowSettings
{
	GENERATED_BODY()

public:
	//~ Begin UObject interface
#if WITH_EDITOR
	virtual void PostInitProperties();
	virtual void PostLoad() override;
	virtual void PostDuplicate(bool bDuplicateForPIE) override;
	virtual void PostEditImport() override;
	virtual void PreSave(FObjectPreSaveContext ObjectSaveContext) override;
	virtual void BeginDestroy() override;
#endif
	//~ End UObject interface

	//~ Begin UPCGSettings interface
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("PlatformSwitch")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("FPCGPlatformSwitchElement", "NodeTitle", "Platform Switch"); }
	virtual FText GetNodeTooltipText() const override;
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::ControlFlow; }
#endif // WITH_EDITOR
	virtual bool HasDynamicPins() const override { return true; }
	virtual bool IsPinStaticallyActive(const FName& PinLabel) const override;
	virtual bool IsPinUsedByNodeExecution(const UPCGPin* InPin) const override;
	virtual FString GetAdditionalTitleInformation() const override;
	virtual bool HasFlippedTitleLines() const override { return true; }
	virtual bool CanCullTaskIfUnwired() const override { return false; } // Useful to run unwired to only cull downstream nodes.

protected:
#if WITH_EDITOR
	virtual EPCGChangeType GetChangeTypeForProperty(const FName& InPropertyName) const override;
#endif
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
	//~ End UPCGSettings interface

#if WITH_EDITOR
	void SetupPreviewPlatformChangeEvents();
	void TearDownPreviewPlatformChangeEvents();
	void OnPreviewPlatformChanged();
	void OnPreviewFeatureLevelChanged(ERHIFeatureLevel::Type);
#endif

public:
	/** Get the users selection, sanitized to remove None and duplicates. */
	TArray<FName> GetSanitizedPlatforms() const;

	/** Returns current platform and platform group, either by querying from editor or by using cooked values. */
	bool GetCurrentPlatformInfo(FName& OutPlatform, FName& OutPlatformGroup) const;

	/** Returns true if platform or platform group included in user's selection. */
	bool IsPlatformSelected(FName InPlatform) const;
	bool IsPlatformSelected(FName InPlatform, FName InCurrentPlatform, FName InCurrentPlatformGroup) const;

protected:
#if WITH_EDITOR
	/** List of all non-advanced input pin names. */
	UFUNCTION()
	TArray<FName> GetPlatformOptions() const;
#endif

protected:
	UPROPERTY(EditAnywhere, Category=Settings, meta = (GetOptions = "GetPlatformOptions"))
	TArray<FName> PlatformOutputs;

	/** The current platform used in cooked builds. */
	UPROPERTY()
	FName CookedPlatform;

	/** The current platform group used in cooked builds. */
	UPROPERTY()
	FName CookedPlatformGroup;

private:
#if WITH_EDITOR
	FDelegateHandle PreviewPlatformChangedHandle;
	FDelegateHandle PreviewFeatureLevelChangedHandle;
#endif
};

class FPCGPlatformSwitchElement : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
	virtual bool SupportsGPUResidentData(FPCGContext* InContext) const override { return true; }
	virtual bool SupportsBasePointDataInputs(FPCGContext* InContext) const { return true; }
};
