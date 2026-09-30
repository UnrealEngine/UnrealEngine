// Copyright Epic Games, Inc. All Rights Reserved.

#include "GridSampleGrassComponent.h"

#include "Components/SplineComponent.h"
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#if WITH_EDITORONLY_DATA
#include "Materials/Material.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialExpressionTextureSampleParameter.h"
#endif
#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif
#include "Misc/App.h"
#include "RHIGlobals.h"
#include "RHITextureReference.h"
#include "TextureResource.h"
#include "UObject/ConstructorHelpers.h"
#include "GridSampleGrassSettings.h"
#include "GridSampleGrassRenderer.h"
#include "GridSampleGrassSceneProxy.h"

DEFINE_LOG_CATEGORY(LogGridSampleGrass);

namespace
{

class FGridSampleGrassAtlasResource final : public FTextureResource
{
public:
	explicit FGridSampleGrassAtlasResource(UGridSampleGrassImpostorAtlas* InOwner)
		: Owner(InOwner)
	{
	}

	virtual uint32 GetSizeX() const override { return Owner->SizeX; }
	virtual uint32 GetSizeY() const override { return Owner->SizeY; }

	virtual void InitRHI(FRHICommandListBase& RHICmdList) override
	{
		const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(TEXT("GridSampleGrass.ImpostorAtlas"), GetSizeX(), GetSizeY(), PF_R8G8B8A8)
			.SetNumMips(Owner->NumMips)
			.SetFlags(TexCreate_ShaderResource | TexCreate_UAV)
			.SetInitialState(ERHIAccess::SRVMask)
			.SetClearValue(FClearValueBinding::Transparent);
		TextureRHI = RHICmdList.CreateTexture(Desc);
		// Explicit trilinear filtering: the one-texel mip guards do not cover anisotropic footprints.
		SamplerStateRHI = GetOrCreateSamplerState(FSamplerStateInitializerRHI(SF_Trilinear, AM_Clamp, AM_Clamp, AM_Clamp));
		RHICmdList.UpdateTextureReference(Owner->TextureReference.TextureReferenceRHI, TextureRHI);
	}

	virtual void ReleaseRHI() override
	{
		RHIClearTextureReference(Owner->TextureReference.TextureReferenceRHI);
		FTextureResource::ReleaseRHI();
	}

private:
	UGridSampleGrassImpostorAtlas* Owner;
};

#if WITH_EDITORONLY_DATA
bool GridSampleGrassDataValidationTextureSampleUsesAtlasParameter(const UMaterialExpressionTextureSample* TextureSample)
{
	static const FName GrassAtlasParameterName("GrassAtlas");
	if (const UMaterialExpressionTextureObjectParameter* TextureObjectParameter = Cast<UMaterialExpressionTextureObjectParameter>(TextureSample->TextureObject.GetTracedInput().Expression))
	{
		return TextureObjectParameter->ParameterName == GrassAtlasParameterName;
	}
	if (!TextureSample->IsA<UMaterialExpressionTextureObjectParameter>())
	{
		if (const UMaterialExpressionTextureSampleParameter* SampleParameter = Cast<UMaterialExpressionTextureSampleParameter>(TextureSample))
		{
			return SampleParameter->ParameterName == GrassAtlasParameterName;
		}
	}
	return false;
}
#endif

/** Edge with its direction precomputed, so the per-texel loops do no redundant work. */
struct FCoverageEdge
{
	FVector2f Start;
	FVector2f End;
	FVector2f Direction;
	float InvLengthSquared;
	float MinY;
	float MaxY;
};

/** Signed distance to the outline, positive inside, 0.5 at the boundary; a binary mask would ramp density across a texel. */
static void RasterizeSignedDistance(
	TConstArrayView<FVector2f> PolygonCm,
	const FVector2f& MaskCenterCm,
	const FVector2f& MaskHalfExtentCm,
	int32 Resolution,
	float RangeCm,
	TArray<uint8>& OutTexels)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(GridSampleGrass_RasterizeSignedDistance);
	Resolution = FMath::Max(Resolution, 1);
	OutTexels.SetNumUninitialized(Resolution * Resolution);

	const int32 NumPoints = PolygonCm.Num();
	if (NumPoints < 3)
	{
		// Fully inside, so a half-authored spline never silently deletes every blade.
		FMemory::Memset(OutTexels.GetData(), 0xff, OutTexels.Num());
		return;
	}

	TArray<FCoverageEdge> Edges;
	Edges.Reserve(NumPoints);
	for (int32 Index = 0, Previous = NumPoints - 1; Index < NumPoints; Previous = Index++)
	{
		FCoverageEdge& Edge = Edges.AddDefaulted_GetRef();
		Edge.Start = PolygonCm[Previous];
		Edge.End = PolygonCm[Index];
		Edge.Direction = Edge.End - Edge.Start;
		const float LengthSquared = Edge.Direction.SizeSquared();
		Edge.InvLengthSquared = (LengthSquared > UE_SMALL_NUMBER) ? 1.0f / LengthSquared : 0.0f;
		Edge.MinY = FMath::Min(Edge.Start.Y, Edge.End.Y);
		Edge.MaxY = FMath::Max(Edge.Start.Y, Edge.End.Y);
	}

	const float InvRange = 1.0f / FMath::Max(RangeCm, UE_SMALL_NUMBER);
	const float RangeSquared = RangeCm * RangeCm;
	const float InvResolution = 1.0f / (float)Resolution;
	const float TexelsPerCmX = 0.5f * (float)Resolution / MaskHalfExtentCm.X;
	const int32 PaddedResolution = Align(Resolution, 4);
	// Turns a position in the level (X, in cm) into a mask column number.
	auto CmToTexelX = [&MaskCenterCm, TexelsPerCmX, Resolution](float Cm)
	{
		return (Cm - MaskCenterCm.X) * TexelsPerCmX + 0.5f * (float)Resolution - 0.5f;
	};

	// Where each mask column's center is, worked out once for every row. The extra padding columns are so far away they never count as close.
	TArray<float> TexelCentersX;
	TexelCentersX.SetNumUninitialized(PaddedResolution);
	for (int32 X = 0; X < Resolution; ++X)
	{
		TexelCentersX[X] = MaskCenterCm.X + (((float)X + 0.5f) * InvResolution * 2.0f - 1.0f) * MaskHalfExtentCm.X;
	}
	for (int32 X = Resolution; X < PaddedResolution; ++X)
	{
		TexelCentersX[X] = TexelCentersX[Resolution - 1] + 1.0e6f;
	}

	const VectorRegister4Float RangeSquaredVec = VectorSetFloat1(RangeSquared);
	const VectorRegister4Float ZeroVec = VectorSetFloat1(0.0f);
	const VectorRegister4Float OneVec = VectorSetFloat1(1.0f);
	const VectorRegister4Float MinusOneVec = VectorSetFloat1(-1.0f);
	const VectorRegister4Float HalfVec = VectorSetFloat1(0.5f);
	const VectorRegister4Float ByteMaxVec = VectorSetFloat1(255.0f);
	const VectorRegister4Float InvRangeVec = VectorSetFloat1(InvRange);

