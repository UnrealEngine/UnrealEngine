// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/RectLightComponent.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureLightProfile.h"
#include "Lights/LightUnitConversion.h"
#include "Logging/MessageLog.h"
#include "Misc/UObjectToken.h"
#include "RenderUtils.h"
#include "SceneInterface.h"
#include "SceneProxies/LegacySceneProxyFactory.h"
#include "SceneView.h"
#include "ScopedTransaction.h"
#include "UObject/ConstructorHelpers.h"
#include "UObject/FortniteMainBranchObjectVersion.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RectLightComponent)

#define LOCTEXT_NAMESPACE "RectLightComponent"

float GetRectLightBarnDoorMaxAngle()
{
	return 88.f;
}

static float SolveQuadraticEq(float A, float B, float C)
{
	float Disc = B * B - 4.0f * C * A;
	if (Disc > UE_KINDA_SMALL_NUMBER)
	{
		Disc = FMath::Sqrt(Disc);
		const float Denom = 1.0f / (2.0f * A);
		float Root0 = (-B + Disc) * Denom;
		float Root1 = (-B - Disc) * Denom;

		return Root0;
	}

	return -1;
}

void CalculateRectLightCullingBarnExtentAndDepth(float Size, float Length, float AngleRad, float Radius, float& OutExtent, float& OutDepth)
{
	float T = Size / 2.0f;

	// 1. calculate opposite side (law of cosines)
	float A = Size;
	float B = Length;
	float C = FMath::Sqrt(A * A + B * B - 2 * A * B * FMath::Cos(AngleRad + UE_HALF_PI));

	// 2. calculate angle between rect plane and shadow boundary (law of sines)
	float AuxAngleRad = FMath::Asin(B * FMath::Sin(AngleRad + UE_HALF_PI) / C);

	// 3. calculate shadow boundary line
	float M = FMath::Tan(AuxAngleRad);
	float K = M * T;

	// 4. intersect shadow boundary line with circle
	float X = SolveQuadraticEq(M * M + 1, 2 * M * K, K * K - Radius * Radius);
	float Y = M * X + K;

	if (FMath::Sqrt((X + T) * (X + T) + Y * Y) >= C)
	{
		OutExtent = X - T;
		OutDepth = Y;
	}
	else
	{
		// if intersection is closer than regular barn doors, fallback to base extent / depth 
		OutExtent = FMath::Sin(AngleRad) * Length;
		OutDepth = FMath::Cos(AngleRad) * Length;
	}
}

void CalculateRectLightBarnCorners(float SourceWidth, float SourceHeight, float BarnExtent, float BarnDepth, TStaticArray<FVector, 8>& OutCorners)
{
	OutCorners[0] = FVector(0.0f, +0.5f * SourceWidth, +0.5f * SourceHeight);
	OutCorners[1] = FVector(0.0f, +0.5f * SourceWidth, -0.5f * SourceHeight);
	OutCorners[2] = FVector(BarnDepth, +0.5f * SourceWidth + BarnExtent, +0.5f * SourceHeight + BarnExtent);
	OutCorners[3] = FVector(BarnDepth, +0.5f * SourceWidth + BarnExtent, -0.5f * SourceHeight - BarnExtent);
	OutCorners[4] = FVector(0.0f, -0.5f * SourceWidth, +0.5f * SourceHeight);
	OutCorners[5] = FVector(0.0f, -0.5f * SourceWidth, -0.5f * SourceHeight);
	OutCorners[6] = FVector(BarnDepth, -0.5f * SourceWidth - BarnExtent, +0.5f * SourceHeight + BarnExtent);
	OutCorners[7] = FVector(BarnDepth, -0.5f * SourceWidth - BarnExtent, -0.5f * SourceHeight - BarnExtent);
}

URectLightComponent::URectLightComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
#if WITH_EDITORONLY_DATA
	if (!IsRunningCommandlet())
	{
		static ConstructorHelpers::FObjectFinder<UTexture2D> StaticTexture(TEXT("/Engine/EditorResources/LightIcons/S_LightRect"));
		static ConstructorHelpers::FObjectFinder<UTexture2D> DynamicTexture(TEXT("/Engine/EditorResources/LightIcons/S_LightRect"));

		StaticEditorTexture = StaticTexture.Object;
		StaticEditorTextureScale = 0.5f;
		DynamicEditorTexture = DynamicTexture.Object;
		DynamicEditorTextureScale = 0.5f;
	}
