// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanVideoBaseLiveLinkSubjectMonitorWidget.h"
#include "MetaHumanVideoBaseLiveLinkSubjectSettings.h"
#include "MetaHumanVideoBaseLiveLinkSubject.h"

#include "Nodes/HyprsenseRealtimeNode.h"

#include "Widgets/SBoxPanel.h"
#include "Engine/Texture2D.h"
#include "TextureResource.h"

#define LOCTEXT_NAMESPACE "MetaHumanVideoBaseLiveLinkSubjectMonitorWidget"



void SMetaHumanVideoBaseLiveLinkSubjectMonitorWidget::Construct(const FArguments& InArgs, UMetaHumanVideoBaseLiveLinkSubjectSettings* InSettings)
{
	ImageViewer = SNew(SMetaHumanImageViewer);
	ImageViewer->SetImage(&ImageViewerBrush);
	ImageViewer->SetNonConstBrush(&ImageViewerBrush);
	ImageViewerBrush.SetUVRegion(FBox2f{ FVector2f{ 0.0f, 0.0f }, FVector2f{ 1.0f, 1.0f } });
	ImageViewer->OnViewChanged.AddLambda([this](FBox2f InUV) // Lambda that reacts to inputs in the image viewer, used for zooming and panning
	{
		ImageViewerBrush.SetUVRegion(InUV);
	});

	Info = SNew(STextBlock);

	ClearTexture();

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.Padding(0, 10, 0, 10)
		.FillHeight(1.0f)
		[
			ImageViewer.ToSharedRef()
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			Info.ToSharedRef()
		]
	];

	InSettings->UpdateDelegate.AddSP(this, &SMetaHumanVideoBaseLiveLinkSubjectMonitorWidget::OnUpdate);
	InSettings->Subject->SendLatestUpdate();
}

void SMetaHumanVideoBaseLiveLinkSubjectMonitorWidget::AddReferencedObjects(FReferenceCollector& InCollector)
{
	InCollector.AddReferencedObject(ImageTexture);
}

FString SMetaHumanVideoBaseLiveLinkSubjectMonitorWidget::GetReferencerName() const
{
	return TEXT("SMetaHumanVideoLiveLinkSubjectMonitorWidget");
}

void SMetaHumanVideoBaseLiveLinkSubjectMonitorWidget::OnUpdate(TSharedPtr<UE::MetaHuman::Pipeline::FPipelineData> InPipelineData)
{
	check(IsInGameThread());

	const UE::MetaHuman::Pipeline::EPipelineExitStatus ExitStatus = InPipelineData->GetExitStatus();
	if (ExitStatus != UE::MetaHuman::Pipeline::EPipelineExitStatus::Unknown)
	{
		ClearTexture();
	}
	else
	{
		const FString ImagePin = TEXT("RealtimeMonoSolver.Debug UE Image Out"); // Not great these being hardwired
		const FString ConfidencePin = TEXT("RealtimeMonoSolver.Confidence Out");
		const FString DroppedFramePin = TEXT("MediaPlayer.Dropped Frame Out");
		const FString ResPin = TEXT("Rotate.UE Image Out");

		const UE::MetaHuman::Pipeline::FUEImageDataType& Image = InPipelineData->GetData<UE::MetaHuman::Pipeline::FUEImageDataType>(ImagePin);
		FillTexture(Image);

		FString InfoString;
		InfoString += FString::Printf(TEXT("Confidence = %.1f"), InPipelineData->GetData<float>(ConfidencePin));

		const UE::MetaHuman::Pipeline::FUEImageDataType& Res = InPipelineData->GetData<UE::MetaHuman::Pipeline::FUEImageDataType>(ResPin);
		InfoString += TEXT("\nRes = ");
		if (Res.Width > 0 && Res.Height > 0)
		{
			InfoString += FString::Printf(TEXT("%i x %i"), Res.Width, Res.Height);
		}
		else
		{
			InfoString += TEXT("Unknown");
		}

		double Now = FPlatformTime::Seconds();

		if (bIsDropping)
		{
			if (Now - DropStart > 2)
			{
				bIsDropping = false;
			}
		}

		if (!bIsDropping)
		{
			if (InPipelineData->GetData<bool>(DroppedFramePin))
			{
				bIsDropping = true;
				DropStart = Now;
			}
		}

		InfoString += FString::Printf(TEXT("\nDropping = %s"), bIsDropping ? TEXT("Yes") : TEXT("No"));

		Info->SetText(FText::FromString(InfoString));
	}
}

void SMetaHumanVideoBaseLiveLinkSubjectMonitorWidget::FillTexture(const UE::MetaHuman::Pipeline::FUEImageDataType& InImage)
{
	if (InImage.Width > 0 && InImage.Height > 0)
	{
		if (!ImageTexture || ImageTexture->GetSizeX() != InImage.Width || ImageTexture->GetSizeY() != InImage.Height)
		{
			ImageTexture = UTexture2D::CreateTransient(InImage.Width, InImage.Height);
			ImageViewerBrush.SetResourceObject(ImageTexture);
			ImageViewerBrush.SetImageSize(FVector2f(ImageTexture->GetSizeX(), ImageTexture->GetSizeY()));
			ImageViewer->ResetView();
		}

		FTexture2DMipMap& Mip0 = ImageTexture->GetPlatformData()->Mips[0];
		if (FColor* TextureData = (FColor*)Mip0.BulkData.Lock(LOCK_READ_WRITE))
		{
			FMemory::Memcpy(TextureData, InImage.Data.GetData(), InImage.Width * InImage.Height * 4);
		}

		Mip0.BulkData.Unlock();
		ImageTexture->UpdateResource();
	}
	else
	{
		ClearTexture();
	}
}

void SMetaHumanVideoBaseLiveLinkSubjectMonitorWidget::ClearTexture()
{
	UE::MetaHuman::Pipeline::FUEImageDataType Image;

	Image.Width = 256;
	Image.Height = 256;
	Image.Data.SetNumZeroed(Image.Width * Image.Height * 4);

	FillTexture(Image);
}

#undef LOCTEXT_NAMESPACE