	// Each row finds inside/outside from where the outline crosses it, and measures distances only near the outline.
	TArray<float> Crossings;
	TArray<float> RowClosestSquared;
	RowClosestSquared.SetNumUninitialized(PaddedResolution);
	for (int32 Y = 0; Y < Resolution; ++Y)
	{
		// Where this row's center is.
		const float RowCenterY = MaskCenterCm.Y + (((float)Y + 0.5f) * InvResolution * 2.0f - 1.0f) * MaskHalfExtentCm.Y;
		uint8* Row = OutTexels.GetData() + (SIZE_T)Y * Resolution;
		float* ClosestSquared = RowClosestSquared.GetData();

		// Every texel starts as far from the outline, only nearby edges bring it closer.
		Crossings.Reset();
		for (int32 X = 0; X < PaddedResolution; X += 4)
		{
			VectorStore(RangeSquaredVec, ClosestSquared + X);
		}

		for (const FCoverageEdge& Edge : Edges)
		{
			// Inside/outside needs every crossing, even from edges far away.
			if ((Edge.End.Y > RowCenterY) != (Edge.Start.Y > RowCenterY))
			{
				Crossings.Add((Edge.Start.X - Edge.End.X) * (RowCenterY - Edge.End.Y) / (Edge.Start.Y - Edge.End.Y) + Edge.End.X);
			}

			// Distances only matter within range of this row.
			if (RowCenterY < Edge.MinY - RangeCm || RowCenterY > Edge.MaxY + RangeCm)
			{
				continue;
			}

			// Only the part of the edge near this row can be close to its texels.
			float SpanMinX = FMath::Min(Edge.Start.X, Edge.End.X);
			float SpanMaxX = FMath::Max(Edge.Start.X, Edge.End.X);
			if (FMath::Abs(Edge.Direction.Y) > UE_SMALL_NUMBER)
			{
				const float FractionAtBandLow = FMath::Clamp((RowCenterY - RangeCm - Edge.Start.Y) / Edge.Direction.Y, 0.0f, 1.0f);
				const float FractionAtBandHigh = FMath::Clamp((RowCenterY + RangeCm - Edge.Start.Y) / Edge.Direction.Y, 0.0f, 1.0f);
				const float XAtBandLow = Edge.Start.X + Edge.Direction.X * FractionAtBandLow;
				const float XAtBandHigh = Edge.Start.X + Edge.Direction.X * FractionAtBandHigh;
				SpanMinX = FMath::Min(XAtBandLow, XAtBandHigh);
				SpanMaxX = FMath::Max(XAtBandLow, XAtBandHigh);
			}
			// Texels that part of the edge can reach, plus one spare texel each side for rounding.
			const int32 SlackFirstX = FMath::FloorToInt32(CmToTexelX(SpanMinX - RangeCm)) - 1;
			const int32 SlackLastX = FMath::CeilToInt32(CmToTexelX(SpanMaxX + RangeCm)) + 1;
			const int32 FirstX = FMath::Max(SlackFirstX, 0);
			const int32 LastX = FMath::Min(SlackLastX, Resolution - 1);
			if (FirstX > LastX)
			{
				continue;
			}

			const VectorRegister4Float EdgeStartX = VectorSetFloat1(Edge.Start.X);
			const VectorRegister4Float EdgeDirectionX = VectorSetFloat1(Edge.Direction.X);
			const VectorRegister4Float EdgeDirectionY = VectorSetFloat1(Edge.Direction.Y);
			const VectorRegister4Float EdgeInvLengthSquared = VectorSetFloat1(Edge.InvLengthSquared);
			const VectorRegister4Float RowOffsetY = VectorSetFloat1(RowCenterY - Edge.Start.Y);
			const VectorRegister4Float RowOffsetAlongEdge = VectorMultiply(RowOffsetY, EdgeDirectionY);
			// Distance to the edge for four texels at a time. Starting on a multiple of four keeps every group inside the arrays.
			for (int32 X = FirstX & ~3; X <= LastX; X += 4)
			{
				const VectorRegister4Float TexelOffsetX = VectorSubtract(VectorLoad(TexelCentersX.GetData() + X), EdgeStartX);
				const VectorRegister4Float AlongEdge = VectorAdd(VectorMultiply(TexelOffsetX, EdgeDirectionX), RowOffsetAlongEdge);
				const VectorRegister4Float NearestFraction = VectorMin(VectorMax(VectorMultiply(AlongEdge, EdgeInvLengthSquared), ZeroVec), OneVec);
				const VectorRegister4Float GapX = VectorSubtract(TexelOffsetX, VectorMultiply(EdgeDirectionX, NearestFraction));
				const VectorRegister4Float GapY = VectorSubtract(RowOffsetY, VectorMultiply(EdgeDirectionY, NearestFraction));
				const VectorRegister4Float EdgeDistanceSquared = VectorAdd(VectorMultiply(GapX, GapX), VectorMultiply(GapY, GapY));
				VectorStore(VectorMin(VectorLoad(ClosestSquared + X), EdgeDistanceSquared), ClosestSquared + X);
			}
		}

		// Fill inside/outside in runs: a texel is inside when an odd number of crossings lie to its right.
		Crossings.Sort();
		const int32 NumCrossings = Crossings.Num();
		int32 RunStart = 0;
		for (int32 CrossingIndex = 0; CrossingIndex <= NumCrossings && RunStart < Resolution; ++CrossingIndex)
		{
			int32 RunEnd = Resolution;
			if (CrossingIndex < NumCrossings)
			{
				const float CrossingX = Crossings[CrossingIndex];
				// Guess where the run ends, then step to the exact texel below.
				const int32 GuessedRunEnd = FMath::CeilToInt32(CmToTexelX(CrossingX));
				RunEnd = FMath::Clamp(GuessedRunEnd, RunStart, Resolution);
				while (RunEnd > RunStart && TexelCentersX[RunEnd - 1] >= CrossingX)
				{
					--RunEnd;
				}
				while (RunEnd < Resolution && TexelCentersX[RunEnd] < CrossingX)
				{
					++RunEnd;
				}
			}
			const bool bInside = ((NumCrossings - CrossingIndex) & 1) != 0;
			FMemory::Memset(Row + RunStart, bInside ? 0xff : 0x00, RunEnd - RunStart);
			RunStart = RunEnd;
		}

		// Only texels near the outline need a real value, the rest keep the inside/outside fill.
		for (int32 X = 0; X < Resolution; X += 4)
		{
			const VectorRegister4Float GroupClosestSquared = VectorLoad(ClosestSquared + X);
			const int32 NearOutlineMask = (int32)VectorMaskBits(VectorCompareLT(GroupClosestSquared, RangeSquaredVec));
			if (NearOutlineMask == 0)
			{
				continue;
			}
			// The last group of a row can be shorter than four, so only real texels are read and written.
			const int32 NumLanes = FMath::Min(4, Resolution - X);
			alignas(16) float Signs[4] = { -1.0f, -1.0f, -1.0f, -1.0f };
			for (int32 Lane = 0; Lane < NumLanes; ++Lane)
			{
				Signs[Lane] = Row[X + Lane] ? 1.0f : -1.0f;
			}
			const VectorRegister4Float SignVec = VectorLoadAligned(Signs);
			const VectorRegister4Float SignedDistance = VectorMultiply(SignVec, VectorSqrt(GroupClosestSquared));
			const VectorRegister4Float NormalizedDistance = VectorMin(VectorMax(VectorMultiply(SignedDistance, InvRangeVec), MinusOneVec), OneVec);
			const VectorRegister4Float EncodedZeroToOne = VectorAdd(HalfVec, VectorMultiply(HalfVec, NormalizedDistance));
			// Same rounding as FMath::RoundToInt, since the value is never negative.
			alignas(16) int32 EncodedBytes[4];
			VectorIntStore(VectorFloatToInt(VectorAdd(VectorMultiply(EncodedZeroToOne, ByteMaxVec), HalfVec)), EncodedBytes);
			for (int32 Lane = 0; Lane < NumLanes; ++Lane)
			{
				if (NearOutlineMask & (1 << Lane))
				{
					Row[X + Lane] = (uint8)EncodedBytes[Lane];
				}
			}
		}
	}
}

} // namespace

