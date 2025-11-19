// Copyright Epic Games, Inc. All Rights Reserved.

#include "ElectraDecodersUtils.h"
#include "Utilities/UtilitiesMP4.h"
#include "Utils/Google/ElectraUtilsVPxVideo.h"


namespace ElectraDecodersUtil
{

namespace
{
	inline void LexFromStringHex(int32& OutValue, const TCHAR* Buffer)
	{
		OutValue = FCString::Strtoi(Buffer, nullptr, 16);
	}

	inline void LexFromStringHexU64(uint64& OutValue, const TCHAR* Buffer)
	{
		OutValue = FCString::Strtoui64(Buffer, nullptr, 16);
	}

}



bool ParseMimeTypeWithCodec(FMimeTypeVideoCodecInfo& OutInfo, const FString& InMimeType)
{
	return false;
}

bool ParseMimeTypeWithCodec(FMimeTypeAudioCodecInfo& OutInfo, const FString& InMimeType)
{
	return false;
}

bool ParseCodecMP4A(FMimeTypeAudioCodecInfo& OutInfo, const FString& InCodecFormat)
{
	if (!InCodecFormat.StartsWith("mp4a"))
	{
		return false;
	}
	OutInfo.Codec = TEXT("mp4a");
	OutInfo.Codec4CC = Make4CC('m','p','4','a');
	// Object and profile follow?
	if (InCodecFormat.Len() > 6 && InCodecFormat[4] == TCHAR('.'))
	{
		// mp4a.xx.d is recognized.
		FString OT, Profile;
		int32 DotPos = InCodecFormat.Find(TEXT("."), ESearchCase::CaseSensitive, ESearchDir::FromStart, 5);
		OT = InCodecFormat.Mid(5, DotPos != INDEX_NONE ? DotPos - 5 : DotPos);
		Profile = InCodecFormat.Mid(DotPos != INDEX_NONE ? DotPos + 1 : DotPos);
		OutInfo.ObjectType = FCString::Strtoi(*OT, nullptr, 16);
		int32 ProfileValue = 0;
		LexFromString(ProfileValue, *Profile);
		OutInfo.Profile = ProfileValue;
	}
	return true;
}

bool ParseCodecH264(FMimeTypeVideoCodecInfo& OutInfo, const FString& InCodecFormat)
{
	if (InCodecFormat.StartsWith("avc"))
	{
		// avc1 and avc3 (inband SPS/PPS) are recognized.
		if (InCodecFormat.Len() > 3)
		{
			// avc1 or avc3 only!
			if (InCodecFormat[3] != TCHAR('1') && InCodecFormat[3] != TCHAR('3'))
			{
				return false;
			}
			OutInfo.Codec = TEXT("avc");
			OutInfo.Codec4CC = InCodecFormat[3] == TCHAR('1') ? Make4CC('a','v','c','1') : Make4CC('a','v','c','3');

			// Profile and level follow?
			if (InCodecFormat.Len() > 5 && InCodecFormat[4] == TCHAR('.'))
			{
				int32 DotPos;
				InCodecFormat.FindLastChar(TCHAR('.'), DotPos);
				FString Temp;
				int32 TempValue;
				// We recognize the expected format avcC.xxyyzz and for legacy reasons also avcC.xxx.zz
				if (InCodecFormat.Len() == 11 && DotPos == 4)
				{
					Temp = InCodecFormat.Mid(5, 2);
					LexFromStringHex(TempValue, *Temp);
					OutInfo.Profile = TempValue;
					Temp = InCodecFormat.Mid(7, 2);
					LexFromStringHex(TempValue, *Temp);
					OutInfo.Constraints = TempValue;
					Temp = InCodecFormat.Mid(9, 2);
					LexFromStringHex(TempValue, *Temp);
					OutInfo.Level = TempValue;
				}
				else if (DotPos != INDEX_NONE)
				{
					Temp = InCodecFormat.Mid(5, DotPos-5);
					LexFromString(TempValue, *Temp);
					OutInfo.Profile = TempValue;
					Temp = InCodecFormat.Mid(DotPos+1);
					LexFromString(TempValue, *Temp);
					OutInfo.Level = TempValue;
				}
				else
				{
					return false;
				}
			}
			return true;
		}
	}
	return false;
}

bool ParseCodecH265(FMimeTypeVideoCodecInfo& OutInfo, const FString& InCodecFormat)
{
	if (InCodecFormat.StartsWith("hvc1") || InCodecFormat.StartsWith("hev1"))
	{
		// hvc1 and hev1 (inband VPS/SPS/PPS) are recognized.
		if (InCodecFormat.Len() > 4)
		{
			OutInfo.Codec = TEXT("hevc");
			OutInfo.Codec4CC = InCodecFormat.StartsWith("hvc1") ? Make4CC('h','v','c','1') : Make4CC('h','e','v','1');

			FString oti = InCodecFormat;
			FString Temp;
			int32 DotPos;
			if (oti.FindChar(TCHAR('.'), DotPos))
			{
				int32 general_profile_space = 0;
				int32 general_tier_flag = 0;
				int32 general_profile_idc = 0;
				int32 general_level_idc = 0;
				uint32 general_profile_compatibility_flag = 0;
				uint64 contraint_flags = 0;
				oti.RightChopInline(DotPos + 1);
				// optional general_profile_space
				if (oti[0] == TCHAR('A') || oti[0] == TCHAR('B') || oti[0] == TCHAR('C'))
				{
					general_profile_space = oti[0] - TCHAR('A') + 1;
					oti.RightChopInline(1);
				}
				else if (oti[0] == TCHAR('a') || oti[0] == TCHAR('b') || oti[0] == TCHAR('c'))
				{
					general_profile_space = oti[0] - TCHAR('a') + 1;
					oti.RightChopInline(1);
				}
				// general_profile_idc
				if (oti.FindChar(TCHAR('.'), DotPos))
				{
					Temp = oti.Left(DotPos);
					oti.RightChopInline(DotPos + 1);
					LexFromString(general_profile_idc, *Temp);
				}
				// general_profile_compatibility_flags
				if (oti.FindChar(TCHAR('.'), DotPos))
				{
					Temp = oti.Left(DotPos);
					oti.RightChopInline(DotPos + 1);
					LexFromString(general_profile_compatibility_flag, *Temp);
				}
				// general_tier_flag
				if (oti[0] != TCHAR('L') && oti[0] != TCHAR('H') && oti[0] != TCHAR('l') && oti[0] != TCHAR('h'))
				{
					return false;
				}
				else if (oti[0] == TCHAR('H') || oti[0] == TCHAR('h'))
				{
					general_tier_flag = 1;
				}
				oti.RightChopInline(1);
				// constraint_flags
				FString ConstraintFlags;
				if (oti.FindChar(TCHAR('.'), DotPos))
				{
					ConstraintFlags = oti.Mid(DotPos + 1);
					oti.LeftInline(DotPos);
					ConstraintFlags.ReplaceInline(TEXT("."), TEXT(""));
					ConstraintFlags += TEXT("000000000000");
					ConstraintFlags.LeftInline(12);
					LexFromStringHexU64(contraint_flags, *ConstraintFlags);
				}
				// general_level_idc
				LexFromString(general_level_idc, *oti);

				OutInfo.Profile = general_profile_idc;
				OutInfo.Level = general_level_idc;
				OutInfo.ProfileSpace = general_profile_space;
				OutInfo.CompatibilityFlags = BitReverse32(general_profile_compatibility_flag);
				OutInfo.Tier = general_tier_flag;
				OutInfo.Constraints = contraint_flags;
				return true;
			}
		}
	}
	return false;
}

bool ParseCodecVP8(FMimeTypeVideoCodecInfo& OutInfo, const FString& InCodecFormat, const TArray<uint8>& InvpcCBox)
{
	if (InCodecFormat.StartsWith("vp08") || InCodecFormat.StartsWith("vp8"))
	{
		FString oti = InCodecFormat;
		OutInfo.Codec = TEXT("vp8");
		OutInfo.Codec4CC = Make4CC('v','p','0','8');
		if (!InvpcCBox.IsEmpty())
		{
			// Enough data to represent the `vpcC` box, and is it of version 1?
			if (InvpcCBox.Num() < 12 || InvpcCBox[0] != 1)
			{
				return false;
			}
			ElectraDecodersUtil::VPxVideo::FVPCodecConfigurationRecord dcr;
			if (dcr.Parse(8, MakeConstArrayView<const uint8>(InvpcCBox.GetData() + 4, InvpcCBox.Num() - 4)))
			{
				OutInfo.Profile = dcr.GetProfile();
				OutInfo.Level = dcr.GetLevel();
				OutInfo.NumBitsLuma = dcr.GetBitDepth();
				OutInfo.Extras.Emplace<VPxVideo::FVPCodecConfigurationRecord::FColorInfo>(dcr.GetColorInfo());
				return true;
			}
			return false;
		}
		if (oti.Len() > 4)
		{
			FString Temp;
			int32 DotPos;
			if (oti.FindChar(TCHAR('.'), DotPos))
			{
				int32 Components[8] {0}, NumComponents=0;
				oti.RightChopInline(DotPos + 1);
				while(oti.Len() && NumComponents<UE_ARRAY_COUNT(Components))
				{
					if (oti.FindChar(TCHAR('.'), DotPos))
					{
						Temp = oti.Left(DotPos);
						oti.RightChopInline(DotPos + 1);
						LexFromString(Components[NumComponents++], *Temp);
					}
					else
					{
						LexFromString(Components[NumComponents++], *oti);
						break;
					}
				}
				OutInfo.Profile = Components[0];
				OutInfo.Level = Components[1];
				OutInfo.NumBitsLuma = Components[2];
				OutInfo.Extras.Emplace<VPxVideo::FVPCodecConfigurationRecord::FColorInfo>(VPxVideo::FVPCodecConfigurationRecord::FColorInfo());
				return true;
			}
		}
	}
	return false;
}

bool ParseCodecVP9(FMimeTypeVideoCodecInfo& OutInfo, const FString& InCodecFormat, const TArray<uint8>& InvpcCBox)
{
	if (InCodecFormat.StartsWith("vp09") || InCodecFormat.StartsWith("vp9"))
	{
		auto BuildRFC6381 = [&]() -> FString
		{
			VPxVideo::FVPCodecConfigurationRecord::FColorInfo& Col = OutInfo.Extras.Get<VPxVideo::FVPCodecConfigurationRecord::FColorInfo>();
			FString rfc(FString::Printf(TEXT("vp09.%02d.%02d.%02d.%02d.%02d.%02d.%02d.%02d"), OutInfo.Profile, OutInfo.Level, OutInfo.NumBitsLuma,
				Col.chromaSubsampling, Col.colourPrimaries, Col.transferCharacteristics, Col.matrixCoefficients, Col.videoFullRangeFlag));
			if (rfc.EndsWith(TEXT(".01.01.01.01.00")))
			{
				rfc.LeftChopInline(15);
			}
			return rfc;
		};

		FString oti = InCodecFormat;
		OutInfo.Codec = TEXT("vp9");
		OutInfo.Codec4CC = Make4CC('v','p','0','9');
		if (!InvpcCBox.IsEmpty())
		{
			// Enough data to represent the `vpcC` box, and is it of version 1?
			if (InvpcCBox.Num() < 12 || InvpcCBox[0] != 1)
			{
				return false;
			}
			ElectraDecodersUtil::VPxVideo::FVPCodecConfigurationRecord dcr;
			if (dcr.Parse(9, MakeConstArrayView<const uint8>(InvpcCBox.GetData() + 4, InvpcCBox.Num() - 4)))
			{
				OutInfo.Profile = dcr.GetProfile();
				OutInfo.Level = dcr.GetLevel();
				OutInfo.NumBitsLuma = dcr.GetBitDepth();
				OutInfo.Extras.Emplace<VPxVideo::FVPCodecConfigurationRecord::FColorInfo>(dcr.GetColorInfo());
				OutInfo.RFC6381 = BuildRFC6381();
				return true;
			}
			return false;
		}
		if (oti.Len() > 4)
		{
			FString Temp;
			int32 DotPos;
			if (oti.FindChar(TCHAR('.'), DotPos))
			{
				int32 Components[8] {0}, NumComponents=0;
				oti.RightChopInline(DotPos + 1);
				while(oti.Len() && NumComponents<UE_ARRAY_COUNT(Components))
				{
					if (oti.FindChar(TCHAR('.'), DotPos))
					{
						Temp = oti.Left(DotPos);
						oti.RightChopInline(DotPos + 1);
						LexFromString(Components[NumComponents++], *Temp);
					}
					else
					{
						LexFromString(Components[NumComponents++], *oti);
						break;
					}
				}
				OutInfo.Profile = Components[0];
				OutInfo.Level = Components[1];
				OutInfo.NumBitsLuma = Components[2];
				OutInfo.Extras.Emplace<VPxVideo::FVPCodecConfigurationRecord::FColorInfo>(VPxVideo::FVPCodecConfigurationRecord::FColorInfo());
				if (NumComponents > 3)
				{
					VPxVideo::FVPCodecConfigurationRecord::FColorInfo& ci = OutInfo.Extras.Get<VPxVideo::FVPCodecConfigurationRecord::FColorInfo>();
					ci.chromaSubsampling = (uint8) Components[3];
					ci.colourPrimaries = (uint8) Components[4];
					ci.transferCharacteristics  = (uint8) Components[5];
					ci.matrixCoefficients = (uint8) Components[6];
					ci.videoFullRangeFlag = (uint8) Components[7];
				}
				OutInfo.RFC6381 = BuildRFC6381();
				return true;
			}
		}
	}
	return false;
}

bool ParseCodecAV1(FMimeTypeVideoCodecInfo& OutInfo, const FString& InCodecFormat, const TArray<uint8>& Inav1CBox, const TArray<uint8>& IncolrBox)
{
	if (InCodecFormat.StartsWith("av01"))
	{
		auto BuildRFC6381 = [&]() -> FString
		{
			AV1Video::FAV1CodecConfigurationRecord::FColorInfo& Col = OutInfo.Extras.Get<AV1Video::FAV1CodecConfigurationRecord::FColorInfo>();
			FString rfc(FString::Printf(TEXT("av01.%d.%02d%c.%02d.%d.%d%d%d.%02d.%02d.%02d.%d"), OutInfo.Profile, OutInfo.Level, OutInfo.Tier?TCHAR('H'):TCHAR('M'), OutInfo.NumBitsLuma,
				Col.monochrome, Col.chromaSubsamplingX, Col.chromaSubsamplingY, Col.chromaSamplingPosition,	Col.colorPrimaries, Col.transferCharacteristics, Col.matrixCoefficients, Col.videoFullRangeFlag));
			if (rfc.EndsWith(TEXT(".0.110.01.01.01.0")))
			{
				rfc.LeftChopInline(17);
			}
			return rfc;
		};

		FString oti = InCodecFormat;
		OutInfo.Codec = TEXT("av1");
		OutInfo.Codec4CC = Make4CC('a','v','0','1');
		if (!Inav1CBox.IsEmpty())
		{
			// Enough data to represent the `av1C` box, and is it of version 1?
			if (Inav1CBox.Num() < 4 || Inav1CBox[0] != 0x81)
			{
				return false;
			}

			ElectraDecodersUtil::AV1Video::FAV1CodecConfigurationRecord dcr;
			if (!dcr.Parse(MakeConstArrayView<const uint8>(Inav1CBox.GetData(), Inav1CBox.Num())))
			{
				return false;
			}
			OutInfo.Profile = dcr.GetProfile();
			OutInfo.Level = dcr.GetLevel();
			OutInfo.Tier = dcr.GetTier();
			OutInfo.NumBitsLuma = dcr.GetBitDepth();
			OutInfo.Extras.Emplace<AV1Video::FAV1CodecConfigurationRecord::FColorInfo>(dcr.GetColorInfo());
			// Is a 'colr' box provided? And does it contain the mandated 'nclx' box?
			Electra::UtilitiesMP4::FMP4AtomReader boxReader(IncolrBox);
			uint32 Type;
			if (boxReader.Read(Type) && Type == Electra::UtilitiesMP4::MakeBoxAtom('n','c','l','x'))
			{
				uint16 colour_primaries, transfer_characteristics, matrix_coeffs;
				uint8 video_full_range_flag = 0;
				if (boxReader.Read(colour_primaries) && boxReader.Read(transfer_characteristics) && boxReader.Read(matrix_coeffs) && boxReader.Read(video_full_range_flag))
				{
					AV1Video::FAV1CodecConfigurationRecord::FColorInfo& ci = OutInfo.Extras.Get<AV1Video::FAV1CodecConfigurationRecord::FColorInfo>();
					ci.colorPrimaries = colour_primaries;
					ci.transferCharacteristics = transfer_characteristics;
					ci.matrixCoefficients = matrix_coeffs;
					ci.videoFullRangeFlag = video_full_range_flag;
				}
			}
			OutInfo.RFC6381 = BuildRFC6381();
			return true;
		}
		if (oti.Len() > 4)
		{
			TArray<FString> Parts;
			InCodecFormat.ParseIntoArray(Parts, TEXT("."), false);
			// Profile, level, tier and bitdepth are required.
			if (Parts.Num() >= 4)
			{
				OutInfo.Extras.Emplace<AV1Video::FAV1CodecConfigurationRecord::FColorInfo>(AV1Video::FAV1CodecConfigurationRecord::FColorInfo());
				AV1Video::FAV1CodecConfigurationRecord::FColorInfo& ci = OutInfo.Extras.Get<AV1Video::FAV1CodecConfigurationRecord::FColorInfo>();
				for(int32 i=1; i<Parts.Num(); ++i)
				{
					switch(i)
					{
						case 1:
						{
							// Profile. Has to be a single digit.
							if (Parts[i].Len() > 1)
							{
								return false;
							}
							LexFromString(OutInfo.Profile, *Parts[i]);
							break;
						}
						case 2:
						{
							// Level and tier. Needs to be 2 digits and an 'M' or 'H'.
							if (Parts[i].Len() != 3 || (Parts[i][2]!=TCHAR('M') && Parts[i][2]!=TCHAR('m') && Parts[i][2]!=TCHAR('H') && Parts[i][2]!=TCHAR('h')))
							{
								return false;
							}
							OutInfo.Tier = Parts[i][2]==TCHAR('H') || Parts[i][2]==TCHAR('h') ? 1 : 0;
							Parts[i].LeftChopInline(1);
							LexFromString(OutInfo.Level, *Parts[i]);
							break;
						}
						case 3:
						{
							// Bitdepth, 2 digits
							if (Parts[i].Len() != 2)
							{
								return false;
							}
							LexFromString(OutInfo.NumBitsLuma, *Parts[i]);
							break;
						}
						/*
							From this point on missing or malformed components are not critical. As per the standard:
								"If any character that is not '.', digits, part of the AV1 4CC, or a tier value is encountered,
								the string SHALL be interpreted ignoring all the characters starting from that character."
						*/
						case 4:
						{
							// Monochrome, 1 digit
							if (Parts[i].Len() != 1)
							{
								return true;
							}
							LexFromString(ci.monochrome, *Parts[i]);
							break;
						}
						case 5:
						{
							// Chroma subsampling, 3 digits
							if (Parts[i].Len() != 3)
							{
								return true;
							}
							if (FChar::IsDigit(Parts[i][0])) ci.chromaSubsamplingX = Parts[i][0]-TCHAR('0'); else return true;
							if (FChar::IsDigit(Parts[i][1])) ci.chromaSubsamplingY = Parts[i][1]-TCHAR('0'); else return true;
							if (FChar::IsDigit(Parts[i][2])) ci.chromaSamplingPosition = Parts[i][2]-TCHAR('0'); else return true;
							break;
						}
						case 6:
						{
							// colorPrimaries.
							if (Parts[i].Len() != 2)
							{
								return false;
							}
							LexFromString(ci.colorPrimaries, *Parts[i]);
							break;
						}
						case 7:
						{
							// transferCharacteristics.
							if (Parts[i].Len() != 2)
							{
								return false;
							}
							LexFromString(ci.transferCharacteristics, *Parts[i]);
							break;
						}
						case 8:
						{
							// matrixCoefficients.
							if (Parts[i].Len() != 2)
							{
								return false;
							}
							LexFromString(ci.matrixCoefficients, *Parts[i]);
							break;
						}
						case 9:
						{
							// videoFullRangeFlag.
							if (Parts[i].Len() != 1)
							{
								return false;
							}
							LexFromString(ci.videoFullRangeFlag, *Parts[i]);
							break;
						}
						default:
						{
							break;
						}
					}
				}
				OutInfo.RFC6381 = BuildRFC6381();
				return true;
			}
		}
	}
	return false;
}


int64 GetVariantValueSafeI64(const TMap<FString, FVariant>& InFromMap, const FString& InName, int64 InDefaultValue)
{
	int64 V = InDefaultValue;
	const FVariant* Var = InFromMap.Find(InName);
	if (Var)
	{
		if (Var->GetType() == EVariantTypes::Int32)
		{
			V = Var->GetValue<int32>();
		}
		else if (Var->GetType() == EVariantTypes::Int64)
		{
			V = Var->GetValue<int64>();
		}
		else if (Var->GetType() == EVariantTypes::UInt64)
		{
			V = (int64) Var->GetValue<uint64>();
		}
		else if (Var->GetType() == EVariantTypes::UInt32)
		{
			V = (int64) Var->GetValue<uint32>();
		}
		else if (Var->GetType() == EVariantTypes::Int16)
		{
			V = Var->GetValue<int16>();
		}
		else if (Var->GetType() == EVariantTypes::Int8)
		{
			V = Var->GetValue<int8>();
		}
		else if (Var->GetType() == EVariantTypes::UInt16)
		{
			V = Var->GetValue<uint16>();
		}
		else if (Var->GetType() == EVariantTypes::UInt8)
		{
			V = Var->GetValue<uint8>();
		}
		else if (Var->GetType() == EVariantTypes::Float)
		{
			V = (int64) Var->GetValue<float>();
		}
		else if (Var->GetType() == EVariantTypes::Double)
		{
			V = (int64) Var->GetValue<double>();
		}
		else if (Var->GetType() == EVariantTypes::Bool)
		{
			V = Var->GetValue<bool>() ? 1 : 0;
		}
	}
	return V;
}


uint64 GetVariantValueSafeU64(const TMap<FString, FVariant>& InFromMap, const FString& InName, uint64 InDefaultValue)
{
	uint64 V = InDefaultValue;
	const FVariant* Var = InFromMap.Find(InName);
	if (Var)
	{
		if (Var->GetType() == EVariantTypes::Int32)
		{
			V = Var->GetValue<int32>();
		}
		else if (Var->GetType() == EVariantTypes::Int64)
		{
			V = (uint64) Var->GetValue<int64>();
		}
		else if (Var->GetType() == EVariantTypes::UInt64)
		{
			V = Var->GetValue<uint64>();
		}
		else if (Var->GetType() == EVariantTypes::UInt32)
		{
			V = Var->GetValue<uint32>();
		}
		else if (Var->GetType() == EVariantTypes::Int16)
		{
			V = Var->GetValue<int16>();
		}
		else if (Var->GetType() == EVariantTypes::Int8)
		{
			V = Var->GetValue<int8>();
		}
		else if (Var->GetType() == EVariantTypes::UInt16)
		{
			V = Var->GetValue<uint16>();
		}
		else if (Var->GetType() == EVariantTypes::UInt8)
		{
			V = Var->GetValue<uint8>();
		}
		else if (Var->GetType() == EVariantTypes::Float)
		{
			V = (uint64) Var->GetValue<float>();
		}
		else if (Var->GetType() == EVariantTypes::Double)
		{
			V = (uint64) Var->GetValue<double>();
		}
		else if (Var->GetType() == EVariantTypes::Bool)
		{
			V = Var->GetValue<bool>() ? 1 : 0;
		}
	}
	return V;
}


double GetVariantValueSafeDouble(const TMap<FString, FVariant>& InFromMap, const FString& InName, double InDefaultValue)
{
	double V = InDefaultValue;
	const FVariant* Var = InFromMap.Find(InName);
	if (Var)
	{
		if (Var->GetType() == EVariantTypes::Int32)
		{
			V = (double) Var->GetValue<int32>();
		}
		else if (Var->GetType() == EVariantTypes::Int64)
		{
			V = (double) Var->GetValue<int64>();
		}
		else if (Var->GetType() == EVariantTypes::UInt32)
		{
			V = (double) Var->GetValue<uint32>();
		}
		else if (Var->GetType() == EVariantTypes::Int16)
		{
			V = (double) Var->GetValue<int16>();
		}
		else if (Var->GetType() == EVariantTypes::Int8)
		{
			V = (double) Var->GetValue<int8>();
		}
		else if (Var->GetType() == EVariantTypes::UInt16)
		{
			V = (double) Var->GetValue<uint16>();
		}
		else if (Var->GetType() == EVariantTypes::UInt8)
		{
			V = (double) Var->GetValue<uint8>();
		}
		else if (Var->GetType() == EVariantTypes::Float)
		{
			V = (double) Var->GetValue<float>();
		}
		else if (Var->GetType() == EVariantTypes::Double)
		{
			V = (double) Var->GetValue<double>();
		}
		else if (Var->GetType() == EVariantTypes::Bool)
		{
			V = Var->GetValue<bool>() ? 1.0 : 0.0;
		}
	}
	return V;
}

TArray<uint8> GetVariantValueUInt8Array(const TMap<FString, FVariant>& InFromMap, const FString& InName)
{
	const FVariant* Var = InFromMap.Find(InName);
	if (Var)
	{
		if (Var->GetType() == EVariantTypes::ByteArray)
		{
			return Var->GetValue<TArray<uint8>>();
		}
	}
	return TArray<uint8>();
}

FString GetVariantValueFString(const TMap<FString, FVariant>& InFromMap, const FString& InName)
{
	const FVariant* Var = InFromMap.Find(InName);
	if (Var)
	{
		if (Var->GetType() == EVariantTypes::String)
		{
			return Var->GetValue<FString>();
		}
	}
	return FString();
}

}
