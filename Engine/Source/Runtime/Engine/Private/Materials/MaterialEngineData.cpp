// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialEngineData.h"
#include "Materials/MaterialInstanceConstantEngineData.h"
#include "Materials/MaterialInstanceDynamicEngineData.h"
#include "Materials/MaterialInstanceEngineData.h"
#include "Materials/MaterialInterfaceEngineData.h"

#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/NeuralProfile.h"
#include "Engine/SpecularProfile.h"
#include "Engine/SubsurfaceProfile.h"
#include "Engine/Texture.h"
#include "Engine/TextureCollection.h"
#include "Engine/TextureStreamingTypes.h"
#include "Engine/ToonProfile.h"
#include "MaterialCachedData.h"
#include "MaterialDomain.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInstanceSupport.h"
#include "MaterialShared.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "PhysicalMaterials/PhysicalMaterialMask.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "Streaming/StreamableRenderResourceState.h"
#include "Streaming/TextureStreamingHelpers.h"
#include "VT/RuntimeVirtualTexture.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialEngineData)
#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialInstanceConstantEngineData)
#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialInstanceDynamicEngineData)
#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialInstanceEngineData)
#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialInterfaceEngineData)

static EMaterialGetParameterValueFlags MakeEngineParameterValueFlags(bool bOveriddenOnly)
{
	EMaterialGetParameterValueFlags Result = EMaterialGetParameterValueFlags::CheckInstanceOverrides;
	if (!bOveriddenOnly)
	{
		Result |= EMaterialGetParameterValueFlags::CheckNonOverrides;
	}
	return Result;
}

static FPostProcessMaterialNode* FindExistingBlendablePostProcessNode(const FFinalPostProcessSettings& Dest, const UMaterialInterface* Material, const UMaterial* Base)
{
	EBlendableLocation Location = Material->GetBlendableLocation(Base);
	int32 Priority = Material->GetBlendablePriority(Base);

	FBlendableEntry* Iterator = nullptr;

	for (FPostProcessMaterialNode* DataPtr = Dest.BlendableManager.IterateBlendables<FPostProcessMaterialNode>(Iterator); DataPtr; DataPtr = Dest.BlendableManager.IterateBlendables<FPostProcessMaterialNode>(Iterator))
	{
		// Only consider materials that are set as blendable
		if (DataPtr->GetIsBlendable() && DataPtr->GetLocation() == Location && DataPtr->GetPriority() == Priority && DataPtr->GetMaterialInterface()->GetMaterial() == Base)
		{
			return DataPtr;
		}
	}

	return nullptr;
}

FMaterialInterfaceEngineData::FMaterialInterfaceEngineData() = default;
FMaterialInterfaceEngineData::~FMaterialInterfaceEngineData() = default;

UPhysicalMaterial* FMaterialInterfaceEngineData::GetPhysicalMaterial() const
{
	LowLevelFatalError(TEXT("Pure virtual not implemented (%s)"), TEXT("FMaterialInterfaceEngineData::GetPhysicalMaterial"));
	return nullptr;
}

UPhysicalMaterialMask* FMaterialInterfaceEngineData::GetPhysicalMaterialMask() const
{
	LowLevelFatalError(TEXT("Pure virtual not implemented (%s)"), TEXT("FMaterialInterfaceEngineData::GetPhysicalMaterialMask"));
	return nullptr;
}

UPhysicalMaterial* FMaterialInterfaceEngineData::GetPhysicalMaterialFromMap(int32 Index) const
{
	LowLevelFatalError(TEXT("Pure virtual not implemented (%s)"), TEXT("FMaterialInterfaceEngineData::GetPhysicalMaterialFromMap"));
	return nullptr;
}

