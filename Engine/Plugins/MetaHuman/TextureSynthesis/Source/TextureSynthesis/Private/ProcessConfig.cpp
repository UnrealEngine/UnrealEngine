// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProcessConfig.h"

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Baking/LayerStackPreset.h"
#include "Stylization/LipCoverage.h"

namespace UE::TextureSynthesis
{
namespace ProcessConfigPrivate
{
const TCHAR* const ConfigFormat = TEXT("ts-texture-synthesis-config");
constexpr int64 ConfigSchemaVersion = 1;
constexpr int32 MinimumAtlasSide = 64;
constexpr int32 MaximumAtlasSide = 8192;

/** SHA-1 over the values of one section in reading order. The field path enters with each value, so that a moved value changes the hash. */
class FSectionHasher
{
public:
	void AddDouble(const FString& FieldPath, double Value)
	{
		AddString(FieldPath);
		Sha.Update(reinterpret_cast<const uint8*>(&Value), sizeof(Value));
	}

	void AddBool(const FString& FieldPath, bool bValue)
	{
		AddString(FieldPath);
		const uint8 Byte = bValue ? 1 : 0;
		Sha.Update(&Byte, 1);
	}

	void AddText(const FString& FieldPath, const FString& Value)
	{
		AddString(FieldPath);
		AddString(Value);
	}

	FSHAHash Finish()
	{
		return Sha.Finalize();
	}

private:
	void AddString(const FString& Value)
	{
		const int64 Length = Value.Len();
		Sha.Update(reinterpret_cast<const uint8*>(&Length), sizeof(Length));
		Sha.UpdateWithString(*Value, static_cast<uint32>(Value.Len()));
	}

	FSHA1 Sha;
};

/** A closed interval, or one that excludes its minimum. */
struct FNumberRange
{
	double Minimum = 0.0;
	double Maximum = 0.0;
	bool bMinimumExclusive = false;

	bool Contains(double Value) const
	{
		return (bMinimumExclusive ? Value > Minimum : Value >= Minimum) && Value <= Maximum;
	}

	FString Describe() const
	{
		return FString::Printf(TEXT("%s%g, %g]"), bMinimumExclusive ? TEXT("(") : TEXT("["), Minimum, Maximum);
	}
};

FNumberRange Closed(double Minimum, double Maximum)
{
	return FNumberRange{Minimum, Maximum, false};
}

FNumberRange AboveUpTo(double Minimum, double Maximum)
{
	return FNumberRange{Minimum, Maximum, true};
}

/** Any finite value; the range check follows in an existing Validate function. */
FNumberRange AnyFinite()
{
	return FNumberRange{-TNumericLimits<double>::Max(), TNumericLimits<double>::Max(), false};
}

/** A relative path inside the Resources folder: forward slashes, no drive, no leading slash, no ".", ".." or empty segment. */
bool IsResourcePath(const FString& Path)
{
	if (Path.IsEmpty() || Path.Contains(TEXT("\\")) || Path.Contains(TEXT(":")) || Path.StartsWith(TEXT("/")))
	{
		return false;
	}
	TArray<FString> Segments;
	Path.ParseIntoArray(Segments, TEXT("/"), false);
	for (const FString& Segment : Segments)
	{
		if (Segment.IsEmpty() || Segment == TEXT(".") || Segment == TEXT(".."))
		{
			return false;
		}
	}
	return true;
}

bool IsLowercaseSha256(const FString& Text)
{
	if (Text.Len() != 64)
	{
		return false;
	}
	for (const TCHAR Char : Text)
	{
		if (!((Char >= TEXT('0') && Char <= TEXT('9')) || (Char >= TEXT('a') && Char <= TEXT('f'))))
		{
			return false;
		}
	}
	return true;
}

/**
 * Reads the fields of one JSON object and names each field by its path in errors. Every read records the key, so that
 * Finish can report the fields the format does not define. FJsonObject looks keys up without case; Finish compares
 * with case, so a key written in another case is reported as unknown.
 */
class FObjectReader
{
public:
	FObjectReader(const TSharedPtr<FJsonObject>& InJsonObject, const FString& InPath, FSectionHasher* InHasher, FString& InError)
		: JsonObject(InJsonObject)
		, Path(InPath)
		, Hasher(InHasher)
		, Error(InError)
	{
	}

	FString FieldPath(const TCHAR* Key) const
	{
		return Path.IsEmpty() ? FString(Key) : FString::Printf(TEXT("%s.%s"), *Path, Key);
	}

	bool Fail(const FString& Message)
	{
		Error = Message;
		return false;
	}

	bool Has(const TCHAR* Key) const
	{
		return JsonObject->TryGetField(Key).IsValid();
	}

	bool ReadNumber(const TCHAR* Key, const FNumberRange& Range, double& Out)
	{
		const TSharedPtr<FJsonValue> Value = Field(Key);
		if (!Value.IsValid())
		{
			return false;
		}
		if (Value->Type != EJson::Number || !FMath::IsFinite(Value->AsNumber()))
		{
			return Fail(FString::Printf(TEXT("%s must be a finite number."), *FieldPath(Key)));
		}
		Out = Value->AsNumber();
		if (!Range.Contains(Out))
		{
			return Fail(FString::Printf(TEXT("%s is %g; it must lie in %s."), *FieldPath(Key), Out, *Range.Describe()));
		}
		if (Hasher)
		{
			Hasher->AddDouble(FieldPath(Key), Out);
		}
		return true;
	}

	/** A float field: the double of the file converted with static_cast<float>. */
	bool ReadFloat(const TCHAR* Key, const FNumberRange& Range, float& Out)
	{
		double Value = 0.0;
		if (!ReadNumber(Key, Range, Value))
		{
			return false;
		}
		Out = static_cast<float>(Value);
		return true;
	}

	/** A whole number: an integral double from Minimum to Maximum. 20 and 20.0 are both accepted, because the app writes 20.0. */
	bool ReadWholeNumber(const TCHAR* Key, int64 Minimum, int64 Maximum, int64& Out)
	{
		const TSharedPtr<FJsonValue> Value = Field(Key);
		if (!Value.IsValid())
		{
			return false;
		}
		const double Number = Value->Type == EJson::Number ? Value->AsNumber() : 0.0;
		if (Value->Type != EJson::Number || !FMath::IsFinite(Number) || Number != FMath::FloorToDouble(Number))
		{
			return Fail(FString::Printf(TEXT("%s must be a whole number."), *FieldPath(Key)));
		}
		if (Number < static_cast<double>(Minimum) || Number > static_cast<double>(Maximum))
		{
			return Fail(FString::Printf(TEXT("%s is %g; it must be a whole number from %lld to %lld."), *FieldPath(Key), Number, Minimum, Maximum));
		}
		Out = static_cast<int64>(Number);
		if (Hasher)
		{
			Hasher->AddDouble(FieldPath(Key), Number);
		}
		return true;
	}

	bool ReadInt32(const TCHAR* Key, int32 Minimum, int32 Maximum, int32& Out)
	{
		int64 Value = 0;
		if (!ReadWholeNumber(Key, Minimum, Maximum, Value))
		{
			return false;
		}
		Out = static_cast<int32>(Value);
		return true;
	}