#if WITH_EDITORONLY_DATA
namespace
{
bool UsesImpostorCardsOnAnyPlatform(const FGridSampleGrassPerPlatformRings& Rings)
{
	if (Rings.Default.UsesImpostorCards())
	{
		return true;
	}

	for (const TPair<FName, FGridSampleGrassRingSet>& PlatformRings : Rings.PerPlatform)
	{
		if (PlatformRings.Value.UsesImpostorCards())
		{
			return true;
		}
	}
	return false;
}
}

namespace GridSampleGrassMaterialValidation
{
bool UsesSharedGrassAtlasSampler(UMaterialInterface* Material)
{
	UMaterial* BaseMaterial = Material ? Material->GetMaterial() : nullptr;
	if (!BaseMaterial)
	{
		return false;
	}

	TArray<UMaterialExpressionTextureSample*> TextureSamples;
	BaseMaterial->GetAllExpressionsInMaterialAndFunctionsOfType<UMaterialExpressionTextureSample>(TextureSamples);
	for (const UMaterialExpressionTextureSample* TextureSample : TextureSamples)
	{
		if (TextureSample && GridSampleGrassDataValidationTextureSampleUsesAtlasParameter(TextureSample) && TextureSample->SamplerSource != SSM_FromTextureAsset)
		{
			return true;
		}
	}
	return false;
}
}
#endif

void UGridSampleGrassImpostorAtlas::InitAtlas(int32 InCaptureSize, int32 NumAzimuths, int32 NumTypes)
{
	const FGridSampleGrassAtlasLayout Layout(InCaptureSize);
	CaptureSize = Layout.CaptureSize;
	SizeX = Layout.Stride * NumAzimuths;
	SizeY = Layout.Stride * NumTypes;
	NumMips = Layout.NumMips;
	Format = PF_R8G8B8A8;
	SRGB = false;
	NeverStream = true;
	Filter = TF_Trilinear;
	SamplerAddressMode = AM_Clamp;
	UpdateResource();
}

FTextureResource* UGridSampleGrassImpostorAtlas::CreateResource()
{
	return new FGridSampleGrassAtlasResource(this);
}

void UGridSampleGrassImpostorAtlas::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
{
	Super::GetResourceSizeEx(CumulativeResourceSize);
	for (int32 Mip = 0; Mip < NumMips; ++Mip)
	{
		CumulativeResourceSize.AddDedicatedVideoMemoryBytes(uint64(FMath::Max(SizeX >> Mip, 1)) * FMath::Max(SizeY >> Mip, 1) * 4);
	}
}

FGridSampleGrassLodTuning::FGridSampleGrassLodTuning()
{
	Rings.Default.Rings.Add({ 300.0f, EGridSampleGrassRingContent::Clump, 0, GridSampleGrassBladesPerClumpLod0 });
	Rings.Default.Rings.Add({ 600.0f, EGridSampleGrassRingContent::Clump, 1, 4 });
	Rings.Default.Rings.Add({ 900.0f, EGridSampleGrassRingContent::MergedClump, 2, GridSampleGrassBladesPerClumpCheap, 1.5f });
}

bool FGridSampleGrassRingSet::Sanitize()
{
	bool bChanged = false;
	if (Rings.Num() > GridSampleGrassMaxRings)
	{
		Rings.SetNum(GridSampleGrassMaxRings);
		bChanged = true;
	}
	if (Rings.IsEmpty())
	{
		Rings.Add({ 500.0f, EGridSampleGrassRingContent::Clump });
		bChanged = true;
	}
	for (FGridSampleGrassRing& Ring : Rings)
	{
		const float Jitter = FMath::IsFinite(Ring.BoundaryJitterCm) && Ring.BoundaryJitterCm >= 0.0f ? Ring.BoundaryJitterCm : -1.0f;
		bChanged |= Jitter != Ring.BoundaryJitterCm;
		Ring.BoundaryJitterCm = Jitter;
		if ((uint8)Ring.Content > (uint8)EGridSampleGrassRingContent::ImpostorCards)
		{
			UE_LOGF(LogGridSampleGrass, Warning, "Ring content %u is not a valid EGridSampleGrassRingContent (failed enum load or Blueprint data); falling back to Clump.", (uint32)Ring.Content);
			Ring.Content = EGridSampleGrassRingContent::Clump;
			bChanged = true;
		}
		const int32 ClampedLod = FMath::Clamp(Ring.ClumpLod, 0, 31);
		bChanged |= ClampedLod != Ring.ClumpLod;
		Ring.ClumpLod = ClampedLod;
		const int32 ClampedBlades = (Ring.BladesPerClump > 0) ? FMath::Min(Ring.BladesPerClump, GridSampleGrassBladesPerClumpLod0) : GridSampleGrassDefaultBladesPerClump(Ring.Content, Ring.ClumpLod);
		bChanged |= ClampedBlades != Ring.BladesPerClump;
		Ring.BladesPerClump = ClampedBlades;
	}
	for (int32 Index = 1; Index < Rings.Num(); ++Index)
	{
		// The enum is ordered most detailed first, so Content may never drop below the ring inside.
		if (Rings[Index].EndCm < Rings[Index - 1].EndCm)
		{
			Rings[Index].EndCm = Rings[Index - 1].EndCm;
			bChanged = true;
		}
		if (Rings[Index].Content < Rings[Index - 1].Content)
		{
			Rings[Index].Content = Rings[Index - 1].Content;
			bChanged = true;
		}
		if (Rings[Index].Content != EGridSampleGrassRingContent::ImpostorCards && Rings[Index - 1].Content != EGridSampleGrassRingContent::ImpostorCards && Rings[Index].ClumpLod < Rings[Index - 1].ClumpLod)
		{
			Rings[Index].ClumpLod = Rings[Index - 1].ClumpLod;
			bChanged = true;
		}
	}
	return bChanged;
}

// Uses each ring's jitter override, or the default if none is set.
// Limits jitter so neighboring ring boundaries cannot cross after distances are scaled and capped.
FVector4f FGridSampleGrassRingSet::ResolveBoundaryJitter(float DefaultJitterCm, float DistanceScale, float MaxEndCm) const
{
	DefaultJitterCm = FMath::IsFinite(DefaultJitterCm) ? FMath::Max(DefaultJitterCm, 0.0f) : GridSampleGrassDefaultBoundaryJitterCm;
	FVector4f Jitter(DefaultJitterCm, DefaultJitterCm, DefaultJitterCm, DefaultJitterCm);
	FVector4f Ends(0.0f, 0.0f, 0.0f, 0.0f);
	const int32 NumRings = FMath::Min(Rings.Num(), GridSampleGrassMaxRings);
	for (int32 Index = 0; Index < NumRings; ++Index)
	{
		const FGridSampleGrassRing& Ring = Rings[Index];
		Ends[Index] = FMath::Max(FMath::Min(Ring.EndCm * DistanceScale, MaxEndCm), Index > 0 ? Ends[Index - 1] : 0.0f);
		Jitter[Index] = Ring.BoundaryJitterCm >= 0.0f ? Ring.BoundaryJitterCm : DefaultJitterCm;
		if (Index > 0)
		{
			Jitter[Index] = FMath::Min(Jitter[Index], Jitter[Index - 1] + (Ends[Index] - Ends[Index - 1]));
		}
	}
	// Both roll signs must preserve order: abs(Jitter[i+1] - Jitter[i]) <= End[i+1] - End[i]. Only reduce amplitudes.
	for (int32 Index = NumRings - 2; Index >= 0; --Index)
	{
		Jitter[Index] = FMath::Min(Jitter[Index], Jitter[Index + 1] + (Ends[Index + 1] - Ends[Index]));
	}
	for (int32 Index = NumRings; Index < GridSampleGrassMaxRings && NumRings > 0; ++Index)
	{
		Jitter[Index] = Jitter[NumRings - 1];
	}
	return Jitter;
}