void FMaterialInterfaceEngineData::OverrideBlendableSettings(FSceneView& View, float Weight) const
{
	check(Weight > 0.0f && Weight <= 1.0f);

	const UMaterialInterface& Owner = GetOwner();
	FFinalPostProcessSettings& Dest = View.FinalPostProcessSettings;

	const UMaterial* Base = Owner.GetMaterial();

	// should we use UMaterial::GetDefaultMaterial(Domain) instead of skipping the material

	if (!Base || Base->MaterialDomain != MD_PostProcess)
	{
		return;
	}

	if (View.IsRuntimeReflectionCapture())
	{
		// Runtime reflection captures support applying a post process material, even when no View.State is set.
		// These can't use a MID because they have no View.State to store it on, but since it's a singleton material,
		// it can't blend, and so it doesn't need one.  The "const_cast" is unavoidable here, as FPostProcessMaterialNode
		// supports modification of the material interface when it's a MID, forcing the member to be non-const, but it
		// won't actually be modified when not a MID.
		FPostProcessMaterialNode MaterialNode(const_cast<UMaterialInterface*>(&Owner), Owner.GetBlendableLocation(Base), 0, false);
		Dest.BlendableManager.PushBlendableData(1.0f, MaterialNode);
		return;
	}
	else if (!View.State)
	{
		return;
	}

	// Materials that write to UserSceneTexture outputs are automatically non-blendable
	bool bIsBlendable = Base->bIsBlendable && Owner.GetUserSceneTextureOutput(Base) == NAME_None;

	FPostProcessMaterialNode* DestNode = bIsBlendable ? FindExistingBlendablePostProcessNode(Dest, &Owner, Base) : nullptr;

	// is this the first one of this material?
	if (!DestNode)
	{
		UMaterialInstanceDynamic* InitialMID = View.State->GetReusableMID(const_cast<UMaterialInterface*>(&Owner));

		if (InitialMID)
		{
			// If the initial node is faded in partly we add the base material (it's assumed to be the neutral state, see docs)
			// and then blend in the material instance (it it's the base there is no need for that)
			const UMaterialInterface* SourceData = (Weight < 1.0f) ? Base : &Owner;

			InitialMID->CopyScalarAndVectorParameters(*SourceData, View.GetShaderPlatform());

			FPostProcessMaterialNode InitialNode(InitialMID, Owner.GetBlendableLocation(Base), Owner.GetBlendablePriority(Base), bIsBlendable);

			// no blending needed on this one
			FPostProcessMaterialNode* InitialDestNode = Dest.BlendableManager.PushBlendableData(1.0f, InitialNode);

			if (Weight < 1.0f && &Owner != Base)
			{
				// We are not done, we still need to fade with SrcMID
				DestNode = InitialDestNode;
			}
		}
	}

	if (DestNode)
	{
		// we apply this material on top of an existing one
		UMaterialInstanceDynamic* DestMID = DestNode->GetMID();
		check(DestMID);

		// The blending functions below only work on instances, so skip blending if we are just a material interface.
		// This can happen in two scenarios:
		// 1. A wrong material type is assigned into the post process material array.
		// 2. The same material is placed in twice.  The MID lookup code above won't create two separate MIDs for the same
		//    material resulting in this code trying to blend a MID w/ a MaterialInterface.
		if (Owner.IsA<UMaterialInstance>())
		{
			// Attempt to cast the UMaterialInterface to a UMaterialInstance pointer.
			UMaterialInstance* SrcMI = static_cast<UMaterialInstance*>(const_cast<UMaterialInterface*>(&Owner));
			check(SrcMI);

			// Here we could check for Weight=1.0 and use copy instead of interpolate but that case quite likely not intended anyway.

			// a material already exists, blend (Scalar and Vector parameters) with existing ones
			DestMID->K2_InterpolateMaterialInstanceParams(DestMID, SrcMI, Weight);
		}
	}
}

USubsurfaceProfile* FMaterialInterfaceEngineData::GetSubsurfaceProfile_Internal() const
{
	return nullptr;
}

USubsurfaceProfile* FMaterialInterfaceEngineData::GetSubsurfaceProfileRoot_Internal() const
{
	return nullptr;
}

uint32 FMaterialInterfaceEngineData::NumSubsurfaceProfileRoot_Internal() const
{
	return 0u;
}

USubsurfaceProfile* FMaterialInterfaceEngineData::GetSubsurfaceProfileRoot_Internal(uint32 Index) const
{
	return nullptr;
}

USubsurfaceProfile* FMaterialInterfaceEngineData::GetSubsurfaceProfileOverride_Internal() const
{
	return nullptr;
}

uint32 FMaterialInterfaceEngineData::NumSpecularProfile_Internal() const
{
	return 0u;
}