	bool ReadBool(const TCHAR* Key, bool& bOut)
	{
		const TSharedPtr<FJsonValue> Value = Field(Key);
		if (!Value.IsValid())
		{
			return false;
		}
		if (Value->Type != EJson::Boolean)
		{
			return Fail(FString::Printf(TEXT("%s must be true or false."), *FieldPath(Key)));
		}
		bOut = Value->AsBool();
		if (Hasher)
		{
			Hasher->AddBool(FieldPath(Key), bOut);
		}
		return true;
	}

	/** A string that is not empty. */
	bool ReadString(const TCHAR* Key, FString& Out)
	{
		const TSharedPtr<FJsonValue> Value = Field(Key);
		if (!Value.IsValid())
		{
			return false;
		}
		if (Value->Type != EJson::String || Value->AsString().IsEmpty())
		{
			return Fail(FString::Printf(TEXT("%s must be a string that is not empty."), *FieldPath(Key)));
		}
		Out = Value->AsString();
		if (Hasher)
		{
			Hasher->AddText(FieldPath(Key), Out);
		}
		return true;
	}

	/** A string with one allowed value, compared with case. Reason completes the error message. */
	bool ExpectString(const TCHAR* Key, const TCHAR* Expected, const TCHAR* Reason)
	{
		FString Value;
		if (!ReadString(Key, Value))
		{
			return false;
		}
		if (!Value.Equals(Expected, ESearchCase::CaseSensitive))
		{
			return Fail(FString::Printf(TEXT("%s is \"%s\"; it must be \"%s\"%s"), *FieldPath(Key), *Value, Expected, Reason));
		}
		return true;
	}

	bool ReadSha256(const TCHAR* Key, FString& Out)
	{
		if (!ReadString(Key, Out))
		{
			return false;
		}
		if (!IsLowercaseSha256(Out))
		{
			return Fail(FString::Printf(TEXT("%s must be a SHA-256 of 64 lowercase hex digits."), *FieldPath(Key)));
		}
		return true;
	}

	/** A relative path that names an existing file of the source, or an existing folder when bDirectory. The hash takes the path as written. */
	bool ReadPath(const TCHAR* Key, const IResourceSource& Source, bool bDirectory, FString& OutRelative)
	{
		FString Relative;
		if (!ReadString(Key, Relative))
		{
			return false;
		}
		if (!IsResourcePath(Relative))
		{
			return Fail(FString::Printf(TEXT("%s is \"%s\"; it must be a path relative to the Resources folder, with forward slashes and without \".\" or \"..\"."),
				*FieldPath(Key), *Relative));
		}
		if (!Source.Exists(Relative))
		{
			return Fail(FString::Printf(TEXT("%s names %s that does not exist: %s"), *FieldPath(Key), bDirectory ? TEXT("a folder") : TEXT("a file"), *Source.DescribeFile(Relative)));
		}
		OutRelative = Relative;
		return true;
	}

	bool ReadObject(const TCHAR* Key, TSharedPtr<FJsonObject>& Out)
	{
		const TSharedPtr<FJsonValue> Value = Field(Key);
		if (!Value.IsValid())
		{
			return false;
		}
		if (Value->Type != EJson::Object || !Value->AsObject().IsValid())
		{
			return Fail(FString::Printf(TEXT("%s must be an object."), *FieldPath(Key)));
		}
		Out = Value->AsObject();
		return true;
	}

	/** An array of two numbers, each in Range. */
	bool ReadNumberPair(const TCHAR* Key, const FNumberRange& Range, double& OutFirst, double& OutSecond)
	{
		TArray<TSharedPtr<FJsonValue>> Values;
		if (!ReadPair(Key, Values))
		{
			return false;
		}
		double Numbers[2] = {0.0, 0.0};
		for (int32 Index = 0; Index < 2; ++Index)
		{
			const TSharedPtr<FJsonValue>& Value = Values[Index];
			if (!Value.IsValid() || Value->Type != EJson::Number || !FMath::IsFinite(Value->AsNumber()))
			{
				return Fail(FString::Printf(TEXT("%s[%d] must be a finite number."), *FieldPath(Key), Index));
			}
			Numbers[Index] = Value->AsNumber();
			if (!Range.Contains(Numbers[Index]))
			{
				return Fail(FString::Printf(TEXT("%s[%d] is %g; it must lie in %s."), *FieldPath(Key), Index, Numbers[Index], *Range.Describe()));
			}
		}
		OutFirst = Numbers[0];
		OutSecond = Numbers[1];
		if (Hasher)
		{
			Hasher->AddDouble(FieldPath(Key), OutFirst);
			Hasher->AddDouble(FieldPath(Key), OutSecond);
		}
		return true;
	}

	/** An array of two whole numbers, width then height, each from Minimum to Maximum. */
	bool ReadSize(const TCHAR* Key, int32 Minimum, int32 Maximum, FIntPoint& Out)
	{
		TArray<TSharedPtr<FJsonValue>> Values;
		if (!ReadPair(Key, Values))
		{
			return false;
		}
		int32 Sides[2] = {0, 0};
		for (int32 Index = 0; Index < 2; ++Index)
		{
			const TSharedPtr<FJsonValue>& Value = Values[Index];
			const double Number = Value.IsValid() && Value->Type == EJson::Number ? Value->AsNumber() : 0.0;
			if (!Value.IsValid() || Value->Type != EJson::Number || !FMath::IsFinite(Number) || Number != FMath::FloorToDouble(Number)
				|| Number < Minimum || Number > Maximum)
			{
				return Fail(FString::Printf(TEXT("%s[%d] must be a whole number from %d to %d."), *FieldPath(Key), Index, Minimum, Maximum));
			}
			Sides[Index] = static_cast<int32>(Number);
		}
		Out = FIntPoint(Sides[0], Sides[1]);
		if (Hasher)
		{
			Hasher->AddDouble(FieldPath(Key), Out.X);
			Hasher->AddDouble(FieldPath(Key), Out.Y);
		}
		return true;
	}

	/** Fails for the first field that no read asked for, compared with case. */
	bool Finish()
	{
		for (const auto& Pair : JsonObject->Values)
		{
			const FString Key(*Pair.Key);
			const bool bKnown = ReadKeys.ContainsByPredicate([&Key](const FString& ReadKey) { return ReadKey.Equals(Key, ESearchCase::CaseSensitive); });
			if (!bKnown)
			{
				return Fail(FString::Printf(TEXT("%s has the unknown field \"%s\"."), Path.IsEmpty() ? TEXT("The file") : *Path, *Key));
			}
		}
		return true;
	}

private:
	TSharedPtr<FJsonValue> Field(const TCHAR* Key)
	{
		ReadKeys.AddUnique(FString(Key));
		TSharedPtr<FJsonValue> Value = JsonObject->TryGetField(Key);
		if (!Value.IsValid() || Value->Type == EJson::None)
		{
			Fail(FString::Printf(TEXT("%s is missing."), *FieldPath(Key)));
			return nullptr;
		}
		return Value;
	}