bool FGridSampleGrassRingSet::UsesImpostorCards() const
{
	for (const FGridSampleGrassRing& Ring : Rings)
	{
		if (Ring.Content == EGridSampleGrassRingContent::ImpostorCards)
		{
			return true;
		}
	}
	return false;
}

FName GridSampleGrassPlatform::GetEffectivePlatformName()
{
#if WITH_EDITOR
	FName PreviewPlatformName;
	if (GEngine && GEngine->GetPreviewPlatformName(PreviewPlatformName) && !PreviewPlatformName.IsNone())
	{
		return PreviewPlatformName;
	}
#endif
	return FName(FPlatformProperties::IniPlatformName());
}

const FGridSampleGrassRingSet& FGridSampleGrassPerPlatformRings::GetRuntimeValue() const
{
	// Exact platform names only: group keys work in the editor but fall back to Default on device.
	const FGridSampleGrassRingSet* Exact = PerPlatform.Find(GridSampleGrassPlatform::GetEffectivePlatformName());
	return Exact ? *Exact : Default;
}

bool FGridSampleGrassPerPlatformRings::SanitizeAll()
{
	bool bChanged = Default.Sanitize();
	for (TPair<FName, FGridSampleGrassRingSet>& Pair : PerPlatform)
	{
		bChanged |= Pair.Value.Sanitize();
	}
	return bChanged;
}

void FGridSampleGrassDynamicDensityTuning::Sanitize()
{
	const FGridSampleGrassDynamicDensityTuning Defaults;
	MinDensityScale = FMath::IsFinite(MinDensityScale) ? FMath::Clamp(MinDensityScale, 0.05f, 1.0f) : Defaults.MinDensityScale;
	StartSpeed = FMath::IsFinite(StartSpeed) ? FMath::Max(StartSpeed, 0.0f) : Defaults.StartSpeed;
	FullSpeed = FMath::Max(FMath::IsFinite(FullSpeed) ? FullSpeed : Defaults.FullSpeed, StartSpeed);
	RampDownSeconds = FMath::IsFinite(RampDownSeconds) ? FMath::Max(RampDownSeconds, 0.0f) : Defaults.RampDownSeconds;
	RampUpSeconds = FMath::IsFinite(RampUpSeconds) ? FMath::Max(RampUpSeconds, 0.0f) : Defaults.RampUpSeconds;
}

/** Defaults that make a freshly placed component render out of the box. */
FGridSampleGrassTuning::FGridSampleGrassTuning()
{
	GrassTypes.Add(FGridSampleGrassTypeDesc());
}

UGridSampleGrassComponent::UGridSampleGrassComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	Mobility = EComponentMobility::Movable;
	CastShadow = false;
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	// In the component ctor, not the struct ctor: ConstructorHelpers is only legal inside UObject construction.
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> DefaultBladeMaterial(TEXT("/GridSampleGrass/M_GridSampleGrassBlade.M_GridSampleGrassBlade"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> DefaultImpostorMaterial(TEXT("/GridSampleGrass/M_GridSampleGrassImpostorMasked.M_GridSampleGrassImpostorMasked"));
	Tuning.BladeMaterial = DefaultBladeMaterial.Object;
	Tuning.ImpostorMaterial = DefaultImpostorMaterial.Object;
}

FPrimitiveSceneProxy* UGridSampleGrassComponent::CreateSceneProxy()
{
	if (Tuning.GrassTypes.IsEmpty())
	{
		return nullptr;
	}
	return new FGridSampleGrassSceneProxy(this);
}

#if WITH_EDITOR
EDataValidationResult UGridSampleGrassComponent::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = EDataValidationResult::Valid;
#if WITH_EDITORONLY_DATA
	UMaterialInterface* Material = Tuning.ImpostorMaterial;
	if (Material && UsesImpostorCardsOnAnyPlatform(Tuning.Lod.Rings) && GridSampleGrassMaterialValidation::UsesSharedGrassAtlasSampler(Material))
	{
		Context.AddError(FText::Format(
			NSLOCTEXT("GridSampleGrass", "InvalidImpostorGrassAtlasSampler", "Impostor material '{0}' samples GrassAtlas with a shared sampler while at least one ring set uses impostor cards. Set the GrassAtlas texture sample's Sampler Source to From Texture Asset so cooked impostor atlases use the atlas clamp sampler."),
			FText::FromString(Material->GetPathName())));
		Result = EDataValidationResult::Invalid;
	}
#endif
	return CombineDataValidationResults(Super::IsDataValid(Context), Result);
}
#endif

void UGridSampleGrassComponent::OnRegister()
{
	Super::OnRegister();
#if WITH_EDITOR
	if (GIsEditor && !IsRunningCommandlet())
	{
		RefreshResolvedSummaries();
	}
#endif
	if (!FApp::CanEverRender())
	{
		return;
	}
	FGridSampleGrassSceneRegistry::Get().EnsureViewExtension_GameThread();
	if (!BladeMID)
	{
		if (UMaterialInterface* BladeBase = Tuning.BladeMaterial)
		{
			BladeMID = UMaterialInstanceDynamic::Create(BladeBase, this);
		}
	}

	RebuildCoverageMask();
	// No card ring means nothing to capture into, and the atlas is the largest allocation here.
	const bool bUsesCards = Tuning.Lod.Rings.GetRuntimeValue().UsesImpostorCards();
	const int32 AtlasTilePx = GridSampleGrassCVars::GetQualityAnyThread() >= 2 ? Tuning.Impostor.CaptureTileSizePx : Tuning.Impostor.CaptureTileSizePx / 2;
	const int32 NumTypes = FMath::Clamp(Tuning.GrassTypes.Num(), 1, GridSampleGrassMaxTypes);
	const int32 NumAzimuths = FMath::Clamp(Tuning.Impostor.AzimuthCount, GridSampleGrassMinAzimuths, GridSampleGrassMaxAzimuths);
	const int32 MaxTileStride = GMaxTextureDimensions / FMath::Max(NumAzimuths, NumTypes);
	FGridSampleGrassAtlasLayout AtlasLayout(AtlasTilePx);
	// Include mip padding when fitting both atlas dimensions to the device limit.
	while (AtlasLayout.Stride > MaxTileStride && AtlasLayout.CaptureSize > 1)
	{
		AtlasLayout = FGridSampleGrassAtlasLayout(AtlasLayout.CaptureSize / 2);
	}
	const FIntPoint RequiredAtlasSize(AtlasLayout.Stride * NumAzimuths, AtlasLayout.Stride * NumTypes);
	// Different tile/type combinations can have the same atlas extent, so validate the layout too.
	const UGridSampleGrassImpostorAtlas* ExistingAtlas = Cast<UGridSampleGrassImpostorAtlas>(ImpostorAtlasRT);
	const bool bAtlasCaptureSizeMismatch = ImpostorAtlasRT && (!ExistingAtlas || ExistingAtlas->CaptureSize != AtlasLayout.CaptureSize);
	const bool bAtlasSizeMismatch = ImpostorAtlasRT && FIntPoint(ImpostorAtlasRT->SizeX, ImpostorAtlasRT->SizeY) != RequiredAtlasSize;
	if (bAtlasCaptureSizeMismatch || bAtlasSizeMismatch)
	{
		ImpostorAtlasRT = nullptr;
		// Its GrassAtlas parameter points at the outgoing target.
		ImpostorMID = nullptr;
	}
	if (bUsesCards && !ImpostorAtlasRT)
	{
		UGridSampleGrassImpostorAtlas* Atlas = NewObject<UGridSampleGrassImpostorAtlas>(this, NAME_None, RF_Transient);
		Atlas->InitAtlas(AtlasLayout.CaptureSize, NumAzimuths, NumTypes);
		ImpostorAtlasRT = Atlas;
	}
	if (bUsesCards && !ImpostorMID)
	{
		if (UMaterialInterface* ImpostorBase = Tuning.ImpostorMaterial)
		{
			// Masked, so between-blade texels are discarded and the real terrain shows through.
			ImpostorMID = UMaterialInstanceDynamic::Create(ImpostorBase, this);
			ImpostorMID->SetTextureParameterValue(TEXT("GrassAtlas"), ImpostorAtlasRT);
		}
	}
}

