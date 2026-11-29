// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	UCurveLinearColorAtlas.cpp
=============================================================================*/

#include "Curves/CurveLinearColorAtlas.h"
#include "Async/TaskGraphInterfaces.h"
#include "Curves/CurveLinearColor.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(CurveLinearColorAtlas)


UCurveLinearColorAtlas::UCurveLinearColorAtlas(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// a better default value for TextureSize is 32 or 64
	//	but that's not simple to change because of the way UProps serialize deltas
	//	instead we change the value in UCurveLinearColorAtlasFactory
	TextureSize = 256;

#if WITH_EDITORONLY_DATA
	GetPartial<FTextureBuildData>().MipGenSettings = TMGS_NoMipmaps;
#endif
	Filter = TextureFilter::TF_Bilinear;
	SRGB = false;
	AddressX = TA_Clamp;
	AddressY = TA_Clamp;
	CompressionSettings = TC_HDR;
#if WITH_EDITORONLY_DATA
	bDisableAllAdjustments = false;
	bHasCachedColorAdjustments = false;
#endif
}
#if WITH_EDITOR
bool UCurveLinearColorAtlas::CanEditChange(const FProperty* InProperty) const
{
	if (!Super::CanEditChange(InProperty))
	{
		return false;
	}

	if (bDisableAllAdjustments &&
		(InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(FTextureBuildData, AdjustBrightness) ||
		 InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(FTextureBuildData, AdjustBrightnessCurve) ||
		 InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(FTextureBuildData, AdjustBrightness) ||
		 InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(FTextureBuildData, AdjustSaturation) ||
		 InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(FTextureBuildData, AdjustVibrance) ||
		 InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(FTextureBuildData, AdjustRGBCurve) ||
		 InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(FTextureBuildData, AdjustHue) ||
		 InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(FTextureBuildData, AdjustMinAlpha) ||
		 InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(FTextureBuildData, AdjustMaxAlpha) ||
		 InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(FTextureBuildData, bChromaKeyTexture) ||
		 InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(FTextureBuildData, ChromaKeyThreshold) ||
		 InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(FTextureBuildData, ChromaKeyColor)))
	{
		return false;
	}

	return true;
}

