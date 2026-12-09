// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGData.h"
#include "Data/PCGDataPtrWrapper.h"
#include "Data/Registry/PCGDataType.h"

#include "PCGTexturePatchChannelData.generated.h"

class UPCGTexture2DSingleBaseData;

namespace UE::MeshPartition
{

//~ These mirror the MeshPartitionEditor texture patch enums, which can't be used by this runtime module's properties.

/** How the values of the texture are applied. See ETexturePatchBlendMode. */
UENUM(BlueprintType)
enum class EPCGTexturePatchBlendMode : uint8
{
	/** The value is the target position (in patch Z), blended with the current position using alpha/falloff. */
	Set,
	/** The value is an offset added to the current position (in patch Z). */
	Additive,
	/** Like Set, but only moves vertices down. */
	Min,
	/** Like Set, but only moves vertices up. */
	Max
};

/** Where the alpha used to blend the texture values comes from. See ETexturePatchAlphaMode. */
UENUM(BlueprintType)
enum class EPCGTexturePatchAlphaMode : uint8
{
	/** Alpha is always 1. */
	AlwaysOne,
	/** Alpha is 0 where the texture value is (near) zero, 1 elsewhere. */
	SelfMask,
	/** Alpha is read from another channel of the same texture. */
	ThisAlphaChannel
};

/** How the patch effect falls off towards its edges. See ETexturePatchFalloffMode. */
UENUM(BlueprintType)
enum class EPCGTexturePatchFalloffMode : uint8
{
	Linear,
	Smooth
};

/** What a texture patch channel drives. */
UENUM(BlueprintType)
enum class EPCGTexturePatchChannelType : uint8
{
	/** Height displacement. A texture patch has at most one height channel. */
	Height,
	/** A mesh partition weight channel. */
	Weight
};

/** Settings of one texture patch channel (height or weight). See UTexturePatchEntry for details. */
USTRUCT(BlueprintType)
struct FPCGTexturePatchChannelParams
{
	GENERATED_BODY()

	/** Channel of the texture to sample. R: 0, G: 1, B: 2, A: 3. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Channel, meta = (ClampMin = "0", ClampMax = "3"))
	int32 TextureChannelIndex = 0;

	/** How to scale values read from the texture. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Channel)
	double EncodingScale = 1.0;

	/** Texture value that is considered 0. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Channel)
	double ZeroInEncoding = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Channel)
	EPCGTexturePatchBlendMode BlendMode = EPCGTexturePatchBlendMode::Set;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Channel)
	EPCGTexturePatchAlphaMode AlphaMode = EPCGTexturePatchAlphaMode::SelfMask;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Channel, meta = (ClampMin = "0", ClampMax = "3", EditCondition = "AlphaMode == EPCGTexturePatchAlphaMode::ThisAlphaChannel", EditConditionHides))
	int32 AlphaChannelIndex = 3;

	/** With SelfMask alpha, values whose absolute value is at most this are masked out. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Channel, meta = (ClampMin = "0", EditCondition = "AlphaMode == EPCGTexturePatchAlphaMode::SelfMask", EditConditionHides))
	double SelfMaskTolerance = 0.001;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Channel)
	EPCGTexturePatchFalloffMode FalloffMode = EPCGTexturePatchFalloffMode::Smooth;

	/** Distance (in local space) across which the patch effect falls off from its edges. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Channel, meta = (ClampMin = "0"))
	float FalloffDistance = 0.f;

	/** When not 0, the patch corners are rounded with this radius. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Channel, meta = (ClampMin = "0"))
	float CornerRadius = 0.f;
};

namespace PCGTexturePatchChannel
{
	/** Default encoding of a channel type, matching UTexturePatchHeightEntry / UTexturePatchWeightEntry. */
	inline void GetDefaultEncoding(EPCGTexturePatchChannelType InType, double& OutEncodingScale, double& OutZeroInEncoding)
	{
		// Height values typically are in [0,1] with 0.5 as the zero.
		const bool bIsHeight = (InType == EPCGTexturePatchChannelType::Height);
		OutEncodingScale = bIsHeight ? 1000.0 : 1.0;
		OutZeroInEncoding = bIsHeight ? 0.5 : 0.0;
	}

	inline FPCGTexturePatchChannelParams MakeDefaultParams(EPCGTexturePatchChannelType InType)
	{
		FPCGTexturePatchChannelParams Params;
		GetDefaultEncoding(InType, Params.EncodingScale, Params.ZeroInEncoding);
		return Params;
	}

