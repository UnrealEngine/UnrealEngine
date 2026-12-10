// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LinearModel/ModelData.h"

#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/PlatformTime.h"
#include "HAL/UnrealMemory.h"
#include "LinearModel/DecimalConversion.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CString.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ResourceSource.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Tasks/Task.h"
#include "TextureSynthesisCoreLog.h"

// The number conversions are locale-independent and correctly rounded, where strtod and FCString::Atod read LC_NUMERIC.
#include <math.h>

namespace UE::TextureSynthesis::LinearModel
{
namespace ModelDataPrivate
{
constexpr int64 NpyPreHeaderSize = 10;

struct FNpyHeader
{
	FString Descr;
	bool bFortranOrder = false;
	TArray<int64, TInlineAllocator<4>> Shape;
};

/** A quoted string of a NumPy header; the opening character is whatever stands at Position. */
void ReadStringInQuotes(TArrayView64<const uint8> Text, int64& Position, TArray<ANSICHAR, TInlineAllocator<32>>& Out)
{
	Out.Reset();
	const uint8 OpeningQuote = Text[Position++];
	while (Position < Text.Num() && Text[Position] != OpeningQuote)
	{
		Out.Add(static_cast<ANSICHAR>(Text[Position++]));
	}
	Out.Add('\0');
	++Position;
}

bool IsAsciiDigit(uint8 Character)
{
	return Character >= '0' && Character <= '9';
}

/**
 * The dictionary grammar of the NumPy headers that the reference results accept, including what they reject (a space
 * before a comma in the shape, a comma before the closing parenthesis of a rank-2 shape, any key other than descr,
 * fortran_order and shape). Text holds the header without the pre-header; its first character is skipped unread.
 */
bool ParseNpyHeader(TArrayView64<const uint8> Text, FNpyHeader& Out, FString& OutError)
{
	Out = FNpyHeader();
	const int64 Length = Text.Num();
	const TCHAR* const ParsingError = TEXT("Header parsing error");
	TArray<ANSICHAR, TInlineAllocator<32>> Token;
	uint8 Checks = 0;
	int64 Position = 1;
	for (;;)
	{
		if (Position >= Length || Text[Position] == '}')
		{
			break;
		}
		const uint8 Character = Text[Position];
		if (Character == ' ' || Character == ',')
		{
			++Position;
			continue;
		}
		if (Character != '\'' && Character != '"' && Character != '`')
		{
			OutError = ParsingError;
			return false;
		}
		ReadStringInQuotes(Text, Position, Token);
		while (Position < Length && (Text[Position] == ':' || Text[Position] == ' '))
		{
			++Position;
		}
		if (FCStringAnsi::Strcmp(Token.GetData(), "descr") == 0)
		{
			// A header that ends after the key is malformed.
			if (Position >= Length)
			{
				OutError = ParsingError;
				return false;
			}
			ReadStringInQuotes(Text, Position, Token);
			Out.Descr = StringCast<TCHAR>(Token.GetData()).Get();
			Checks |= 1;
		}
		else if (FCStringAnsi::Strcmp(Token.GetData(), "fortran_order") == 0)
		{
			Token.Reset();
			while (Position < Length && Text[Position] != ' ' && Text[Position] != ',')
			{
				Token.Add(static_cast<ANSICHAR>(Text[Position++]));
			}
			Token.Add('\0');
			++Position;
			if (FCStringAnsi::Strcmp(Token.GetData(), "True") == 0)
			{
				Out.bFortranOrder = true;
			}
			else if (FCStringAnsi::Strcmp(Token.GetData(), "False") == 0)
			{
				Out.bFortranOrder = false;
			}
			else
			{
				OutError = TEXT("Unrecognized value for fortran_order");
				return false;
			}
			Checks |= 2;
		}
		else if (FCStringAnsi::Strcmp(Token.GetData(), "shape") == 0)
		{
			if (Position >= Length || Text[Position++] != '(')
			{
				OutError = ParsingError;
				return false;
			}
			bool bNumberStarted = false;
			bool bShapeClosed = false;
			int64 Number = 0;
			for (;;)
			{
				if (Position >= Length)
				{
					break;
				}
				const uint8 ShapeCharacter = Text[Position];
				if (!bNumberStarted)
				{
					if (IsAsciiDigit(ShapeCharacter))
					{
						bNumberStarted = true;
						Number = ShapeCharacter - '0';
						++Position;
					}
					else if (ShapeCharacter == ')')
					{
						bShapeClosed = true;
						break;
					}
					else if (ShapeCharacter == ' ')
					{
						++Position;
					}
					else
					{
						OutError = ParsingError;
						return false;
					}
				}
				else if (IsAsciiDigit(ShapeCharacter))
				{
					// Saturates above int32 instead of overflowing; ParseNpy rejects such a dimension.
					Number = FMath::Min<int64>(Number * 10 + (ShapeCharacter - '0'), static_cast<int64>(MAX_int32) + 1);
					++Position;
				}
				else if (ShapeCharacter == ',' || ShapeCharacter == ' ' || ShapeCharacter == ')')
				{
					Out.Shape.Add(Number);
					bNumberStarted = false;
					Checks |= 4;
					if (Text[Position++] == ')')
					{
						bShapeClosed = true;
						break;
					}
					if (Position < Length && Text[Position] == ')')
					{
						++Position;
						bShapeClosed = true;
						break;
					}
				}
				else if (ShapeCharacter == 'L')
				{
					++Position;
				}
				else
				{
					OutError = ParsingError;
					return false;
				}
			}
			// A header that ends inside the shape would load the values with the dimensions that were read.
			if (!bShapeClosed)
			{
				OutError = ParsingError;
				return false;
			}
		}
		else
		{
			OutError = TEXT("Unrecognized key in header");
			return false;
		}
	}
	if (Checks != 7)
	{
		OutError = ParsingError;
		return false;
	}
	return true;
}

/** The side length of a square RGB image stored as 3 * N * N values, or 0. */
int32 SquareSideOfRgbValues(int64 NumValues)
{
	if (NumValues <= 0 || NumValues % 3 != 0)
	{
		return 0;
	}
	const int64 NumPixels = NumValues / 3;
	const int64 Side = FMath::RoundToInt64(FMath::Sqrt(static_cast<double>(NumPixels)));
	return Side * Side == NumPixels ? static_cast<int32>(Side) : 0;
}

int64 NumValues(const FNpyArrayView& Array)
{
	return Array.Rows * Array.Columns;
}

/** The element types and the shapes that the synthesis reads. */
bool CheckArrays(const FNpyArrayView (&Npy)[NumModelFiles], FString& OutError)
{
	struct FExpected
	{
		EModelFile File;
		ANSICHAR Kind;
		int32 WordSize;
	};
	const FExpected Expected[] = {
		{EModelFile::AlbedoHF, 'u', 1},
		{EModelFile::AlbedoLF, 'u', 2},
		{EModelFile::AlbedoLFModel, 'f', 4},
		{EModelFile::PcaMu, 'f', 4},
		{EModelFile::PcaS, 'f', 4},
		{EModelFile::PcaT, 'f', 4},
		{EModelFile::V1Ranges, 'f', 4},
		{EModelFile::YellowMask, 'f', 4},
	};
	for (const FExpected& Item : Expected)
	{
		const FNpyArrayView& Array = Npy[static_cast<int32>(Item.File)];
		if (!Array.Data)
		{
			OutError = FString::Printf(TEXT("missing model file %s"), GetModelFileName(Item.File));
			return false;
		}
		if (Array.Kind != Item.Kind || Array.WordSize != Item.WordSize)
		{
			OutError = FString::Printf(TEXT("unexpected element type in %s"), GetModelFileName(Item.File));
			return false;
		}
	}

	const FNpyArrayView& HF = Npy[static_cast<int32>(EModelFile::AlbedoHF)];
	const FNpyArrayView& LF = Npy[static_cast<int32>(EModelFile::AlbedoLF)];
	const FNpyArrayView& LFModel = Npy[static_cast<int32>(EModelFile::AlbedoLFModel)];
	const FNpyArrayView& YellowMask = Npy[static_cast<int32>(EModelFile::YellowMask)];
	if (SquareSideOfRgbValues(HF.Columns) == 0 || SquareSideOfRgbValues(LF.Columns) == 0)
	{
		OutError = TEXT("the HF and LF arrays do not hold square RGB images");
		return false;
	}
	if (HF.Rows != LF.Rows)
	{
		OutError = TEXT("the HF and LF arrays hold different character counts");
		return false;
	}
	if (LFModel.Rows != 3 || LFModel.Columns != LF.Columns || YellowMask.Rows != LF.Columns || YellowMask.Columns != 1)
	{
		OutError = TEXT("the LF model or the yellow mask does not match the LF resolution");
		return false;
	}
	const FNpyArrayView& V1Ranges = Npy[static_cast<int32>(EModelFile::V1Ranges)];
	if (V1Ranges.Columns != 2 || V1Ranges.Rows < 1)
	{
		OutError = TEXT("v1_ranges.npy must hold at least one row of two values");
		return false;
	}
	if (NumValues(Npy[static_cast<int32>(EModelFile::PcaMu)]) != 3)
	{
		OutError = TEXT("skin_tones_pca_mu.npy must hold three values");
		return false;
	}
	const FNpyArrayView& PcaT = Npy[static_cast<int32>(EModelFile::PcaT)];
	if (PcaT.Rows != 3 || PcaT.Columns != 2)
	{
		OutError = TEXT("skin_tones_pca_T.npy must be a 3 x 2 array");
		return false;
	}
	if (NumValues(Npy[static_cast<int32>(EModelFile::PcaS)]) != 2)
	{
		OutError = TEXT("skin_tones_pca_S.npy must hold two values");
		return false;
	}
	return true;
}

/**
 * Moves the array data of File within its own buffer to the first address aligned to the element size when it is not
 * aligned (a non-standard header length). The header bytes are not needed after parsing, and nothing is allocated.
 */
void AlignArrayData(TArray<uint8>& File, FNpyArrayView& Array)
{
	const UPTRINT Misalignment = reinterpret_cast<UPTRINT>(Array.Data) % static_cast<UPTRINT>(Array.WordSize);
	if (Misalignment == 0)
	{
		return;
	}
	const int64 BaseMisalignment = static_cast<int64>(reinterpret_cast<UPTRINT>(File.GetData()) % static_cast<UPTRINT>(Array.WordSize));
	const int64 NewOffset = (Array.WordSize - BaseMisalignment) % Array.WordSize;
	FMemory::Memmove(File.GetData() + NewOffset, File.GetData() + Array.DataOffset, static_cast<SIZE_T>(NumValues(Array) * Array.WordSize));
	Array.DataOffset = NewOffset;
	Array.Data = File.GetData() + NewOffset;
}

template <typename T>
TArrayView64<const T> MakeView(const FNpyArrayView& Array)
{
	return TArrayView64<const T>(reinterpret_cast<const T*>(Array.Data), NumValues(Array));
}

bool AreAllFinite(TArrayView64<const float> Values)
{
	for (const float Value : Values)
	{
		if (!FMath::IsFinite(Value))
		{
			return false;
		}
	}
	return true;
}

/** A JSON number: an integer literal as int64, any other literal as double. */
struct FJsonNumber
{
	bool bInteger = false;
	int64 Integer = 0;
	double Double = 0.0;