void UCurveLinearColorAtlas::PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	// Determine whether any property that requires recompression of the texture, or notification to Materials has changed.
	bool bRequiresNotifyMaterials = false;

	if (PropertyChangedEvent.Property != nullptr)
	{
		const FName PropertyName(PropertyChangedEvent.Property->GetFName());
		// if Resizing
		if ( PropertyName == GET_MEMBER_NAME_CHECKED(UCurveLinearColorAtlas, TextureSize) )
		{
			TextureSize = FMath::Max<uint32>(TextureSize,2);

			UpdateTextures();
			bRequiresNotifyMaterials = true;
		}
		else if (PropertyName == GET_MEMBER_NAME_CHECKED(UCurveLinearColorAtlas, GradientCurves))
		{
			// note: any old curves that were removed do not get their OnUpdateCurve delegate removed! (it still will notify me)
			//	but when we get a notification from them, we will then remove their OnUpdateCurve delegate

			for (int32 i = 0; i < GradientCurves.Num(); ++i)
			{
				if (GradientCurves[i] != nullptr)
				{
					// AddDelegateInstance will just keep adding more copies of the same delegate to the callback list
					//	first remove all notifications to me, then add :
					GradientCurves[i]->OnUpdateCurve.RemoveAll(this);
					GradientCurves[i]->OnUpdateCurve.AddUObject(this, &UCurveLinearColorAtlas::OnCurveUpdated);
				}
			}
			UpdateTextures();
			bRequiresNotifyMaterials = true;
		}
		else if (PropertyName == GET_MEMBER_NAME_CHECKED(UCurveLinearColorAtlas, bDisableAllAdjustments))
		{
			if (bDisableAllAdjustments)
			{
				CacheAndResetColorAdjustments();
			}
			else
			{
				RestoreCachedColorAdjustments();
			}

			UpdateTextures();
			bRequiresNotifyMaterials = true;
		}
		else if (bDisableAllAdjustments)
		{
			if (PropertyName == GET_MEMBER_NAME_CHECKED(FTextureBuildData, AdjustBrightness))
			{
				GetPartial<FTextureBuildData>().AdjustBrightness = 0.0f;
			}
			else if (PropertyName == GET_MEMBER_NAME_CHECKED(FTextureBuildData, AdjustBrightnessCurve))
			{
				GetPartial<FTextureBuildData>().AdjustBrightnessCurve = 0.0f;
			}
			else if (PropertyName == GET_MEMBER_NAME_CHECKED(FTextureBuildData, AdjustBrightness))
			{
				GetPartial<FTextureBuildData>().AdjustBrightness = 0.0f;
			}
			else if (PropertyName == GET_MEMBER_NAME_CHECKED(FTextureBuildData, AdjustSaturation))
			{
				GetPartial<FTextureBuildData>().AdjustSaturation = 0.0f;
			}
			else if (PropertyName == GET_MEMBER_NAME_CHECKED(FTextureBuildData, AdjustVibrance))
			{
				GetPartial<FTextureBuildData>().AdjustVibrance = 0.0f;
			}
			else if (PropertyName == GET_MEMBER_NAME_CHECKED(FTextureBuildData, AdjustRGBCurve))
			{
				GetPartial<FTextureBuildData>().AdjustRGBCurve = 0.0f;
			}
			else if (PropertyName == GET_MEMBER_NAME_CHECKED(FTextureBuildData, AdjustHue))
			{
				GetPartial<FTextureBuildData>().AdjustHue = 0.0f;
			}
			else if (PropertyName == GET_MEMBER_NAME_CHECKED(FTextureBuildData, AdjustMinAlpha))
			{
				GetPartial<FTextureBuildData>().AdjustMinAlpha = 0.0f;
			}
			else if (PropertyName == GET_MEMBER_NAME_CHECKED(FTextureBuildData, AdjustMaxAlpha))
			{
				GetPartial<FTextureBuildData>().AdjustMaxAlpha = 0.0f;
			}
			else if (PropertyName == GET_MEMBER_NAME_CHECKED(FTextureBuildData, bChromaKeyTexture))
			{
				GetPartial<FTextureBuildData>().bChromaKeyTexture = false;
			}
		}
	}

	// Notify any loaded material instances if changed our compression format
	if (bRequiresNotifyMaterials)
	{
		NotifyMaterials();
	}
}

void UCurveLinearColorAtlas::CacheAndResetColorAdjustments()
{
	Modify();

	bHasCachedColorAdjustments = true;

	CachedColorAdjustments.bChromaKeyTexture = GetPartial<FTextureBuildData>().bChromaKeyTexture;
	CachedColorAdjustments.AdjustBrightness = GetPartial<FTextureBuildData>().AdjustBrightness;
	CachedColorAdjustments.AdjustBrightnessCurve = GetPartial<FTextureBuildData>().AdjustBrightnessCurve;
	CachedColorAdjustments.AdjustVibrance = GetPartial<FTextureBuildData>().AdjustVibrance;
	CachedColorAdjustments.AdjustSaturation = GetPartial<FTextureBuildData>().AdjustSaturation;
	CachedColorAdjustments.AdjustRGBCurve = GetPartial<FTextureBuildData>().AdjustRGBCurve;
	CachedColorAdjustments.AdjustHue = GetPartial<FTextureBuildData>().AdjustHue;
	CachedColorAdjustments.AdjustMinAlpha = GetPartial<FTextureBuildData>().AdjustMinAlpha;
	CachedColorAdjustments.AdjustMaxAlpha = GetPartial<FTextureBuildData>().AdjustMaxAlpha;

	GetPartial<FTextureBuildData>().AdjustBrightness = 1.0f;
	GetPartial<FTextureBuildData>().AdjustBrightnessCurve = 1.0f;
	GetPartial<FTextureBuildData>().AdjustVibrance = 0.0f;
	GetPartial<FTextureBuildData>().AdjustSaturation = 1.0f;
	GetPartial<FTextureBuildData>().AdjustRGBCurve = 1.0f;
	GetPartial<FTextureBuildData>().AdjustHue = 0.0f;
	GetPartial<FTextureBuildData>().AdjustMinAlpha = 0.0f;
	GetPartial<FTextureBuildData>().AdjustMaxAlpha = 1.0f;
	GetPartial<FTextureBuildData>().bChromaKeyTexture = false;
}

