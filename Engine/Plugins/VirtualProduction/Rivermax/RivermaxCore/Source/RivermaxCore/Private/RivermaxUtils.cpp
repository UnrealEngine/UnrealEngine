// Copyright Epic Games, Inc. All Rights Reserved.

#include "RivermaxUtils.h"

#include "HAL/IConsoleManager.h"
#include "RivermaxLog.h"
#include "RivermaxTypes.h"
#include "RTPHeader.h"

namespace UE::RivermaxCore::Private::Utils
{
	uint32 TimestampToFrameNumber(uint32 Timestamp, const FFrameRate& FrameRate)
	{
		using namespace UE::RivermaxCore::Private::Utils;
		const double MediaFrameTime = Timestamp / MediaClockSampleRate;
		const uint32 FrameNumber = FMath::RoundToInt(MediaFrameTime * FrameRate.AsDecimal());
		return FrameNumber;
	}

	/** Returns a mediaclock timestamp, for rtp, based on a clock time */
	uint32 GetTimestampFromTime(uint64 InTimeNanosec, double InMediaClockRate)
	{
		// RTP timestamp is 32 bits and based on media clock (usually 90kHz).
		// Conversion based on rivermax samples

		const uint64 Nanoscale = 1E9;
		const uint64 Seconds = InTimeNanosec / Nanoscale;
		const uint64 Nanoseconds = InTimeNanosec % Nanoscale;
		const uint64 MediaFrameNumber = Seconds * InMediaClockRate;
		const uint64 MediaSubFrameNumber = Nanoseconds * InMediaClockRate / Nanoscale;
		const double Mask = 0x100000000;
		const double MediaTime = FMath::Fmod(MediaFrameNumber, Mask);
		const double MediaSubTime = FMath::Fmod(MediaSubFrameNumber, Mask);
		return MediaTime + MediaSubTime;
	}

	FTimecode GetTimecodeFromTime(uint64 InTimeNanosec, double InMediaClockRate, const FFrameRate& FrameRate)
	{
		FTimespan Timespan = FTimespan(InTimeNanosec / ETimespan::NanosecondsPerTick);

		// This should come from timecode provider or media profile.
		constexpr int32 DaylightSavingTimeHourOffset = 0; 
		constexpr int32 UTCSecondsOffset = 37;

		// Adjust for daylight saving that might be required. 
		Timespan -= FTimespan(DaylightSavingTimeHourOffset, 0, 0);

		// Convert from TAI PTP Time to UTC
		Timespan -= FTimespan(0, 0, UTCSecondsOffset);

		constexpr bool bRollOver = true;

		return FTimecode::FromTimespan(Timespan, FrameRate, bRollOver);
	}