#if WITH_EDITOR
void UGridSampleGrassComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Tuning.DynamicDensity.Sanitize();
	// Fix an illegal ring list in place, so the panel shows what will actually render.
	Tuning.Lod.Rings.SanitizeAll();
	Tuning.Lod.MaxTrianglesPerBlade.Default = GridSampleGrassBladeTopology::SnapToPowerOfTwo(Tuning.Lod.MaxTrianglesPerBlade.Default);
	for (TPair<FName, int32>& PlatformMax : Tuning.Lod.MaxTrianglesPerBlade.PerPlatform)
	{
		PlatformMax.Value = GridSampleGrassBladeTopology::SnapToPowerOfTwo(PlatformMax.Value);
	}
	const int32 SnappedRate = GridSampleGrassBladeTopology::SnapToPowerOfTwo(FMath::Clamp(Tuning.Lod.LodSimplifyRate, 2, GridSampleGrassBladeTopology::MaxTrianglesPerBlade));
	Tuning.Lod.LodSimplifyRate = (Tuning.Lod.MaxTrianglesPerBlade.Default > 1) ? FMath::Min(SnappedRate, Tuning.Lod.MaxTrianglesPerBlade.Default) : 2;
	const int32 SimplifyRate = Tuning.Lod.LodSimplifyRate;
	auto ClampRingLods = [SimplifyRate](FGridSampleGrassRingSet& RingSet, int32 PlatformMaxTris)
	{
		// Floor at step 1 so blades still halve when the chain has only one step.
		const int32 LastClumpLod = FMath::Max(GridSampleGrassBladeTopology::NumBladeLodLevels(PlatformMaxTris, SimplifyRate) - 1, 1);
		for (FGridSampleGrassRing& Ring : RingSet.Rings)
		{
			Ring.ClumpLod = FMath::Min(Ring.ClumpLod, LastClumpLod);
		}
	};
	ClampRingLods(Tuning.Lod.Rings.Default, Tuning.Lod.MaxTrianglesPerBlade.Default);
	for (TPair<FName, FGridSampleGrassRingSet>& PlatformRings : Tuning.Lod.Rings.PerPlatform)
	{
		// Clamp each platform against its own max, not Default, or authored steps get lost.
		const int32* PlatformMaxTris = Tuning.Lod.MaxTrianglesPerBlade.PerPlatform.Find(PlatformRings.Key);
		ClampRingLods(PlatformRings.Value, PlatformMaxTris ? *PlatformMaxTris : Tuning.Lod.MaxTrianglesPerBlade.Default);
	}
	if (Tuning.GrassTypes.Num() > GridSampleGrassMaxTypes)
	{
		Tuning.GrassTypes.SetNum(GridSampleGrassMaxTypes);
	}
	// OnRegister only fills the MIDs when null, so a details-panel swap needs them dropped first.
	BladeMID = nullptr;
	ImpostorMID = nullptr;
	RebuildCoverageMask();
	RefreshResolvedSummaries();
	Super::PostEditChangeProperty(PropertyChangedEvent);
}

void UGridSampleGrassComponent::PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent)
{
	const FName ChangedProperty = PropertyChangedEvent.GetPropertyName();
	const int32 EditedRing = PropertyChangedEvent.GetArrayIndex(TEXT("Rings"));
	if (EditedRing >= 0 && (ChangedProperty == GET_MEMBER_NAME_CHECKED(FGridSampleGrassRing, ClumpLod) || ChangedProperty == GET_MEMBER_NAME_CHECKED(FGridSampleGrassRing, Content)))
	{
		Tuning.Lod.Rings.SanitizeAll();
		auto FollowStepBladeCount = [EditedRing](FGridSampleGrassRingSet& RingSet)
		{
			if (!RingSet.Rings.IsValidIndex(EditedRing))
			{
				return;
			}
			FGridSampleGrassRing& Ring = RingSet.Rings[EditedRing];
			if (Ring.BladesPerClump == GridSampleGrassBladesPerClumpLod0 || Ring.BladesPerClump == GridSampleGrassBladesPerClumpCheap)
			{
				Ring.BladesPerClump = GridSampleGrassDefaultBladesPerClump(Ring.Content, Ring.ClumpLod);
			}
		};
		FollowStepBladeCount(Tuning.Lod.Rings.Default);
		for (TPair<FName, FGridSampleGrassRingSet>& PlatformRings : Tuning.Lod.Rings.PerPlatform)
		{
			FollowStepBladeCount(PlatformRings.Value);
		}
	}
	Super::PostEditChangeChainProperty(PropertyChangedEvent);
}