void UCurveLinearColorAtlas::RestoreCachedColorAdjustments()
{
	if (bHasCachedColorAdjustments)
	{
		Modify();

		GetPartial<FTextureBuildData>().AdjustBrightness = CachedColorAdjustments.AdjustBrightness;
		GetPartial<FTextureBuildData>().AdjustBrightnessCurve = CachedColorAdjustments.AdjustBrightnessCurve;
		GetPartial<FTextureBuildData>().AdjustVibrance = CachedColorAdjustments.AdjustVibrance;
		GetPartial<FTextureBuildData>().AdjustSaturation = CachedColorAdjustments.AdjustSaturation;
		GetPartial<FTextureBuildData>().AdjustRGBCurve = CachedColorAdjustments.AdjustRGBCurve;
		GetPartial<FTextureBuildData>().AdjustHue = CachedColorAdjustments.AdjustHue;
		GetPartial<FTextureBuildData>().AdjustMinAlpha = CachedColorAdjustments.AdjustMinAlpha;
		GetPartial<FTextureBuildData>().AdjustMaxAlpha = CachedColorAdjustments.AdjustMaxAlpha;
		GetPartial<FTextureBuildData>().bChromaKeyTexture = CachedColorAdjustments.bChromaKeyTexture;
	}
}
#endif

void UCurveLinearColorAtlas::PostLoad()
{
#if WITH_EDITOR
	for (int32 i = 0; i < GradientCurves.Num(); ++i)
	{
		if (GradientCurves[i] != nullptr)
		{
			GradientCurves[i]->OnUpdateCurve.AddUObject(this, &UCurveLinearColorAtlas::OnCurveUpdated);
		}
	}
	
	// re-draw into the Texture Source on load
	//	when the code is stable this should be an unnecessary nop
	//	but it lets us refresh the data when the code changes
	if ( 1 )
	{
		UpdateTextures();
	}
#endif // #if WITH_EDITOR

	// Super is UTexture2D
	//	will do CachePlatformData for us

	Super::PostLoad();
}

#if WITH_EDITOR
static void RenderGradient(TArrayView<FFloat16Color>& InSrcData, UObject* Gradient, int32 Start, int32 Width, bool bUseUnadjustedColor)
{
	UCurveLinearColor* GradientCurve = Cast<UCurveLinearColor>(Gradient);
	if ( GradientCurve )
	{
		// Render a gradient
		if (bUseUnadjustedColor)
		{
			GradientCurve->PushUnadjustedToSourceData(InSrcData, Start, Width);
		}
		else
		{
			GradientCurve->PushToSourceData(InSrcData, Start, Width);
		}
	}
	else
	{
		FFloat16Color White16 = FLinearColor::White;

		for (int32 x = 0; x < Width; x++)
		{
			InSrcData[Start + x] = White16;
		}
	}
}