	bool ReadPair(const TCHAR* Key, TArray<TSharedPtr<FJsonValue>>& OutValues)
	{
		const TSharedPtr<FJsonValue> Value = Field(Key);
		if (!Value.IsValid())
		{
			return false;
		}
		if (Value->Type != EJson::Array || Value->AsArray().Num() != 2)
		{
			return Fail(FString::Printf(TEXT("%s must be an array of two numbers."), *FieldPath(Key)));
		}
		OutValues = Value->AsArray();
		return true;
	}

	TSharedPtr<FJsonObject> JsonObject;
	FString Path;
	FSectionHasher* Hasher = nullptr;
	FString& Error;
	TArray<FString> ReadKeys;
};

/**
 * Runs FBaseStylizationSettings::Validate. On failure each field is applied alone to settings that pass, so that the
 * error names the field. When no single field fails, the two radii fail together: the medium scale must exceed the fine scale.
 */
bool ValidateBaseStylization(const UE::TextureSynthesis::Stylization::FBaseStylizationSettings& Settings, FString& OutError)
{
	using UE::TextureSynthesis::Stylization::FBaseStylizationSettings;
	FString Message;
	if (Settings.Validate(Message))
	{
		return true;
	}
	FBaseStylizationSettings Reference;
	Reference.Multiscale.SmallRadius = 1;
	Reference.Multiscale.LargeRadius = 128;
	const auto FieldFails = [&Reference, &OutError](const TCHAR* Key, auto&& Apply) -> bool
	{
		FBaseStylizationSettings Probe = Reference;
		Apply(Probe);
		FString ProbeError;
		if (Probe.Validate(ProbeError))
		{
			return false;
		}
		OutError = FString::Printf(TEXT("%s: %s"), Key, *ProbeError);
		return true;
	};
	const UE::TextureSynthesis::Stylization::FMultiscaleSettings& Knobs = Settings.Multiscale;
	if (FieldFails(TEXT("base_stylization.multiscale.remove_fine"), [&Knobs](FBaseStylizationSettings& Probe) { Probe.Multiscale.RemoveFine = Knobs.RemoveFine; })
		|| FieldFails(TEXT("base_stylization.multiscale.remove_medium"), [&Knobs](FBaseStylizationSettings& Probe) { Probe.Multiscale.RemoveMedium = Knobs.RemoveMedium; })
		|| FieldFails(TEXT("base_stylization.multiscale.small_radius"), [&Knobs](FBaseStylizationSettings& Probe) { Probe.Multiscale.SmallRadius = Knobs.SmallRadius; })
		|| FieldFails(TEXT("base_stylization.multiscale.large_radius"), [&Knobs](FBaseStylizationSettings& Probe) { Probe.Multiscale.LargeRadius = Knobs.LargeRadius; })
		|| FieldFails(TEXT("base_stylization.multiscale.guide_sigma"), [&Knobs](FBaseStylizationSettings& Probe) { Probe.Multiscale.GuideSigma = Knobs.GuideSigma; })
		|| FieldFails(TEXT("base_stylization.multiscale.epsilon"), [&Knobs](FBaseStylizationSettings& Probe) { Probe.Multiscale.Epsilon = Knobs.Epsilon; })
		|| FieldFails(TEXT("base_stylization.preservation_sigma"), [&Settings](FBaseStylizationSettings& Probe) { Probe.PreservationSigma = Settings.PreservationSigma; }))
	{
		return false;
	}
	OutError = FString::Printf(TEXT("base_stylization.multiscale.small_radius and large_radius: %s"), *Message);
	return false;
}

/**
 * Runs FLipColorSettings::Validate for the ranges of feather and opacity. The coverage stand-in has no core-radius
 * limit: the facade checks the feather against the loaded coverage with ValidateStylizationSettings. Each field is then
 * applied alone, as above.
 */
bool ValidateLips(const UE::TextureSynthesis::Stylization::FLipColorSettings& Settings, FString& OutError)
{
	using UE::TextureSynthesis::Stylization::FLipColorSettings;
	UE::TextureSynthesis::Stylization::FLipCoverage NoCoreLimit;
	NoCoreLimit.MaximumCoreRadius = TNumericLimits<float>::Max();
	FString Message;
	if (Settings.Validate(NoCoreLimit, Message))
	{
		return true;
	}
	const auto FieldFails = [&NoCoreLimit, &OutError](const TCHAR* Key, auto&& Apply) -> bool
	{
		FLipColorSettings Probe;
		Apply(Probe);
		FString ProbeError;
		if (Probe.Validate(NoCoreLimit, ProbeError))
		{
			return false;
		}
		OutError = FString::Printf(TEXT("%s: %s"), Key, *ProbeError);
		return true;
	};
	if (FieldFails(TEXT("lips.feather"), [&Settings](FLipColorSettings& Probe) { Probe.Feather = Settings.Feather; })
		|| FieldFails(TEXT("lips.opacity"), [&Settings](FLipColorSettings& Probe) { Probe.Opacity = Settings.Opacity; }))
	{
		return false;
	}
	OutError = FString::Printf(TEXT("lips: %s"), *Message);
	return false;
}

bool ReadSource(FObjectReader& Root, FSectionHasher& Hasher, FString& Error, FProcessConfig& Out)
{
	if (!Root.ReadString(TEXT("name"), Out.Name))
	{
		return false;
	}
	Hasher.AddText(TEXT("name"), Out.Name);
	TSharedPtr<FJsonObject> Object;
	if (!Root.ReadObject(TEXT("source"), Object))
	{
		return false;
	}
	FObjectReader Source(Object, TEXT("source"), &Hasher, Error);
	return Source.ReadString(TEXT("session_file"), Out.Source.SessionFile)
		&& Source.ReadSha256(TEXT("session_sha256"), Out.Source.SessionSha256)
		&& Source.ReadString(TEXT("processing_version"), Out.Source.ProcessingVersion)
		&& Source.ReadSha256(TEXT("lip_mask_sha256"), Out.Source.LipMaskSha256)
		&& Source.Finish();
}

bool ReadModel(FObjectReader& Root, const IResourceSource& Source, FSectionHasher& Hasher, FString& Error, FProcessConfigModel& Out)
{
	TSharedPtr<FJsonObject> Object;
	if (!Root.ReadObject(TEXT("model"), Object))
	{
		return false;
	}
	FObjectReader Model(Object, TEXT("model"), &Hasher, Error);
	return Model.ReadPath(TEXT("linear_model"), Source, true, Out.LinearModelDirectory)
		&& Model.ReadPath(TEXT("skin_tone_mask"), Source, false, Out.SkinToneMaskFile)
		&& Model.ReadPath(TEXT("picker_spaces"), Source, false, Out.PickerSpacesFile)
		&& Model.ReadInt32(TEXT("titan_threads"), 0, 64, Out.LinearModelThreads)
		&& Model.Finish();
}

/** skin_colour.py MAX_BISECTION_ITERATIONS and MEAN_TOLERANCE. The tolerance may not exceed one byte level, the app's limit on the final residual. */
bool ReadSkin(FObjectReader& Root, FSectionHasher& Hasher, FString& Error, FProcessConfigSkin& Out)
{
	TSharedPtr<FJsonObject> Object;
	if (!Root.ReadObject(TEXT("skin"), Object))
	{
		return false;
	}
	FObjectReader Skin(Object, TEXT("skin"), &Hasher, Error);
	return Skin.ReadInt32(TEXT("offset_max_iterations"), 1, 64, Out.OffsetMaxIterations)
		&& Skin.ReadNumber(TEXT("offset_mean_tolerance"), AboveUpTo(0.0, 1.0 / 255.0), Out.OffsetMeanTolerance)
		&& Skin.Finish();
}

/** The keys of the app's session file: appearance.technique, appearance.preservation_sigma and appearance.parameters.multiscale. */
bool ReadBaseStylization(FObjectReader& Root, FSectionHasher& Hasher, FString& Error, UE::TextureSynthesis::Stylization::FBaseStylizationSettings& Out)
{
	TSharedPtr<FJsonObject> Object;
	if (!Root.ReadObject(TEXT("base_stylization"), Object))
	{
		return false;
	}
	FObjectReader Base(Object, TEXT("base_stylization"), &Hasher, Error);
	TSharedPtr<FJsonObject> MultiscaleObject;
	if (!Base.ExpectString(TEXT("technique"), TEXT("multiscale"), TEXT(": the plugin implements only the multiscale technique."))
		|| !Base.ReadFloat(TEXT("preservation_sigma"), AnyFinite(), Out.PreservationSigma)
		|| !Base.ReadObject(TEXT("multiscale"), MultiscaleObject)
		|| !Base.Finish())
	{
		return false;
	}
	FObjectReader Multiscale(MultiscaleObject, TEXT("base_stylization.multiscale"), &Hasher, Error);
	UE::TextureSynthesis::Stylization::FMultiscaleSettings& Knobs = Out.Multiscale;
	return Multiscale.ReadFloat(TEXT("remove_fine"), AnyFinite(), Knobs.RemoveFine)
		&& Multiscale.ReadFloat(TEXT("remove_medium"), AnyFinite(), Knobs.RemoveMedium)
		&& Multiscale.ReadInt32(TEXT("small_radius"), TNumericLimits<int32>::Min(), TNumericLimits<int32>::Max(), Knobs.SmallRadius)
		&& Multiscale.ReadInt32(TEXT("large_radius"), TNumericLimits<int32>::Min(), TNumericLimits<int32>::Max(), Knobs.LargeRadius)
		&& Multiscale.ReadFloat(TEXT("guide_sigma"), AnyFinite(), Knobs.GuideSigma)
		&& Multiscale.ReadNumber(TEXT("epsilon"), AnyFinite(), Knobs.Epsilon)
		&& Multiscale.Finish()
		&& ValidateBaseStylization(Out, Error);
}

/** The keys of the app's session file appearance.lips, without mode and rgb: the lip color is a request input. */
bool ReadLips(FObjectReader& Root, FSectionHasher& Hasher, FString& Error, UE::TextureSynthesis::Stylization::FLipColorSettings& Out)
{
	TSharedPtr<FJsonObject> Object;
	if (!Root.ReadObject(TEXT("lips"), Object))
	{
		return false;
	}
	FObjectReader Lips(Object, TEXT("lips"), &Hasher, Error);
	return Lips.ReadFloat(TEXT("feather"), AnyFinite(), Out.Feather)
		&& Lips.ReadFloat(TEXT("opacity"), AnyFinite(), Out.Opacity)
		&& Lips.Finish()
		&& ValidateLips(Out, Error);
}

/**
 * The bake ranges follow the checks of FHeadBakeSettings::Validate where those exist (samples 1 to 8, AO rays 1 to 1024, secondary rays 1 to 256, bias 0 to 90 degrees, gutter
 * and distances not negative). The upper limits of lengths, bounds, gutter and head scale are limits of this file. The
 * values go straight into the bake settings of the lighting module; FHeadBakeSettings::Validate runs last, the same
 * check that the bake applies.
 */
bool ReadBake(FObjectReader& Root, FSectionHasher& Hasher, FString& Error, UE::TextureSynthesis::Baking::FHeadBakeSettings& Out)
{
	TSharedPtr<FJsonObject> BakeObject;
	if (!Root.ReadObject(TEXT("bake"), BakeObject))
	{
		return false;
	}
	FObjectReader Bake(BakeObject, TEXT("bake"), &Hasher, Error);
	int64 Seed = 0;
	if (!Bake.ExpectString(TEXT("length_unit"), TEXT("cm"), TEXT(": the bake values are centimeters of the mesh-local head."))
		|| !Bake.ReadNumber(TEXT("head_scale"), Closed(0.1, 10.0), Out.HeadScale)
		|| !Bake.ReadInt32(TEXT("samples_per_axis"), 1, 8, Out.SamplesPerAxis)
		|| !Bake.ReadInt32(TEXT("gutter_size"), 0, 16, Out.GutterSize)
		|| !Bake.ReadWholeNumber(TEXT("seed"), 0, MAX_uint32, Seed))
	{
		return false;
	}
	// Optional; absent means 1, the blurs of the layer masks at the atlas size. Above 1 the result changes.
	if (Bake.Has(TEXT("mask_blur_resolution_divisor")) && !Bake.ReadInt32(TEXT("mask_blur_resolution_divisor"), 1, 16, Out.MaskBlurResolutionDivisor))
	{
		return false;
	}
	Out.Seed = static_cast<uint32>(Seed);

	TSharedPtr<FJsonObject> AOObject;
	if (!Bake.ReadObject(TEXT("ao"), AOObject))
	{
		return false;
	}
	FObjectReader AO(AOObject, TEXT("bake.ao"), &Hasher, Error);
	if (!AO.ReadInt32(TEXT("rays"), 1, 1024, Out.AORays)
		|| !AO.ReadNumber(TEXT("horizon_bias_degrees"), Closed(0.0, 90.0), Out.AOHorizonBiasDegrees)
		|| !AO.ReadNumber(TEXT("falloff_distance_cm"), AboveUpTo(0.0, 1000.0), Out.AOFalloffDistanceCm)
		|| !AO.ReadNumber(TEXT("origin_offset_cm"), AboveUpTo(0.0, 1.0), Out.AOOriginOffsetCm)
		|| !AO.ReadInt32(TEXT("resolution_divisor"), 1, 16, Out.AOResolutionDivisor)
		|| !AO.ReadInt32(TEXT("samples_per_axis"), 1, 8, Out.AOSamplesPerAxis)
		|| !AO.Finish())
	{
		return false;
	}

	TSharedPtr<FJsonObject> CurvatureObject;
	if (!Bake.ReadObject(TEXT("curvature"), CurvatureObject))
	{
		return false;
	}
	FObjectReader Curvature(CurvatureObject, TEXT("bake.curvature"), &Hasher, Error);
	if (!Curvature.ReadInt32(TEXT("secondary_rays"), 1, 256, Out.CurvatureSecondaryRays)
		|| !Curvature.ReadNumber(TEXT("ring_radius_cm"), AboveUpTo(0.0, 10.0), Out.CurvatureRingRadiusCm)
		|| !Curvature.ReadNumber(TEXT("ray_offset_cm"), Closed(0.0, 10.0), Out.CurvatureRayOffsetCm)
		|| !Curvature.ReadNumber(TEXT("ray_depth_cm"), Closed(0.0, 10.0), Out.CurvatureRayDepthCm)
		|| !Curvature.ReadNumber(TEXT("convex_bound_per_cm"), AboveUpTo(0.0, 10000.0), Out.CurvatureConvexBoundPerCm)
		|| !Curvature.ReadNumber(TEXT("concave_bound_per_cm"), AboveUpTo(0.0, 10000.0), Out.CurvatureConcaveBoundPerCm)
		|| !Curvature.ReadInt32(TEXT("resolution_divisor"), 1, 16, Out.CurvatureResolutionDivisor)
		|| !Curvature.ReadInt32(TEXT("samples_per_axis"), 1, 8, Out.CurvatureSamplesPerAxis)
		|| !Curvature.Finish())
	{
		return false;
	}
	if (!(Out.CurvatureRayOffsetCm + Out.CurvatureRayDepthCm > 0.0))
	{
		return Curvature.Fail(TEXT("bake.curvature.ray_offset_cm and ray_depth_cm: their sum, the length of a secondary ray, must be above 0."));
	}

	TSharedPtr<FJsonObject> ReferenceObject;
	if (!Bake.ReadObject(TEXT("reference_head"), ReferenceObject))
	{
		return false;
	}
	FObjectReader Reference(ReferenceObject, TEXT("bake.reference_head"), &Hasher, Error);
	if (!Reference.ReadNumber(TEXT("surface_area_cm2"), AboveUpTo(0.0, 1.0e6), Out.ReferenceSurfaceAreaCm2) || !Reference.Finish())
	{
		return false;
	}

	TSharedPtr<FJsonObject> GuardObject;
	if (!Bake.ReadObject(TEXT("size_guard"), GuardObject))
	{
		return false;
	}
	FObjectReader Guard(GuardObject, TEXT("bake.size_guard"), &Hasher, Error);
	if (!Guard.ReadNumberPair(TEXT("warn_outside"), AboveUpTo(0.0, 100.0), Out.SizeGuardWarn.X, Out.SizeGuardWarn.Y)
		|| !Guard.ReadNumberPair(TEXT("fail_outside"), AboveUpTo(0.0, 100.0), Out.SizeGuardFail.X, Out.SizeGuardFail.Y)
		|| !Guard.Finish())
	{
		return false;
	}
	if (!(Out.SizeGuardFail.X < Out.SizeGuardWarn.X && Out.SizeGuardWarn.X <= 1.0 && 1.0 <= Out.SizeGuardWarn.Y && Out.SizeGuardWarn.Y < Out.SizeGuardFail.Y))
	{
		return Guard.Fail(TEXT("bake.size_guard needs fail_outside[0] < warn_outside[0] <= 1 <= warn_outside[1] < fail_outside[1]."));
	}
	if (!Bake.Finish())
	{
		return false;
	}
	FString Message;
	if (!Out.Validate(Message))
	{
		return Bake.Fail(FString::Printf(TEXT("bake: %s"), *Message));
	}
	return true;
}

bool ReadLayout(FObjectReader& Layouts, const TCHAR* Key, bool bFNv2, const IResourceSource& Source, FSectionHasher& Hasher, FString& Error, FProcessConfigLayout& Out)
{
	TSharedPtr<FJsonObject> Object;
	if (!Layouts.ReadObject(Key, Object))
	{
		return false;
	}
	FObjectReader Layout(Object, Layouts.FieldPath(Key), &Hasher, Error);
	if (!Layout.ReadSize(TEXT("atlas_size"), MinimumAtlasSide, MaximumAtlasSide, Out.AtlasSize) || !Layout.ReadBool(TEXT("reproject"), Out.bReproject))
	{
		return false;
	}
	// The reprojection maps the DHI albedo into the FNv1 atlas only. FNv2 uses the DHI layout.
	if (Out.bReproject == bFNv2)
	{
		return Layout.Fail(FString::Printf(TEXT("%s must be %s: the reprojection maps the DHI albedo into the FNv1 atlas, and FNv2 uses the DHI layout."),
			*Layout.FieldPath(TEXT("reproject")), bFNv2 ? TEXT("false") : TEXT("true")));
	}
	if (Out.bReproject)
	{
		const FIntPoint FNv1Size(UE::TextureSynthesis::Stylization::FNv1OutputWidth, UE::TextureSynthesis::Stylization::FNv1OutputHeight);
		if (Out.AtlasSize != FNv1Size)
		{
			return Layout.Fail(FString::Printf(TEXT("%s must be [%d, %d], the output size of the FNv1 reprojection."), *Layout.FieldPath(TEXT("atlas_size")), FNv1Size.X, FNv1Size.Y));
		}
		if (!Layout.ReadPath(TEXT("reprojection_assets"), Source, false, Out.ReprojectionManifestFile)
			|| !Layout.ReadInt32(TEXT("border_passes"), 0, 1024, Out.BorderPasses))
		{
			return false;
		}
		if (Out.BorderPasses != UE::TextureSynthesis::Stylization::FNv1BorderPasses)
		{
			return Layout.Fail(FString::Printf(TEXT("%s must be %d, the border passes of the app's reprojection, which the reprojection stage uses."),
				*Layout.FieldPath(TEXT("border_passes")), UE::TextureSynthesis::Stylization::FNv1BorderPasses));
		}
	}
	else
	{
		// Without reprojection the output is the prepared DHI albedo, so a texture request rejects any other atlas size.
		const FIntPoint PreparedSize(UE::TextureSynthesis::Stylization::PreparedImageSize, UE::TextureSynthesis::Stylization::PreparedImageSize);
		if (Out.AtlasSize != PreparedSize)
		{
			return Layout.Fail(FString::Printf(TEXT("%s must be [%d, %d], the size of the prepared albedo, when reproject is false."), *Layout.FieldPath(TEXT("atlas_size")), PreparedSize.X,
				PreparedSize.Y));
		}

		const TCHAR* const ReprojectionKeys[] = {TEXT("reprojection_assets"), TEXT("border_passes")};
		for (const TCHAR* ReprojectionKey : ReprojectionKeys)
		{
			if (Layout.Has(ReprojectionKey))
			{
				return Layout.Fail(FString::Printf(TEXT("%s is allowed only when reproject is true."), *Layout.FieldPath(ReprojectionKey)));
			}
		}
	}
	return Layout.ReadPath(TEXT("lighting_preset"), Source, false, Out.LightingPresetFile)
		&& Layout.ReadPath(TEXT("curvature_generator_kernels"), Source, false, Out.CurvatureGeneratorKernelsFile)
		&& Layout.Finish();
}

/**
 * Reads the config file ConfigPath of ConfigSource and resolves its relative paths against Source. ConfigSource is
 * Source for the bundled config, or a folder source of the file's folder for a config given by path.
 */
bool ReadProcessConfig(const IResourceSource& ConfigSource, const FString& ConfigPath, const TSharedRef<const IResourceSource>& SourceRef, FProcessConfig& Out, FString& Error)
{
	const IResourceSource& Source = *SourceRef;
	Out.ResourceSource = SourceRef;
	Out.FilePath = ConfigSource.GetLocalFilePath(ConfigPath);
	// The time stamp is taken before the text: a save during the read then causes one more reload, not a lost change.
	// A config inside a TS config asset has no file on disk and no time stamp; it is not reloaded.
	Out.FileTimeStamp = Out.FilePath.IsEmpty() ? FDateTime::MinValue() : IFileManager::Get().GetTimeStamp(*Out.FilePath);
	FString Text;
	FString ReadError;
	if ((!Out.FilePath.IsEmpty() && Out.FileTimeStamp == FDateTime::MinValue()) || !ReadResourceText(ConfigSource, ConfigPath, Text, ReadError))
	{
		Error = TEXT("The file could not be read.");
		return false;
	}
	TSharedPtr<FJsonObject> RootObject;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), RootObject) || !RootObject.IsValid())
	{
		Error = TEXT("The file is not a JSON object.");
		return false;
	}

	FSectionHasher Hashers[static_cast<int32>(EProcessConfigSection::Count)];
	const auto HasherOf = [&Hashers](EProcessConfigSection Section) -> FSectionHasher& { return Hashers[static_cast<int32>(Section)]; };

	FObjectReader Root(RootObject, FString(), nullptr, Error);
	int64 SchemaVersion = 0;
	if (!Root.ExpectString(TEXT("format"), ConfigFormat, TEXT(" (format ids use the prefix ts-)."))
		|| !Root.ReadWholeNumber(TEXT("schema_version"), ConfigSchemaVersion, ConfigSchemaVersion, SchemaVersion)
		|| !ReadSource(Root, HasherOf(EProcessConfigSection::Source), Error, Out)
		|| !ReadModel(Root, Source, HasherOf(EProcessConfigSection::Model), Error, Out.Model)
		|| !ReadSkin(Root, HasherOf(EProcessConfigSection::Skin), Error, Out.Skin)
		|| !ReadBaseStylization(Root, HasherOf(EProcessConfigSection::BaseStylization), Error, Out.BaseStylization)
		|| !ReadLips(Root, HasherOf(EProcessConfigSection::Lips), Error, Out.Lips)
		|| !ReadBake(Root, HasherOf(EProcessConfigSection::Bake), Error, Out.Bake))
	{
		return false;
	}

	TSharedPtr<FJsonObject> LayoutsObject;
	if (!Root.ReadObject(TEXT("layouts"), LayoutsObject))
	{
		return false;
	}
	FObjectReader Layouts(LayoutsObject, TEXT("layouts"), nullptr, Error);
	if (!ReadLayout(Layouts, TEXT("FNv1"), false, Source, HasherOf(EProcessConfigSection::LayoutFNv1), Error, Out.FNv1)
		|| !ReadLayout(Layouts, TEXT("FNv2"), true, Source, HasherOf(EProcessConfigSection::LayoutFNv2), Error, Out.FNv2)
		|| !Layouts.Finish())
	{
		return false;
	}

	TSharedPtr<FJsonObject> TimingObject;
	if (!Root.ReadObject(TEXT("timing"), TimingObject))
	{
		return false;
	}
	FObjectReader Timing(TimingObject, TEXT("timing"), &HasherOf(EProcessConfigSection::Timing), Error);
	if (!Timing.ReadBool(TEXT("per_step_diagnostics"), Out.bPerStepDiagnostics) || !Timing.Finish() || !Root.Finish())
	{
		return false;
	}

	for (int32 Section = 0; Section < static_cast<int32>(EProcessConfigSection::Count); ++Section)
	{
		Out.SectionHashes[Section] = Hashers[Section].Finish();
	}
	return true;
}
}

