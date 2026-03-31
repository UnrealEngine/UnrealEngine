// Copyright Epic Games, Inc. All Rights Reserved.

#include "SemanticSearchModule.h"
#include "AssetProcessorManager.h"
#include "AssetProcessors/AssetProcessorUtils.h"
#include "ISemanticSearchModule.h"
#include "RemoteEmbeddingProvider.h"
#include "HAL/ConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "AssetRegistry/AssetRegistryModule.h"

namespace UE::SemanticSearch::Private
{

static TSharedPtr<FRemoteEmbeddingProvider> GTestProvider;

// Returns all assets in the folders listed in SemanticSearch.IndexedPaths.
static TArray<FAssetData> GetAssetsInIndexedFolders(IAssetRegistry& AssetRegistry)
{
	TArray<FString> IndexedPaths;
	if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("SemanticSearch.IndexedPaths")))
	{
		CVar->GetString().ParseIntoArray(IndexedPaths, TEXT(","), /*bCullEmpty=*/true);
	}

	if (IndexedPaths.IsEmpty())
	{
		UE_LOG(LogSemanticSearch, Warning, TEXT("GetAssetsInIndexedFolders: SemanticSearch.IndexedPaths is empty or CVar not found"));
	}

	TArray<FAssetData> Result;
	for (FString& Folder : IndexedPaths)
	{
		Folder.TrimStartAndEndInline();
		FString FolderPath = Folder.EndsWith(TEXT("/")) ? Folder.LeftChop(1) : Folder;
		const int32 Before = Result.Num();
		AssetRegistry.GetAssetsByPath(FName(FolderPath), Result, /*bRecursive=*/true);
		UE_LOG(LogSemanticSearch, Log, TEXT("GetAssetsInIndexedFolders: '%s' -> %d assets"), *FolderPath, Result.Num() - Before);
	}
	return Result;
}

static TSharedPtr<FRemoteEmbeddingProvider> GetOrCreateProvider()
{
	if (!GTestProvider.IsValid())
	{
		GTestProvider = MakeShared<FRemoteEmbeddingProvider>();
	}
	return GTestProvider;
}

// SemanticSearch.IndexStats
static FAutoConsoleCommand IndexStatsCommand(
	TEXT("SemanticSearch.IndexStats"),
	TEXT("Print the number of assets currently in the vector index."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		TSharedPtr<IVectorIndex> VectorIndex = FAssetProcessorManager::Get().GetVectorIndex();
		if (!VectorIndex)
		{
			UE_LOG(LogSemanticSearch, Warning, TEXT("No vector index is registered."));
			return;
		}

		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		TArray<FAssetData> Assets = GetAssetsInIndexedFolders(AssetRegistry);

		int32 Indexed = 0;
		for (const FAssetData& Asset : Assets)
		{
			if (VectorIndex->Contains(GetAssetIndexID(Asset)))
			{
				++Indexed;
			}
		}
		const int32 Total = Assets.Num();
		UE_LOG(LogSemanticSearch, Log, TEXT("Index: %lld entries | Folder assets: %d total, %d indexed, %d not indexed (%d dims)"),
			VectorIndex->GetCount(), Total, Indexed, Total - Indexed, VectorIndex->GetDimension());
	})
);

// SemanticSearch.IndexAll
static FAutoConsoleCommand IndexAllCommand(
	TEXT("SemanticSearch.IndexAll"),
	TEXT("Index all assets in the configured folders that are not yet in the FAISS index."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		TSharedPtr<IVectorIndex> VectorIndex = FAssetProcessorManager::Get().GetVectorIndex();
		if (!VectorIndex)
		{
			UE_LOG(LogSemanticSearch, Warning, TEXT("No vector index is registered."));
			return;
		}

		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		TArray<FAssetData> Assets = GetAssetsInIndexedFolders(AssetRegistry);
		UE_LOG(LogSemanticSearch, Log, TEXT("IndexAll: found %d assets in indexed folders"), Assets.Num());

		int32 Queued = 0;
		int32 AlreadyIndexed = 0;
		for (const FAssetData& Asset : Assets)
		{
			if (VectorIndex->Contains(GetAssetIndexID(Asset)))
			{
				++AlreadyIndexed;
			}
			else
			{
				ISemanticSearchModule::Get().IndexAsset(Asset);
				++Queued;
			}
		}
		UE_LOG(LogSemanticSearch, Log, TEXT("IndexAll: queued %d assets for indexing, %d already indexed"),
			Queued, AlreadyIndexed);
	})
);

// SemanticSearch.TestSearch <query text>
static FAutoConsoleCommand TestSearchCommand(
	TEXT("SemanticSearch.TestSearch"),
	TEXT("Search the vector index with a text query. Usage: SemanticSearch.TestSearch <query text>"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		if (Args.Num() < 1)
		{
			UE_LOG(LogSemanticSearch, Warning, TEXT("Usage: SemanticSearch.TestSearch <query text>"));
			return;
		}

		TSharedPtr<IVectorIndex> VectorIndex = FAssetProcessorManager::Get().GetVectorIndex();
		if (!VectorIndex || VectorIndex->GetCount() == 0)
		{
			UE_LOG(LogSemanticSearch, Warning, TEXT("Vector index is empty — no assets indexed yet."));
			return;
		}

		const FString QueryText = FString::Join(Args, TEXT(" "));
		UE_LOG(LogSemanticSearch, Log, TEXT("Searching for: \"%s\" (index size: %lld)"), *QueryText, VectorIndex->GetCount());

		// Build ID -> asset path map from all configured indexed folders
		TMap<int64, FString> IDToPath;
		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		TArray<FString> IndexedPaths;
		if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("SemanticSearch.IndexedPaths")))
		{
			CVar->GetString().ParseIntoArray(IndexedPaths, TEXT(","), /*bCullEmpty=*/true);
		}
		for (FString& Folder : IndexedPaths)
		{
			Folder.TrimStartAndEndInline();
			// GetAssetsByPath expects the path without trailing slash
			TArray<FAssetData> Assets;
			FString FolderPath = Folder.EndsWith(TEXT("/")) ? Folder.LeftChop(1) : Folder;
			AssetRegistry.GetAssetsByPath(FName(FolderPath), Assets, /*bRecursive=*/true);
			for (const FAssetData& AssetData : Assets)
			{
				IDToPath.Add(GetAssetIndexID(AssetData), AssetData.GetObjectPathString());
			}
		}

		TSharedPtr<FRemoteEmbeddingProvider> Provider = GetOrCreateProvider();
		Provider->GenerateEmbeddingAsync(QueryText,
			[VectorIndex, IDToPath = MoveTemp(IDToPath)](const FEmbeddingResponse& Response)
			{
				if (!Response.ErrorMessage.IsEmpty())
				{
					UE_LOG(LogSemanticSearch, Error, TEXT("Embedding failed: %s"), *Response.ErrorMessage);
					return;
				}

				constexpr int32 K = 5;
				TArray<FSearchResult> Results = VectorIndex->Search(Response.Embedding, K);

				UE_LOG(LogSemanticSearch, Log, TEXT("Top %d results:"), Results.Num());
				for (int32 i = 0; i < Results.Num(); ++i)
				{
					const FString* Path = IDToPath.Find(Results[i].ID);
					UE_LOG(LogSemanticSearch, Log, TEXT("  [%d] dist=%.4f  %s"),
						i + 1,
						Results[i].Distance,
						Path ? **Path : TEXT("<unknown>"));
				}
			}, nullptr);
	})
);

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