	TArray<uint16> TimecodeToAtcUDW10(const FTimecode& InTimecode, const FFrameRate& Rate)
	{
		// UDW1-8 - Timecode.
		// UDW9-16 - Control, user bits.

		auto ToBCD = [](uint8 Value) -> uint8
		{
			return uint8(((Value / 10) << 4) | (Value % 10));
		};

		uint8 BCDFrames  = ToBCD(uint8(InTimecode.Frames));
		uint8 BCDSeconds = ToBCD(uint8(InTimecode.Seconds));
		uint8 BCDMinutes = ToBCD(uint8(InTimecode.Minutes));
		uint8 BCDHours   = ToBCD(uint8(InTimecode.Hours));

		// Each data word follows the same format: 
		// 
		// b0–b2 = 0
		// b3 = DistributedBinaryBits (DBB) flag bit (may carry control info)
		// b4–b7 = payload nibble
		// b8 = parity
		// b9 = inverse of b8
		// DistributedBinaryBits is currently unused. It is used for fractional FPS (Drop-Frame Timecode (DF)) and 
		// Color-Frame Flag (CF) 
		//
		//* UDW1 : Frames units(BCD 0–9)     DBB unused(0)
		//* UDW2 : Frames tens(BCD 0–2)      DBB = Drop - Frame flag(1 = DF, 0 = NDF)
		//* UDW3 : Seconds units(BCD 0–9)    DBB unused(0)
		//* UDW4 : Seconds tens(BCD 0–5)     DBB = Color - Frame flag(1 = CF aligned)
		//* UDW5 : Minutes units(BCD 0–9)    DBB unused(0)
		//* UDW6 : Minutes tens(BCD 0–5)     DBB = Binary Group 1 user bit
		//* UDW7 : Hours units(BCD 0–9)      DBB unused(0)
		//* UDW8 : Hours tens(BCD 0–2)       DBB = Binary Group 2 user bit
		//
		auto MakeUDW10 = [](uint8 Nibble, bool DistributedBinaryBits = false) -> uint16
		{
			const uint16 Low8 = uint16(((Nibble & 0xF) << 4) | (DistributedBinaryBits ? 0x8 : 0x0));
			const uint16 ParityEvenBit = (FMath::CountBits(static_cast<uint32>(Low8)) & 1) ? 1u : 0u;
			const uint16 Bit9 = (~ParityEvenBit) & 0x1;
			return static_cast<uint16>(Low8 | (ParityEvenBit << 8) | (Bit9 << 9));
		};

		TArray<uint16> UserDataWords;
		UserDataWords.Reserve(16);

		const FFrameRate TwentyNineNineSeven = FFrameRate(30000, 1001);
		const FFrameRate FiftyNineNintyFour = FFrameRate(60000, 1001);
		const bool bDropFrame = InTimecode.bDropFrameFormat || 
			((Rate == TwentyNineNineSeven) || (Rate == FiftyNineNintyFour));

		// UDW1–8: BCD digits
		UserDataWords.Add(MakeUDW10((BCDFrames >> 0) & 0xF)); // Frames units
		UserDataWords.Add(MakeUDW10((BCDFrames >> 4) & 0xF, bDropFrame)); // Frames tens (DBB can hold Drop-Frame)
		UserDataWords.Add(MakeUDW10((BCDSeconds >> 0) & 0xF)); // Seconds units
		UserDataWords.Add(MakeUDW10((BCDSeconds >> 4) & 0xF)); // Seconds tens (DBB can hold Color-Frame)
		UserDataWords.Add(MakeUDW10((BCDMinutes >> 0) & 0xF)); // Minutes units
		UserDataWords.Add(MakeUDW10((BCDMinutes >> 4) & 0xF)); // Minutes tens
		UserDataWords.Add(MakeUDW10((BCDHours >> 0) & 0xF)); // Hours units
		UserDataWords.Add(MakeUDW10((BCDHours >> 4) & 0xF)); // Hours tens

		// UDW9–16: Unused for now.
		for (int i = 0; i < 8; ++i)
		{
			UserDataWords.Add(MakeUDW10(0));
		}
		constexpr uint16 MaxNumUDW = 255;

		check(UserDataWords.Num() <= MaxNumUDW);

		return UserDataWords;
	}

	void GenerateRtpHeaderWithFields(const FString& JsonFilePath, const FString& OutputJsonPath)
	{
#if RIVERMAX_PACKET_DEBUG
		constexpr int32 MaxSize = 200;
		uint8 MemoryToDelete[MaxSize];
		FBigEndianHeaderPacker HeaderPacker(MemoryToDelete, MaxSize, true /*bClearExistingData*/);
		FString JsonContent;

		if (!FFileHelper::LoadFileToString(JsonContent, *JsonFilePath))
		{
			UE_LOG(LogTemp, Error, TEXT("Failed to load json: %s"), *JsonFilePath);
			return;
		}

		TSharedPtr<FJsonObject> RootObject;
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonContent);

		if (!FJsonSerializer::Deserialize(Reader, RootObject) || !RootObject.IsValid())
		{
			UE_LOG(LogTemp, Error, TEXT("Failed to parse json"));
			return;
		}