FString GetProcessConfigResourcePath()
{
	return TEXT("Config/texture_synthesis.json");
}

namespace ProcessConfigPrivate
{
bool LoadProcessConfigFrom(const IResourceSource& ConfigSource, const FString& ConfigPath, const TSharedRef<const IResourceSource>& Source, bool bFromSource,
	FProcessConfig& Out, FString& OutError)
{
	FProcessConfig Loaded;
	FString Error;
	if (!ReadProcessConfig(ConfigSource, ConfigPath, Source, Loaded, Error))
	{
		OutError = FString::Printf(TEXT("Process config %s: %s"), *ConfigSource.DescribeFile(ConfigPath), *Error);
		return false;
	}
	Loaded.FileDescription = ConfigSource.DescribeFile(ConfigPath);
	Loaded.bFromSource = bFromSource;
	Out = MoveTemp(Loaded);
	return true;
}
}

bool LoadProcessConfig(const TSharedRef<const IResourceSource>& Source, FProcessConfig& Out, FString& OutError)
{
	return ProcessConfigPrivate::LoadProcessConfigFrom(*Source, GetProcessConfigResourcePath(), Source, true, Out, OutError);
}

bool LoadProcessConfig(const FString& Path, const TSharedRef<const IResourceSource>& Source, FProcessConfig& Out, FString& OutError)
{
	if (Path.IsEmpty())
	{
		OutError = TEXT("The process config path is empty.");
		return false;
	}
	// A config given by path is read through a folder source of its own folder.
	const FString FullPath = FPaths::ConvertRelativePathToFull(Path);
	return ProcessConfigPrivate::LoadProcessConfigFrom(*MakeFolderResourceSource(FPaths::GetPath(FullPath)), FPaths::GetCleanFilename(FullPath), Source, false, Out,
		OutError);
}