	/**
	 * False for a double that does not round to a finite float. FLT_MAX + half its last-place step is the rounding
	 * boundary: every magnitude below it rounds to FLT_MAX or less, so the shortest text of FLT_MAX (3.4028235e38) loads.
	 */
	bool ToFloat(float& Out) const
	{
		constexpr double FloatRoundingLimit = 0x1.ffffffp+127;
		if (bInteger)
		{
			Out = static_cast<float>(Integer);
			return true;
		}
		if (!(FMath::Abs(Double) < FloatRoundingLimit))
		{
			return false;
		}
		Out = static_cast<float>(Double);
		return true;
	}
};

bool IsJsonNumberLiteral(const ANSICHAR* Text, bool& bOutInteger)
{
	const ANSICHAR* Cursor = Text;
	if (*Cursor == '-')
	{
		++Cursor;
	}
	if (!IsAsciiDigit(*Cursor))
	{
		return false;
	}
	while (IsAsciiDigit(*Cursor))
	{
		++Cursor;
	}
	bOutInteger = true;
	if (*Cursor == '.')
	{
		bOutInteger = false;
		++Cursor;
		if (!IsAsciiDigit(*Cursor))
		{
			return false;
		}
		while (IsAsciiDigit(*Cursor))
		{
			++Cursor;
		}
	}
	if (*Cursor == 'e' || *Cursor == 'E')
	{
		bOutInteger = false;
		++Cursor;
		if (*Cursor == '+' || *Cursor == '-')
		{
			++Cursor;
		}
		if (!IsAsciiDigit(*Cursor))
		{
			return false;
		}
		while (IsAsciiDigit(*Cursor))
		{
			++Cursor;
		}
	}
	return *Cursor == '\0';
}

enum class ENumberRead : uint8
{
	Ok,
	NotANumber,
	NotALiteral,
	IntegerOutOfRange,
	DoubleOutOfRange,
};

/**
 * Converts a JSON number literal (NUL-terminated ASCII): an integer literal to int64, any other literal to double,
 * correctly rounded. Rejects a value outside the range, also a double result that is subnormal or zero from non-zero
 * digits, which the reference results reject as out of range.
 */
ENumberRead ConvertNumberLiteral(const ANSICHAR* Literal, FJsonNumber& Out)
{
	bool bInteger = false;
	if (!IsJsonNumberLiteral(Literal, bInteger))
	{
		return ENumberRead::NotALiteral;
	}
	const ANSICHAR* const End = Literal + FCStringAnsi::Strlen(Literal);
	if (bInteger)
	{
		Out.bInteger = true;
		const FParseResult Result = ParseInt64(Literal, End, Out.Integer);
		return Result.IsOk() && Result.End == End ? ENumberRead::Ok : ENumberRead::IntegerOutOfRange;
	}
	Out.bInteger = false;
	const FParseResult Result = ParseDouble(Literal, End, EFloatTextFormat::Decimal, Out.Double);
	return Result.IsOk() && Result.End == End && fpclassify(Out.Double) != FP_SUBNORMAL ? ENumberRead::Ok : ENumberRead::DoubleOutOfRange;
}

/** The values are read with StoreNumbersAsStrings, so that ConvertNumberLiteral converts the literal itself. */
ENumberRead ReadNumber(const FJsonValue& Value, FJsonNumber& Out)
{
	FString Literal;
	if (Value.Type != EJson::Number || !Value.TryGetString(Literal))
	{
		return ENumberRead::NotANumber;
	}
	const auto Utf8 = StringCast<UTF8CHAR>(*Literal);
	const ANSICHAR* const Bytes = reinterpret_cast<const ANSICHAR*>(Utf8.Get());
	if (Utf8.Length() != FCStringAnsi::Strlen(Bytes))
	{
		return ENumberRead::NotALiteral;
	}
	return ConvertNumberLiteral(Bytes, Out);
}

/** Values outside int32 are rejected; a number with a fraction is truncated. */
bool JsonNumberToInt(const FJsonNumber& Parsed, int32& Out)
{
	const bool bInRange = Parsed.bInteger
		? Parsed.Integer >= MIN_int32 && Parsed.Integer <= MAX_int32
		: Parsed.Double > static_cast<double>(MIN_int32) - 1.0 && Parsed.Double < static_cast<double>(MAX_int32) + 1.0;
	if (!bInRange)
	{
		return false;
	}
	Out = Parsed.bInteger ? static_cast<int32>(Parsed.Integer) : static_cast<int32>(Parsed.Double);
	return true;
}

/** Reads the members of ts_params.json and names the failing member in the error. */
class FParamsReader
{
public:
	explicit FParamsReader(FString& InError)
		: Error(InError)
	{
	}