		const TArray<TSharedPtr<FJsonValue>>* FieldArray;
		if (!RootObject->TryGetArrayField(TEXT("Fields"), FieldArray))
		{
			UE_LOG(LogTemp, Error, TEXT("Json does not contain \"Fields\" array"));
			return;
		}

		for (const TSharedPtr<FJsonValue>& FieldValue : *FieldArray)
		{
			const TSharedPtr<FJsonObject> FieldObj = FieldValue->AsObject();
			if (!FieldObj.IsValid()) continue;

			FString FieldName;
			int32 Bits = 0;

			if (!FieldObj->TryGetStringField(TEXT("Field"), FieldName))
			{
				UE_LOG(LogTemp, Warning, TEXT("Missing member: \"Field\""));
				continue;
			}
			if (!FieldObj->TryGetNumberField(TEXT("Bits"), Bits))
			{
				UE_LOG(LogTemp, Warning, TEXT("Missing member: \"Bits\" for field %s"), *FieldName);
				continue;
			}

			HeaderPacker.AddField(0, Bits, *FieldName);
		}
		HeaderPacker.Finalize();

		TArray<TSharedPtr<FJsonValue>> OutputFields;

		const FBigEndianHeaderPacker::FFieldInfo* PreviousBitField = nullptr;

		FBigEndianHeaderPacker::FFieldInfo Record;
		Record.Data = 0;
		Record.NumBits = 0;
		Record.FieldName = "";

		const TArray<TArray<FBigEndianHeaderPacker::FFieldInfo>>& FieldsInOrder = HeaderPacker.GetFieldsInOrderByRef();
		for (const TArray<FBigEndianHeaderPacker::FFieldInfo>& FieldsPerByte : FieldsInOrder)
		{
			for (int32 FieldIndex = FieldsPerByte.Num() - 1; FieldIndex >= 0; --FieldIndex)
			{
				const FBigEndianHeaderPacker::FFieldInfo* CurrentBitField = &FieldsPerByte[FieldIndex];

				// This will ignore the first field since to write the field into json file we need to be sure that previous field
				// isn't the same as current to group them up.
				if (PreviousBitField != nullptr)
				{
					TSharedPtr<FJsonObject> JsonField = MakeShared<FJsonObject>();
					// In case where previous field matches the current field, we group them up and add the bits together
					Record.NumBits += PreviousBitField->NumBits;

					// If previous field doesn't match the current, then we write it into json and null the bits.
					if (PreviousBitField->FieldName != CurrentBitField->FieldName)
					{
						JsonField->SetStringField(TEXT("Field"), PreviousBitField->FieldName);
						JsonField->SetNumberField(TEXT("Bits"), Record.NumBits);
						OutputFields.Add(MakeShared<FJsonValueObject>(JsonField));
						Record.NumBits = 0;
					}
				}

				PreviousBitField = CurrentBitField;

			}
		}

		// Process the last bit field.
		if (PreviousBitField != nullptr)
		{
			Record.NumBits += PreviousBitField->NumBits;
			TSharedPtr<FJsonObject> JsonField = MakeShared<FJsonObject>();
			JsonField->SetStringField(TEXT("Field"), PreviousBitField->FieldName);
			JsonField->SetNumberField(TEXT("Bits"), Record.NumBits);
			OutputFields.Add(MakeShared<FJsonValueObject>(JsonField));
		}

		TSharedPtr<FJsonObject> OutputRoot = MakeShared<FJsonObject>();
		OutputRoot->SetArrayField(TEXT("Fields"), OutputFields);

		FString OutputString;
		TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutputString);
		FJsonSerializer::Serialize(OutputRoot.ToSharedRef(), Writer);

		if (!FFileHelper::SaveStringToFile(OutputString, *OutputJsonPath))
		{
			UE_LOG(LogTemp, Error, TEXT("Unable to save json file: %s"), *OutputJsonPath);
		}
		else
		{
			UE_LOG(LogTemp, Log, TEXT("Bit packed and byte ordered fields exported to json: %s"), *OutputJsonPath);
		}
#endif 
	}
}