USpecularProfile* FMaterialInterfaceEngineData::GetSpecularProfile_Internal(uint32 Index) const
{
	return nullptr;
}

USpecularProfile* FMaterialInterfaceEngineData::GetSpecularProfileOverride_Internal() const
{
	return nullptr;
}

uint32 FMaterialInterfaceEngineData::NumToonProfile_Internal() const
{
	return 0u;
}

UToonProfile* FMaterialInterfaceEngineData::GetToonProfile_Internal(uint32 Index) const
{
	return nullptr;
}

const FDefaultToonProfileEntry* FMaterialInterfaceEngineData::GetToonProfileEntry_Internal(uint32 Index) const
{
	return nullptr;
}

UToonProfile* FMaterialInterfaceEngineData::GetToonProfileOverride_Internal() const
{
	return nullptr;
}

UNeuralProfile* FMaterialInterfaceEngineData::GetNeuralProfile_Internal() const
{
	return nullptr;
}

bool FMaterialInterfaceEngineData::GetTextureCollectionParameterValue(const FHashedMaterialParameterInfo& ParameterInfo, UTextureCollection*& OutValue, bool bOveriddenOnly) const
{
	FMaterialParameterMetadata Result;
	if (GetOwner().GetParameterValue(EMaterialParameterType::TextureCollection, ParameterInfo, Result, MakeEngineParameterValueFlags(bOveriddenOnly)))
	{
		OutValue = Result.Value.TextureCollection;
		return true;
	}
	return false;
}

bool FMaterialInterfaceEngineData::GetRuntimeVirtualTextureParameterValue(const FHashedMaterialParameterInfo& ParameterInfo, URuntimeVirtualTexture*& OutValue, bool bOveriddenOnly) const
{
	FMaterialParameterMetadata Result;
	if (GetOwner().GetParameterValue(EMaterialParameterType::RuntimeVirtualTexture, ParameterInfo, Result, MakeEngineParameterValueFlags(bOveriddenOnly)))
	{
		OutValue = Result.Value.RuntimeVirtualTexture;
		return true;
	}
	return false;
}

bool FMaterialInterfaceEngineData::GetSparseVolumeTextureParameterValue(const FHashedMaterialParameterInfo& ParameterInfo, USparseVolumeTexture*& OutValue, bool bOveriddenOnly) const
{
	FMaterialParameterMetadata Result;
	if (GetOwner().GetParameterValue(EMaterialParameterType::SparseVolumeTexture, ParameterInfo, Result, MakeEngineParameterValueFlags(bOveriddenOnly)))
	{
		OutValue = Result.Value.SparseVolumeTexture;
		return true;
	}
	return false;
}

bool FMaterialInterfaceEngineData::GetToonProfileParameterValue(const FHashedMaterialParameterInfo& ParameterInfo, UToonProfile*& OutValue, bool bOveriddenOnly) const
{
	FMaterialParameterMetadata Result;
	if (GetOwner().GetParameterValue(EMaterialParameterType::ToonProfile, ParameterInfo, Result, MakeEngineParameterValueFlags(bOveriddenOnly)))
	{
		OutValue = Result.Value.ToonProfile;
		return true;
	}
	return false;
}

bool FMaterialInterfaceEngineData::GetFontParameterValue(const FHashedMaterialParameterInfo& ParameterInfo, UFont*& OutFontValue, int32& OutFontPage, bool bOveriddenOnly) const
{
	FMaterialParameterMetadata Result;
	if (GetOwner().GetParameterValue(EMaterialParameterType::Font, ParameterInfo, Result, MakeEngineParameterValueFlags(bOveriddenOnly)))
	{
		OutFontValue = Result.Value.Font.Value;
		OutFontPage = Result.Value.Font.Page;
		return true;
	}
	return false;
}

