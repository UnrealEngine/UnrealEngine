// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterAnalytics.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterBodyIdentity.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanCharacterPipeline.h"
#include "Cloud/MetaHumanARServiceRequest.h"

#include "EngineAnalytics.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"

namespace UE::MetaHuman::Analytics
{		
	namespace
	{
		const FString EventNamePrefix = TEXT("Editor.MetaHumanCharacter.");

		void StartRecordEvent(TArray<FAnalyticsEventAttribute>& EventAttributes, UMetaHumanCharacter* InMetaHumanCharacter)
		{
			// Like FString UMetaHumanIdentity::GetHashedIdentityAssetID() 
			FPrimaryAssetId PrimaryAssetId(InMetaHumanCharacter->GetClass()->GetFName(), InMetaHumanCharacter->GetFName());
			FString PrimaryAssetIdStr = PrimaryAssetId.PrimaryAssetType.GetName().ToString() / PrimaryAssetId.PrimaryAssetName.ToString();
			FSHA1 PrimaryAssetIdSha1;
			PrimaryAssetIdSha1.UpdateWithString(*PrimaryAssetIdStr, PrimaryAssetIdStr.Len());
			const FSHAHash IdentityIDHash = PrimaryAssetIdSha1.Finalize();
			EventAttributes.Add(FAnalyticsEventAttribute(TEXT("CharacterId"), IdentityIDHash.ToString()));
		}

		void FinishRecordEvent(const FString& EventName, const TArray<FAnalyticsEventAttribute>& EventAttributes)
		{
			check(FEngineAnalytics::IsAvailable());
			const FString FullEventName = EventNamePrefix + EventName;
			FEngineAnalytics::GetProvider().RecordEvent(FullEventName, EventAttributes);
		}

		void RecordBodyTypeInformation(TArray<FAnalyticsEventAttribute>& EventAttributes, UMetaHumanCharacter* InMetaHumanCharacter)
		{
			if (UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterEditorSubsystem = UMetaHumanCharacterEditorSubsystem::Get())
			{
				TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> BodyState = MetaHumanCharacterEditorSubsystem->GetBodyState(InMetaHumanCharacter);
				EMetaHumanCharacterBodySystem BodySystem = BodyState->GetBodyType();
				switch (BodySystem)
				{
				case EMetaHumanCharacterBodySystem::Legacy:
				{
					EMetaHumanBodyType BodyType = BodyState->GetLegacyBodyType();
					EventAttributes.Add(FAnalyticsEventAttribute(TEXT("LegacyBodyType"), static_cast<int32>(BodyType)));
				}
				break;
				case EMetaHumanCharacterBodySystem::Blendable:
				{
					EventAttributes.Add(FAnalyticsEventAttribute(TEXT("BlendableBody"), true));
				}
				break;
				default:;
				}
			}
		}
	}

#define MH_CLOUD_CIRCUIT_BREAK_NO_ANALYTICS()\
if (!FEngineAnalytics::IsAvailable()) return

	void RecordNewCharacterEvent(TNotNull<UMetaHumanCharacter*> InMetaHumanCharacter)
	{
		MH_CLOUD_CIRCUIT_BREAK_NO_ANALYTICS();

		TArray<FAnalyticsEventAttribute> EventAttributes;
		StartRecordEvent(EventAttributes, InMetaHumanCharacter);
		FinishRecordEvent(TEXT("New"), EventAttributes);
	}

	void RecordOpenCharacterEditorEvent(TNotNull<UMetaHumanCharacter*> InMetaHumanCharacter)
	{
		MH_CLOUD_CIRCUIT_BREAK_NO_ANALYTICS();

		TArray<FAnalyticsEventAttribute> EventAttributes;
		StartRecordEvent(EventAttributes, InMetaHumanCharacter);		
		FinishRecordEvent(TEXT("OpenEditor"), EventAttributes);
	}

