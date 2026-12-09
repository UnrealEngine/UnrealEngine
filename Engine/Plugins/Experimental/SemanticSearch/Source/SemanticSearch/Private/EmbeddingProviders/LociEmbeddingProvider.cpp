// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LociEmbeddingProvider.h"

#include "Dom/JsonObject.h"
#include "Interfaces/IHttpRequest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "SemanticSearchModule.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Settings/SemanticSearchSettings.h"

namespace UE::SemanticSearch::Private
{

uint32 FLociEmbeddingConfig::GetHash() const
{
	uint32 Hash = FCrc::StrCrc32(*EmbeddingModelVersion);
	Hash = HashCombine(Hash, static_cast<uint32>(EmbeddingDimension));
	return Hash;
}

FString GetLociConfigPath()
{
	return FPaths::EngineDir() / TEXT("Restricted/NotForLicensees/Config/SemanticSearch.json");
}

static FLociEmbeddingConfig ReadConfigFromFile()
{
	const FString ConfigPath = GetLociConfigPath();
	FString FileContents;
	if (!FFileHelper::LoadFileToString(FileContents, *ConfigPath))
	{
		UE_LOGF(LogSemanticSearch, Warning, "Failed to load config: %ls", *ConfigPath);
		return {};
	}

	TSharedPtr<FJsonObject> Json;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(FileContents);
	if (!FJsonSerializer::Deserialize(Reader, Json) || !Json.IsValid())
	{
		UE_LOGF(LogSemanticSearch, Warning, "Failed to parse config JSON: %ls", *ConfigPath);
		return {};
	}

	FLociEmbeddingConfig OutConfig;
	if (!Json->TryGetStringField(TEXT("embed_url"), OutConfig.EmbedURL))
	{
		UE_LOGF(LogSemanticSearch, Warning, "Missing 'embed_url' in config: %ls", *ConfigPath);
	}
	if (!Json->TryGetStringField(TEXT("caption_url"), OutConfig.CaptionURL))
	{
		UE_LOGF(LogSemanticSearch, Warning, "Missing 'caption_url' in config: %ls", *ConfigPath);
	}
	if (!Json->TryGetNumberField(TEXT("embedding_dimension"), OutConfig.EmbeddingDimension))
	{
		UE_LOGF(LogSemanticSearch, Warning, "Missing 'embedding_dimension' in config: %ls", *ConfigPath);
	}
	if (!Json->TryGetStringField(TEXT("caption_model_version"), OutConfig.CaptionModelVersion))
	{
		UE_LOGF(LogSemanticSearch, Warning, "Missing 'caption_model_version' in config: %ls", *ConfigPath);
	}
	if (!Json->TryGetStringField(TEXT("embedding_model_version"), OutConfig.EmbeddingModelVersion))
	{
		UE_LOGF(LogSemanticSearch, Warning, "Missing 'embedding_model_version' in config: %ls", *ConfigPath);
	}
	const TSharedPtr<FJsonObject>* ModelsObj;
	if (Json->TryGetObjectField(TEXT("models"), ModelsObj))
	{
		const TMap<FString, FString> KeyMap = {
			{ TEXT("audio"), TEXT("Audio") },
			{ TEXT("video"), TEXT("Video") }
		};
		for (const auto& [JsonKey, ConfigKey] : KeyMap){
			const TSharedPtr<FJsonObject>* ModelEntry;
			FLociModelParams Params;
			if ((*ModelsObj)->TryGetObjectField(JsonKey, ModelEntry) && (*ModelEntry)->TryGetStringField(TEXT("model_name"), Params.ModelName))
			{
				double Temperature;
				if ((*ModelEntry)->TryGetNumberField(TEXT("temperature"), Temperature))
				{
					Params.Temperature = Temperature;
				}
				double TopP;
				if ((*ModelEntry)->TryGetNumberField(TEXT("top_p"), TopP))
				{
					Params.TopP = TopP;
				}
				OutConfig.Models.Add(ConfigKey, Params);
			}
			else
			{
				UE_LOGF(LogSemanticSearch, Warning, "Missing key 'models.%ls.model_name' in config: %ls", *JsonKey, *ConfigPath);
			}
		}
	}
	else
	{
		UE_LOGF(LogSemanticSearch, Warning, "Missing 'models' in config: %ls", *ConfigPath);
	}
	return OutConfig;
}

FLociEmbeddingProvider::FLociEmbeddingProvider()
	: FLociEmbeddingProvider(ReadConfigFromFile())
{
}

FLociEmbeddingProvider::FLociEmbeddingProvider(FLociEmbeddingConfig InConfig)
	: Config(MoveTemp(InConfig))
	, HttpClient(FSemanticHttpClient::CreateFromSettings(Config.MaxConcurrentRequestsCap))
{
	UE_LOGF(LogSemanticSearch, Log, "LociEmbeddingProvider created (Embed: %ls, Caption: %ls, Dim: %d, EmbedModel: %ls, CaptionModel: %ls)",
		*Config.EmbedURL, *Config.CaptionURL, Config.EmbeddingDimension, *Config.EmbeddingModelVersion, *Config.CaptionModelVersion);
}

int32 FLociEmbeddingProvider::GetEmbeddingDimension() const
{
	return Config.EmbeddingDimension;
}

uint32 FLociEmbeddingProvider::GetConfigHash() const
{
	return Config.GetHash();
}

const TMap<FString, FString> FLociEmbeddingProvider::TaskPresetMap = {
	{ TEXT("Audio"), TEXT("AUDIO_TAG_AND_CAPTION_V1") },
	{ TEXT("Video"), TEXT("ANIM_TAG_AND_CAPTION_V1") }
};

void FLociEmbeddingProvider::GenerateCaptionAsync(
	FCaptionRequest&& Request,
	FOnCaptionComplete&& InOnComplete,
	DerivedData::FRequestOwner* RequestOwner)
{
	FString ModelKey;
	for (const FAssetMedia& M : Request.AssetMedia)
	{
		if (M.MimeType.StartsWith(TEXT("audio/")))      { ModelKey = TEXT("Audio"); break; }
		else if (M.MimeType.StartsWith(TEXT("video/"))) { ModelKey = TEXT("Video"); break; }
	}

	// Inject model_name from config if mimetype is audio or video
	if (!Request.ModelConfig.IsValid())
	{
		const FLociModelParams* Params = Config.Models.Find(ModelKey);
		if (Params && !Params->ModelName.IsEmpty())
		{
			Request.ModelConfig = MakeShared<FJsonObject>();
			Request.ModelConfig->SetStringField(TEXT("model_name"), Params->ModelName);
			if (Params->Temperature.IsSet())
			{
				Request.ModelConfig->SetNumberField(TEXT("temperature"), Params->Temperature.GetValue());
			}
			if (Params->TopP.IsSet())
			{
				Request.ModelConfig->SetNumberField(TEXT("top_p"), Params->TopP.GetValue());
			}
		}
	}

	const FString TaskPreset = TaskPresetMap.FindRef(ModelKey, DefaultTaskPreset);

	const int64 TokenCost = EstimateCaptionTokenCost(Request);
	UE_LOGF(LogSemanticSearch, Verbose, "Caption request token estimate: %lld (%ls)",
		TokenCost, *Request.AssetPath);

	// Build multipart body for caption request
	FString Boundary;
	TArray<uint8> Body = BuildMultipartBody(Request, TaskPreset, Boundary);

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Http = HttpClient.CreateRetryRequest(/*bRetryRateLimited*/ RequestOwner != nullptr);
	ConfigureJsonPostRequest(Http, Config.CaptionURL);
	Http->SetHeader(TEXT("Content-Type"),
		FString::Printf(TEXT("multipart/form-data; boundary=%s"), *Boundary));
	Http->SetContent(MoveTemp(Body));

	DispatchHttpJsonRequest<FCaptionResponse>(Http, HttpClient.GetCaptionQueue(), RequestOwner, MoveTemp(InOnComplete),
		[](const TSharedRef<FJsonObject>& Json, FCaptionResponse& Response)
		{
			if (!Json->TryGetStringField(TEXT("caption"), Response.Caption))
			{
				Response.ErrorMessage = TEXT("Missing 'caption' in response");
				return;
			}

			const TArray<TSharedPtr<FJsonValue>>* TagsArray;
			if (Json->TryGetArrayField(TEXT("tags"), TagsArray))
			{
				for (const TSharedPtr<FJsonValue>& Val : *TagsArray)
				{
					FString Tag;
					if (Val->TryGetString(Tag))
					{
						Response.Keywords.Add(Tag);
					}
				}
			}

			// The content filter returns 200 with an empty caption and no tags
			if (Response.Caption.IsEmpty() && Response.Keywords.IsEmpty())
			{
				Response.ErrorMessage = TEXT("Empty caption and tags (possible content filter hit)");
			}
		},
		TokenCost);
}

void FLociEmbeddingProvider::GenerateEmbeddingAsync(
	const FStringView Text,
	FOnEmbeddingComplete&& InOnComplete,
	DerivedData::FRequestOwner* RequestOwner)
{
	TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("text"), FString(Text));
	Payload->SetNumberField(TEXT("dimensions"), Config.EmbeddingDimension);