void UE::MaterialEngine::GetStreamingRenderAssetPrimitiveInfo(
	const FMaterialCachedTexturesSamplingInfo& CachedSamplingInfo,
	const FBoxSphereBounds& ComponentBounds,
	const float ComponentScaling,
	const FMeshUVChannelInfo& InUVChannelData,
	const EMaterialQualityLevel::Type& MaterialQualityLevel,
	TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamingTextures)
{
	const TArray<uint16>& Mapping = CachedSamplingInfo.ShaderPlatformMapping.QualityMapping[MaterialQualityLevel];

	for (const uint16& SamplingInfoIndex : Mapping)
	{
		check(CachedSamplingInfo.TextureSamplingInfos.IsValidIndex(SamplingInfoIndex));
		const FTextureSamplingInfo& TextureSamplingInfo = CachedSamplingInfo.TextureSamplingInfos[SamplingInfoIndex];
		check(TextureSamplingInfo.Texture);

		const float TextureDensity = [&]
		{
			const float MaterialDensity = TextureSamplingInfo.GetTextureDensity(InUVChannelData);
			// fallback based on FStreamingTextureLevelContext::ProcessMaterial
			if (!MaterialDensity)
			{
				return InUVChannelData.LocalUVDensities[0];
			}
			return MaterialDensity;
		}();

		FStreamingRenderAssetPrimitiveInfo& Info = OutStreamingTextures.AddDefaulted_GetRef();
		Info.RenderAsset = TextureSamplingInfo.Texture;
		Info.TexelFactor = TextureDensity * ComponentScaling;
		Info.PackedRelativeBox = PackedRelativeBox_Identity;
		UnpackRelativeBox(ComponentBounds, Info.PackedRelativeBox, Info.Bounds);

		// checkSlow rather than ensure: this runs per-texture-per-primitive on every SSAM registration.
		// The invariant is that TextureDensity (from the cache or UV fallback) and ComponentScaling are finite;
		// non-finite values imply an upstream bug worth catching in Debug builds, not worth the per-call cost
		// in Development/Test/Shipping.
		checkSlow(FMath::IsFinite(Info.TexelFactor));
	}
}

FMaterialEngineData::FMaterialEngineData() = default;
FMaterialEngineData::~FMaterialEngineData() = default;

UPhysicalMaterial* FMaterialEngineData::GetPhysicalMaterial() const
{
	if (GEngine)
	{
		const UMaterial& Owner = GetOwner();
		return (Owner.PhysMaterial != nullptr) ? Owner.PhysMaterial.Get() : GEngine->GetDefaultPhysMaterial();
	}
	return nullptr;
}

UPhysicalMaterialMask* FMaterialEngineData::GetPhysicalMaterialMask() const
{
	return GetOwner().PhysMaterialMask;
}

UPhysicalMaterial* FMaterialEngineData::GetPhysicalMaterialFromMap(int32 Index) const
{
	if (Index >= 0 && Index < EPhysicalMaterialMaskColor::MAX)
	{
		return GetOwner().PhysicalMaterialMap[Index];
	}
	return nullptr;
}

USubsurfaceProfile* FMaterialEngineData::GetSubsurfaceProfile_Internal() const
{
	checkSlow(IsInGameThread());
	return GetOwner().SubsurfaceProfile;
}

USubsurfaceProfile* FMaterialEngineData::GetSubsurfaceProfileRoot_Internal() const
{
	checkSlow(IsInGameThread());
	return GetOwner().SubsurfaceProfile;
}

uint32 FMaterialEngineData::NumSubsurfaceProfileRoot_Internal() const
{
	return GetOwner().SubsurfaceProfiles.Num();
}

USubsurfaceProfile* FMaterialEngineData::GetSubsurfaceProfileRoot_Internal(uint32 Index) const
{
	checkSlow(IsInGameThread());
	const UMaterial& Owner = GetOwner();
	check(Index < uint32(Owner.SubsurfaceProfiles.Num()));
	return Owner.SubsurfaceProfiles[Index];
}

USubsurfaceProfile* FMaterialEngineData::GetSubsurfaceProfileOverride_Internal() const
{
	checkSlow(IsInGameThread());
	return nullptr; // No override for root material
}

uint32 FMaterialEngineData::NumSpecularProfile_Internal() const
{
	return GetOwner().SpecularProfiles.Num();
}

USpecularProfile* FMaterialEngineData::GetSpecularProfile_Internal(uint32 Index) const
{
	checkSlow(IsInGameThread());
	const UMaterial& Owner = GetOwner();
	check(Index < uint32(Owner.SpecularProfiles.Num()));
	return Owner.SpecularProfiles[Index];
}

