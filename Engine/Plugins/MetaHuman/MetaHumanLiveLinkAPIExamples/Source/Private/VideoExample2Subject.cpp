// Copyright Epic Games, Inc. All Rights Reserved.

#include "VideoExample2Subject.h"

#include "Modules/ModuleManager.h"
#include "IImageWrapperModule.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"



FVideoExample2Subject::FVideoExample2Subject(ILiveLinkClient* InLiveLinkClient, const FGuid& InSourceGuid, const FName& InSubjectName, UMetaHumanVideoBaseLiveLinkSubjectSettings* InSettings, const FString& InImageSequencePathFormat) : FMetaHumanVideoBaseLiveLinkSubject(InLiveLinkClient, InSourceGuid, InSubjectName, InSettings)
{
	ImageSequencePathFormat = InImageSequencePathFormat;
}

static FString ExpandFilePathFormat(const FString& InFilePathFormat, int32 InFrameNumber)
{
	static_assert(sizeof(TCHAR) == 2); // Ensure TCHAR is the 16-bit wchar_t type expected by swprintf

	TCHAR Buffer[512];
	swprintf(Buffer, sizeof(Buffer) / sizeof(TCHAR), *InFilePathFormat, InFrameNumber);
	return Buffer;
}

void FVideoExample2Subject::MediaSamplerMain()
{
	int32 Frame = 1; // Start reading from frame number 1 in case image sequence on disk does not start at frame zero
	const double Start = FPlatformTime::Seconds();

	while (IsRunning())
	{
		while (FPlatformTime::Seconds() - Start < Frame / 60.0)
		{
			FPlatformProcess::Sleep(0.001);
		}

		// Read image sequence frames from disk

		const FString ImagePath = ExpandFilePathFormat(ImageSequencePathFormat, Frame);
		bool bIsOK = false;

		if (FPaths::FileExists(ImagePath))
		{
			TArray<uint8> RawFileData;
			if (FFileHelper::LoadFileToArray(RawFileData, *ImagePath))
			{
				IImageWrapperModule& ImageWrapperModule = FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));

				for (EImageFormat ImageFormat : { EImageFormat::PNG, EImageFormat::JPEG })
				{
					TSharedPtr<IImageWrapper> ImageWrapper = ImageWrapperModule.CreateImageWrapper(ImageFormat);

					if (ImageWrapper.IsValid() && ImageWrapper->SetCompressed(RawFileData.GetData(), RawFileData.Num()))
					{
						FVideoSample VideoSample;
						if (ImageWrapper->GetRaw(ERGBFormat::BGRA, 8, VideoSample.Data))
						{
							VideoSample.Width = ImageWrapper->GetWidth();
							VideoSample.Height = ImageWrapper->GetHeight();

							FTimecode Timecode(1, 0, Frame / 60, Frame % 60, false);
							VideoSample.Time = FQualifiedFrameTime(Timecode, FFrameRate(60, 1));
							VideoSample.TimeSource = ETimeSource::Media;

							AddVideoSample(MoveTemp(VideoSample));

							bIsOK = true;

							break;
						}
					}
				}
			}
		}

		if (!bIsOK)
		{
			// Error handling. Call SetError and exit function. Error message will be
			// written to the log and displayed in the subject's details panel.

			const FString ErrorMessage = FString::Printf(TEXT("Failed to load image %s"), *ImagePath);

			UE_LOG(LogMetaHumanLocalLiveLinkSubject, Error, TEXT("%s"), *ErrorMessage);

			SetError(ErrorMessage);

			break;
		}

		Frame++;
	}
}
