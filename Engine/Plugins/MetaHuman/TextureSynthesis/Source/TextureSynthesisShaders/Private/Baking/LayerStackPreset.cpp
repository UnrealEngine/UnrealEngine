// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Baking/LayerStackPreset.h"

#include "Baking/LayerStackGPUPrivate.h"
#include "Dom/JsonObject.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "Modules/ModuleManager.h"
#include "ResourceSource.h"
#include "Serialization/JsonSerializer.h"

namespace UE::TextureSynthesis::Baking::PresetReader
{
using FJsonArray = TArray<TSharedPtr<FJsonValue>>;

static bool Fail(const FString& Message, FString& OutError)
{
	OutError = Message;
	return false;
}

static bool ReadJSONFile(const IResourceSource& Source, const FString& Path, TSharedPtr<FJsonObject>& OutObject, FString& OutError)
{
	FString Text;
	FString ReadError;
	if (!ReadResourceText(Source, Path, Text, ReadError) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), OutObject) || !OutObject.IsValid())
	{
		return Fail(FString::Printf(TEXT("Could not read JSON: %s"), *Source.DescribeFile(Path)), OutError);
	}
	return true;
}

/**
 * Strict field readers. A required field that is missing or has another JSON type fails with the field name and the
 * place; no reader takes a default for a required field, and none logs.
 */
static bool ReadString(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, const FString& Where, FString& Out, FString& OutError)
{
	if (!Object->TryGetStringField(Key, Out))
	{
		return Fail(FString::Printf(TEXT("%s needs the text field %s."), *Where, Key), OutError);
	}
	return true;
}

static bool ReadBool(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, const FString& Where, bool& Out, FString& OutError)
{
	if (!Object->TryGetBoolField(Key, Out))
	{
		return Fail(FString::Printf(TEXT("%s needs the field %s with the value true or false."), *Where, Key), OutError);
	}
	return true;
}

static bool ReadNumber(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, const FString& Where, float& Out, FString& OutError)
{
	double Value = 0.0;
	if (!Object->TryGetNumberField(Key, Value) || !FMath::IsFinite(Value) || !FMath::IsFinite(static_cast<float>(Value)))
	{
		return Fail(FString::Printf(TEXT("%s needs the finite number field %s."), *Where, Key), OutError);
	}
	Out = static_cast<float>(Value);
	return true;
}

static bool ReadWhole(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, const FString& Where, int32 Minimum, int32 Maximum, int32& Out, FString& OutError)
{
	double Value = 0.0;
	if (!Object->TryGetNumberField(Key, Value) || !(Value >= Minimum && Value <= Maximum) || Value != FMath::FloorToDouble(Value))
	{
		return Fail(FString::Printf(TEXT("%s needs the whole number field %s from %d to %d."), *Where, Key, Minimum, Maximum), OutError);
	}
	Out = static_cast<int32>(Value);
	return true;
}

/** A number field that may be absent. A field of another JSON type fails. */
static bool ReadOptionalNumber(const TSharedPtr<FJsonObject>& Object, const FString& Key, const FString& Where, float& InOut, FString& OutError)
{
	if (!Object->HasField(Key))
	{
		return true;
	}
	return ReadNumber(Object, *Key, Where, InOut, OutError);
}

/** Raw little-endian float32 values, no header; every value must be finite. */
static bool ReadFloatFile(const IResourceSource& Source, const FString& Path, int64 ExpectedCount, TArray<float>& OutValues, FString& OutError)
{
	const FString Filename = Source.DescribeFile(Path);
	TArray<uint8> Bytes;
	FString ReadError;
	if (!Source.Read(Path, Bytes, ReadError))
	{
		return Fail(FString::Printf(TEXT("Could not read %s: %s"), *Filename, *ReadError), OutError);
	}
	if (Bytes.Num() != ExpectedCount * static_cast<int64>(sizeof(float)))
	{
		return Fail(FString::Printf(TEXT("%s holds %lld bytes, expected %lld."), *Filename, static_cast<int64>(Bytes.Num()), ExpectedCount * static_cast<int64>(sizeof(float))), OutError);
	}
	OutValues.SetNumUninitialized(ExpectedCount);
	FMemory::Memcpy(OutValues.GetData(), Bytes.GetData(), Bytes.Num());
	for (const float Value : OutValues)
	{
		if (!FMath::IsFinite(Value))
		{
			return Fail(FString::Printf(TEXT("%s contains a non-finite value."), *Filename), OutError);
		}
	}
	return true;
}