UNeuralProfile* FMaterialEngineData::GetNeuralProfile_Internal() const
{
	checkSlow(IsInGameThread());
	return GetOwner().NeuralProfile;
}

uint32 FMaterialEngineData::NumToonProfile_Internal() const
{
	return GetOwner().ToonProfiles.Num();
}

UToonProfile* FMaterialEngineData::GetToonProfile_Internal(uint32 Index) const
{
	checkSlow(IsInGameThread());
	const UMaterial& Owner = GetOwner();
	check(Index < uint32(Owner.ToonProfiles.Num()));
	return Owner.ToonProfiles[Index].ToonProfile;
}

const FDefaultToonProfileEntry* FMaterialEngineData::GetToonProfileEntry_Internal(uint32 Index) const
{
	checkSlow(IsInGameThread());
	const UMaterial& Owner = GetOwner();
	check(Index < uint32(Owner.ToonProfiles.Num()));
	return &Owner.ToonProfiles[Index];
}

TArrayView<const TObjectPtr<UPhysicalMaterial>> FMaterialEngineData::GetRenderTracePhysicalMaterialOutputs() const
{
	return MakeArrayView(GetOwner().RenderTracePhysicalMaterialOutputs);
}

void FMaterialEngineData::SetRenderTracePhysicalMaterialOutputs(TArrayView<TObjectPtr<UPhysicalMaterial>> PhysicalMaterials)
{
	GetOwner().RenderTracePhysicalMaterialOutputs = PhysicalMaterials;
}

FMaterialInstanceEngineData::FMaterialInstanceEngineData() = default;
FMaterialInstanceEngineData::~FMaterialInstanceEngineData() = default;

UPhysicalMaterial* FMaterialInstanceEngineData::GetPhysicalMaterial() const
{
	const UMaterialInstance& Owner = GetOwner();
	if (Owner.GetReentrantFlag())
	{
		return UMaterial::GetDefaultMaterial(MD_Surface)->GetPartial<FMaterialInterfaceEngineData>().GetPhysicalMaterial();
	}

	FMICReentranceGuard Guard(const_cast<UMaterialInstance*>(&Owner)); // should not need this to determine loop

	if (Owner.bOverridePhysMaterial)
	{
		if (Owner.PhysMaterial)
		{
			return Owner.PhysMaterial;
		}
		else
		{
			UPhysicalMaterial* DefaultPhysMaterial = GEngine->GetDefaultPhysMaterial();
			check(DefaultPhysMaterial != nullptr);
			return DefaultPhysMaterial;
		}
	}
	else if (Owner.Parent)
	{
		// If no physical material has been associated with this instance, simply use the parent's physical material.
		return Owner.Parent->GetPartial<FMaterialInterfaceEngineData>().GetPhysicalMaterial();
	}
	else
	{
		// no material specified and no parent, fall back to default physical material
		UPhysicalMaterial* DefaultPhysMaterial = GEngine->GetDefaultPhysMaterial();
		check(DefaultPhysMaterial != nullptr);
		return DefaultPhysMaterial;
	}
}

UPhysicalMaterialMask* FMaterialInstanceEngineData::GetPhysicalMaterialMask() const
{
	return nullptr;
}

UPhysicalMaterial* FMaterialInstanceEngineData::GetPhysicalMaterialFromMap(int32 Index) const
{
	if (Index < 0 || Index >= EPhysicalMaterialMaskColor::MAX)
	{
		return nullptr;
	}
	return GetOwner().PhysicalMaterialMap[Index];
}

USubsurfaceProfile* FMaterialInstanceEngineData::GetSubsurfaceProfile_Internal() const
{
	checkSlow(IsInGameThread());
	const UMaterialInstance& Owner = GetOwner();
	if (Owner.bOverrideSubsurfaceProfile)
	{
		return Owner.SubsurfaceProfile;
	}

	// go up the chain if possible
	return Owner.Parent ? Owner.Parent->GetPartial<FMaterialInterfaceEngineData>().GetSubsurfaceProfile_Internal() : nullptr;
}