bool LoadProcessConfig(const FString& Path, FProcessConfig& Out, FString& OutError)
{
	const TSharedPtr<const IResourceSource> Source = GetDefaultResourceSource(OutError);
	if (!Source.IsValid())
	{
		return false;
	}
	return LoadProcessConfig(Path, Source.ToSharedRef(), Out, OutError);
}

bool LoadProcessConfig(const FString& Path, const FString& ResourcesDirectory, FProcessConfig& Out, FString& OutError)
{
	const FString FullResources = ResourcesDirectory.IsEmpty() ? FString() : FPaths::ConvertRelativePathToFull(ResourcesDirectory);
	if (FullResources.IsEmpty() || !IFileManager::Get().DirectoryExists(*FullResources))
	{
		OutError = FString::Printf(TEXT("Process config %s: The Resources folder does not exist: \"%s\"."), *FPaths::ConvertRelativePathToFull(Path), *FullResources);
		return false;
	}
	return LoadProcessConfig(Path, MakeFolderResourceSource(FullResources), Out, OutError);
}

bool ReloadProcessConfig(const FProcessConfig& Previous, FProcessConfig& Out, FString& OutError)
{
	if (!Previous.ResourceSource.IsValid())
	{
		OutError = TEXT("The process config was never loaded.");
		return false;
	}
	return Previous.bFromSource ? LoadProcessConfig(Previous.ResourceSource.ToSharedRef(), Out, OutError)
		: LoadProcessConfig(Previous.FilePath, Previous.ResourceSource.ToSharedRef(), Out, OutError);
}