	void RecordBuildPipelineCharacterEvent(TNotNull<UMetaHumanCharacter*> InMetaHumanCharacter, const TSubclassOf<UMetaHumanCharacterPipeline> InMaybePipeline)
	{
		MH_CLOUD_CIRCUIT_BREAK_NO_ANALYTICS();

		TArray<FAnalyticsEventAttribute> EventAttributes;
		StartRecordEvent(EventAttributes, InMetaHumanCharacter);
		if (InMaybePipeline!=nullptr)
		{
			FSHA1 PrimaryAssetIdSha1;
			PrimaryAssetIdSha1.UpdateWithString(*InMaybePipeline->GetPathName(), InMaybePipeline->GetPathName().Len());
			EventAttributes.Add(FAnalyticsEventAttribute(TEXT("PipelineID"), PrimaryAssetIdSha1.Finalize().ToString()));
		}
		EventAttributes.Add(FAnalyticsEventAttribute(TEXT("HasSynthesisedTextures"), InMetaHumanCharacter->HasSynthesizedTextures()));
		EventAttributes.Add(FAnalyticsEventAttribute(TEXT("HasHighResolutionTextures"), InMetaHumanCharacter->HasHighResolutionTextures()));

		RecordBodyTypeInformation(EventAttributes, InMetaHumanCharacter);
		FinishRecordEvent(TEXT("Build"), EventAttributes);
	}

	void RecordRequestAutorigEvent(TNotNull<UMetaHumanCharacter*> InMetaHumanCharacter, UE::MetaHuman::ERigType RigType)
	{
		MH_CLOUD_CIRCUIT_BREAK_NO_ANALYTICS();

		TArray<FAnalyticsEventAttribute> EventAttributes;
		StartRecordEvent(EventAttributes, InMetaHumanCharacter);
		EventAttributes.Add(FAnalyticsEventAttribute(TEXT("RigType"), static_cast<int32>(RigType)));
		RecordBodyTypeInformation(EventAttributes, InMetaHumanCharacter);
		FinishRecordEvent(TEXT("Autorig"), EventAttributes);
	}

	void RecordRequestHighResolutionTexturesEvent(TNotNull<UMetaHumanCharacter*> InMetaHumanCharacter, ERequestTextureResolution RequestTextureResolution)
	{
		TArray<FAnalyticsEventAttribute> EventAttributes;
		StartRecordEvent(EventAttributes, InMetaHumanCharacter);
		EventAttributes.Add(FAnalyticsEventAttribute(TEXT("Resolution"), static_cast<int32>(RequestTextureResolution)));
		FinishRecordEvent(TEXT("HighResolutionTextures"), EventAttributes);
	}

	void RecordCreateMeshFromDnaEvent(TNotNull<UMetaHumanCharacter*> InMetaHumanCharacter)
	{
		MH_CLOUD_CIRCUIT_BREAK_NO_ANALYTICS();

		TArray<FAnalyticsEventAttribute> EventAttributes;
		StartRecordEvent(EventAttributes, InMetaHumanCharacter);
		FinishRecordEvent(TEXT("CrateMeshFromDNA"), EventAttributes);
	}

	void RecordSaveFaceDNAEvent(TNotNull<UMetaHumanCharacter*> InMetaHumanCharacter)
	{
		MH_CLOUD_CIRCUIT_BREAK_NO_ANALYTICS();

		TArray<FAnalyticsEventAttribute> EventAttributes;
		StartRecordEvent(EventAttributes, InMetaHumanCharacter);
		FinishRecordEvent(TEXT("SaveFaceDNA"), EventAttributes);
	}

	void RecordSaveBodyDNAEvent(TNotNull<UMetaHumanCharacter*> InMetaHumanCharacter)
	{
		MH_CLOUD_CIRCUIT_BREAK_NO_ANALYTICS();

		TArray<FAnalyticsEventAttribute> EventAttributes;
		StartRecordEvent(EventAttributes, InMetaHumanCharacter);
		FinishRecordEvent(TEXT("SaveBodyDNA"), EventAttributes);
	}

	void RecordSaveHighResolutionTexturesEvent(TNotNull<UMetaHumanCharacter*> InMetaHumanCharacter)
	{
		MH_CLOUD_CIRCUIT_BREAK_NO_ANALYTICS();

		TArray<FAnalyticsEventAttribute> EventAttributes;
		StartRecordEvent(EventAttributes, InMetaHumanCharacter);
		FinishRecordEvent(TEXT("SaveHighResolutionTextures"), EventAttributes);
	}
}