void UGridSampleGrassComponent::RefreshResolvedSummaries()
{
	// Mirrors the proxy constructor's quality/platform derivation so the panel shows what will actually render; keep the two in step.
	const int32 Quality = FMath::Clamp(GridSampleGrassCVars::GetQualityAnyThread(), 0, 3);
	const int32 GridResolution = FMath::Max(32, (FMath::RoundToInt32(Tuning.GridResolution * GridSampleGrassQuality::GridScale[Quality]) / 8) * 8);
	const float ClipHalfExtentCm = 0.5f * GridResolution * Tuning.CellSizeCm - 2.0f * Tuning.CellSizeCm;
	const int32 SlotsPerCellAxis = FMath::Max(1, FMath::FloorToInt32(FMath::Sqrt((float)Tuning.MaxSlotsPerCell)));
	Tuning.ResolvedGridSummary = FString::Printf(TEXT("Reach %.0f cm (%d cells x %.0f cm), clump spacing %.1f cm (%dx%d slots per cell)"),
		ClipHalfExtentCm, GridResolution, Tuning.CellSizeCm, Tuning.CellSizeCm / (float)SlotsPerCellAxis, SlotsPerCellAxis, SlotsPerCellAxis);

	if (Tuning.GrassTypes.IsEmpty())
	{
		Tuning.ResolvedBladeSummary = TEXT("No grass types: nothing renders.");
	}
	else
	{
		float AuthoredMinCm = TNumericLimits<float>::Max();
		float AuthoredMaxCm = 0.0f;
		float AuthoredWidthMinCm = TNumericLimits<float>::Max();
		float AuthoredWidthMaxCm = 0.0f;
		for (const FGridSampleGrassTypeDesc& Type : Tuning.GrassTypes)
		{
			AuthoredMinCm = FMath::Min3(AuthoredMinCm, Type.BladeHeightCm.X, Type.BladeHeightCm.Y);
			AuthoredMaxCm = FMath::Max3(AuthoredMaxCm, Type.BladeHeightCm.X, Type.BladeHeightCm.Y);
			AuthoredWidthMinCm = FMath::Min3(AuthoredWidthMinCm, Type.BladeWidthCm.X, Type.BladeWidthCm.Y);
			AuthoredWidthMaxCm = FMath::Max3(AuthoredWidthMaxCm, Type.BladeWidthCm.X, Type.BladeWidthCm.Y);
		}
		const float SizeMin = FMath::Min(Tuning.Lod.InstanceScaleRange.X, Tuning.Lod.InstanceScaleRange.Y);
		const float SizeMax = FMath::Max(Tuning.Lod.InstanceScaleRange.X, Tuning.Lod.InstanceScaleRange.Y);
		const float HeightMin = FMath::Min(Tuning.Lod.InstanceHeightScaleRange.X, Tuning.Lod.InstanceHeightScaleRange.Y);
		const float HeightMax = FMath::Max(Tuning.Lod.InstanceHeightScaleRange.X, Tuning.Lod.InstanceHeightScaleRange.Y);
		Tuning.ResolvedBladeSummary = FString::Printf(TEXT("Blades %.1f-%.1f cm tall, %.1f-%.1f cm wide"),
			AuthoredMinCm * SizeMin * HeightMin, AuthoredMaxCm * SizeMax * HeightMax, AuthoredWidthMinCm * SizeMin, AuthoredWidthMaxCm * SizeMax);
	}

	float TypeFootprint = 1.0f;
	for (const FGridSampleGrassTypeDesc& Type : Tuning.GrassTypes)
	{
		TypeFootprint = FMath::Max(TypeFootprint, Type.Advanced.MergedFootprintScale);
	}
	const bool bDemoteRings = GridSampleGrassQuality::DemoteRings[Quality];

	// Each ring set resolves against its own triangle budget, matching what it would render on its platform.
	auto WriteRingSummaries = [this, Quality, GridResolution, SlotsPerCellAxis, ClipHalfExtentCm, TypeFootprint, bDemoteRings](FGridSampleGrassRingSet& RingSet, int32 AuthoredMaxTris)
	{
		FGridSampleGrassRingSet SafeRings = RingSet;
		SafeRings.Sanitize();
		const FVector4f RingJitterCm = SafeRings.ResolveBoundaryJitter(Tuning.Lod.RingBoundaryJitterCm, GridSampleGrassQuality::RingScale[Quality], ClipHalfExtentCm);
		const int32 PlatformMaxTris = GridSampleGrassBladeTopology::SnapToPowerOfTwo(AuthoredMaxTris);
		const int32 EffectiveMaxTris = FMath::Max(1, FMath::FloorToInt32((float)PlatformMaxTris * GridSampleGrassQuality::BladeTriangleScale[Quality]));
		const int32 SimplifyRate = (PlatformMaxTris > 1) ? FMath::Min(GridSampleGrassBladeTopology::SnapToPowerOfTwo(FMath::Clamp(Tuning.Lod.LodSimplifyRate, 2, GridSampleGrassBladeTopology::MaxTrianglesPerBlade)), PlatformMaxTris) : 2;
		const int32 LastBladeLod = GridSampleGrassBladeTopology::NumBladeLodLevels(EffectiveMaxTris, SimplifyRate) - 1;

		GridSampleGrassBinSizing::FRingDemandArgs DemandArgs;
		const float SlotsPerCm = (float)SlotsPerCellAxis / Tuning.CellSizeCm;
		DemandArgs.SlotsPerCmSqr = SlotsPerCm * SlotsPerCm;
		DemandArgs.MaxCandidateInstances = FMath::Square((uint32)GridResolution * (uint32)SlotsPerCellAxis);
		DemandArgs.ImpostorDensityScale = Tuning.Impostor.DensityScale;
		DemandArgs.NearBoost = Tuning.Impostor.NearBoost;
		DemandArgs.AzimuthDitherFraction = Tuning.Impostor.AzimuthDitherFraction;
		DemandArgs.NumAzimuths = (uint32)FMath::Clamp(Tuning.Impostor.AzimuthCount, GridSampleGrassMinAzimuths, GridSampleGrassMaxAzimuths);
		const int32 NumBudgetTypes = FMath::Clamp(Tuning.GrassTypes.Num(), 1, GridSampleGrassMaxTypes);

		float PreviousEndCm = 0.0f;
		int32 PreviousTriangles = GridSampleGrassBladeTopology::MaxTrianglesPerBlade;
		for (int32 RingIndex = 0; RingIndex < RingSet.Rings.Num(); ++RingIndex)
		{
			if (RingIndex >= SafeRings.Rings.Num())
			{
				RingSet.Rings[RingIndex].ResolvedSummary = FString::Printf(TEXT("Ignored: over the %d-ring limit."), GridSampleGrassMaxRings);
				continue;
			}
			const FGridSampleGrassRing& Ring = SafeRings.Rings[RingIndex];
			const float StartCm = PreviousEndCm;
			const float EndCm = FMath::Max(FMath::Min(Ring.EndCm * GridSampleGrassQuality::RingScale[Quality], ClipHalfExtentCm), PreviousEndCm);
			PreviousEndCm = EndCm;
			FString Line;
			if (Ring.Content == EGridSampleGrassRingContent::ImpostorCards || Tuning.GrassTypes.IsEmpty())
			{
				Line = FString::Printf(TEXT("%.0f-%.0f cm"), StartCm, EndCm);
			}
			else
			{
				const int32 RingLod = Ring.ClumpLod + (bDemoteRings ? 1 : 0);
				const int32 Triangles = FMath::Min(GridSampleGrassBladeTopology::TrianglesForLod(EffectiveMaxTris, SimplifyRate, FMath::Min(RingLod, LastBladeLod)), PreviousTriangles);
				PreviousTriangles = Triangles;
				const int32 StepBlades = GridSampleGrassDefaultBladesPerClump(Ring.Content, RingLod);
				const int32 UncappedBlades = (Ring.BladesPerClump > 0) ? Ring.BladesPerClump : StepBlades;
				const int32 Blades = bDemoteRings ? FMath::Min(UncappedBlades, StepBlades) : UncappedBlades;
				const bool bMerged = Ring.Content == EGridSampleGrassRingContent::MergedClump;
				const float Footprint = bMerged ? FMath::Max(Ring.MergedFootprintScale > 0.0f ? Ring.MergedFootprintScale : TypeFootprint, 1.0f) : 1.0f;
				float WidthCmMin = TNumericLimits<float>::Max();
				float WidthCmMax = 0.0f;
				for (const FGridSampleGrassTypeDesc& Type : Tuning.GrassTypes)
				{
					// The width law from GridSampleGrassClumpMesh::Build.
					const float CountRatio = (float)GridSampleGrassBladesPerClumpLod0 / (float)FMath::Clamp(Blades, 1, GridSampleGrassBladesPerClumpLod0);
					const float BladeRatio = (1.0f + (CountRatio - 1.0f) * FMath::Clamp(Type.Advanced.WidthCompensation, 0.0f, 1.0f)) * Footprint * Footprint;
					const float WidthMul = BladeRatio * (Triangles == 1 ? 1.0f + FMath::Clamp(Type.Advanced.TipWidthFraction, 0.0f, 1.0f) : 1.0f);
					WidthCmMin = FMath::Min(WidthCmMin, FMath::Min(Type.BladeWidthCm.X, Type.BladeWidthCm.Y) * WidthMul);
					WidthCmMax = FMath::Max(WidthCmMax, FMath::Max(Type.BladeWidthCm.X, Type.BladeWidthCm.Y) * WidthMul);
				}
				Line = FString::Printf(TEXT("%.0f-%.0f cm, blade width %.1f-%.1f cm"), StartCm, EndCm, WidthCmMin, WidthCmMax);
			}
			// Deliberately ignores debug forcing (ForceRing/ForceType): the readout shows the runtime budget.
			DemandArgs.RingStartCm = StartCm;
			DemandArgs.RingEndCm = EndCm;
			DemandArgs.StartJitterCm = RingIndex > 0 ? RingJitterCm[RingIndex - 1] : 0.0f;
			DemandArgs.EndJitterCm = RingJitterCm[RingIndex];
			const bool bCardRing = Ring.Content == EGridSampleGrassRingContent::ImpostorCards;
			const uint32 BinCapacity = bCardRing ? GridSampleGrassBinSizing::CardBinCapacity(DemandArgs) : GridSampleGrassBinSizing::GeoBinCapacity(DemandArgs);
			const int32 RingBins = NumBudgetTypes * (bCardRing ? (int32)DemandArgs.NumAzimuths : 1);
			Line += FString::Printf(TEXT(", jitter %.0f cm, %.1f MB GPU"), RingJitterCm[RingIndex], (double)BinCapacity * (double)RingBins * (double)GridSampleGrassInstanceRecordBytes / (1024.0 * 1024.0));
			if (EndCm - StartCm <= 1.0f)
			{
				Line += FString::Printf(TEXT("\nZERO WIDTH, draws nothing: clamped to the %.0f cm reach. Raise Grid Resolution or Cell Size Cm."), ClipHalfExtentCm);
			}
			RingSet.Rings[RingIndex].ResolvedSummary = MoveTemp(Line);
		}
	};
	WriteRingSummaries(Tuning.Lod.Rings.Default, Tuning.Lod.MaxTrianglesPerBlade.Default);
	for (TPair<FName, FGridSampleGrassRingSet>& PlatformRings : Tuning.Lod.Rings.PerPlatform)
	{
		const int32* PlatformMaxTris = Tuning.Lod.MaxTrianglesPerBlade.PerPlatform.Find(PlatformRings.Key);
		WriteRingSummaries(PlatformRings.Value, PlatformMaxTris ? *PlatformMaxTris : Tuning.Lod.MaxTrianglesPerBlade.Default);
	}
}
#endif