	/**
	 * Call after the channel type changed to InNewType: resets the encoding to InNewType's defaults if it equals the other type's defaults.
	 * Only values are compared, so don't call it for an explicitly set (e.g. overridden) encoding.
	 */
	inline void ApplyChannelTypeChangeToEncoding(EPCGTexturePatchChannelType InNewType, FPCGTexturePatchChannelParams& InOutParams)
	{
		const EPCGTexturePatchChannelType OtherType = (InNewType == EPCGTexturePatchChannelType::Height) ? EPCGTexturePatchChannelType::Weight : EPCGTexturePatchChannelType::Height;

		double OtherEncodingScale, OtherZeroInEncoding;
		GetDefaultEncoding(OtherType, OtherEncodingScale, OtherZeroInEncoding);

		if (InOutParams.EncodingScale == OtherEncodingScale && InOutParams.ZeroInEncoding == OtherZeroInEncoding)
		{
			GetDefaultEncoding(InNewType, InOutParams.EncodingScale, InOutParams.ZeroInEncoding);
		}
	}
}

USTRUCT(meta = (PCG_DataTypeDisplayName = "Texture Patch Channel"))
struct FPCGDataTypeInfoTexturePatchChannel : public FPCGDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO()
};

/**
 * A texture (asset, render target or GPU texture) bundled with the settings of the texture patch channel it drives: the height, or a
 * named weight channel. Consumed by the Mesh Partition Texture Patch Instance Spawner.
 */
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGTexturePatchChannelData : public UPCGData
{
	GENERATED_BODY()

public:
	UPCGTexturePatchChannelData(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	//~ Begin UPCGData interface
	PCG_ASSIGN_TYPE_INFO(FPCGDataTypeInfoTexturePatchChannel)
	virtual bool IsCacheable() const override;
	virtual void ReleaseTransientResources(const TCHAR* InReason = nullptr) override;
	virtual FPCGCrc ComputeCrc(bool bFullDataCrc) const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
	virtual UPCGData* DuplicateData(FPCGContext* Context, bool bInitializeMetadata = true) const override;
	virtual bool HasCachedLastSelector() const override;
	virtual FPCGAttributePropertyInputSelector GetCachedLastSelector() const override;
	virtual void SetLastSelector(const FPCGAttributePropertySelector& InSelector) override;
#if !NO_LOGGING
	virtual bool GetDescriptionString(const FPCGDescriptionParams& Params, FString* OutDescription) const override;
#endif // !NO_LOGGING
	//~ End UPCGData interface

	//~ Begin UObject interface
	virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;
	//~ End UObject interface

	void Initialize(const UPCGTexture2DSingleBaseData* InTextureData, EPCGTexturePatchChannelType InChannelType, FName InWeightChannelName,
		bool bInApplyHeightMinMaxBlend, double InHeightMinMaxBlendDistance, const FPCGTexturePatchChannelParams& InParams);

	PCGMESHPARTITIONINTEROP_API const UPCGTexture2DSingleBaseData* GetTextureData() const;
	EPCGTexturePatchChannelType GetChannelType() const { return ChannelType; }
	FName GetWeightChannelName() const { return WeightChannelName; }
	bool GetApplyHeightMinMaxBlend() const { return bApplyHeightMinMaxBlend; }
	double GetHeightMinMaxBlendDistance() const { return HeightMinMaxBlendDistance; }
	const FPCGTexturePatchChannelParams& GetParams() const { return Params; }

private:
	/**
	 * The wrapped texture. The data ptr wrapper counts as a reference, so the texture keeps its transient resources (e.g. GPU texture)
	 * while this data is alive. The texture is not part of this data's network (no VisitDataNetwork override), so releasing this data
	 * doesn't release resources other data may share: ReleaseTransientResources drops the reference instead, and GetResourceSizeEx
	 * accounts for the texture memory.
	 * Caveats:
	 * - Releasing another data whose network includes the texture still releases its resources. The spawner then reports a readback failure.
	 * - The texture isn't reoutered with this data when output data is retained or exported, so a persisted channel has no transient texture.
	 */
	UPROPERTY()
	FPCGDataPtrWrapper TextureData;

	UPROPERTY()
	EPCGTexturePatchChannelType ChannelType = EPCGTexturePatchChannelType::Height;

	UPROPERTY()
	FName WeightChannelName;

	UPROPERTY()
	bool bApplyHeightMinMaxBlend = false;

	UPROPERTY()
	double HeightMinMaxBlendDistance = 0.0;

	UPROPERTY()
	FPCGTexturePatchChannelParams Params;

	/** Latest attribute manipulated on this data, to resolve @Last. */
	UPROPERTY()
	FPCGAttributePropertyInputSelector CachedLastSelector;

	UPROPERTY()
	bool bHasCachedLastSelector = false;
};

} // namespace UE::MeshPartition