// Immediately render a new material to the specified slot index (SlotIndex must be within this section's range)
void UCurveLinearColorAtlas::OnCurveUpdated(UCurveBase* Curve, EPropertyChangeType::Type ChangeType)
{
	// @@ todo : this ("Interactive" branch) is broken (for dragging the handles at the top, it works for dragging points in the curve graph)
	//	in theory we should see "Interactive" ChangeType during curve drags
	//	but in fact UCurveBase::OnCurveChanged just always passes "ValueSet" even during mouse drags
	//	so we never see Interactive, and are always re-rendering the Atlas
	if (ChangeType == EPropertyChangeType::Interactive)
	{
		return;
	}

	/*
	UE_LOGF(LogCore,Display, "UCurveLinearColorAtlas::OnCurveUpdated : [%ls] from [%ls]", 
					*GetName(),*Curve->GetName()
					);	
	*/

	UCurveLinearColor* Gradient = CastChecked<UCurveLinearColor>(Curve);

	int32 SlotIndex = GradientCurves.Find(Gradient);

	if ( SlotIndex == INDEX_NONE )
	{
		// this Curve is no longer in my list
		//	eg. it was removed from my array
		//	do not notify me any more:
		Gradient->OnUpdateCurve.RemoveAll(this);
		return;
	}

	// @todo : for efficiency, could update just the one gradient instead of all?

	UpdateTextures();
}

// Render any textures
void UCurveLinearColorAtlas::UpdateTextures()
{
	LLM_SCOPE(ELLMTag::Textures);
	
	TextureSize = FMath::Max<uint32>(TextureSize,2);
	check( TextureSize > 1 );
	
	// TextureHeight set automatically from NumCurves
	uint32 NumCurves = GradientCurves.Num();
	uint32 TextureHeight = FMath::Max<uint32>(NumCurves,1);

	PreEditChange(nullptr);

	if (GetPartial<FTextureBuildData>().Source.GetSizeX() != TextureSize ||
		GetPartial<FTextureBuildData>().Source.GetSizeY() != TextureHeight ||
		GetPartial<FTextureBuildData>().Source.GetFormat() != TSF_RGBA16F )
	{
		GetPartial<FTextureBuildData>().Source.Init(TextureSize, TextureHeight, 1, 1, TSF_RGBA16F);
	}

	const int32 TextureNumPixels = TextureSize * TextureHeight;
	FFloat16Color * SrcData = (FFloat16Color *) GetPartial<FTextureBuildData>().Source.LockMip(0);

	TArrayView<FFloat16Color> SrcDataArrayView(SrcData,TextureNumPixels);
	check( GetPartial<FTextureBuildData>().Source.CalcMipSize(0) == SrcDataArrayView.NumBytes() );

	for (uint32 i = 0; i < NumCurves; ++i)
	{
		RenderGradient(SrcDataArrayView, GradientCurves[i], i*TextureSize, TextureSize, bDisableAllAdjustments);
	}

	FFloat16Color White16 = FLinearColor::White;

	for (uint32 y = NumCurves; y < TextureHeight; y++)
	{
		// this is only used when NumCurves == 1 , then TextureHeight == 1
		for (uint32 x = 0; x < TextureSize; x++)
		{
			SrcData[y*TextureSize + x] = White16;
		}
	}

	GetPartial<FTextureBuildData>().Source.UnlockMip(0);
	PostEditChange();
}
#endif // WITH_EDITOR

#if WITH_EDITORONLY_DATA
FGuid UCurveLinearColorAtlas::BuildLightingGuid()
{
	return BuildLightingGuidFromHash();
}
#endif // WITH_EDITORONLY_DATA

bool UCurveLinearColorAtlas::GetCurveIndex(UCurveLinearColor* InCurve, int32& Index)
{
	Index = GradientCurves.Find(InCurve);
	if (Index != INDEX_NONE)
	{
		return true;
	}
	return false;
}

bool UCurveLinearColorAtlas::GetCurvePosition(UCurveLinearColor* InCurve, float& Position)
{
	int32 Index = GradientCurves.Find(InCurve);
	Position = 0.0f;
	if (Index != INDEX_NONE)
	{
		Position = (float)Index;
		return true;
	}
	return false;
}