bool HasProcessConfigChanged(const FProcessConfig& Config)
{
	if (Config.FilePath.IsEmpty())
	{
		// A config inside a TS config asset has no time stamp (a re-import makes a new source); a config that was never loaded counts as changed.
		return !Config.ResourceSource.IsValid();
	}
	return IFileManager::Get().GetTimeStamp(*Config.FilePath) != Config.FileTimeStamp;
}

TArray<EProcessConfigSection> GetChangedSections(const FProcessConfig& Previous, const FProcessConfig& Current)
{
	TArray<EProcessConfigSection> Changed;
	for (int32 Section = 0; Section < static_cast<int32>(EProcessConfigSection::Count); ++Section)
	{
		if (Previous.SectionHashes[Section] != Current.SectionHashes[Section])
		{
			Changed.Add(static_cast<EProcessConfigSection>(Section));
		}
	}
	return Changed;
}

const FProcessConfigLayout& GetLayout(const FProcessConfig& Config, bool bFNv2)
{
	return bFNv2 ? Config.FNv2 : Config.FNv1;
}

UE::TextureSynthesis::Stylization::FTextureRequestLayout MakeTextureRequestLayout(const FProcessConfigLayout& Layout)
{
	UE::TextureSynthesis::Stylization::FTextureRequestLayout RequestLayout;
	RequestLayout.AtlasSize = Layout.AtlasSize;
	RequestLayout.bReproject = Layout.bReproject;
	return RequestLayout;
}

