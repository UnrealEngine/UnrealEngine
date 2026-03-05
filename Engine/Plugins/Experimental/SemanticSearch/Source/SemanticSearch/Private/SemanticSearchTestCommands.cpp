// Copyright Epic Games, Inc. All Rights Reserved.

#include "SemanticSearchModule.h"
#include "RemoteEmbeddingProvider.h"
#include "HAL/ConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace UE::SemanticSearch::Private
{

static TSharedPtr<FRemoteEmbeddingProvider> GTestProvider;

static TSharedPtr<FRemoteEmbeddingProvider> GetOrCreateProvider()
{
	if (!GTestProvider.IsValid())
	{
		GTestProvider = MakeShared<FRemoteEmbeddingProvider>();
	}
	return GTestProvider;
}

// SemanticSearch.TestCaption <image_file_path>
static FAutoConsoleCommand TestCaptionCommand(
	TEXT("SemanticSearch.TestCaption"),
	TEXT("Test caption generation from an image file. Usage: SemanticSearch.TestCaption <image_file_path>"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		if (Args.Num() < 1)
		{
			UE_LOG(LogSemanticSearch, Warning, TEXT("Usage: SemanticSearch.TestCaption <image_file_path>"));
			return;
		}

		const FString FilePath = Args[0];
		if (!FPaths::FileExists(FilePath))
		{
			UE_LOG(LogSemanticSearch, Error, TEXT("File not found: %s"), *FilePath);
			return;
		}

		TArray<uint8> FileData;
		if (!FFileHelper::LoadFileToArray(FileData, *FilePath))
		{
			UE_LOG(LogSemanticSearch, Error, TEXT("Failed to load file: %s"), *FilePath);
			return;
		}

		const FString Ext = FPaths::GetExtension(FilePath).ToLower();
		FString MimeType = TEXT("application/octet-stream");
		if (Ext == TEXT("png"))              MimeType = TEXT("image/png");
		else if (Ext == TEXT("jpg") || Ext == TEXT("jpeg")) MimeType = TEXT("image/jpeg");
		else if (Ext == TEXT("bmp"))         MimeType = TEXT("image/bmp");

		FCaptionRequest Request;
		FAssetMedia Media;
		Media.MimeType = MimeType;
		Media.Data = MoveTemp(FileData);
		Request.AssetMedia.Add(MoveTemp(Media));

		UE_LOG(LogSemanticSearch, Log, TEXT("Sending caption request (%s, %d bytes)..."), *MimeType, Request.AssetMedia[0].Data.Num());

		TSharedPtr<FRemoteEmbeddingProvider> Provider = GetOrCreateProvider();
		Provider->GenerateCaptionAsync(MoveTemp(Request),
			[](const FCaptionResponse& Response)
			{
				if (!Response.ErrorMessage.IsEmpty())
				{
					UE_LOG(LogSemanticSearch, Error, TEXT("Caption failed: %s"), *Response.ErrorMessage);
					return;
				}

				UE_LOG(LogSemanticSearch, Log, TEXT("Caption: %s"), *Response.Caption);
				if (Response.Keywords.Num() > 0)
				{
					UE_LOG(LogSemanticSearch, Log, TEXT("Keywords: %s"), *FString::Join(Response.Keywords, TEXT(", ")));
				}
			}, nullptr);
	})
);

// SemanticSearch.TestEmbedding [text]
static FAutoConsoleCommand TestEmbeddingCommand(
	TEXT("SemanticSearch.TestEmbedding"),
	TEXT("Test embedding generation. Usage: SemanticSearch.TestEmbedding [text to embed]"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FString Text;
		if (Args.Num() > 0)
		{
			Text = FString::Join(Args, TEXT(" "));
		}
		else
		{
			Text = TEXT("A red wooden chair with four legs");
		}

		UE_LOG(LogSemanticSearch, Log, TEXT("Generating embedding for: \"%s\""), *Text);

		TSharedPtr<FRemoteEmbeddingProvider> Provider = GetOrCreateProvider();
		Provider->GenerateEmbeddingAsync(Text,
			[](const FEmbeddingResponse& Response)
			{
				if (!Response.ErrorMessage.IsEmpty())
				{
					UE_LOG(LogSemanticSearch, Error, TEXT("Embedding failed: %s"), *Response.ErrorMessage);
					return;
				}

				UE_LOG(LogSemanticSearch, Log, TEXT("Embedding: %d dimensions"), Response.Embedding.Num());
				if (!Response.ModelVersion.IsEmpty())
				{
					UE_LOG(LogSemanticSearch, Log, TEXT("Model: %s"), *Response.ModelVersion);
				}

				if (Response.Embedding.Num() > 0)
				{
					const int32 Preview = FMath::Min(Response.Embedding.Num(), 5);
					FString Vals;
					for (int32 i = 0; i < Preview; ++i)
					{
						if (i > 0) Vals += TEXT(", ");
						Vals += FString::Printf(TEXT("%.6f"), Response.Embedding[i]);
					}
					UE_LOG(LogSemanticSearch, Log, TEXT("First %d values: [%s, ...]"), Preview, *Vals);
				}
			}, nullptr);
	})
);

}