#endif

	SourceWidth = 64.0f;
	SourceHeight = 64.0f;
	SourceTexture = nullptr;
	SourceTextureOffset = FVector2f(0.0f, 0.0f);
	SourceTextureScale = FVector2f(1.0f, 1.0f);
	BarnDoorAngle = GetRectLightBarnDoorMaxAngle();
	BarnDoorLength = 20.0f;
	LightFunctionConeAngle = 0.0f;
}

FLightSceneProxy* URectLightComponent::CreateSceneProxy() const
{
	if (!IsPSOPrecaching())
	{
		const FRectLightSceneProxyDesc Desc = BuildSceneProxyDesc(*this);
		if (ILegacySceneProxyFactory* LegacyFactory = Desc.SceneInterface ? Desc.SceneInterface->GetLegacySceneProxyFactory() : nullptr)
		{
			return LegacyFactory->CreateRectLightSceneProxy(Desc);
		}
	}
	return nullptr;
}

void URectLightComponent::SetSourceTexture(UTexture* NewValue)
{
	if (NewValue && NewValue->VirtualTextureStreaming)
	{
		// Virtual textures aren't supported.
		// We could add support in future, but we would need to force stream them before uploading to the RectLight Atlas so there would be little benefit for the added complexity.
		UE_LOGF(LogTemp, Warning, "RectLightComponent (%ls) doesn't support Virtual Textures (%ls).", *GetName(), *NewValue->GetName())
		return;
	}

	if (AreDynamicDataChangesAllowed()
		&& SourceTexture != NewValue)
	{
		SourceTexture = NewValue;

		// This will trigger a recreation of the LightSceneProxy
		MarkRenderStateDirty();
	}
}

void URectLightComponent::SetSourceWidth(float NewValue)
{
	if (AreDynamicDataChangesAllowed()
		&& SourceWidth != NewValue)
	{
		SourceWidth = NewValue;
		MarkRenderStateDirty();
	}
}

void URectLightComponent::SetSourceHeight(float NewValue)
{
	if (AreDynamicDataChangesAllowed()
		&& SourceHeight != NewValue)
	{
		SourceHeight = NewValue;
		MarkRenderStateDirty();
	}
}

void URectLightComponent::SetBarnDoorLength(float NewValue)
{
	if (AreDynamicDataChangesAllowed()
		&& BarnDoorLength != NewValue)
	{
		BarnDoorLength = FMath::Max(NewValue, 0.1f);
		MarkRenderStateDirty();
	}
}

void URectLightComponent::SetBarnDoorAngle(float NewValue)
{
	if (AreDynamicDataChangesAllowed()
		&& BarnDoorAngle != NewValue)
	{
		const float MaxAngle = GetRectLightBarnDoorMaxAngle();
		BarnDoorAngle = FMath::Clamp(NewValue, 0.f, MaxAngle);
		MarkRenderStateDirty();
	}
}

float URectLightComponent::ComputeLightBrightness() const
{
	float Brightness = UE::Lights::RectLightIntensityToBrightness(Super::ComputeLightBrightness(), IntensityUnits, SourceWidth, SourceHeight, bLightRequiresBrokenEVMath);
	if (bLightRequiresDoubling)
	{
		Brightness *= 2;
	}
	return Brightness;
}

#if WITH_EDITOR
void URectLightComponent::SetLightBrightness(float InBrightness)
{
	// Undo legacy factor applied during ComputeLightBrightness so we can round-trip the value without changing it
	if (bLightRequiresDoubling)
	{
		InBrightness *= 0.5f;
	}

	if (IntensityUnits == ELightUnits::Candelas)
	{
		Super::SetLightBrightness(InBrightness / (100.f * 100.f)); // Conversion from cm2 to m2
	}
	else if (IntensityUnits == ELightUnits::Nits)
	{
		const float AreaInCm2 = SourceWidth * SourceHeight;
		Super::SetLightBrightness(InBrightness / AreaInCm2);
	}
	else if (IntensityUnits == ELightUnits::Lumens)
	{
		Super::SetLightBrightness(InBrightness / (100.f * 100.f / UE_PI)); // Conversion from cm2 to m2 and PI from the cosine distribution
	}
	else if (IntensityUnits == ELightUnits::EV)
	{
		Super::SetLightBrightness(LuminanceToEV100(InBrightness / (100.f * 100.f)));
	}
	else
	{
		Super::SetLightBrightness(InBrightness / 16); // Legacy scale of 16
	}
}

