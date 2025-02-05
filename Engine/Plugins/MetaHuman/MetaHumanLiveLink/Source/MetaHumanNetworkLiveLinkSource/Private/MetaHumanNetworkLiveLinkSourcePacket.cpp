// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanNetworkLiveLinkSourcePacket.h"

bool FMetaHumanNetworkLiveLinkSourcePacket::Read(const FArrayReaderPtr& InPayloadPtr)
{
	FArrayReader& Payload = *InPayloadPtr;
	
	Payload << Version;

	// Subject ID
	uint16 SubjectIdLength;
	Payload << SubjectIdLength;
	SubjectId = ReadString(Payload, SubjectIdLength);

	// Qualified Frame Time (Time code)
	QualifiedFrameTime = ReadQualifiedFrameTime(Payload);

	// Control Values
	ReadControlValues(Payload, ControlValues);

	// Head Pose
	ReadHeadPose(Payload, HeadPose);
	
	return !Payload.IsError();
}

uint16 FMetaHumanNetworkLiveLinkSourcePacket::GetVersion() const
{
	return Version;
}

FString FMetaHumanNetworkLiveLinkSourcePacket::GetSubjectId() const
{
	return SubjectId;
}

FQualifiedFrameTime FMetaHumanNetworkLiveLinkSourcePacket::GetQualifiedFrameTime() const
{
	return QualifiedFrameTime;
}

const TArray<uint16>& FMetaHumanNetworkLiveLinkSourcePacket::GetControlValues() const
{
	return ControlValues;
}

const TArray<float>& FMetaHumanNetworkLiveLinkSourcePacket::GetHeadPose() const
{
	return HeadPose;
}

TArray<uint8> FMetaHumanNetworkLiveLinkSourcePacket::ReadData(FArrayReader& InArrayReader, const uint32 InLen)
{
	TArray<uint8> DataArray;
	DataArray.SetNumUninitialized(InLen);
	InArrayReader.Serialize(DataArray.GetData(), InLen);
	return DataArray;
}

FString FMetaHumanNetworkLiveLinkSourcePacket::ReadString(FArrayReader& InArrayReader, const uint32 InLen)
{
	TArray<uint8> Data = ReadData(InArrayReader, InLen);
	return FString(StringCast<TCHAR>((const UTF8CHAR*)Data.GetData(), Data.Num()));
}

FName FMetaHumanNetworkLiveLinkSourcePacket::ReadName(FArrayReader& InArrayReader, const uint32 InLen)
{
	FString String = ReadString(InArrayReader, InLen);
	return FName(String);
}

FQualifiedFrameTime FMetaHumanNetworkLiveLinkSourcePacket::ReadQualifiedFrameTime(FArrayReader& InArrayReader)
{
	int32 FrameNumber;
	float SubFrame;
	int32 FrameRateNumerator;
	int32 FrameRateDenominator;

	InArrayReader << FrameNumber;
	InArrayReader << SubFrame;
	InArrayReader << FrameRateNumerator;
	InArrayReader << FrameRateDenominator;

	const FFrameTime FrameTime(FrameNumber, SubFrame);
	const FFrameRate FrameRate(FrameRateNumerator, FrameRateDenominator);
	return FQualifiedFrameTime(FrameTime, FrameRate);
}

void FMetaHumanNetworkLiveLinkSourcePacket::ReadControlValues(FArrayReader& InArrayReader, TArray<uint16>& OutControlValues)
{
	uint16 ControlValuesCount;
	InArrayReader << ControlValuesCount;

	OutControlValues.SetNumUninitialized(ControlValuesCount);
	for (uint16 ControlValueIndex = 0; ControlValueIndex < ControlValuesCount; ++ControlValueIndex)
	{
		InArrayReader << OutControlValues[ControlValueIndex];
	}
}

void FMetaHumanNetworkLiveLinkSourcePacket::ReadHeadPose(FArrayReader& InArrayReader, TArray<float>& OutHeadPose)
{
	OutHeadPose.SetNumUninitialized(HeadPoseValueCount);
	for (int32 Index = 0; Index < HeadPoseValueCount; ++Index)
	{
		InArrayReader << OutHeadPose[Index];
	}
}