	FString PayloadStr;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&PayloadStr);
	FJsonSerializer::Serialize(Payload, Writer);

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Http = HttpClient.CreateRetryRequest(/*bRetryRateLimited*/ RequestOwner != nullptr);
	ConfigureJsonPostRequest(Http, Config.EmbedURL);
	Http->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Http->SetContentAsString(PayloadStr);

	DispatchHttpJsonRequest<FEmbeddingResponse>(Http, HttpClient.GetEmbedQueue(), RequestOwner, MoveTemp(InOnComplete),
		[Dimension = Config.EmbeddingDimension](const TSharedRef<FJsonObject>& Json, FEmbeddingResponse& Response)
		{
			const TArray<TSharedPtr<FJsonValue>>* EmbArray;
			if (!Json->TryGetArrayField(TEXT("embedding"), EmbArray))
			{
				Response.ErrorMessage = TEXT("Missing 'embedding' in response");
				return;
			}
			if (EmbArray->Num() != Dimension)
			{
				Response.ErrorMessage = FString::Printf(TEXT("Embedding has %d values, expected %d"), EmbArray->Num(), Dimension);
				return;
			}

			Response.Embedding.Reserve(EmbArray->Num());
			for (const TSharedPtr<FJsonValue>& Val : *EmbArray)
			{
				double Num;
				if (Val->TryGetNumber(Num))
				{
					Response.Embedding.Add(static_cast<float>(Num));
				}
				else
				{
					Response.Embedding.Empty();
					Response.ErrorMessage = TEXT("Invalid value in embedding array");
					return;
				}
			}

			const TSharedPtr<FJsonObject>* MetadataObj;
			if (Json->TryGetObjectField(TEXT("metadata"), MetadataObj))
			{
				(*MetadataObj)->TryGetStringField(TEXT("model_name"), Response.ModelVersion);
			}
		});
}