	const FJsonValue* Member(const FJsonObject& Object, const FString& Path, const TCHAR* Key)
	{
		// FJsonObject's map compares keys without case, and the app's reader (Python) with case: a key spelled with other
		// letter cases is not the member.
		const TSharedPtr<FJsonValue>* Found = Object.Values.Find(Key);
		if (Found && !FStringView(Key).Equals(Object.Values.FindKey(*Found)->ToView(), ESearchCase::CaseSensitive))
		{
			Found = nullptr;
		}
		if (!Found || !Found->IsValid())
		{
			Error = FString::Printf(TEXT("%s has no member \"%s\""), *Path, Key);
			return nullptr;
		}
		return Found->Get();
	}

	const FJsonObject* AsObject(const FJsonValue* Value, const FString& Path)
	{
		if (!Value)
		{
			return nullptr;
		}
		if (Value->Type != EJson::Object || !Value->AsObject().IsValid())
		{
			Error = FString::Printf(TEXT("%s is not an object"), *Path);
			return nullptr;
		}
		return Value->AsObject().Get();
	}

	const TArray<TSharedPtr<FJsonValue>>* AsArray(const FJsonValue* Value, const FString& Path, int32 MinNum, int32 ExactNum = INDEX_NONE)
	{
		if (!Value)
		{
			return nullptr;
		}
		if (Value->Type != EJson::Array)
		{
			Error = FString::Printf(TEXT("%s is not an array"), *Path);
			return nullptr;
		}
		const TArray<TSharedPtr<FJsonValue>>& Array = Value->AsArray();
		for (const TSharedPtr<FJsonValue>& Item : Array)
		{
			if (!Item.IsValid())
			{
				Error = FString::Printf(TEXT("%s holds an invalid value"), *Path);
				return nullptr;
			}
		}
		if (ExactNum != INDEX_NONE && Array.Num() != ExactNum)
		{
			Error = FString::Printf(TEXT("%s holds %d values instead of %d"), *Path, Array.Num(), ExactNum);
			return nullptr;
		}
		if (Array.Num() < MinNum)
		{
			Error = FString::Printf(TEXT("%s holds %d values, at least %d are needed"), *Path, Array.Num(), MinNum);
			return nullptr;
		}
		return &Array;
	}

	bool Number(const FJsonValue* Value, const FString& Path, FJsonNumber& Out)
	{
		if (!Value)
		{
			return false;
		}
		const ENumberRead Read = ReadNumber(*Value, Out);
		if (Read == ENumberRead::Ok)
		{
			return true;
		}
		const TCHAR* const Reason = Read == ENumberRead::NotANumber ? TEXT("is not a number")
			: Read == ENumberRead::NotALiteral ? TEXT("is not a JSON number literal")
			: Read == ENumberRead::IntegerOutOfRange ? TEXT("is an integer outside the range of a 64-bit integer")
			: TEXT("is outside the range of a double or below the smallest normal double");
		Error = FString::Printf(TEXT("%s %s"), *Path, Reason);
		return false;
	}

	bool Float(const FJsonValue* Value, const FString& Path, float& Out)
	{
		FJsonNumber Parsed;
		if (!Number(Value, Path, Parsed))
		{
			return false;
		}
		if (!Parsed.ToFloat(Out))
		{
			Error = FString::Printf(TEXT("%s is outside the range of a float"), *Path);
			return false;
		}
		return true;
	}

