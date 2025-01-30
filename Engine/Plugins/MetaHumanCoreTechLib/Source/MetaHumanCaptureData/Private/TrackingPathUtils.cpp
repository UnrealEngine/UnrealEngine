// Copyright Epic Games, Inc. All Rights Reserved.

#include "TrackingPathUtils.h"

#include "ImageSequenceUtils.h"
#include "ImgMediaSource.h"
#include "Internationalization/Regex.h"

bool FTrackingPathUtils::GetTrackingFilePathAndInfo(const class UImgMediaSource* InImgSequence, FString& OutTrackingFilePath, int32& OutFrameOffset, int32& OutNumFrames)
{
	return GetTrackingFilePathAndInfo(InImgSequence->GetFullPath(), OutTrackingFilePath, OutFrameOffset, OutNumFrames);
}

bool FTrackingPathUtils::GetTrackingFilePathAndInfo(const FString& InFullSequencePath, FString& OutTrackingFilePath, int32& OutFrameOffset, int32& OutNumFrames)
{
	TArray<FString> ImageFiles;
	bool bFoundImages = FImageSequenceUtils::GetImageSequenceFilesFromPath(InFullSequencePath, ImageFiles);

	if (ImageFiles.Num() == 0)
	{
		return false;
	}

	ImageFiles.Sort();

	// find an image filename which can be some optional alphabetic or underscore/space/hyphen characters followed by some digits 
	// followed by some optional alphabetic or underscore/space/hyphen characters with any extension
	const FRegexPattern ImageFilenamePattern(TEXT("^(([a-zA-Z0-9]*[_\\s-])*)([0-9]+)[a-zA-Z_\\s-]*\\.[a-zA-Z]+$"));
	FRegexMatcher ImageFilenameMatcher(ImageFilenamePattern, ImageFiles[0]);

	if (ImageFilenameMatcher.FindNext())
	{
		const FString Digits = ImageFilenameMatcher.GetCaptureGroup(3);
		const int32 DigitsStart = ImageFilenameMatcher.GetCaptureGroupBeginning(3);
		OutFrameOffset = FCString::Atoi(*Digits);
		const FString InitialChars = ImageFiles[0].Left(DigitsStart);
		const FString EndChars = ImageFiles[0].Right(ImageFiles[0].Len() - Digits.Len() - DigitsStart);
		FString DigitsSpecifier = TEXT("%0") + FString::FromInt(Digits.Len()) + TEXT("d");
		OutTrackingFilePath = InFullSequencePath / InitialChars + DigitsSpecifier + EndChars;
		OutNumFrames = ImageFiles.Num();
		return true;
	}

	return false;
}

FString FTrackingPathUtils::ExpandFilePathFormat(const FString& InFilePathFormat, int32 InFrameNumber)
{
	static_assert(sizeof(TCHAR) == 2); // Ensure TCHAR is the 16-bit wchar_t type expected by swprintf

	TCHAR Buffer[512];
	swprintf(Buffer, sizeof(Buffer) / sizeof(TCHAR), *InFilePathFormat, InFrameNumber);
	return Buffer;
}