/** Decodes an image file of the source with the ImageWrapper module, as FImageUtils::LoadImage does. */
static bool LoadImageFile(const IResourceSource& Source, const FString& Path, FImage& OutImage)
{
	TArray<uint8> Buffer;
	FString ReadError;
	if (!Source.Read(Path, Buffer, ReadError))
	{
		return false;
	}
	// FTextureSynthesisShadersModule::StartupModule loads ImageWrapper, so that this function may run on any thread.
	IImageWrapperModule& ImageWrapper = FModuleManager::GetModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
	return ImageWrapper.DecompressImage(Buffer.GetData(), Buffer.Num(), OutImage);
}

static bool ReadColor(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, FVector3f& Out, FString& OutError)
{
	const FJsonArray* Values = nullptr;
	if (!Object->TryGetArrayField(Key, Values) || Values->Num() != 3)
	{
		return Fail(FString::Printf(TEXT("%s must be an array of three numbers."), Key), OutError);
	}
	for (int32 Channel = 0; Channel < 3; ++Channel)
	{
		double Value = 0.0;
		if (!(*Values)[Channel].IsValid() || !(*Values)[Channel]->TryGetNumber(Value) || !FMath::IsFinite(Value))
		{
			return Fail(FString::Printf(TEXT("%s must be an array of three numbers."), Key), OutError);
		}
		Out[Channel] = static_cast<float>(Value);
	}
	return true;
}

static bool ReadFilter(const TSharedPtr<FJsonObject>& Filter, FLightingBakeSettings& Out, FString& OutError)
{
	// Every filter field may be absent and then keeps the default of FLightingBakeSettings, the values of the Painter
	// filter. A field that is present must have the right type.
	static const FString Where(TEXT("The filter block"));
	const auto Light = [&Filter, &OutError](const TCHAR* Prefix, FBakedLight& Out) -> bool
	{
		if (!ReadOptionalNumber(Filter, FString::Printf(TEXT("%s_intensity"), Prefix), Where, Out.Intensity, OutError)
			|| !ReadOptionalNumber(Filter, FString::Printf(TEXT("%s_horizontal_angle"), Prefix), Where, Out.HorizontalAngle, OutError)
			|| !ReadOptionalNumber(Filter, FString::Printf(TEXT("%s_vertical_angle"), Prefix), Where, Out.VerticalAngle, OutError))
		{
			return false;
		}
		const FString ColorKey = FString::Printf(TEXT("%s_color"), Prefix);
		return !Filter->HasField(ColorKey) || ReadColor(Filter, *ColorKey, Out.Color, OutError);
	};
	if (!Light(TEXT("sun"), Out.Sun) || !Light(TEXT("light_1"), Out.Lights[0]) || !Light(TEXT("light_2"), Out.Lights[1]))
	{
		return false;
	}
	if (!ReadOptionalNumber(Filter, TEXT("sky_intensity"), Where, Out.SkyIntensity, OutError)
		|| !ReadOptionalNumber(Filter, TEXT("diffuse_ao"), Where, Out.DiffuseAO, OutError))
	{
		return false;
	}
	for (const TPair<const TCHAR*, FVector3f*> Pair : {TPair<const TCHAR*, FVector3f*>(TEXT("sky_color"), &Out.SkyColor), TPair<const TCHAR*, FVector3f*>(TEXT("horizon_color"), &Out.HorizonColor),
														TPair<const TCHAR*, FVector3f*>(TEXT("ground_color"), &Out.GroundColor)})
	{
		if (Filter->HasField(Pair.Key) && !ReadColor(Filter, Pair.Key, *Pair.Value, OutError))
		{
			return false;
		}
	}
	return true;
}