USubsurfaceProfile* FMaterialInstanceEngineData::GetSubsurfaceProfileRoot_Internal() const
{
	// Return the subsurface profile form the root material to create named parameters.
	checkSlow(IsInGameThread());
	const UMaterialInstance& Owner = GetOwner();
	return Owner.Parent ? Owner.Parent->GetPartial<FMaterialInterfaceEngineData>().GetSubsurfaceProfileRoot_Internal() : nullptr;
}

uint32 FMaterialInstanceEngineData::NumSubsurfaceProfileRoot_Internal() const
{
	// Return the subsurface profile count form the root material.
	checkSlow(IsInGameThread());
	const UMaterialInstance& Owner = GetOwner();
	return Owner.Parent ? Owner.Parent->GetPartial<FMaterialInterfaceEngineData>().NumSubsurfaceProfileRoot_Internal() : 0u;
}

USubsurfaceProfile* FMaterialInstanceEngineData::GetSubsurfaceProfileRoot_Internal(uint32 Index) const
{
	// Return the Subsurface profile from the root material.
	checkSlow(IsInGameThread());
	const UMaterialInstance& Owner = GetOwner();
	return Owner.Parent ? Owner.Parent->GetPartial<FMaterialInterfaceEngineData>().GetSubsurfaceProfileRoot_Internal(Index) : nullptr;
}

USubsurfaceProfile* FMaterialInstanceEngineData::GetSubsurfaceProfileOverride_Internal() const
{
	// Return the possible override for all the instance, but root material always return null as no override since in this case the material Profile itself will be used.
	// The single overriden SSSProbile will overide all the Probile from the root material.
	checkSlow(IsInGameThread());
	const UMaterialInstance& Owner = GetOwner();
	if (Owner.bOverrideSubsurfaceProfile)
	{
		return Owner.SubsurfaceProfile;
	}
	return Owner.Parent ? Owner.Parent->GetPartial<FMaterialInterfaceEngineData>().GetSubsurfaceProfileOverride_Internal() : nullptr;
}

uint32 FMaterialInstanceEngineData::NumSpecularProfile_Internal() const
{
	// Return the specular profile count form the root material.
	checkSlow(IsInGameThread());
	const UMaterialInstance& Owner = GetOwner();
	return Owner.Parent ? Owner.Parent->GetPartial<FMaterialInterfaceEngineData>().NumSpecularProfile_Internal() : 0u;
}

USpecularProfile* FMaterialInstanceEngineData::GetSpecularProfile_Internal(uint32 Index) const
{
	// Return the Specular profile from the root material.
	checkSlow(IsInGameThread());
	const UMaterialInstance& Owner = GetOwner();
	return Owner.Parent ? Owner.Parent->GetPartial<FMaterialInterfaceEngineData>().GetSpecularProfile_Internal(Index) : nullptr;
}

USpecularProfile* FMaterialInstanceEngineData::GetSpecularProfileOverride_Internal() const
{
	// Recursively look for override among the ancestors
	const UMaterialInstance& Owner = GetOwner();
	USpecularProfile* Out = nullptr;
	if (Owner.bOverrideSpecularProfile && Owner.SpecularProfileOverride)
	{
		Out = Owner.SpecularProfileOverride;
	}
	else if (Owner.Parent)
	{
		Out = Owner.Parent->GetPartial<FMaterialInterfaceEngineData>().GetSpecularProfileOverride_Internal();
	}
	return Out;
}

uint32 FMaterialInstanceEngineData::NumToonProfile_Internal() const
{
	// Return the toon profile count form the root material.
	checkSlow(IsInGameThread());
	return GetOwner().MaterialInstanceToonProfiles.Num();
}

UToonProfile* FMaterialInstanceEngineData::GetToonProfile_Internal(uint32 Index) const
{
	// Return the Toon profile from the root material.
	checkSlow(IsInGameThread());
	const UMaterialInstance& Owner = GetOwner();
	check(Index < uint32(Owner.MaterialInstanceToonProfiles.Num()));
	return Owner.MaterialInstanceToonProfiles[Index].ToonProfile;
}

const FDefaultToonProfileEntry* FMaterialInstanceEngineData::GetToonProfileEntry_Internal(uint32 Index) const
{
	// Return the Toon profile from the root material.
	checkSlow(IsInGameThread());
	const UMaterialInstance& Owner = GetOwner();
	check(Index < uint32(Owner.MaterialInstanceToonProfiles.Num()));
	return &Owner.MaterialInstanceToonProfiles[Index];
}