	/** An integer literal, or a number with a fraction, truncated. Values outside int32 are rejected. */
	bool Int(const FJsonValue* Value, const FString& Path, int32& Out)
	{
		FJsonNumber Parsed;
		if (!Number(Value, Path, Parsed))
		{
			return false;
		}
		if (!JsonNumberToInt(Parsed, Out))
		{
			Error = FString::Printf(TEXT("%s is outside the range of a 32-bit integer"), *Path);
			return false;
		}
		return true;
	}

	bool String(const FJsonValue* Value, const FString& Path, FString& Out)
	{
		if (!Value)
		{
			return false;
		}
		if (Value->Type != EJson::String)
		{
			Error = FString::Printf(TEXT("%s is not a string"), *Path);
			return false;
		}
		Out = Value->AsString();
		return true;
	}

	/** A (min, max) pair: the first two numbers of an array; further values are ignored. */
	bool Piecewise(const FJsonObject& Character, const FString& CharacterPath, const TCHAR* Key, FPiecewiseParam& Out)
	{
		const FString Path = CharacterPath + TEXT(".") + Key;
		const TArray<TSharedPtr<FJsonValue>>* Values = AsArray(Member(Character, CharacterPath, Key), Path, 2);
		return Values
			&& Float((*Values)[0].Get(), Path + TEXT("[0]"), Out.AtZero)
			&& Float((*Values)[1].Get(), Path + TEXT("[1]"), Out.AtOne);
	}

	/** Four arrays of six numbers, min RGB then max RGB. */
	bool ColorRanges(const FJsonValue* Value, const FString& Path, FColorRanges& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Maps = AsArray(Value, Path, 0, NumColorRanges);
		if (!Maps)
		{
			return false;
		}
		for (int32 Map = 0; Map < NumColorRanges; ++Map)
		{
			const FString MapPath = FString::Printf(TEXT("%s[%d]"), *Path, Map);
			const TArray<TSharedPtr<FJsonValue>>* Values = AsArray((*Maps)[Map].Get(), MapPath, 0, 6);
			if (!Values)
			{
				return false;
			}
			float Range[6];
			for (int32 Index = 0; Index < 6; ++Index)
			{
				if (!Float((*Values)[Index].Get(), FString::Printf(TEXT("%s[%d]"), *MapPath, Index), Range[Index]))
				{
					return false;
				}
			}
			Out.Maps[Map].Min = FVector3f(Range[0], Range[1], Range[2]);
			Out.Maps[Map].Max = FVector3f(Range[3], Range[4], Range[5]);
		}
		return true;
	}