void UGridSampleGrassComponent::CreateDefaultCoverageShape()
{
	if (!CoverageSpline)
	{
		return;
	}

	const FVector Center = GetComponentLocation();
	const double HalfX = PlaneHalfExtentCm.X * 0.8;
	const double HalfY = PlaneHalfExtentCm.Y * 0.8;
	const FVector Corners[4] = {
		FVector(Center.X - HalfX, Center.Y - HalfY, Center.Z),
		FVector(Center.X + HalfX, Center.Y - HalfY, Center.Z),
		FVector(Center.X + HalfX, Center.Y + HalfY, Center.Z),
		FVector(Center.X - HalfX, Center.Y + HalfY, Center.Z) };

	CoverageSpline->Modify();
	CoverageSpline->ClearSplinePoints(false);
	for (const FVector& Corner : Corners)
	{
		CoverageSpline->AddSplinePoint(Corner, ESplineCoordinateSpace::World, false);
	}
	CoverageSpline->SetClosedLoop(true, false);
	CoverageSpline->UpdateSpline();
	RebuildCoverageMask();
}

void UGridSampleGrassComponent::ClearCoverageShape()
{
	if (CoverageSpline)
	{
		CoverageSpline->Modify();
		CoverageSpline->ClearSplinePoints(true);
	}
	// An empty spline is what RebuildCoverageMask treats as "no shape", so this needs no other state.
	RebuildCoverageMask();
}

