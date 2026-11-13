// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Data/PCGTexturePatchChannelData.h"
#include "PCGElement.h"
#include "PCGSettings.h"

#include "PCGMakeTexturePatchChannel.generated.h"

namespace UE::MeshPartition
{

/** Wraps each input texture with texture patch channel settings, to feed the Mesh Partition Texture Patch Instance Spawner. */
UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPCGMakeTexturePatchChannelSettings : public UPCGSettings
{
	GENERATED_BODY()

public:
	UPCGMakeTexturePatchChannelSettings();

	//~Begin UObject interface
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	//~End UObject interface

	//~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("MakeTexturePatchChannel")); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Generic; }
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
#endif
	virtual FString GetAdditionalTitleInformation() const override;
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfigureInfo) override;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
	//~End UPCGSettings interface

public:
	/**
	 * What the channel drives. Changing it (in the editor or through an override) resets the encoding to the new type's defaults, unless it was
	 * edited, or overridden along with the channel type.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings, meta = (PCG_Overridable))
	EPCGTexturePatchChannelType ChannelType = EPCGTexturePatchChannelType::Height;

	/** Mesh partition weight channel to write. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings, meta = (PCG_Overridable, EditCondition = "ChannelType == EPCGTexturePatchChannelType::Weight", EditConditionHides))
	FName WeightChannelName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings, meta = (PCG_Overridable, ShowOnlyInnerProperties))
	FPCGTexturePatchChannelParams Params;
};

class FPCGMakeTexturePatchChannelElement : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
	// The input textures are only wrapped, never sampled: don't read GPU textures back to the CPU.
	virtual bool SupportsGPUResidentData(FPCGContext* InContext) const override { return true; }
};

} // namespace UE::MeshPartition