FString GetCurvatureGeneratorKernelsDirectory(const FProcessConfigLayout& Layout)
{
	return GetResourceDirectory(Layout.CurvatureGeneratorKernelsFile);
}

bool LoadLayoutLightingPreset(const IResourceSource& Source, const FProcessConfigLayout& Layout, UE::TextureSynthesis::Baking::FLayerStackSettings& OutSettings,
	TSharedPtr<const UE::TextureSynthesis::Baking::FCurvatureGeneratorKernels>& OutKernels, FString& OutPresetIdentity, FString& OutError)
{
	TArray<uint8> PresetBytes;
	FString Error;
	if (!Source.Read(Layout.LightingPresetFile, PresetBytes, Error))
	{
		OutError = FString::Printf(TEXT("The lighting preset could not be read: %s"), *Source.DescribeFile(Layout.LightingPresetFile));
		return false;
	}
	const TSharedPtr<const UE::TextureSynthesis::Baking::FCurvatureGeneratorKernels> Kernels =
		UE::TextureSynthesis::Baking::LoadCurvatureGeneratorKernels(Source, GetCurvatureGeneratorKernelsDirectory(Layout), Error);
	if (!Kernels.IsValid())
	{
		OutError = FString::Printf(TEXT("Curvature generator kernels %s: %s"), *Source.DescribeFile(Layout.CurvatureGeneratorKernelsFile), *Error);
		return false;
	}
	UE::TextureSynthesis::Baking::FLayerStackSettings Settings;
	if (!UE::TextureSynthesis::Baking::ReadLayerStackPreset(Source, Layout.LightingPresetFile, Layout.AtlasSize, Kernels, Settings, Error))
	{
		OutError = FString::Printf(TEXT("Lighting preset %s: %s"), *Source.DescribeFile(Layout.LightingPresetFile), *Error);
		return false;
	}
	FSHA1 Sha;
	Sha.Update(PresetBytes.GetData(), static_cast<uint64>(PresetBytes.Num()));
	OutPresetIdentity = Sha.Finalize().ToString().ToLower();
	OutKernels = Settings.UsesCurvature() ? Kernels : nullptr;
	OutSettings = MoveTemp(Settings);
	return true;
}

namespace ProcessConfigPrivate
{
struct FLightingPresetEntry
{
	FDateTime PresetStamp;
	FDateTime KernelsStamp;
	TSharedPtr<const FLayoutLightingPreset> Preset;
	/** A source without loose files: the entry serves only this source while it lives; null for a folder source. */
	TWeakPtr<const IResourceSource> AssetSource;
	bool bHasAssetSource = false;
};

/** Guards LightingPresets. Never re-entered, and never held across a load: the presets load without it. */
UE::FMutex LightingPresetLock;

TMap<FString, FLightingPresetEntry>& LightingPresets()
{
	static TMap<FString, FLightingPresetEntry> Presets;
	return Presets;
}
}

TSharedPtr<const FLayoutLightingPreset> GetLayoutLightingPreset(const TSharedRef<const IResourceSource>& InSource, const FProcessConfigLayout& Layout, FString& OutError)
{
	using namespace ProcessConfigPrivate;
	const IResourceSource& Source = *InSource;
	// A folder source is keyed by its folder, since a folder is opened again as a new source, and its files are checked
	// by time stamp. A source without loose files (a TS config asset) is keyed by its identity: its files have no time
	// stamp, and a re-import makes a new source with the same description. Its entry holds the source weakly and serves
	// only that source while it lives, so a new source at a reused address misses, and the entries of freed sources are
	// dropped (with their GPU images) on the next insert.
	const bool bHasLooseFiles = !Source.GetLocalFilePath(FString()).IsEmpty();
	const FString SourceKey = bHasLooseFiles ? Source.GetDescription() : FString::Printf(TEXT("%p %s"), &Source, *Source.GetDescription());
	const FString Key = FString::Printf(TEXT("%s|%s|%s|%dx%d"), *SourceKey, *Layout.LightingPresetFile, *Layout.CurvatureGeneratorKernelsFile,
		Layout.AtlasSize.X, Layout.AtlasSize.Y);
	// Files in a TS config asset have no time stamp (both stay FDateTime::MinValue()): a source of an asset does not change.
	const auto TimeStamp = [&Source](const FString& RelativePath)
	{
		const FString LocalFile = Source.GetLocalFilePath(RelativePath);
		return LocalFile.IsEmpty() ? FDateTime::MinValue() : IFileManager::Get().GetTimeStamp(*LocalFile);
	};
	const FDateTime PresetStamp = TimeStamp(Layout.LightingPresetFile);
	const FDateTime KernelsStamp = TimeStamp(Layout.CurvatureGeneratorKernelsFile);
	const auto FindFresh = [&Key, &Source, &PresetStamp, &KernelsStamp]() -> TSharedPtr<const FLayoutLightingPreset>
	{
		const FLightingPresetEntry* Found = LightingPresets().Find(Key);
		const bool bSameSource = Found && (!Found->bHasAssetSource || Found->AssetSource.Pin().Get() == &Source);
		return bSameSource && Found->PresetStamp == PresetStamp && Found->KernelsStamp == KernelsStamp ? Found->Preset : nullptr;
	};
	{
		UE::TUniqueLock Lock(LightingPresetLock);
		if (const TSharedPtr<const FLayoutLightingPreset> Found = FindFresh())
		{
			return Found;
		}
	}
	// Loaded without the lock, so that a thread that needs another preset, or the game thread, does not wait for this
	// read and decode. When two threads load one preset, the first one stored is kept, so that every model shares it.
	const TSharedRef<FLayoutLightingPreset> Loaded = MakeShared<FLayoutLightingPreset>();
	if (!LoadLayoutLightingPreset(Source, Layout, Loaded->Settings, Loaded->Kernels, Loaded->Identity, OutError))
	{
		return nullptr;
	}
	UE::TUniqueLock Lock(LightingPresetLock);
	if (const TSharedPtr<const FLayoutLightingPreset> Found = FindFresh())
	{
		return Found;
	}
	for (auto It = LightingPresets().CreateIterator(); It; ++It)
	{
		if (It.Value().bHasAssetSource && !It.Value().AssetSource.IsValid())
		{
			It.RemoveCurrent();
		}
	}
	FLightingPresetEntry& Entry = LightingPresets().Add(Key, FLightingPresetEntry{PresetStamp, KernelsStamp, Loaded});
	if (!bHasLooseFiles)
	{
		Entry.AssetSource = InSource;
		Entry.bHasAssetSource = true;
	}
	return Loaded;
}