	FString& Error;
};

/** The members of Object in byte-wise key order, which decides the result when two keys map to the same value. */
TArray<TPair<FString, const FJsonValue*>> SortedMembers(const FJsonObject& Object)
{
	TArray<TPair<FString, const FJsonValue*>> Members;
	Members.Reserve(Object.Values.Num());
	for (const auto& Pair : Object.Values)
	{
		Members.Emplace(FString(*Pair.Key), Pair.Value.Get());
	}
	Members.Sort([](const TPair<FString, const FJsonValue*>& A, const TPair<FString, const FJsonValue*>& B)
	{
		return A.Key.Compare(B.Key, ESearchCase::CaseSensitive) < 0;
	});
	return Members;
}

bool IsCSpace(ANSICHAR Character)
{
	return Character == ' ' || (Character >= '\t' && Character <= '\r');
}

/** A decimal integer after optional white space and sign; the characters after it are ignored. */
bool ParseResolutionKey(const ANSICHAR* Utf8, int32& Out)
{
	const ANSICHAR* Cursor = Utf8;
	while (IsCSpace(*Cursor))
	{
		++Cursor;
	}
	if (*Cursor == '+' && IsAsciiDigit(static_cast<uint8>(Cursor[1])))
	{
		++Cursor;
	}
	int64 Value = 0;
	const FParseResult Result = ParseInt64(Cursor, Cursor + FCStringAnsi::Strlen(Cursor), Value);
	if (!Result.IsOk() || Value < MIN_int32 || Value > MAX_int32)
	{
		return false;
	}
	Out = static_cast<int32>(Value);
	return true;
}

bool ParseResolutionKey(const FString& Key, int32& Out)
{
	return ParseResolutionKey(reinterpret_cast<const ANSICHAR*>(StringCast<UTF8CHAR>(*Key).Get()), Out);
}

/**
 * A finite float that fills the whole string after optional white space: an optional sign, then a decimal or a 0x
 * hexadecimal number, correctly rounded. False for a value outside the float range and for a subnormal result, which
 * the reference results reject as out of range.
 */
bool ParseFloatString(const ANSICHAR* Utf8, int32 Length, float& Out)
{
	const ANSICHAR* Cursor = Utf8;
	const ANSICHAR* const End = Utf8 + Length;
	while (Cursor < End && IsCSpace(*Cursor))
	{
		++Cursor;
	}
	bool bNegative = false;
	if (Cursor < End && (*Cursor == '+' || *Cursor == '-'))
	{
		bNegative = *Cursor == '-';
		++Cursor;
	}
	if (Cursor == End || *Cursor == '+' || *Cursor == '-')
	{
		return false;
	}
	EFloatTextFormat Format = EFloatTextFormat::Decimal;
	if (End - Cursor > 2 && Cursor[0] == '0' && (Cursor[1] == 'x' || Cursor[1] == 'X') && Cursor[2] != '+' && Cursor[2] != '-')
	{
		Format = EFloatTextFormat::Hexadecimal;
		Cursor += 2;
	}
	float Value = 0.0f;
	const FParseResult Result = ParseFloat(Cursor, End, Format, Value);
	if (!Result.IsOk() || Result.End != End || !FMath::IsFinite(Value) || fpclassify(Value) == FP_SUBNORMAL)
	{
		return false;
	}
	Out = bNegative ? -Value : Value;
	return true;
}

bool ParseFloatString(const FString& Text, float& Out)
{
	const auto Utf8 = StringCast<UTF8CHAR>(*Text);
	return ParseFloatString(reinterpret_cast<const ANSICHAR*>(Utf8.Get()), Utf8.Length(), Out);
}

bool ParseModel(FParamsReader& Reader, const FJsonObject& Model, FModelParams& Out)
{
	const FString Path = TEXT("model");
	// Every key is checked before any value is read.
	for (const TCHAR* Key : {TEXT("ts_version"), TEXT("resolution_LF"), TEXT("n_characters"), TEXT("n_textures_of_type_per_chr"), TEXT("v_ui_axis_transform"), TEXT("v0_range")})
	{
		if (!Reader.Member(Model, Path, Key))
		{
			return false;
		}
	}
	if (!Reader.String(Reader.Member(Model, Path, TEXT("ts_version")), TEXT("model.ts_version"), Out.ModelVersion)
		|| !Reader.Int(Reader.Member(Model, Path, TEXT("resolution_LF")), TEXT("model.resolution_LF"), Out.ResolutionLF)
		|| !Reader.Int(Reader.Member(Model, Path, TEXT("n_characters")), TEXT("model.n_characters"), Out.NumCharacters)
		|| !Reader.Int(Reader.Member(Model, Path, TEXT("v_ui_axis_transform")), TEXT("model.v_ui_axis_transform"), Out.VUiAxisTransform))
	{
		return false;
	}

	// An unknown texture type counts as the albedo, and the first albedo count in key order is kept.
	const FJsonObject* Textures = Reader.AsObject(Reader.Member(Model, Path, TEXT("n_textures_of_type_per_chr")), TEXT("model.n_textures_of_type_per_chr"));
	if (!Textures)
	{
		return false;
	}
	bool bAlbedoSet = false;
	Out.NumAlbedoMaps = 0;
	for (const TPair<FString, const FJsonValue*>& Member : SortedMembers(*Textures))
	{
		const FString& Key = Member.Key;
		int32 Count = 0;
		if (!Reader.Int(Member.Value, TEXT("model.n_textures_of_type_per_chr.") + Key, Count))
		{
			return false;
		}
		const bool bAlbedo = !Key.Equals(TEXT("normal"), ESearchCase::CaseSensitive) && !Key.Equals(TEXT("cavity"), ESearchCase::CaseSensitive);
		if (bAlbedo && !bAlbedoSet)
		{
			Out.NumAlbedoMaps = Count;
			bAlbedoSet = true;
		}
	}

	const TArray<TSharedPtr<FJsonValue>>* V0Range = Reader.AsArray(Reader.Member(Model, Path, TEXT("v0_range")), TEXT("model.v0_range"), 2);
	if (!V0Range)
	{
		return false;
	}
	FString V0Strings[2];
	for (int32 Index = 0; Index < V0Range->Num(); ++Index)
	{
		FString Text;
		if (!Reader.String((*V0Range)[Index].Get(), FString::Printf(TEXT("model.v0_range[%d]"), Index), Text))
		{
			return false;
		}
		if (Index < 2)
		{
			V0Strings[Index] = MoveTemp(Text);
		}
	}
	if (!ParseFloatString(V0Strings[0], Out.V0RangeMin) || !ParseFloatString(V0Strings[1], Out.V0RangeMax))
	{
		Reader.Error = FString::Printf(TEXT("model.v0_range [\"%s\", \"%s\"] does not hold two finite numbers in the float range"), *V0Strings[0], *V0Strings[1]);
		return false;
	}

	if (Out.NumCharacters < 0)
	{
		Reader.Error = FString::Printf(TEXT("model.n_characters is %d"), Out.NumCharacters);
		return false;
	}
	if (Out.VUiAxisTransform < 0 || Out.VUiAxisTransform > 3)
	{
		Reader.Error = FString::Printf(TEXT("model.v_ui_axis_transform is %d; it must be 0, 1, 2 or 3"), Out.VUiAxisTransform);
		return false;
	}
	if (Out.NumAlbedoMaps < 1)
	{
		Reader.Error = FString::Printf(TEXT("model.n_textures_of_type_per_chr declares %d albedo maps; the neutral albedo needs at least one"), Out.NumAlbedoMaps);
		return false;
	}
	return true;
}

bool ParseCharacter(FParamsReader& Reader, const FJsonObject& Character, const FString& Path, FCharacterParams& Out)
{
	// The keys and the layout of every color range are checked before any value is read.
	for (const TCHAR* Key : {TEXT("gain_LF"), TEXT("gain_HF"), TEXT("yellowness_LF"), TEXT("redness_HF"), TEXT("saturation_HF"), TEXT("v_ui_chr_0"), TEXT("colour_ranges")})
	{
		if (!Reader.Member(Character, Path, Key))
		{
			return false;
		}
	}
	const FString RangesPath = Path + TEXT(".colour_ranges");
	const FJsonObject* Ranges = Reader.AsObject(Reader.Member(Character, Path, TEXT("colour_ranges")), RangesPath);
	if (!Ranges)
	{
		return false;
	}
	const FJsonValue* LF = Reader.Member(*Ranges, RangesPath, TEXT("LF"));
	const FJsonValue* HFValue = Reader.Member(*Ranges, RangesPath, TEXT("HF"));
	if (!LF || !HFValue)
	{
		return false;
	}
	const FJsonObject* HF = Reader.AsObject(HFValue, RangesPath + TEXT(".HF"));
	if (!HF)
	{
		return false;
	}

	if (!Reader.Piecewise(Character, Path, TEXT("gain_LF"), Out.GainLF)
		|| !Reader.Piecewise(Character, Path, TEXT("gain_HF"), Out.GainHF)
		|| !Reader.Piecewise(Character, Path, TEXT("redness_HF"), Out.RednessHF)
		|| !Reader.Piecewise(Character, Path, TEXT("saturation_HF"), Out.SaturationHF)
		|| !Reader.Piecewise(Character, Path, TEXT("yellowness_LF"), Out.YellownessLF)
		|| !Reader.Float(Reader.Member(Character, Path, TEXT("v_ui_chr_0")), Path + TEXT(".v_ui_chr_0"), Out.VUiChr0)
		|| !Reader.ColorRanges(LF, RangesPath + TEXT(".LF"), Out.LFRanges))
	{
		return false;
	}

	// Keys in byte-wise order: of two keys of one resolution ("4" and "04"), the last one wins.
	Out.HFRanges.Reset();
	for (const TPair<FString, const FJsonValue*>& Member : SortedMembers(*HF))
	{
		const FString& Key = Member.Key;
		const FString KeyPath = FString::Printf(TEXT("%s.HF[\"%s\"]"), *RangesPath, *Key);
		FColorRanges HFRanges;
		if (!Reader.ColorRanges(Member.Value, KeyPath, HFRanges))
		{
			return false;
		}
		int32 Resolution = 0;
		if (!ParseResolutionKey(Key, Resolution))
		{
			Reader.Error = FString::Printf(TEXT("%s: the key is not a resolution"), *KeyPath);
			return false;
		}
		Out.HFRanges.Add(Resolution, HFRanges);
	}
	return true;
}
}

const TCHAR* GetModelFileName(EModelFile File)
{
	switch (File)
	{
	case EModelFile::AlbedoHF: return TEXT("albedo_HF_0.npy");
	case EModelFile::AlbedoLF: return TEXT("albedo_LF_0.npy");
	case EModelFile::AlbedoLFModel: return TEXT("albedo_LF_model.npy");
	case EModelFile::PcaMu: return TEXT("skin_tones_pca_mu.npy");
	case EModelFile::PcaS: return TEXT("skin_tones_pca_S.npy");
	case EModelFile::PcaT: return TEXT("skin_tones_pca_T.npy");
	case EModelFile::V1Ranges: return TEXT("v1_ranges.npy");
	case EModelFile::YellowMask: return TEXT("yellow_mask.npy");
	default: return TEXT("");
	}
}

bool ParseNpy(TArrayView64<const uint8> Bytes, bool bFlattenToColumn, FNpyArrayView& Out, FString& OutError)
{
	using namespace ModelDataPrivate;
	Out = FNpyArrayView();
	const int64 Size = Bytes.Num();
	if (!Bytes.GetData() || Size < NpyPreHeaderSize || FMemory::Memcmp(Bytes.GetData(), "\x93NUMPY", 6) != 0)
	{
		OutError = TEXT("not a NumPy file");
		return false;
	}
	if (Bytes[6] != 1 || Bytes[7] != 0)
	{
		OutError = TEXT("unsupported NumPy file version");
		return false;
	}
	const int64 HeaderLength = static_cast<int64>(Bytes[8]) | (static_cast<int64>(Bytes[9]) << 8);
	if (NpyPreHeaderSize + HeaderLength > Size)
	{
		OutError = TEXT("truncated NumPy header");
		return false;
	}

	FNpyHeader Header;
	FString HeaderError;
	if (!ParseNpyHeader(Bytes.Slice(NpyPreHeaderSize, HeaderLength), Header, HeaderError))
	{
		OutError = TEXT("NumPy header: ") + HeaderError;
		return false;
	}
	if (Header.bFortranOrder)
	{
		OutError = TEXT("Fortran-order NumPy arrays are not supported");
		return false;
	}
	int32 WordSize = 0;
	// NumPy type codes are case-sensitive: "<F4" is no float32.
	const auto IsDescr = [&Header](const TCHAR* Descr)
	{
		return Header.Descr.Equals(Descr, ESearchCase::CaseSensitive);
	};
	if (IsDescr(TEXT("<f4")))
	{
		WordSize = 4;
	}
	else if (IsDescr(TEXT("<u2")))
	{
		WordSize = 2;
	}
	else if (IsDescr(TEXT("|u1")) || IsDescr(TEXT("<u1")))
	{
		WordSize = 1;
	}
	else
	{
		OutError = TEXT("unsupported NumPy element type ") + Header.Descr;
		return false;
	}
	const int32 Rank = Header.Shape.Num();
	if (Rank < 1 || Rank > 3 || (Rank == 3 && !bFlattenToColumn))
	{
		OutError = TEXT("unsupported NumPy array rank");
		return false;
	}
	// Every dimension and every product of dimensions stays within int32.
	int64 Count = 1;
	for (const int64 Dimension : Header.Shape)
	{
		if (Dimension <= 0 || Dimension > MAX_int32 || Count > MAX_int32 / Dimension)
		{
			OutError = TEXT("NumPy data size does not match the shape");
			return false;
		}
		Count *= Dimension;
	}
	int64 Rows = Rank == 3 ? Count : Header.Shape[0];
	int64 Columns = Rank == 2 ? Header.Shape[1] : 1;
	const int64 DataOffset = NpyPreHeaderSize + HeaderLength;
	if (DataOffset + Rows * Columns * WordSize > Size)
	{
		OutError = TEXT("NumPy data size does not match the shape");
		return false;
	}
	if (bFlattenToColumn && Rank == 2)
	{
		Rows *= Columns;
		Columns = 1;
	}

	Out.Data = Bytes.GetData() + DataOffset;
	Out.DataOffset = DataOffset;
	Out.Rows = Rows;
	Out.Columns = Columns;
	Out.WordSize = WordSize;
	Out.Kind = Header.Descr[1] == TEXT('f') ? 'f' : 'u';
	return true;
}

bool ParseModelParams(const FString& JsonText, FModelParams& Out, FString& OutError)
{
	using namespace ModelDataPrivate;
	TRACE_CPUPROFILER_EVENT_SCOPE(TextureSynthesis.LinearModel.ParseModelParams);
	// StoreNumbersAsStrings, so that ConvertNumberLiteral converts each literal itself.
	Out = FModelParams();
	TSharedPtr<FJsonValue> Root;
	const TSharedRef<TJsonReader<TCHAR>> JsonReader = TJsonReaderFactory<TCHAR>::Create(JsonText);
	if (!FJsonSerializer::Deserialize(JsonReader, Root, FJsonSerializer::EFlags::StoreNumbersAsStrings) || !Root.IsValid())
	{
		OutError = FString::Printf(TEXT("invalid JSON: %s"), *JsonReader->GetErrorMessage());
		return false;
	}

	FParamsReader Reader(OutError);
	const FJsonObject* RootObject = Reader.AsObject(Root.Get(), TEXT("the document"));
	if (!RootObject)
	{
		return false;
	}
	const FJsonValue* ModelValue = Reader.Member(*RootObject, TEXT("the document"), TEXT("model"));
	if (!ModelValue)
	{
		return false;
	}
	const FJsonValue* CharactersValue = Reader.Member(*RootObject, TEXT("the document"), TEXT("characters"));
	if (!CharactersValue)
	{
		return false;
	}
	const FJsonObject* Model = Reader.AsObject(ModelValue, TEXT("model"));
	if (!Model || !ParseModel(Reader, *Model, Out))
	{
		return false;
	}
	const FJsonObject* Characters = Reader.AsObject(CharactersValue, TEXT("characters"));
	if (!Characters)
	{
		return false;
	}
	Out.Characters.Reserve(FMath::Min(Out.NumCharacters, Characters->Values.Num()));
	for (int32 Index = 0; Index < Out.NumCharacters; ++Index)
	{
		const FString Key = FString::Printf(TEXT("chr_%04d"), Index + 1);
		const FString Path = TEXT("characters.") + Key;
		const FJsonObject* Character = Reader.AsObject(Reader.Member(*Characters, TEXT("characters"), *Key), Path);
		if (!Character || !ParseCharacter(Reader, *Character, Path, Out.Characters.AddDefaulted_GetRef()))
		{
			return false;
		}
	}

	int32 Dash = INDEX_NONE;
	if (!Out.ModelVersion.FindChar(TEXT('-'), Dash) || Out.ModelVersion.Left(Dash) != RequiredModelVersion)
	{
		OutError = FString::Printf(TEXT("model.ts_version \"%s\" is not \"%s-<suffix>\""), *Out.ModelVersion, RequiredModelVersion);
		return false;
	}
	return true;
}

bool ParseModelParamsFile(TConstArrayView<uint8> FileBytes, FModelParams& Out, FString& OutError)
{
	FString Text;
	FFileHelper::BufferToString(Text, FileBytes.GetData(), FileBytes.Num());
	return ParseModelParams(Text, Out, OutError);
}

namespace ModelDataPrivate
{
double MillisecondsSince(double StartSeconds)
{
	return (FPlatformTime::Seconds() - StartSeconds) * 1000.0;
}

bool LoadModelDataTimed(const IResourceSource& Source, const FString& ModelFolder, FModelData& Out, FString& OutError, FModelLoadTimings& Timings)
{
	// R100-20: no task body blocks; the blocking reads run on this thread or on the source's I/O threads. This thread reads
	// ts_params.json first and launches its parse as a task, then starts the reads of the NumPy files other than
	// albedo_HF_0.npy (StartRead: a folder reads them on the I/O threads; a TS config asset reads their stored bytes here
	// and decompresses them in tasks), and reads albedo_HF_0.npy, the largest file by far, while the other reads and the
	// parse of ts_params.json run. Each NumPy file is parsed (its header only) by a task that the completion of its read
	// releases. The results are checked afterwards in file order, so that the messages are those of a sequential read that
	// stops at the first failure.
	struct FFileResult
	{
		bool bRead = false;
		bool bParsed = false;
		FString Error;
		/** FPlatformTime::Seconds when the read completed, for the files read with StartRead. */
		double ReadEndSeconds = 0.0;
		double ParseMs = 0.0;
	};
	constexpr int32 ParamsIndex = NumModelFiles;
	constexpr int32 HFIndex = static_cast<int32>(EModelFile::AlbedoHF);
	FFileResult Results[NumModelFiles + 1];
	FNpyArrayView Npy[NumModelFiles];
	FModelParams& Params = Out.Params;
	const FString ParamsPath = CombineResourcePath(ModelFolder, ParamsFileName);

	double PhaseStart = FPlatformTime::Seconds();
	const auto EndPhase = [&PhaseStart](double& OutMs)
	{
		const double Now = FPlatformTime::Seconds();
		OutMs = (Now - PhaseStart) * 1000.0;
		PhaseStart = Now;
	};

	// Every task below references these locals; the function waits for all of them, and for every read, before it returns.
	TArray<UE::Tasks::FTask, TInlineAllocator<NumModelFiles + 1>> Tasks;
	TArray<TUniquePtr<IResourceReadRequest>, TInlineAllocator<NumModelFiles>> Requests;

	TArray<uint8> ParamsBytes;
	FFileResult& ParamsResult = Results[ParamsIndex];
	ParamsResult.bRead = Source.Read(ParamsPath, ParamsBytes, ParamsResult.Error);
	EndPhase(Timings.ParamsReadMs);
	if (ParamsResult.bRead)
	{
		Tasks.Add(UE::Tasks::Launch(TEXT("TextureSynthesis.LinearModel.ParseModelParams"), [&ParamsResult, &ParamsBytes, &Params]()
		{
			const double ParseStart = FPlatformTime::Seconds();
			ParamsResult.bParsed = ParseModelParamsFile(ParamsBytes, Params, ParamsResult.Error);
			ParamsResult.ParseMs = MillisecondsSince(ParseStart);
		}));
	}

	const auto ParseFile = [&Out, &Results, &Npy](int32 Index)
	{
		FFileResult& Result = Results[Index];
		if (!Result.bRead)
		{
			return;
		}
		const double ParseStart = FPlatformTime::Seconds();
		const TArray<uint8>& Bytes = Out.Files[Index];
		Result.bParsed = ParseNpy(TArrayView64<const uint8>(Bytes.GetData(), Bytes.Num()), static_cast<EModelFile>(Index) == EModelFile::YellowMask, Npy[Index], Result.Error);
		Result.ParseMs = MillisecondsSince(ParseStart);
	};

	const double ReadsStart = FPlatformTime::Seconds();
	for (int32 Index = 0; Index < NumModelFiles; ++Index)
	{
		if (Index == HFIndex)
		{
			continue;
		}
		// The parse waits for the read as a prerequisite, so that no task waits inside its body.
		UE::Tasks::FTaskEvent ReadDone(TEXT("TextureSynthesis.LinearModel.ModelFileRead"));
		Tasks.Add(UE::Tasks::Launch(TEXT("TextureSynthesis.LinearModel.ParseModelFile"), [&ParseFile, Index]()
		{
			ParseFile(Index);
		}, UE::Tasks::Prerequisites(ReadDone)));
		FFileResult& Result = Results[Index];
		Requests.Add(Source.StartRead(CombineResourcePath(ModelFolder, GetModelFileName(static_cast<EModelFile>(Index))), Out.Files[Index], Result.Error,
			[&Result, ReadDone](bool bRead) mutable
			{
				Result.bRead = bRead;
				Result.ReadEndSeconds = FPlatformTime::Seconds();
				ReadDone.Trigger();
			}));
	}
	EndPhase(Timings.StartReadsMs);

	FFileResult& HFResult = Results[HFIndex];
	HFResult.bRead = Source.Read(CombineResourcePath(ModelFolder, GetModelFileName(EModelFile::AlbedoHF)), Out.Files[HFIndex], HFResult.Error);
	EndPhase(Timings.HFReadMs);
	ParseFile(HFIndex);

	UE::Tasks::Wait(Tasks);
	// Each request waits for its I/O to complete before it releases it and its file handle.
	Requests.Reset();
	EndPhase(Timings.WaitMs);

	Timings.ParamsParseMs = ParamsResult.ParseMs;
	for (int32 Index = 0; Index < NumModelFiles; ++Index)
	{
		Timings.NpyParseMs += Results[Index].ParseMs;
		if (Index != HFIndex)
		{
			Timings.OtherReadsMs = FMath::Max(Timings.OtherReadsMs, (Results[Index].ReadEndSeconds - ReadsStart) * 1000.0);
		}
	}
	const double ChecksStart = PhaseStart;
	ON_SCOPE_EXIT
	{
		Timings.CheckMs = MillisecondsSince(ChecksStart);
	};

	for (int32 FileIndex = 0; FileIndex < NumModelFiles; ++FileIndex)
	{
		const EModelFile File = static_cast<EModelFile>(FileIndex);
		const FFileResult& Result = Results[FileIndex];
		if (!Result.bRead)
		{
			OutError = FString::Printf(TEXT("Cannot read the linear model file %s: %s"), *Source.DescribeFile(CombineResourcePath(ModelFolder, GetModelFileName(File))), *Result.Error);
			return false;
		}
		if (!Result.bParsed)
		{
			OutError = FString::Printf(TEXT("Invalid linear model file: %s: %s"), GetModelFileName(File), *Result.Error);
			return false;
		}
	}
	FString ArraysError;
	if (!CheckArrays(Npy, ArraysError))
	{
		OutError = FString::Printf(TEXT("Invalid linear model: %s"), *ArraysError);
		return false;
	}
	for (int32 FileIndex = 0; FileIndex < NumModelFiles; ++FileIndex)
	{
		AlignArrayData(Out.Files[FileIndex], Npy[FileIndex]);
		if (Npy[FileIndex].Kind == 'f' && !AreAllFinite(MakeView<float>(Npy[FileIndex])))
		{
			OutError = FString::Printf(TEXT("Invalid linear model: %s holds a value that is not finite"), GetModelFileName(static_cast<EModelFile>(FileIndex)));
			return false;
		}
	}

	const FNpyArrayView& HF = Npy[static_cast<int32>(EModelFile::AlbedoHF)];
	const FNpyArrayView& LF = Npy[static_cast<int32>(EModelFile::AlbedoLF)];
	FModelArrays& Arrays = Out.Arrays;
	Arrays.NumCharacters = static_cast<int32>(HF.Rows);
	Arrays.Resolution = SquareSideOfRgbValues(HF.Columns);
	Arrays.ResolutionLF = SquareSideOfRgbValues(LF.Columns);
	Arrays.NumV1Ranges = static_cast<int32>(Npy[static_cast<int32>(EModelFile::V1Ranges)].Rows);
	Arrays.AlbedoHF = MakeView<uint8>(HF);
	Arrays.AlbedoLF = MakeView<uint16>(LF);
	Arrays.AlbedoLFModel = MakeView<float>(Npy[static_cast<int32>(EModelFile::AlbedoLFModel)]);
	Arrays.YellowMask = MakeView<float>(Npy[static_cast<int32>(EModelFile::YellowMask)]);
	Arrays.V1Ranges = MakeView<float>(Npy[static_cast<int32>(EModelFile::V1Ranges)]);
	float Mu[3];
	FMemory::Memcpy(Mu, Npy[static_cast<int32>(EModelFile::PcaMu)].Data, sizeof(Mu));
	Arrays.PcaMu = FVector3f(Mu[0], Mu[1], Mu[2]);
	FMemory::Memcpy(Arrays.PcaT, Npy[static_cast<int32>(EModelFile::PcaT)].Data, sizeof(Arrays.PcaT));
	FMemory::Memcpy(Arrays.PcaS, Npy[static_cast<int32>(EModelFile::PcaS)].Data, sizeof(Arrays.PcaS));

	auto ParamsFailure = [&OutError, &Source, &ParamsPath, &Params](const FString& Reason)
	{
		OutError = FString::Printf(TEXT("Could not load the linear model parameters %s: %s (model version %s, required %s)"),
			*Source.DescribeFile(ParamsPath), *Reason, *Params.ModelVersion, RequiredModelVersion);
		return false;
	};
	if (!Results[ParamsIndex].bParsed)
	{
		return ParamsFailure(Results[ParamsIndex].Error);
	}
	if (Params.ResolutionLF != Arrays.ResolutionLF)
	{
		return ParamsFailure(FString::Printf(TEXT("model.resolution_LF %d does not match the LF arrays of %d x %d"), Params.ResolutionLF, Arrays.ResolutionLF, Arrays.ResolutionLF));
	}
	if (Params.NumCharacters != Arrays.NumCharacters)
	{
		OutError = FString::Printf(TEXT("ts_params.json lists %d characters, the model arrays hold %d"), Params.NumCharacters, Arrays.NumCharacters);
		return false;
	}
	for (int32 Index = 0; Index < Params.Characters.Num(); ++Index)
	{
		if (!Params.Characters[Index].HFRanges.Contains(Arrays.Resolution))
		{
			return ParamsFailure(FString::Printf(TEXT("characters.chr_%04d.colour_ranges.HF has no entry \"%d\" for the model resolution"), Index + 1, Arrays.Resolution));
		}
	}
	return true;
}
}

bool LoadModelData(const IResourceSource& Source, const FString& ModelFolder, FModelData& Out, FString& OutError, FModelLoadTimings* OutTimings)
{
	using namespace ModelDataPrivate;
	TRACE_CPUPROFILER_EVENT_SCOPE(TextureSynthesis.LinearModel.LoadModelData);
	const double Start = FPlatformTime::Seconds();
	FModelLoadTimings Timings;
	const bool bLoaded = LoadModelDataTimed(Source, ModelFolder, Out, OutError, Timings);
	Timings.TotalMs = MillisecondsSince(Start);
	UE_LOGF(LogTextureSynthesisCore, Verbose,
		"LoadModelData %ls %ls in %.2f ms: ts_params.json read %.2f ms, parse %.2f ms (task); NumPy reads started in %.2f ms, albedo_HF_0.npy read %.2f ms, other reads %.2f ms (overlapped), NumPy parses %.3f ms; wait %.2f ms, checks %.2f ms",
		*Source.DescribeFile(ModelFolder), bLoaded ? TEXT("loaded") : TEXT("failed"), Timings.TotalMs, Timings.ParamsReadMs, Timings.ParamsParseMs,
		Timings.StartReadsMs, Timings.HFReadMs, Timings.OtherReadsMs, Timings.NpyParseMs, Timings.WaitMs, Timings.CheckMs);
	if (OutTimings)
	{
		*OutTimings = Timings;
	}
	return bLoaded;
}

int64 FModelData::GetAllocatedSize() const
{
	int64 Bytes = 0;
	for (const TArray<uint8>& File : Files)
	{
		Bytes += File.GetAllocatedSize();
	}
	return Bytes;
}
}
