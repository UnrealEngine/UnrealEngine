// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "PVMeshBuilderBaseSettings.h"

#include "Containers/Array.h"

#include "DataTypes/PVMeshBuilderParams.h"

#include "PVMeshLODSettings.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVMeshLODSettings : public UPVMeshBuilderBaseSettings
{
	GENERATED_BODY()

public:
	UPVMeshLODSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("MeshLODSettings")); }
	virtual FText GetDefaultNodeTitle() const override;
#endif

protected:
	virtual FPCGDataTypeIdentifier GetOutputPinTypeIdentifier() const override;
	virtual FPCGElementPtr CreateElement() const override;

public:
	UPROPERTY(EditAnywhere, Category = "LODs", meta = (ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVMeshBuilderLODChainParams LODSettings;
};

class FPVMeshLODSettingsElement : public FPVBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
