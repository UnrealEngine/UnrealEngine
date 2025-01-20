// Copyright Epic Games, Inc. All Rights Reserved.

#include "SchemeHandlers/MediaStreamFileSchemeHandler.h"

#include "HAL/FileManager.h"
#include "IMediaStreamObjectHandler.h"
#include "MediaSource.h"
#include "MediaStream.h"
#include "MediaStreamModule.h"
#include "MediaStreamObjectHandlerManager.h"
#include "MediaStreamSource.h"
#include "Misc/Paths.h"

#if WITH_EDITOR
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailGroup.h"
#include "Widgets/Input/SFilePathPicker.h"
#include "Widgets/Text/STextBlock.h"
#endif

#define LOCTEXT_NAMESPACE "MediaStreamFileSchemeHandler"

const FLazyName FMediaStreamFileSchemeHandler::Scheme = TEXT("File");

FMediaStreamSource FMediaStreamFileSchemeHandler::CreateSource(UObject* InOuter, const FString& InPath)
{
	FMediaStreamSource Source;

	if (!IsValid(InOuter))
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Media Stream in FMediaStreamFileSchemeHandler::CreateSource"));
		return Source;
	}

	Source.Scheme = Scheme;

	UMediaSource* MediaSource = CreateMediaSource(InOuter, InPath);

	if (!MediaSource)
	{
		return Source;
	}

	Source.Path = InPath;
	Source.Object = MediaSource;

	return Source;
}

UMediaPlayer* FMediaStreamFileSchemeHandler::CreateOrUpdatePlayer(const FMediaStreamSchemeHandlerCreatePlayerParams& InParams)
{
	if (!IsValid(InParams.MediaStream))
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Media Stream in FMediaStreamFileSchemeHandler::CreateOrUpdatePlayer"));
		return nullptr;
	}

	UObject* MediaObject = InParams.MediaStream->GetSource().Object;

	if (!IsValid(MediaObject))
	{
		MediaObject = CreateMediaSource(InParams.MediaStream, InParams.MediaStream->GetSource().Path);

		if (!IsValid(MediaObject))
		{
			return nullptr;
		}
	}

	UMediaSource* MediaSource = Cast<UMediaSource>(MediaObject);

	if (!IsValid(MediaSource))
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Media Path in FMediaStreamFileSchemeHandler::CreateOrUpdatePlayer [%s]"), *MediaObject->GetClass()->GetName());
		return nullptr;
	}

	return FMediaStreamObjectHandlerManager::Get().CreateOrUpdatePlayer(InParams << MediaSource);
}

FString FMediaStreamFileSchemeHandler::ResolveFilePath(const FString& InPath)
{
	FString FilePath = InPath;

	if (IFileManager::Get().FileExists(*FilePath))
	{
		return FilePath;
	}

	const FString ProjectPath = FPaths::GetProjectFilePath();
	FilePath = FPaths::Combine(ProjectPath, InPath);

	if (IFileManager::Get().FileExists(*FilePath))
	{
		return FilePath;
	}

	const FString EnginePath = FPaths::EngineDir();
	FilePath = FPaths::Combine(EnginePath, InPath);

	if (IFileManager::Get().FileExists(*FilePath))
	{
		return FilePath;
	}

	UE_LOG(LogMediaStream, Error, TEXT("Invalid File Path in FMediaStreamFileSchemeHandler::ResolveFilePath [%s]"), *InPath);
	return "";
}

UMediaSource* FMediaStreamFileSchemeHandler::CreateMediaSource(UObject* InOuter, const FString& InPath)
{
	const FString FilePath = ResolveFilePath(InPath);

	if (FilePath.IsEmpty())
	{
		return nullptr;
	}

	UMediaSource* MediaSource = UMediaSource::SpawnMediaSourceForString(FilePath, InOuter);

	if (!MediaSource)
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Media Path in FMediaStreamFileSchemeHandler::CreateMediaSource [%s]"), *FilePath);
		return nullptr;
	}

	return MediaSource;
}

#if WITH_EDITOR
void FMediaStreamFileSchemeHandler::CreatePropertyCustomization(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailGroup& InDetailsGroup, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	AddFileSelector(InPropertyHandle, InDetailsGroup, InCustomizationUtils);
}

void FMediaStreamFileSchemeHandler::AddFileSelector(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailGroup& InSourceGroup, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	TWeakPtr<IPropertyHandle> PropertyHandleWeak = InPropertyHandle;

	FDetailWidgetRow& FilePathRow = InSourceGroup.AddWidgetRow();

	TAttribute<EVisibility> Visibility = TAttribute<EVisibility>::CreateSP(this, &FMediaStreamFileSchemeHandler::GetFileSelectorVisibility, PropertyHandleWeak);

	FilePathRow.NameContent()
	[
		SNew(STextBlock)
		.Font(IDetailLayoutBuilder::GetDetailFont())
		.Text(LOCTEXT("FilePath", "File Path"))
		.Visibility(Visibility)
	];

	FilePathRow.ValueContent()
	[
		SNew(SFilePathPicker)
		.BrowseButtonImage(FAppStyle::GetBrush("PropertyWindow.Button_Ellipsis"))
		.BrowseButtonStyle(FAppStyle::Get(), "HoverHintOnly")
		.BrowseButtonToolTip(LOCTEXT("FileButtonToolTipText", "Choose a file from this computer"))
		.BrowseTitle(LOCTEXT("PropertyEditorTitle", "File picker..."))
		.FilePath_Static(&FMediaStreamSchemeHandlerLibrary::GetPath, PropertyHandleWeak)
		.FileTypeFilter(TEXT("All files (*.*)|*.*"))
		.OnPathPicked(this, &FMediaStreamFileSchemeHandler::OnFilePicked, PropertyHandleWeak)
		.Visibility(Visibility)
	];
}

EVisibility FMediaStreamFileSchemeHandler::GetFileSelectorVisibility(TWeakPtr<IPropertyHandle> InPropertyHandleWeak) const
{
	if (FMediaStreamSchemeHandlerLibrary::GetScheme(InPropertyHandleWeak) == Scheme)
	{
		return EVisibility::Visible;
	}

	return EVisibility::Collapsed;
}

void FMediaStreamFileSchemeHandler::OnFilePicked(const FString& InFilePath, TWeakPtr<IPropertyHandle> InPropertyHandleWeak)
{
	if (TSharedPtr<IPropertyHandle> PropertyHandle = InPropertyHandleWeak.Pin())
	{
		FMediaStreamSchemeHandlerLibrary::SetSource(PropertyHandle.ToSharedRef(), Scheme, InFilePath);
	}
}

#endif

#undef LOCTEXT_NAMESPACE
