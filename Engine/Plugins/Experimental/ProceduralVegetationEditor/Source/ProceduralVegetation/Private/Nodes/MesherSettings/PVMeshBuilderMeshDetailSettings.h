// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "PVMeshBuilderBaseSettings.h"
#include "DataTypes/PVMeshBuilderParams.h"
#include "PVMeshBuilderMeshDetailSettings.generated.h"

/** Replaced by UPVMeshLODSettings, which holds the same parameters once per level of detail. */
UCLASS(BlueprintType, ClassGroup = (Procedural),
	meta=(DeprecatedNode, DeprecationMessage="Use Mesh LOD Settings instead. This node drives a single LOD."))
class UPVMeshBuilderMeshDetailSettings : public UPVMeshBuilderBaseSettings
{
	GENERATED_BODY()

public:
	UPVMeshBuilderMeshDetailSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("MeshBuilderMeshDetailSettings")); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;

	/** Warns when this node still sets a Skeletal Resolution, which the LOD chain owns instead. */
	virtual void PostLoad() override;

	virtual void ApplyDeprecationBeforeUpdatePins(UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InInputPins,
		TArray<TObjectPtr<UPCGPin>>& InOutputPins) override;
	virtual void ApplyDeprecation(UPCGNode* InOutNode) override;
#endif

protected:
	virtual FPCGDataTypeIdentifier GetOutputPinTypeIdentifier() const override;
	virtual FPCGElementPtr CreateElement() const override;

public:
	//~ Stays PCG_Overridable, so a saved graph keeps the override pins it already has.
	UPROPERTY(EditAnywhere, Category = "Mesh Details", meta = (ShowOnlyInnerProperties, PCG_Overridable))
	FPVMeshBuilderMeshDetailParams Params;

#if WITH_EDITOR
private:
	/** Whether the output pin had edges when loading started. */
	bool bHadOutputEdgesBeforeRetarget = false;
#endif
};

class FPVMeshBuilderMeshDetailSettingsElement : public FPVBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
