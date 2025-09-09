// Copyright Epic Games, Inc. All Rights Reserved.

#include "LandscapeLayerInfoObject.h"

#include "Landscape.h"
#include "LandscapeInfo.h"
#include "LandscapeProxy.h"
#include "LandscapeSettings.h"
#include "UObject/UObjectIterator.h"
#include "UObject/FortniteMainBranchObjectVersion.h"
#include "Engine/World.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LandscapeLayerInfoObject)


ULandscapeLayerInfoObject::ULandscapeLayerInfoObject(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	if (!IsTemplate())
	{
		// Assign initial random LayerUsageDebugColor
		LayerUsageDebugColor = GenerateLayerUsageDebugColor();

		// The default blend method comes from the settings :
		BlendMethod = GetDefault<ULandscapeSettings>()->GetTargetLayerDefaultBlendMethod();
	}
}

FLinearColor ULandscapeLayerInfoObject::GenerateLayerUsageDebugColor() const
{
	uint8 Hash[20];
	FString PathNameString = GetPathName();
	FSHA1::HashBuffer(*PathNameString, PathNameString.Len() * sizeof(PathNameString[0]), Hash);

	return FLinearColor(float(Hash[0]) / 255.f, float(Hash[1]) / 255.f, float(Hash[2]) / 255.f, 1.f);
}

void ULandscapeLayerInfoObject::SetBlendMethod(ELandscapeTargetLayerBlendMethod InBlendMethod, bool bInModify)
{
	const bool bHasValueChanged = (InBlendMethod != BlendMethod);
	if (bHasValueChanged)
	{
		if (bInModify)
		{
			Modify();
		}
		BlendMethod = InBlendMethod;
	}

	// TODO [jonathan.bard] : send event for data change
}

void ULandscapeLayerInfoObject::SetBlendGroup(const FName& InBlendGroup, bool bInModify)
{
	const bool bHasValueChanged = (InBlendGroup != BlendGroup);
	if (bHasValueChanged)
	{
		if (bInModify)
		{
			Modify();
		}
		BlendGroup = InBlendGroup;
	}

	// TODO [jonathan.bard] : send event for data change
}

void ULandscapeLayerInfoObject::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);
}

#if WITH_EDITOR

void ULandscapeLayerInfoObject::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName MemberPropertyName = PropertyChangedEvent.MemberProperty ? PropertyChangedEvent.MemberProperty->GetFName() : NAME_None;

	// TODO [jonathan.bard] : automate the data changes via a data change event, so that we don't have to perform ad-hoc fixups like this 

	if ((MemberPropertyName == GET_MEMBER_NAME_CHECKED(ULandscapeLayerInfoObject, PhysMaterial))
		|| (MemberPropertyName == GET_MEMBER_NAME_CHECKED(ULandscapeLayerInfoObject, MinimumCollisionRelevanceWeight)))
	{
		for (TObjectIterator<ALandscapeProxy> It(/*AdditionalExclusionFlags = */RF_ClassDefaultObject, /*bIncludeDerivedClasses = */true, /*InInternalExclusionFlags = */EInternalObjectFlags::Garbage); It; ++It)
		{
			ALandscapeProxy* Proxy = *It;
			if (Proxy->GetWorld() && !Proxy->GetWorld()->IsPlayInEditor())
			{
				ULandscapeInfo* Info = Proxy->GetLandscapeInfo();
				if (Info)
				{
					for (int32 i = 0; i < Info->Layers.Num(); ++i)
					{
						if (Info->Layers[i].LayerInfoObj == this)
						{
							Proxy->ChangedPhysMaterial();
							break;
						}
					}
				}
			}
		}
	}
	else if (MemberPropertyName == GET_MEMBER_NAME_CHECKED(ULandscapeLayerInfoObject, LayerUsageDebugColor))
	{
		LayerUsageDebugColor.A = 1.0f;
		for (TObjectIterator<ALandscapeProxy> It(/*AdditionalExclusionFlags = */RF_ClassDefaultObject, /*bIncludeDerivedClasses = */true, /*InInternalExclusionFlags = */EInternalObjectFlags::Garbage); It; ++It)
		{
			ALandscapeProxy* Proxy = *It;
			if (Proxy->GetWorld() && !Proxy->GetWorld()->IsPlayInEditor())
			{
				Proxy->MarkComponentsRenderStateDirty();
			}
		}
	}
	else if ((MemberPropertyName == GET_MEMBER_NAME_CHECKED(ULandscapeLayerInfoObject, SplineFalloffModulationTexture))
		|| (MemberPropertyName == GET_MEMBER_NAME_CHECKED(ULandscapeLayerInfoObject, SplineFalloffModulationColorMask))
		|| (MemberPropertyName == GET_MEMBER_NAME_CHECKED(ULandscapeLayerInfoObject, SplineFalloffModulationBias))
		|| (MemberPropertyName == GET_MEMBER_NAME_CHECKED(ULandscapeLayerInfoObject, SplineFalloffModulationScale))
		|| (MemberPropertyName == GET_MEMBER_NAME_CHECKED(ULandscapeLayerInfoObject, SplineFalloffModulationTiling)))
	{
		for (TObjectIterator<ULandscapeInfo> It(/*AdditionalExclusionFlags = */RF_ClassDefaultObject, /*bIncludeDerivedClasses = */true, /*InInternalExclusionFlags = */EInternalObjectFlags::Garbage); It; ++It)
		{
			if (ALandscape* Landscape = It->LandscapeActor.Get())
			{
				Landscape->OnLayerInfoSplineFalloffModulationChanged(this);
			}
		}
	}
	else if (MemberPropertyName == GET_MEMBER_NAME_CHECKED(ULandscapeLayerInfoObject, BlendMethod))
	{
		SetBlendMethod(BlendMethod, /*bInModify = */true);
	}
	else if (MemberPropertyName == GET_MEMBER_NAME_CHECKED(ULandscapeLayerInfoObject, BlendGroup))
	{
		SetBlendGroup(BlendGroup, /*bInModify = */true);
	}
}

void ULandscapeLayerInfoObject::PostEditUndo()
{
	Super::PostEditUndo();

	// TODO [jonathan.bard] : send event for data change and remove this object iterator nonsense : 

	// Force the update of spline data for the (potentially) affected landscapes in case of an undo
	for (TObjectIterator<ULandscapeInfo> It(/*AdditionalExclusionFlags = */RF_ClassDefaultObject, /*bIncludeDerivedClasses = */true, /*InInternalExclusionFlags = */EInternalObjectFlags::Garbage); It; ++It)
	{
		if (ALandscape* Landscape = It->LandscapeActor.Get())
		{
			Landscape->OnLayerInfoSplineFalloffModulationChanged(this);
		}
	}
}

void ULandscapeLayerInfoObject::PostLoad()
{
	Super::PostLoad();

#if WITH_EDITOR
	if (GetLinkerCustomVersion(FFortniteMainBranchObjectVersion::GUID) < FFortniteMainBranchObjectVersion::LandscapeAdvancedWeightBlending)
	{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		BlendMethod = bNoWeightBlend_DEPRECATED ? ELandscapeTargetLayerBlendMethod::None : ELandscapeTargetLayerBlendMethod::FinalWeightBlending;
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}
	
	if (GIsEditor)
	{
		if (!HasAnyFlags(RF_Standalone))
		{
			SetFlags(RF_Standalone);
		}
		Hardness = FMath::Clamp<float>(Hardness, 0.0f, 1.0f);
	}
#endif // WITH_EDITOR
}

#endif // WITH_EDITOR