void UGridSampleGrassComponent::RebuildCoverageMask()
{
	check(IsInGameThread());
	const USplineComponent* Spline = CoverageSpline;
	if (!Spline || Spline->GetNumberOfSplinePoints() < 3)
	{
		PreviousSplineMaskTexture = SplineMaskTexture;
		SplineMaskTexture = nullptr;
		MarkRenderStateDirty();
		return;
	}

	// At load this runs from the root's OnRegister, before the spline child has computed its ComponentToWorld, so refresh it or the bake lands in local space.
	CoverageSpline->UpdateComponentToWorld();

	const int32 Resolution = FMath::Clamp(Tuning.CoverageSplineResolution, 32, 1024);
	const int32 SamplesPerSegment = FMath::Clamp(Tuning.CoverageSplineSamplesPerSegment, 1, 32);

	// Walk at a fixed arc-length step, or curved segments collapse to their control points.
	const int32 NumSegments = Spline->GetNumberOfSplinePoints() * SamplesPerSegment;
	const float Length = Spline->GetSplineLength();
	TArray<FVector2f> PolygonCm;
	PolygonCm.Reserve(NumSegments);
	for (int32 Index = 0; Index < NumSegments; ++Index)
	{
		const float Distance = Length * ((float)Index / (float)NumSegments);
		const FVector Location = Spline->GetLocationAtDistanceAlongSpline(Distance, ESplineCoordinateSpace::World);
		PolygonCm.Add(FVector2f((float)Location.X, (float)Location.Y));
	}

	// Spans the OUTLINE's bounds, not the plane rect, plus a margin so clamped sampling never reads as inside.
	FBox2f OutlineBounds(ForceInit);
	for (const FVector2f& Point : PolygonCm)
	{
		OutlineBounds += Point;
	}
	constexpr float MarginTexels = 4.0f;
	const float MarginScale = 1.0f / FMath::Max(1.0f - 2.0f * MarginTexels / (float)Resolution, 0.5f);
	const FVector2f MaskCenterCm = 0.5f * (OutlineBounds.Min + OutlineBounds.Max);
	const FVector2f MaskHalfExtentCm(
		FMath::Max(0.5f * (OutlineBounds.Max.X - OutlineBounds.Min.X) * MarginScale, 1.0f),
		FMath::Max(0.5f * (OutlineBounds.Max.Y - OutlineBounds.Min.Y) * MarginScale, 1.0f));
	// A few texels either side is enough; further out only the sign matters.
	const float TexelCm = 2.0f * FMath::Max(MaskHalfExtentCm.X, MaskHalfExtentCm.Y) / (float)Resolution;
	const float RangeCm = FMath::Max(MarginTexels * TexelCm, 1.0f);

	uint32 CoverageHash = GetTypeHash(MaskCenterCm);
	CoverageHash = HashCombine(CoverageHash, GetTypeHash(MaskHalfExtentCm));
	CoverageHash = HashCombine(CoverageHash, (uint32)Resolution);
	for (const FVector2f& Point : PolygonCm)
	{
		CoverageHash = HashCombine(CoverageHash, GetTypeHash(Point));
	}
	SplineMaskCenterCm = MaskCenterCm;
	SplineMaskHalfExtentCm = MaskHalfExtentCm;
	SplineMaskDistanceRangeCm = RangeCm;
	if (CoverageHash == BakedCoverageHash && (SplineMaskTexture || bBakedCoverageIsEmpty))
	{
		return;
	}
	BakedCoverageHash = CoverageHash;
	bBakedCoverageIsEmpty = false;

	TArray<uint8> Texels;
	RasterizeSignedDistance(PolygonCm, MaskCenterCm, MaskHalfExtentCm, Resolution, RangeCm, Texels);

	int64 CoveredTexels = 0;
	for (const uint8 Texel : Texels)
	{
		CoveredTexels += (Texel > 127) ? 1 : 0;
	}
	UE_LOGF(LogGridSampleGrass, Verbose, "Coverage bake: %d spline points, %.0f cm long, %dx%d mask over +/-(%.0f,%.0f) at (%.0f,%.0f), %.1f cm per texel -> %.1f%% inside",
		PolygonCm.Num(), Length, Resolution, Resolution, MaskHalfExtentCm.X, MaskHalfExtentCm.Y,
		MaskCenterCm.X, MaskCenterCm.Y, TexelCm,
		100.0 * (double)CoveredTexels / (double)FMath::Max(Texels.Num(), 1));

	// Coincident points enclose nothing, and a mask inside nowhere would delete every blade.
	if (CoveredTexels == 0)
	{
		UE_LOGF(LogGridSampleGrass, Warning, "Coverage spline encloses no area; ignoring it. Check that its points are not coincident or collinear.");
		bBakedCoverageIsEmpty = true;
		PreviousSplineMaskTexture = SplineMaskTexture;
		SplineMaskTexture = nullptr;
		MarkRenderStateDirty();
		return;
	}

	// The plane rect is a separate hard clip, so an outline past it is cut by the rect instead.
	const FVector ComponentLocation = GetComponentLocation();
	if (FMath::Abs(MaskCenterCm.X - (float)ComponentLocation.X) + MaskHalfExtentCm.X > (float)PlaneHalfExtentCm.X ||
		FMath::Abs(MaskCenterCm.Y - (float)ComponentLocation.Y) + MaskHalfExtentCm.Y > (float)PlaneHalfExtentCm.Y)
	{
		UE_LOGF(LogGridSampleGrass, Warning, "Coverage spline reaches outside the plane rect (+/-(%.0f,%.0f) at (%.0f,%.0f)); the rect clips it. Grow PlaneHalfExtentCm to respect the whole outline.",
			PlaneHalfExtentCm.X, PlaneHalfExtentCm.Y, ComponentLocation.X, ComponentLocation.Y);
	}

	// Always a fresh texture: UpdateResource on the live one deletes the FTextureResource the current proxy still binds. PreviousSplineMaskTexture keeps the outgoing one alive; only the next bake replaces it.
	PreviousSplineMaskTexture = SplineMaskTexture;
	// BGRA, not G8: a single-channel transient texture does not reliably reach the GPU here.
	SplineMaskTexture = UTexture2D::CreateTransient(Resolution, Resolution, PF_B8G8R8A8);
	if (!SplineMaskTexture)
	{
		// The proxy must match the now-null mask; the cleared cache state retries the bake on the next call.
		MarkRenderStateDirty();
		return;
	}
	SplineMaskTexture->SRGB = false;
	SplineMaskTexture->NeverStream = true;
	SplineMaskTexture->Filter = TF_Bilinear;
	SplineMaskTexture->AddressX = TA_Clamp;
	SplineMaskTexture->AddressY = TA_Clamp;
	if (FTexturePlatformData* PlatformData = SplineMaskTexture->GetPlatformData())
	{
		if (PlatformData->Mips.Num() > 0)
		{
			FByteBulkData& BulkData = PlatformData->Mips[0].BulkData;
			if (void* Destination = BulkData.Lock(LOCK_READ_WRITE))
			{
				FColor* Pixels = (FColor*)Destination;
				for (int32 Index = 0; Index < Texels.Num(); ++Index)
				{
					Pixels[Index] = FColor(Texels[Index], Texels[Index], Texels[Index], Texels[Index]);
				}
			}
			BulkData.Unlock();
		}
	}
	SplineMaskTexture->UpdateResource();
	MarkRenderStateDirty();
}

FBoxSphereBounds UGridSampleGrassComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	float MaxBladeHeightCm = 0.0f;
	for (const FGridSampleGrassTypeDesc& Type : Tuning.GrassTypes)
	{
		// Max of both components: the pair is authored freely, and an inverted pair must not shrink the bounds.
		MaxBladeHeightCm = FMath::Max3(MaxBladeHeightCm, Type.BladeHeightCm.X, Type.BladeHeightCm.Y);
	}
	const float ReachCm = MaxBladeHeightCm * FMath::Max3(Tuning.Lod.InstanceScaleRange.X, Tuning.Lod.InstanceScaleRange.Y, 1.0f) * FMath::Max3(Tuning.Lod.InstanceHeightScaleRange.X, Tuning.Lod.InstanceHeightScaleRange.Y, 1.0f) + 10.0f;
	const FVector BoxExtent(PlaneHalfExtentCm.X + ReachCm, PlaneHalfExtentCm.Y + ReachCm, FMath::Max(100.0f, ReachCm));
	// Placement is a world-axis rect in absolute cm that ignores rotation and scale, so the bounds must too or a scaled component culls visible grass.
	const FVector Center = LocalToWorld.GetLocation();
	return FBoxSphereBounds(FBox(Center - BoxExtent, Center + BoxExtent));
}

void UGridSampleGrassComponent::GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials) const
{
	if (BladeMID)
	{
		OutMaterials.Add(BladeMID);
	}
	if (ImpostorMID)
	{
		OutMaterials.Add(ImpostorMID);
	}
}

AGridSampleGrassActor::AGridSampleGrassActor()
{
	GrassComponent = CreateDefaultSubobject<UGridSampleGrassComponent>(TEXT("GrassComponent"));
	RootComponent = GrassComponent;

	// Ships collapsed, so grass covers the whole plane until an artist shapes it.
	CoverageSpline = CreateDefaultSubobject<USplineComponent>(TEXT("CoverageSpline"));
	CoverageSpline->SetupAttachment(GrassComponent);
	CoverageSpline->SetClosedLoop(true);
	CoverageSpline->ClearSplinePoints();
	GrassComponent->CoverageSpline = CoverageSpline;
}

void AGridSampleGrassActor::CreateDefaultCoverageShape()
{
	if (GrassComponent)
	{
		GrassComponent->CreateDefaultCoverageShape();
	}
}

void AGridSampleGrassActor::ClearCoverageShape()
{
	if (GrassComponent)
	{
		GrassComponent->ClearCoverageShape();
	}
}

void AGridSampleGrassActor::RebuildCoverageMask()
{
	if (GrassComponent)
	{
		GrassComponent->RebuildCoverageMask();
	}
}

#if WITH_EDITOR
void AGridSampleGrassActor::PostEditMove(bool bFinished)
{
	Super::PostEditMove(bFinished);
	// Catches spline point drags as well as moving the actor, both of which change where the mask lands.
	if (bFinished && GrassComponent)
	{
		GrassComponent->RebuildCoverageMask();
	}
}
#endif
