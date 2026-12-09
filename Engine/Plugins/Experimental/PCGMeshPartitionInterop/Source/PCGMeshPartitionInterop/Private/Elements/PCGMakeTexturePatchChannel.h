// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	/**
	 * Only relevant when the height channel uses Min or Max blend mode. When true, the weights are not applied in areas where the height
	 * data was ignored due to being above/below the current values in Min/Max blend mode.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings, meta = (PCG_Overridable, EditCondition = "ChannelType == EPCGTexturePatchChannelType::Weight", EditConditionHides))
	bool bApplyHeightMinMaxBlend = false;

	/**
	 * When using 'Apply Height Min Max Blend', the range of heights across which the weights blend. If equal to the height channel's
	 * softness parameter, heights blended by the softness also have their weights linearly blended.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings, meta = (PCG_Overridable, ClampMin = "0", UIMax = "1000",
		EditCondition = "ChannelType == EPCGTexturePatchChannelType::Weight && bApplyHeightMinMaxBlend", EditConditionHides))
	double HeightMinMaxBlendDistance = 0.0;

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
