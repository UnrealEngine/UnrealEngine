// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LinearModel.h"

#include "LinearModel/AlbedoSynthesis.h"
#include "LinearModel/LinearModelTypes.h"
#include "LinearModel/ModelData.h"
#include "LinearModel/SkinToneModel.h"
#include "Math/UnrealMathUtility.h"
#include "Math/VectorRegister.h"
#include "ResourceSource.h"
#include "TextureSynthesisCoreLog.h"
#include "Templates/UnrealTemplate.h"

namespace UE::TextureSynthesis
{
namespace LinearModelPrivate
{
namespace
{
bool IsUnitInterval(float Value)
{
	return FMath::IsFinite(Value) && Value >= 0.0f && Value <= 1.0f;
}
}
}

struct FLinearModel::FImpl
{
	LinearModel::FModelData Data;
	int32 NumThreads = 0;
};

FLinearModel::FLinearModel() = default;

FLinearModel::~FLinearModel()
{
	Clear();
}

bool FLinearModel::Init(const FString& ModelFolder, FString& OutError, int32 NumThreads)
{
	return Init(*MakeFolderResourceSource(ModelFolder), FString(), OutError, NumThreads);
}

bool FLinearModel::Init(const IResourceSource& Source, const FString& ModelFolder, FString& OutError, int32 NumThreads)
{
	Clear();

	TPimplPtr<FImpl> NewImpl = MakePimpl<FImpl>();
	if (!LinearModel::LoadModelData(Source, ModelFolder, NewImpl->Data, OutError))
	{
		return false;
	}
	NewImpl->NumThreads = FMath::Clamp(NumThreads, 0, MaxSynthesisThreads);
	UE_LOGF(LogTextureSynthesisCore, Verbose, "Linear model %ls loaded", *Source.DescribeFile(ModelFolder));

	Impl = MoveTemp(NewImpl);
	return true;
}

bool FLinearModel::IsValid() const
{
	return Impl.IsValid();
}

void FLinearModel::Clear()
{
	Impl.Reset();
}

FString FLinearModel::GetModelVersion() const
{
	return Impl.IsValid() ? Impl->Data.Params.ModelVersion : FString();
}

FString FLinearModel::GetRequiredModelVersion()
{
	return LinearModel::RequiredModelVersion;
}

bool FLinearModel::IsSupportedModelVersion(const FString& ModelVersion)
{
	int32 Dash = INDEX_NONE;
	return ModelVersion.FindChar(TEXT('-'), Dash) && ModelVersion.Left(Dash) == GetRequiredModelVersion();
}

int32 FLinearModel::GetNumCharacters() const
{
	return Impl.IsValid() ? Impl->Data.Arrays.NumCharacters : 0;
}

FString FLinearModel::GetCharacterName(int32 HFIndex) const
{
	if (HFIndex < 0 || HFIndex >= GetNumCharacters())
	{
		return FString();
	}
	return FString::Printf(TEXT("chr_%04d"), HFIndex + 1);
}

int32 FLinearModel::GetTextureSize() const
{
	return Impl.IsValid() ? Impl->Data.Arrays.Resolution : 0;
}

int64 FLinearModel::GetAllocatedSize() const
{
	return Impl.IsValid() ? Impl->Data.GetAllocatedSize() : 0;
}

bool FLinearModel::PickerToVUi(double XExact, double YExact, FVector2f& OutVUi)
{
	if (!FMath::IsFinite(XExact) || !FMath::IsFinite(YExact) || XExact < 0.0 || XExact > 1.0 || YExact < 0.0 || YExact > 1.0)
	{
		return false;
	}
	OutVUi = FVector2f(static_cast<float>(XExact), static_cast<float>(1.0 - YExact));
	return true;
}

bool FLinearModel::GetSkinTone(const FVector2f& VUi, FLinearColor& OutSkinTone) const
{
	using namespace LinearModelPrivate;
	if (!IsValid() || !IsUnitInterval(VUi.X) || !IsUnitInterval(VUi.Y))
	{
		return false;
	}
	const LinearModel::FModelData& Data = Impl->Data;
	const FVector3f SkinTone = LinearModel::SkinToneOfV(Data.Arrays, LinearModel::VUiToV(Data.Params, Data.Arrays, VUi));
	OutSkinTone = FLinearColor(SkinTone.X, SkinTone.Y, SkinTone.Z);
	return true;
}

bool FLinearModel::SynthesizeAlbedo(int32 HFIndex, const FVector2f& VUi, TArrayView<FColor> OutBGRA, FString& OutError) const
{
	using namespace LinearModelPrivate;
	if (!IsValid())
	{
		OutError = TEXT("The linear model is not initialized");
		return false;
	}
	const LinearModel::FModelData& Data = Impl->Data;
	const int32 NumCharacters = Data.Arrays.NumCharacters;
	if (HFIndex < 0 || HFIndex >= NumCharacters)
	{
		OutError = FString::Printf(TEXT("HF index %d is outside 0 to %d"), HFIndex, NumCharacters - 1);
		return false;
	}
	if (!IsUnitInterval(VUi.X) || !IsUnitInterval(VUi.Y))
	{
		OutError = TEXT("The skin tone picker coordinates must be finite values from 0 to 1");
		return false;
	}
	const int64 NumPixels = static_cast<int64>(Data.Arrays.Resolution) * Data.Arrays.Resolution;
	if (OutBGRA.Num() != NumPixels)
	{
		OutError = FString::Printf(TEXT("The output holds %d pixels, the model gives %lld"), OutBGRA.Num(), NumPixels);
		return false;
	}

	LinearModel::FAlbedoRequest Request;
	Request.HFIndex = HFIndex;
	Request.V = LinearModel::VUiToV(Data.Params, Data.Arrays, VUi);
	// The calibration takes v_ui[0] before the axis transform; the reference results depend on it.
	Request.Calibration = LinearModel::GetCalibration(Data.Params.Characters[HFIndex], VUi.X);
	Request.SkinTone = LinearModel::SkinToneOfV(Data.Arrays, Request.V);
	LinearModel::SynthesizeNeutralAlbedo(Data.Params, Data.Arrays, Request, Impl->NumThreads, OutBGRA);
	return true;
}

void FLinearModel::BGRAToUnitRGB(TConstArrayView<FColor> InBGRA, TArray<float>& OutUnitRGB)
{
	// float(byte) / 255.0f, a correctly rounded float32 division in both paths; a reciprocal multiply would round
	// differently.
	const int32 NumPixels = InBGRA.Num();
	checkf(NumPixels <= MAX_int32 / 3, TEXT("BGRAToUnitRGB takes at most %d pixels, not %d."), MAX_int32 / 3, NumPixels);
	OutUnitRGB.SetNumUninitialized(NumPixels * 3);
	const FColor* In = InBGRA.GetData();
	float* Out = OutUnitRGB.GetData();
	int32 PixelIndex = 0;
#if PLATFORM_LITTLE_ENDIAN
	static_assert(sizeof(FColor) == sizeof(uint32));
	const VectorRegister4Int ByteMask = VectorIntSet1(0xff);
	const VectorRegister4Float Divisor = VectorSetFloat1(255.0f);
	for (; PixelIndex + 4 <= NumPixels; PixelIndex += 4)
	{
		// Four pixels, one little-endian uint32 each: B in bits 0-7, G in 8-15, R in 16-23.
		const VectorRegister4Int Pixels = VectorIntLoad(In + PixelIndex);
		const VectorRegister4Float R = VectorDivide(VectorIntToFloat(VectorIntAnd(VectorShiftRightImmLogical(Pixels, 16), ByteMask)), Divisor);
		const VectorRegister4Float G = VectorDivide(VectorIntToFloat(VectorIntAnd(VectorShiftRightImmLogical(Pixels, 8), ByteMask)), Divisor);
		const VectorRegister4Float B = VectorDivide(VectorIntToFloat(VectorIntAnd(Pixels, ByteMask)), Divisor);
		// Interleave to (r0 g0 b0 r1) (g1 b1 r2 g2) (b2 r3 g3 b3).
		const VectorRegister4Float R01G01 = VectorShuffle(R, G, 0, 1, 0, 1);
		const VectorRegister4Float B0R1 = VectorShuffle(B, R, 0, 0, 1, 1);
		const VectorRegister4Float G1B1 = VectorShuffle(G, B, 1, 1, 1, 1);
		const VectorRegister4Float R2G2 = VectorShuffle(R, G, 2, 2, 2, 2);
		const VectorRegister4Float B2R3 = VectorShuffle(B, R, 2, 2, 3, 3);
		const VectorRegister4Float G3B3 = VectorShuffle(G, B, 3, 3, 3, 3);
		float* const Values = Out + 3 * PixelIndex;
		VectorStore(VectorShuffle(R01G01, B0R1, 0, 2, 0, 2), Values);
		VectorStore(VectorShuffle(G1B1, R2G2, 0, 2, 0, 2), Values + 4);
		VectorStore(VectorShuffle(B2R3, G3B3, 0, 2, 0, 2), Values + 8);
	}
#endif
	for (; PixelIndex < NumPixels; ++PixelIndex)
	{
		Out[3 * PixelIndex + 0] = static_cast<float>(In[PixelIndex].R) / 255.0f;
		Out[3 * PixelIndex + 1] = static_cast<float>(In[PixelIndex].G) / 255.0f;
		Out[3 * PixelIndex + 2] = static_cast<float>(In[PixelIndex].B) / 255.0f;
	}
}
}