bool URectLightComponent::CanEditChange(const FProperty* InProperty) const
{
	if (InProperty)
	{
		FString PropertyName = InProperty->GetName();

		if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(URectLightComponent, LightFunctionConeAngle))
		{
			if (Mobility == EComponentMobility::Static)
			{
				return false;
			}
			return LightFunctionMaterial != NULL;
		}
	}

	return Super::CanEditChange(InProperty);
}

void URectLightComponent::CheckForErrors()
{
	Super::CheckForErrors();

	ValidateTexture();

	if (bLightRequiresDoubling)
	{
		FMessageLog("MapCheck").Warning()
			->AddToken(FUObjectToken::Create(this))
			->AddToken(FTextToken::Create(LOCTEXT("MapCheck_Message_RectLightLegacyIntensity", "was created before rect light intensity was corrected and is rendered with a legacy 2x intensity factor to preserve its look.")))
			->AddToken(FActionToken::Create(LOCTEXT("MapCheck_FixRectLightLegacyIntensity", "Fix"),
				LOCTEXT("MapCheck_FixRectLightLegacyIntensity_Desc", "Click to remove the legacy factor and rescale the intensity so the light keeps its brightness."),
				FOnActionTokenExecuted::CreateUObject(this, &URectLightComponent::RemoveLegacyIntensityDoubling), true));
	}
}

void URectLightComponent::RemoveLegacyIntensityDoubling()
{
	// Nothing to do for ordinary lights or EV lights that use the "wrong" math as those are less easy to fix by adjusting intensity
	if (!bLightRequiresDoubling)
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("RemoveLegacyIntensityDoubling", "Fix Rect Light Legacy Intensity"));
	Modify();

	const float TargetBrightness = ComputeLightBrightness();
	bLightRequiresDoubling = false;

	// A light with no positive brightness (zero intensity, or the broken EV formula at or below EV 0) has nothing to preserve, and the corrected EV formula cannot express it.
	if (TargetBrightness > 0.0f)
	{
		// SetLightBrightness inverts the corrected EV formula only, so the round trip is exact only once the broken one is gone too.
		bLightRequiresBrokenEVMath = false;

		if (IESTexture && IESTexture->TextureMultiplier > 0.0f && bUseIESBrightness && IESBrightnessScale > 0.0f)
		{
			// SetLightBrightness would write into the shared IES asset. Brightness is proportional to this light's own scale in every unit once
			// the broken EV formula is cleared, so rescale that instead.
			const float CurrentBrightness = ComputeLightBrightness();
			if (CurrentBrightness > 0.0f)
			{
				IESBrightnessScale *= TargetBrightness / CurrentBrightness;
			}
		}
		else
		{
			SetLightBrightness(TargetBrightness);
		}
	}

	PostEditChange();
}

void URectLightComponent::ValidateTexture() const
{
	if (SourceTexture && SourceTexture->VirtualTextureStreaming)
	{
		FFormatNamedArguments Arguments;
		Arguments.Add(TEXT("SourceTexture"), FText::FromString(SourceTexture->GetName()));

		FMessageLog("MapCheck").Warning()
			->AddToken(FUObjectToken::Create(this))
			->AddToken(FTextToken::Create(FText::Format(LOCTEXT("RectLight_VirtualTextureWarning", "Source Texture {SourceTexture} is a Virtual Texture.\n This is unsupported for Rect Lights and won't appear correctly in cooked builds."), Arguments)));
	}
}

bool URectLightComponent::ShouldFilterSourceTexture(const FAssetData& InAssetData) const
{
	const FName VirtualTexturePropertyName("VirtualTextureStreaming");
	const bool VirtualTextureStreaming = InAssetData.GetTagValueRef<bool>(VirtualTexturePropertyName);
	return VirtualTextureStreaming != 0;
}
#endif // WITH_EDITOR

