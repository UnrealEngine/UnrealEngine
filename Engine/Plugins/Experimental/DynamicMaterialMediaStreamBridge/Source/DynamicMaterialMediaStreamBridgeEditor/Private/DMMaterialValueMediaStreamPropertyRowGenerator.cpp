// Copyright Epic Games, Inc. All Rights Reserved.

#include "DMMaterialValueMediaStreamPropertyRowGenerator.h"

#include "Components/DMMaterialComponent.h"
#include "DMEDefs.h"
#include "DMMaterialValueMediaStream.h"
#include "IDynamicMaterialEditorModule.h"
#include "IMediaStreamPlayer.h"
#include "MediaStream.h"
#include "Model/DynamicMaterialModelBase.h"
#include "UI/Utils/IDMWidgetLibrary.h"
#include "UObject/Object.h"
#include "Utils/DMMaterialModelFunctionLibrary.h"

const TSharedRef<FDMMaterialValueMediaStreamPropertyRowGenerator>& FDMMaterialValueMediaStreamPropertyRowGenerator::Get()
{
	static TSharedRef<FDMMaterialValueMediaStreamPropertyRowGenerator> Generator = MakeShared<FDMMaterialValueMediaStreamPropertyRowGenerator>();
	return Generator;
}

void FDMMaterialValueMediaStreamPropertyRowGenerator::AddComponentProperties(FDMComponentPropertyRowGeneratorParams& InParams)
{
	if (!IsValid(InParams.Object))
	{
		return;
	}

	if (InParams.ProcessedObjects.Contains(InParams.Object))
	{
		return;
	}

	UDMMaterialValueMediaStream* MediaStreamValue = Cast<UDMMaterialValueMediaStream>(InParams.Object);

	if (!MediaStreamValue)
	{
		return;
	}

	InParams.ProcessedObjects.Add(InParams.Object);

	UMediaStream* MediaStream = MediaStreamValue->GetMediaStream();

	if (!MediaStream)
	{
		return;
	}

	FDMComponentPropertyRowGeneratorParams MediaStreamParams = InParams;
	MediaStreamParams.Object = MediaStream;

	AddSourceProperty(MediaStreamParams);
	AddPlayerProperty(MediaStreamParams);
}

void FDMMaterialValueMediaStreamPropertyRowGenerator::AddSourceProperty(FDMComponentPropertyRowGeneratorParams& InParams)
{
	FDMPropertyHandle& NewHandle = InParams.PropertyRows->Add_GetRef(
		IDMWidgetLibrary::Get().GetPropertyHandle(InParams.CreatePropertyHandleParams(TEXT("Source")))
	);
	NewHandle.CategoryOverrideName = TEXT("Media Stream");
}

void FDMMaterialValueMediaStreamPropertyRowGenerator::AddPlayerProperty(FDMComponentPropertyRowGeneratorParams& InParams)
{
	UMediaStream* MediaStream = Cast<UMediaStream>(InParams.Object);

	IMediaStreamPlayer* Player = MediaStream->GetPlayer().GetInterface();

	if (!Player || Player->IsReadOnly())
	{
		return;
	}

	const FName PreviewCategory = TEXT("Preview Controls");
	const FName SourceCategory = TEXT("Source Controls");
	const FName VideoPlayerCategory = TEXT("Media Stream");

	const FString RelativePath = InParams.Object->GetPathName(InParams.PreviewMaterialModelBase);
	UMediaStream* OriginalMediaStream = UDMMaterialModelFunctionLibrary::FindSubobject<UMediaStream>(InParams.OriginalMaterialModelBase, RelativePath);

	FDMPropertyHandle& ControlHandle = InParams.PropertyRows->Add_GetRef(
		IDMWidgetLibrary::Get().GetPropertyHandle(InParams.CreatePropertyHandleParams(TEXT("Control")))
	);
	ControlHandle.CategoryOverrideName = PreviewCategory;

	if (OriginalMediaStream)
	{
		FDMComponentPropertyRowGeneratorParams SourceParams = InParams;
		SourceParams.Object = OriginalMediaStream;

		FDMPropertyHandle& SourceControlHandle = InParams.PropertyRows->Add_GetRef(
				IDMWidgetLibrary::Get().GetPropertyHandle(SourceParams.CreatePropertyHandleParams(TEXT("Control")))
			);
		SourceControlHandle.CategoryOverrideName = SourceCategory;
	}

	{
		FDMComponentPropertyRowGeneratorParams PlayerParams = InParams;
		PlayerParams.Object = Player->_getUObject();

		FDMPropertyHandle& PlaylistIndexHandle = InParams.PropertyRows->Add_GetRef(
			IDMWidgetLibrary::Get().GetPropertyHandle(PlayerParams.CreatePropertyHandleParams(TEXT("PlaylistIndex")))
		);
		PlaylistIndexHandle.CategoryOverrideName = VideoPlayerCategory;

		FDMPropertyHandle& PlaybackStateHandle = InParams.PropertyRows->Add_GetRef(
			IDMWidgetLibrary::Get().GetPropertyHandle(PlayerParams.CreatePropertyHandleParams(TEXT("PlaybackState")))
		);
		PlaybackStateHandle.CategoryOverrideName = VideoPlayerCategory;

		FDMPropertyHandle& RequestedSeekFrameHandle = InParams.PropertyRows->Add_GetRef(
			IDMWidgetLibrary::Get().GetPropertyHandle(PlayerParams.CreatePropertyHandleParams(TEXT("RequestedSeekFrame")))
		);
		RequestedSeekFrameHandle.CategoryOverrideName = VideoPlayerCategory;
	}

	FDMPropertyHandle& TextureHandle = InParams.PropertyRows->Add_GetRef(
		IDMWidgetLibrary::Get().GetPropertyHandle(InParams.CreatePropertyHandleParams(TEXT("MediaTexture")))
	);
	TextureHandle.CategoryOverrideName = VideoPlayerCategory;

	FDMPropertyHandle& TextureConfigHandle = InParams.PropertyRows->Add_GetRef(
		IDMWidgetLibrary::Get().GetPropertyHandle(InParams.CreatePropertyHandleParams(TEXT("TextureConfig")))
	);
	TextureConfigHandle.CategoryOverrideName = VideoPlayerCategory;

	FDMPropertyHandle& PlayerConfigHandle = InParams.PropertyRows->Add_GetRef(
		IDMWidgetLibrary::Get().GetPropertyHandle(InParams.CreatePropertyHandleParams(TEXT("PlayerConfig")))
	);
	PlayerConfigHandle.CategoryOverrideName = VideoPlayerCategory;
}