void FLociEmbeddingProvider::CancelAllPendingRequests()
{
	HttpClient.CancelAllPendingRequests();
}

TArray<uint8> FLociEmbeddingProvider::BuildMultipartBody(
	const FCaptionRequest& Request, const FString& TaskPreset, FString& OutBoundary) const
{
	OutBoundary = FString::Printf(TEXT("----UE%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));

	TArray<uint8> Body;
	const FString Delim = FString::Printf(TEXT("--%s\r\n"), *OutBoundary);
	const FString End   = FString::Printf(TEXT("--%s--\r\n"), *OutBoundary);

	auto Append = [&Body](const FString& S)
	{
		FTCHARToUTF8 Utf8(*S);
		Body.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	};

	// media file parts
	for (int32 i = 0; i < Request.AssetMedia.Num(); ++i)
	{
		const FAssetMedia& M = Request.AssetMedia[i];
		if (M.Data.Num() == 0) continue;

		FString Ext = TEXT("bin");
		if      (M.MimeType == TEXT("image/png"))          Ext = TEXT("png");
		else if (M.MimeType == TEXT("image/jpeg"))         Ext = TEXT("jpg");
		else if (M.MimeType == TEXT("application/json"))   Ext = TEXT("json");
		else if (M.MimeType.StartsWith(TEXT("text/")))     Ext = TEXT("txt");
		else if (M.MimeType.StartsWith(TEXT("audio/")))	  Ext = TEXT("wav");

		Append(Delim);
		Append(FString::Printf(TEXT("Content-Disposition: form-data; name=\"media\"; filename=\"media_%d.%s\"\r\n"), i, *Ext));
		Append(FString::Printf(TEXT("Content-Type: %s\r\n\r\n"), *M.MimeType));
		Body.Append(M.Data.GetData(), M.Data.Num());
		Append(TEXT("\r\n"));
	}

	// task_preset
	Append(Delim);
	Append(TEXT("Content-Disposition: form-data; name=\"task_preset\"\r\n\r\n"));
	Append(FString::Printf(TEXT("%s\r\n"), *TaskPreset));

	
	// model_config
	if (Request.ModelConfig.IsValid())
	{
		FString ModelConfigStr;
		TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Wr =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&ModelConfigStr);
		FJsonSerializer::Serialize(Request.ModelConfig.ToSharedRef(), Wr);

		Append(Delim);
		Append(TEXT("Content-Disposition: form-data; name=\"model_config\"\r\n\r\n"));
		Append(FString::Printf(TEXT("%s\r\n"), *ModelConfigStr));
	}
	
	// user_prompt
	if (!Request.UserPrompt.IsEmpty())
	{
		Append(Delim);
		Append(TEXT("Content-Disposition: form-data; name=\"user_prompt\"\r\n\r\n"));
		Append(FString::Printf(TEXT("%s\r\n"), *Request.UserPrompt));
	}

	// metadata — merge asset_path and asset_class into the metadata JSON
	{
		TSharedPtr<FJsonObject> MetadataJson = Request.Metadata.IsValid()
			? MakeShared<FJsonObject>(*Request.Metadata)
			: MakeShared<FJsonObject>();

		if (!Request.AssetPath.IsEmpty())
		{
			MetadataJson->SetStringField(TEXT("asset_path"), Request.AssetPath);
		}
		if (!Request.AssetType.IsEmpty())
		{
			MetadataJson->SetStringField(TEXT("asset_class"), Request.AssetType);
		}

		if (MetadataJson->Values.Num() > 0)
		{
			FString MetaStr;
			TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Wr =
				TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&MetaStr);
			FJsonSerializer::Serialize(MetadataJson.ToSharedRef(), Wr);

			Append(Delim);
			Append(TEXT("Content-Disposition: form-data; name=\"metadata\"\r\n\r\n"));
			Append(FString::Printf(TEXT("%s\r\n"), *MetaStr));
		}
	}

	Append(End);
	return Body;
}
}