void ClearLayoutLightingPresets()
{
	using namespace ProcessConfigPrivate;
	// Moved out, so that the presets (and the GPU images they release) are freed without the lock.
	TMap<FString, FLightingPresetEntry> Dropped;
	{
		UE::TUniqueLock Lock(LightingPresetLock);
		Dropped = MoveTemp(LightingPresets());
		LightingPresets().Reset();
	}
}

namespace ProcessConfigPrivate
{
/** One block of picker_spaces.json. Only the numeric fields that define the space are read. */
bool ReadPickerSpace(const TSharedPtr<FJsonObject>& Root, const TCHAR* Key, FPickerSpace& Out, FString& OutError)
{
	const TSharedPtr<FJsonObject>* Block = nullptr;
	if (!Root->TryGetObjectField(Key, Block) || Block == nullptr || !Block->IsValid())
	{
		OutError = FString::Printf(TEXT("%s is missing or not an object."), Key);
		return false;
	}
	const auto ReadNumbers = [Block, Key, &OutError](const TCHAR* Field, int32 Count, double* OutValues) -> bool
	{
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (!(*Block)->TryGetArrayField(Field, Values) || Values == nullptr || Values->Num() != Count)
		{
			OutError = FString::Printf(TEXT("%s.%s must be an array of %d numbers."), Key, Field, Count);
			return false;
		}
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const TSharedPtr<FJsonValue>& Value = (*Values)[Index];
			if (!Value.IsValid() || Value->Type != EJson::Number || !FMath::IsFinite(Value->AsNumber()))
			{
				OutError = FString::Printf(TEXT("%s.%s[%d] must be a finite number."), Key, Field, Index);
				return false;
			}
			OutValues[Index] = Value->AsNumber();
		}
		return true;
	};
	double U1[2] = {0.0, 0.0};
	double U2[2] = {0.0, 0.0};
	double U3[2] = {0.0, 0.0};
	FPickerSpace Space;
	if (!ReadNumbers(TEXT("mean_levels"), 3, Space.MeanLevels) || !ReadNumbers(TEXT("basis_row_major"), 9, Space.Basis)
		|| !ReadNumbers(TEXT("u1_levels"), 2, U1) || !ReadNumbers(TEXT("u2_levels"), 2, U2) || !ReadNumbers(TEXT("u3_levels"), 2, U3))
	{
		return false;
	}
	double Slices = 0.0;
	double AppResolution = 0.0;
	if (!(*Block)->TryGetNumberField(TEXT("slices"), Slices) || Slices != FMath::FloorToDouble(Slices) || Slices < 2.0 || Slices > 100000.0)
	{
		OutError = FString::Printf(TEXT("%s.slices must be a whole number of at least 2."), Key);
		return false;
	}
	if (!(*Block)->TryGetNumberField(TEXT("app_resolution"), AppResolution) || AppResolution != static_cast<double>(PickerAppSliceSize))
	{
		OutError = FString::Printf(TEXT("%s.app_resolution must be %d, the size of the app's shipped slices."), Key, PickerAppSliceSize);
		return false;
	}
	Space.U1Min = U1[0];
	Space.U1Max = U1[1];
	Space.U2Min = U2[0];
	Space.U2Max = U2[1];
	Space.U3Min = U3[0];
	Space.U3Max = U3[1];
	Space.NumSlices = static_cast<int32>(Slices);
	if (!IsValidPickerSpace(Space))
	{
		OutError = FString::Printf(TEXT("%s is not a valid picker space: the values must be finite and the ranges must increase."), Key);
		return false;
	}
	Out = Space;
	return true;
}
}

bool LoadPickerSpaces(const IResourceSource& Source, const FString& RelativePath, FPickerSpace& OutSkin, FPickerSpace& OutLips, FString& OutError)
{
	const FString File = Source.DescribeFile(RelativePath);
	FString Text;
	FString ReadError;
	if (!ReadResourceText(Source, RelativePath, Text, ReadError))
	{
		OutError = FString::Printf(TEXT("Picker spaces %s: the file could not be read."), *File);
		return false;
	}
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
	{
		OutError = FString::Printf(TEXT("Picker spaces %s: the file is not a JSON object."), *File);
		return false;
	}
	FString Format;
	double Schema = 0.0;
	if (!Root->TryGetStringField(TEXT("format"), Format) || Format != TEXT("ts-picker-spaces") || !Root->TryGetNumberField(TEXT("schema_version"), Schema)
		|| Schema != 1.0)
	{
		OutError = FString::Printf(TEXT("Picker spaces %s: the format is \"%s\", schema %g; it must be ts-picker-spaces, schema 1 (format ids use the prefix ts-)."),
			*File, *Format, Schema);
		return false;
	}
	FPickerSpace Skin;
	FPickerSpace Lips;
	FString Error;
	if (!ProcessConfigPrivate::ReadPickerSpace(Root, TEXT("skin"), Skin, Error) || !ProcessConfigPrivate::ReadPickerSpace(Root, TEXT("lips"), Lips, Error))
	{
		OutError = FString::Printf(TEXT("Picker spaces %s: %s"), *File, *Error);
		return false;
	}
	OutSkin = Skin;
	OutLips = Lips;
	return true;
}

UE::TextureSynthesis::Stylization::FStylizationPipelineSettings MakePipelineSettings(const FProcessConfig& Config, const FProcessConfigLayout& Layout, const FIntVector& LipRGB)
{
	UE::TextureSynthesis::Stylization::FStylizationPipelineSettings Settings;
	Settings.Base = Config.BaseStylization;
	Settings.Lips = Config.Lips;
	Settings.Lips.RGB = LipRGB;
	Settings.bApplyLips = true;
	Settings.bReproject = Layout.bReproject;
	return Settings;
}
}