static bool LoadMask16(const IResourceSource& Source, const FString& Path, FIntPoint TextureSize, TArray<float>& Out, FString& OutError)
{
	FImage Image;
	if (!LoadImageFile(Source, Path, Image))
	{
		return Fail(FString::Printf(TEXT("Could not read the mask %s"), *Source.DescribeFile(Path)), OutError);
	}
	if (Image.Format != ERawImageFormat::G16 || Image.SizeX != TextureSize.X || Image.SizeY != TextureSize.Y)
	{
		return Fail(FString::Printf(TEXT("%s must be a 16-bit grayscale PNG of %d x %d."), *Source.DescribeFile(Path), TextureSize.X, TextureSize.Y), OutError);
	}
	const TArrayView64<const uint16> Values = Image.AsG16();
	Out.SetNumUninitialized(Values.Num());
	for (int64 Index = 0; Index < Values.Num(); ++Index)
	{
		Out[Index] = static_cast<float>(Values[Index]) / 65535.0f;
	}
	return true;
}
}

namespace UE::TextureSynthesis::Baking
{
bool ReadLayerStackPreset(const IResourceSource& Source, const FString& PresetFile, FIntPoint TextureSize, const TSharedPtr<const FCurvatureGeneratorKernels>& CurvatureKernels, FLayerStackSettings& OutSettings,
	FString& OutError)
{
	using namespace PresetReader;
	OutSettings = FLayerStackSettings();
	TSharedPtr<FJsonObject> Preset;
	if (!ReadJSONFile(Source, PresetFile, Preset, OutError))
	{
		return false;
	}
	double SchemaVersion = 0.0;
	FString Format;
	if (!Preset->TryGetStringField(TEXT("format"), Format) || Format != TEXT("ts-lighting-preset")
		|| !Preset->TryGetNumberField(TEXT("schema_version"), SchemaVersion) || SchemaVersion != 1)
	{
		return Fail(FString::Printf(TEXT("The file has the format \"%s\", schema %g; it must be ts-lighting-preset, schema 1 (format ids use the prefix ts-)."),
			*Format, SchemaVersion), OutError);
	}
	static const FString PresetWhere(TEXT("The preset"));
	// texture_size records the size that the masks and kernels were made for. When present it must be the size of the
	// texture that the caller composes.
	if (Preset->HasField(TEXT("texture_size")))
	{
		const FJsonArray* Size = nullptr;
		double SizeX = 0.0;
		double SizeY = 0.0;
		if (!Preset->TryGetArrayField(TEXT("texture_size"), Size) || Size->Num() != 2 || !(*Size)[0].IsValid() || !(*Size)[1].IsValid()
			|| !(*Size)[0]->TryGetNumber(SizeX) || !(*Size)[1]->TryGetNumber(SizeY))
		{
			return Fail(TEXT("texture_size of the preset must be an array of two numbers."), OutError);
		}
		if (SizeX != TextureSize.X || SizeY != TextureSize.Y)
		{
			return Fail(FString::Printf(TEXT("The preset was made for a texture of %g x %g; the texture is %d x %d."), SizeX, SizeY, TextureSize.X, TextureSize.Y), OutError);
		}
	}
	const FString Folder = GetResourceDirectory(PresetFile);
	const TSharedPtr<FJsonObject>* Filter = nullptr;
	if (!Preset->TryGetObjectField(TEXT("filter"), Filter))
	{
		return Fail(TEXT("The preset needs a filter block."), OutError);
	}
	if (!ReadFilter(*Filter, OutSettings.Filter, OutError))
	{
		return false;
	}
	if (!ReadNumber(Preset, TEXT("filter_opacity"), PresetWhere, OutSettings.Filter.FilterOpacity, OutError))
	{
		return false;
	}
	// The filter replaces the color below it, mixed by filter_opacity. No other blend of the filter is implemented.
	if (Preset->HasField(TEXT("filter_blend")))
	{
		FString FilterBlend;
		if (!Preset->TryGetStringField(TEXT("filter_blend"), FilterBlend) || FilterBlend != TEXT("replace"))
		{
			return Fail(TEXT("filter_blend of the preset must be the text replace; no other blend of the filter is implemented."), OutError);
		}
	}
	OutSettings.Filter.bFilterVisible = true;
	const TSharedPtr<FJsonObject>* Resources = nullptr;
	Preset->TryGetObjectField(TEXT("resources"), Resources);
	const FJsonArray* Layers = nullptr;
	if (!Preset->TryGetArrayField(TEXT("layers"), Layers))
	{
		return Fail(TEXT("The preset needs a layers array."), OutError);
	}
	TMap<FString, TArray<float>> LoadedMasks;
	const auto Mask = [&](const FString& Name, TArray<float>& Out) -> bool
	{
		if (const TArray<float>* Found = LoadedMasks.Find(Name))
		{
			Out = *Found;
			return true;
		}
		if (!LoadMask16(Source, CombineResourcePath(Folder, Name), TextureSize, Out, OutError))
		{
			return false;
		}
		LoadedMasks.Add(Name, Out);
		return true;
	};
	for (const TSharedPtr<FJsonValue>& LayerValue : *Layers)
	{
		const TSharedPtr<FJsonObject>* LayerObject = nullptr;
		if (!LayerValue.IsValid() || !LayerValue->TryGetObject(LayerObject) || !LayerObject->IsValid())
		{
			return Fail(TEXT("Each layer must be an object."), OutError);
		}
		const TSharedPtr<FJsonObject>& LayerJSON = *LayerObject;
		FPainterLayer Layer;
		if (!ReadString(LayerJSON, TEXT("name"), FString::Printf(TEXT("Layer %d"), OutSettings.Layers.Num() + 1), Layer.Name, OutError))
		{
			return false;
		}
		const FString LayerWhere = FString::Printf(TEXT("Layer %s"), *Layer.Name);
		FString Blend;
		if (!ReadBool(LayerJSON, TEXT("visible"), LayerWhere, Layer.bVisible, OutError)
			|| !ReadNumber(LayerJSON, TEXT("opacity"), LayerWhere, Layer.Opacity, OutError)
			|| !ReadString(LayerJSON, TEXT("blend"), LayerWhere, Blend, OutError))
		{
			return false;
		}
		if (Blend == TEXT("normal"))
		{
			Layer.Blend = EPainterBlend::Normal;
		}
		else if (Blend == TEXT("multiply"))
		{
			Layer.Blend = EPainterBlend::Multiply;
		}
		else if (Blend == TEXT("lighten"))
		{
			Layer.Blend = EPainterBlend::Lighten;
		}
		else if (Layer.bVisible)
		{
			return Fail(FString::Printf(TEXT("Layer %s uses the blend mode %s, which is not ported."), *Layer.Name, *Blend), OutError);
		}
		if (!ReadColor(LayerJSON, TEXT("color"), Layer.Color, OutError))
		{
			return false;
		}
		if (!Layer.bVisible)
		{
			// Excluded layers keep their description but load no resources.
			OutSettings.Layers.Add(Layer);
			continue;
		}
		const FJsonArray* Ops = nullptr;
		if (!LayerJSON->TryGetArrayField(TEXT("mask"), Ops))
		{
			return Fail(FString::Printf(TEXT("Layer %s needs a mask array."), *Layer.Name), OutError);
		}
		for (const TSharedPtr<FJsonValue>& OpValue : *Ops)
		{
			const TSharedPtr<FJsonObject>* OpObject = nullptr;
			if (!OpValue.IsValid() || !OpValue->TryGetObject(OpObject) || !OpObject->IsValid())
			{
				return Fail(FString::Printf(TEXT("Each mask operation of layer %s must be an object."), *Layer.Name), OutError);
			}
			const TSharedPtr<FJsonObject>& OpJSON = *OpObject;
			FString Kind;
			if (!ReadString(OpJSON, TEXT("op"), FString::Printf(TEXT("Mask operation %d of layer %s"), Layer.Mask.Num() + 1, *Layer.Name), Kind, OutError))
			{
				return false;
			}
			const FString OpWhere = FString::Printf(TEXT("The %s operation of layer %s"), *Kind, *Layer.Name);
			FMaskOperation Op;
			if (Kind == TEXT("ao_generator"))
			{
				Op.Type = EMaskOperation::AOGenerator;
				if (!ReadNumber(OpJSON, TEXT("ao_balance"), OpWhere, Op.AOBalance, OutError)
					|| !ReadNumber(OpJSON, TEXT("ao_contrast"), OpWhere, Op.AOContrast, OutError)
					|| !ReadBool(OpJSON, TEXT("ao_invert"), OpWhere, Op.bAOInvert, OutError)
					|| !ReadNumber(OpJSON, TEXT("global_balance"), OpWhere, Op.GlobalBalance, OutError)
					|| !ReadNumber(OpJSON, TEXT("global_contrast"), OpWhere, Op.GlobalContrast, OutError)
					|| !ReadBool(OpJSON, TEXT("global_invert"), OpWhere, Op.bGlobalInvert, OutError))
				{
					return false;
				}
			}
			else if (Kind == TEXT("blur"))
			{
				Op.Type = EMaskOperation::Blur;
				FString Kernel;
				if (!ReadString(OpJSON, TEXT("kernel"), OpWhere, Kernel, OutError)
					|| !ReadWhole(OpJSON, TEXT("width"), OpWhere, 1, 16384, Op.KernelSize.X, OutError)
					|| !ReadWhole(OpJSON, TEXT("height"), OpWhere, 1, 16384, Op.KernelSize.Y, OutError))
				{
					return false;
				}
				const TSharedPtr<FJsonObject>* Record = nullptr;
				if (Resources && (*Resources)->TryGetObjectField(Kernel, Record))
				{
					// texture_size of the kernel record, when present, must be two numbers equal to the texture size.
					if ((*Record)->HasField(TEXT("texture_size")))
					{
						const FJsonArray* Size = nullptr;
						double KernelSizeX = 0.0;
						double KernelSizeY = 0.0;
						if (!(*Record)->TryGetArrayField(TEXT("texture_size"), Size) || Size->Num() != 2 || !(*Size)[0].IsValid() || !(*Size)[1].IsValid()
							|| !(*Size)[0]->TryGetNumber(KernelSizeX) || !(*Size)[1]->TryGetNumber(KernelSizeY))
						{
							return Fail(FString::Printf(TEXT("texture_size of the blur kernel %s must be an array of two numbers."), *Kernel), OutError);
						}
						if (KernelSizeX != TextureSize.X || KernelSizeY != TextureSize.Y)
						{
							return Fail(FString::Printf(TEXT("The blur kernel %s was measured for another texture size."), *Kernel), OutError);
						}
					}
				}
				if (!ReadFloatFile(Source, CombineResourcePath(Folder, Kernel), static_cast<int64>(Op.KernelSize.X) * Op.KernelSize.Y, Op.Kernel, OutError))
				{
					return false;
				}
			}
			else if (Kind == TEXT("levels"))
			{
				Op.Type = EMaskOperation::Levels;
				if (!ReadNumber(OpJSON, TEXT("input_min"), OpWhere, Op.InputMin, OutError)
					|| !ReadNumber(OpJSON, TEXT("input_max"), OpWhere, Op.InputMax, OutError)
					|| !ReadNumber(OpJSON, TEXT("gamma"), OpWhere, Op.Gamma, OutError)
					|| !ReadNumber(OpJSON, TEXT("output_min"), OpWhere, Op.OutputMin, OutError)
					|| !ReadNumber(OpJSON, TEXT("output_max"), OpWhere, Op.OutputMax, OutError))
				{
					return false;
				}
				// The Levels operation does not clamp its result, as the measured Painter effect with Clamp off. A
				// preset that asks for the clamp would get another result than its text says.
				if (OpJSON->HasField(TEXT("clamp")))
				{
					bool bClamp = false;
					if (!ReadBool(OpJSON, TEXT("clamp"), OpWhere, bClamp, OutError))
					{
						return false;
					}
					if (bClamp)
					{
						return Fail(FString::Printf(TEXT("%s sets clamp to true; the clamp of the Levels effect is not implemented."), *OpWhere), OutError);
					}
				}
			}
			else if (Kind == TEXT("subtract_strokes") || Kind == TEXT("normal_strokes"))
			{
				Op.Type = Kind == TEXT("normal_strokes") ? EMaskOperation::NormalStrokes : EMaskOperation::SubtractStrokes;
				FString AlphaFile;
				FString PremultipliedFile;
				if (!ReadString(OpJSON, TEXT("alpha"), OpWhere, AlphaFile, OutError) || !ReadString(OpJSON, TEXT("premultiplied"), OpWhere, PremultipliedFile, OutError)
					|| !Mask(AlphaFile, Op.Alpha) || !Mask(PremultipliedFile, Op.Premultiplied))
				{
					return false;
				}
			}
			else if (Kind == TEXT("bitmap"))
			{
				Op.Type = EMaskOperation::Bitmap;
				FString ImageFile;
				if (!ReadString(OpJSON, TEXT("image"), OpWhere, ImageFile, OutError) || !Mask(ImageFile, Op.Bitmap))
				{
					return false;
				}
			}
			else if (Kind == TEXT("curvature_generator"))
			{
				Op.Type = EMaskOperation::CurvatureGenerator;
				if (!ReadWhole(OpJSON, TEXT("curvature_mode"), OpWhere, 0, 255, Op.CurvatureMode, OutError))
				{
					return false;
				}
				const TCHAR* const ScaleKeys[] = {TEXT("curvature_sharp"), TEXT("curvature_fine"), TEXT("curvature_soft"), TEXT("curvature_medium"),
					TEXT("curvature_large"), TEXT("curvature_big"), TEXT("curvature_huge")};
				for (int32 Scale = 0; Scale < static_cast<int32>(ECurvatureScale::Count); ++Scale)
				{
					if (!ReadNumber(OpJSON, ScaleKeys[Scale], OpWhere, Op.CurvatureWeights[Scale], OutError))
					{
						return false;
					}
				}
				if (!ReadNumber(OpJSON, TEXT("curvature_contrast"), OpWhere, Op.CurvatureContrast, OutError)
					|| !ReadNumber(OpJSON, TEXT("curvature_brightness"), OpWhere, Op.CurvatureBrightness, OutError)
					|| !ReadBool(OpJSON, TEXT("curvature_invert"), OpWhere, Op.bCurvatureInvert, OutError)
					|| !ReadNumber(OpJSON, TEXT("global_balance"), OpWhere, Op.GlobalBalance, OutError)
					|| !ReadNumber(OpJSON, TEXT("global_contrast"), OpWhere, Op.GlobalContrast, OutError)
					|| !ReadBool(OpJSON, TEXT("global_invert"), OpWhere, Op.bGlobalInvert, OutError))
				{
					return false;
				}
				if (!OutSettings.CurvatureKernels.IsValid())
				{
					OutSettings.CurvatureKernels = CurvatureKernels.IsValid() ? CurvatureKernels : GetDefaultCurvatureGeneratorKernels(OutError);
					if (!OutSettings.CurvatureKernels.IsValid())
					{
						return Fail(FString::Printf(TEXT("The curvature generator kernels did not load: %s"), *OutError), OutError);
					}
				}
			}
			else
			{
				return Fail(FString::Printf(TEXT("Layer %s uses the mask operation %s, which is not ported."), *Layer.Name, *Kind), OutError);
			}
			Layer.Mask.Add(MoveTemp(Op));
		}
		OutSettings.Layers.Add(MoveTemp(Layer));
	}
	return OutSettings.Validate(TextureSize, OutError);
}
}