/**
* @return ELightComponentType for the light component class 
*/
ELightComponentType URectLightComponent::GetLightType() const
{
	return LightType_Rect;
}

float URectLightComponent::GetUniformPenumbraSize() const
{
	if (LightmassSettings.bUseAreaShadowsForStationaryLight)
	{
		// Interpret distance as shadow factor directly
		return 1.0f;
	}
	else
	{
		float SourceRadius = FMath::Sqrt( SourceWidth * SourceHeight );
		// Heuristic to derive uniform penumbra size from light source radius
		return FMath::Clamp(SourceRadius == 0 ? .05f : SourceRadius * .005f, .0001f, 1.0f);
	}
}

void URectLightComponent::BeginDestroy()
{
	Super::BeginDestroy();
}

#if WITH_EDITOR
/**
 * Called after property has changed via e.g. property window or set command.
 *
 * @param	PropertyThatChanged	FProperty that has been changed, NULL if unknown
 */
void URectLightComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	SourceWidth  = FMath::Max(1.0f, SourceWidth);
	SourceHeight = FMath::Max(1.0f, SourceHeight);

	Super::PostEditChangeProperty(PropertyChangedEvent);
}
#endif // WITH_EDITOR


void URectLightComponent::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);

	Super::Serialize(Ar);

	if (Ar.IsLoading() && Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID) < FFortniteMainBranchObjectVersion::RectLightFixedEVUnitConversion)
	{
		// Before this version, the lights contained a subtly wrong interpretation of EV units (see ComputeLightBrighness() above). To preserve
		// backwards compatibility, we cannot simply change the intensity here (as it would not address other way the intensity can be set such
		// as from blueprints, sequencer, etc ...). Instead, make sure that older lights that come in with EV units just apply the old formula.
		// Limit this fix to lights with units that were explicitly configured to use EV so that older lights will get the correct behavior if
		// their units are changed later. Technically a light that is saved on disk in one unit and dynamically changed to EV in blueprint code
		// will be broken, but this seems like a rare enough case and minimizing the number of files that have this workaround boolean set is
		// preferable.
		if (IntensityUnits == ELightUnits::EV)
		{
			bLightRequiresBrokenEVMath = true;
		}
	}

	if (Ar.IsLoading() && Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID) < FFortniteMainBranchObjectVersion::RectLightFixedTwoSidedFactor)
	{
		// Before this version, rect lights included a division by 0.5 * area (perhaps intended to account for lights emitting in both directions)
		// which meant that lights were 2x brighter than the units they aimed to represent. For backwards compatibility, we cannot blindly "fix"
		// this factor as content has already been dialed without it. Similarly to the fix above, we detect here when the light was created,
		// so that we can maintain the look of old scenes, while correcting any scenes created from this point forward.
		bLightRequiresDoubling = true;
	}
}

void URectLightComponent::PostLoad()
{
	Super::PostLoad();

#if WITH_EDITOR
	ValidateTexture();
#endif
}

void URectLightComponent::BuildSceneProxyDesc(const URectLightComponent& InLightComponent, FRectLightSceneProxyDesc& OutProxyDesc)
{
	ULocalLightComponent::BuildSceneProxyDesc(InLightComponent, OutProxyDesc);

	OutProxyDesc.SourceWidth = InLightComponent.SourceWidth;
	OutProxyDesc.SourceHeight = InLightComponent.SourceHeight;
	OutProxyDesc.BarnDoorAngle = InLightComponent.BarnDoorAngle;
	OutProxyDesc.BarnDoorLength = InLightComponent.BarnDoorLength;
	OutProxyDesc.LightFunctionConeAngle = InLightComponent.LightFunctionConeAngle;
	OutProxyDesc.SourceTexture = InLightComponent.SourceTexture;
	OutProxyDesc.SourceTextureScale = InLightComponent.SourceTextureScale;
	OutProxyDesc.SourceTextureOffset = InLightComponent.SourceTextureOffset;
}

#undef LOCTEXT_NAMESPACE