UToonProfile* FMaterialInstanceEngineData::GetToonProfileOverride_Internal() const
{
	return nullptr;
}

FMaterialInstanceConstantEngineData::FMaterialInstanceConstantEngineData() = default;
FMaterialInstanceConstantEngineData::~FMaterialInstanceConstantEngineData() = default;

UPhysicalMaterialMask* FMaterialInstanceConstantEngineData::GetPhysicalMaterialMask() const
{
	return GetOwner().PhysMaterialMask;
}

UTextureCollection* FMaterialInstanceConstantEngineData::K2_GetTextureCollectionParameterValue(FName ParameterName)
{
	UTextureCollection* Result = nullptr;
	GetTextureCollectionParameterValue(ParameterName, Result);
	return Result;
}

FMaterialInstanceDynamicEngineData::FMaterialInstanceDynamicEngineData() = default;
FMaterialInstanceDynamicEngineData::~FMaterialInstanceDynamicEngineData() = default;

void FMaterialInstanceDynamicEngineData::SetRuntimeVirtualTextureParameterValue(FName ParameterName, URuntimeVirtualTexture* Value)
{
	FMaterialParameterInfo ParameterInfo(ParameterName);
	GetOwner().SetRuntimeVirtualTextureParameterValueInternal(ParameterInfo, Value);
}

void FMaterialInstanceDynamicEngineData::SetRuntimeVirtualTextureParameterValueByInfo(const FMaterialParameterInfo& ParameterInfo, URuntimeVirtualTexture* Value)
{
	GetOwner().SetRuntimeVirtualTextureParameterValueInternal(ParameterInfo, Value);
}

void FMaterialInstanceDynamicEngineData::SetMaterialCacheFieldParameterValue(FName ParameterName, UMaterialCacheField* Value)
{
	FMaterialParameterInfo ParameterInfo(ParameterName);
	GetOwner().SetMaterialCacheFieldParameterValueInternal(ParameterInfo, Value);
}

void FMaterialInstanceDynamicEngineData::SetMaterialCacheFieldParameterValueByInfo(const FMaterialParameterInfo& ParameterInfo, UMaterialCacheField* Value)
{
	GetOwner().SetMaterialCacheFieldParameterValueInternal(ParameterInfo, Value);
}

void FMaterialInstanceDynamicEngineData::SetSparseVolumeTextureParameterValue(FName ParameterName, USparseVolumeTexture* Value)
{
	FMaterialParameterInfo ParameterInfo(ParameterName);
	GetOwner().SetSparseVolumeTextureParameterValueInternal(ParameterInfo, Value);
}

void FMaterialInstanceDynamicEngineData::SetTextureCollectionParameterValueByInfo(const FMaterialParameterInfo& ParameterInfo, UTextureCollection* Value)
{
	GetOwner().SetTextureCollectionParameterValueInternal(ParameterInfo, Value);
}

void FMaterialInstanceDynamicEngineData::SetTextureCollectionParameterValue(FName ParameterName, UTextureCollection* Value)
{
	FMaterialParameterInfo ParameterInfo(ParameterName);
	SetTextureCollectionParameterValueByInfo(ParameterInfo, Value);
}

UTextureCollection* FMaterialInstanceDynamicEngineData::K2_GetTextureCollectionParameterValueByInfo(const FMaterialParameterInfo& ParameterInfo)
{
	UTextureCollection* Result = nullptr;
	GetTextureCollectionParameterValue(ParameterInfo, Result);
	return Result;
}

UTextureCollection* FMaterialInstanceDynamicEngineData::K2_GetTextureCollectionParameterValue(FName ParameterName)
{
	FMaterialParameterInfo ParameterInfo(ParameterName);
	return K2_GetTextureCollectionParameterValueByInfo(ParameterInfo);
}

void FMaterialInstanceDynamicEngineData::SetFontParameterValue(const FMaterialParameterInfo& ParameterInfo, UFont* FontValue, int32 FontPage)
{
	GetOwner().SetFontParameterValueInternal(ParameterInfo, FontValue, FontPage);
}
