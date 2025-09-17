// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterAnalytics.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterBodyIdentity.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanCharacterPipeline.h"
#include "MetaHumanCharacterAssetEditor.h"
#include "MetaHumanCharacterEditorMode.h"
#include "Cloud/MetaHumanARServiceRequest.h"

#include "Editor.h"
#include "EngineAnalytics.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "GeneralProjectSettings.h"
#include "ToolkitBuilder.h"

#include "Subsystems/AssetEditorSubsystem.h"
#include "Tools/UAssetEditor.h"

namespace UE::MetaHuman::Analytics
{
	namespace Private
	{
		const FString EventNamePrefix = TEXT("Editor.MetaHumanCharacter.");

		FString AnonymizeString(const FString& String)
		{
			FSHA1 Sha1;
			Sha1.UpdateWithString(*String, String.Len());
			const FSHAHash HashedName = Sha1.Finalize();
			return HashedName.ToString();
		}

		FString AnonymizeName(const FName& Name)
		{
			return AnonymizeString(Name.ToString());
		}

		FGuid TryGetSessionIdForCharacter(const UMetaHumanCharacter* InMetaHumanCharacter)
		{
			UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
			if (IAssetEditorInstance* AssetEditorInstance = AssetEditorSubsystem->FindEditorForAsset(const_cast<UObject*>(Cast<const UObject>(InMetaHumanCharacter)), false))
			{
				if (UAssetEditor* AssetEditor = static_cast<UAssetEditor*>(AssetEditorInstance))
				{
					UMetaHumanCharacterAssetEditor* MetaHumanAssetEditor = static_cast<UMetaHumanCharacterAssetEditor*>(AssetEditor);
					{
						return MetaHumanAssetEditor->GetSessionGuid();
					}
				}
			}
			return {};
		}

		void SetSessionIdForCharacter(TArray<FAnalyticsEventAttribute>& EventAttributes, const UMetaHumanCharacter* InMetaHumanCharacter)
		{
			//NOTE: we will add the session ID even if it can't be found as 0000.... for now
			FString SessionId = TryGetSessionIdForCharacter(InMetaHumanCharacter).ToString();
			EventAttributes.Add(FAnalyticsEventAttribute(TEXT("SessionId"), SessionId));
		}

		void StartRecordEvent(TArray<FAnalyticsEventAttribute>& EventAttributes, const UMetaHumanCharacter* InMetaHumanCharacter)
		{
			FPrimaryAssetId PrimaryAssetId(*InMetaHumanCharacter->GetPathName(), InMetaHumanCharacter->GetFName());
			const FString PrimaryAssetIdStr = PrimaryAssetId.PrimaryAssetType.GetName().ToString() / PrimaryAssetId.PrimaryAssetName.ToString();
			const UGeneralProjectSettings* GeneralProjectSettings = GetDefault<UGeneralProjectSettings>();
			const FString ProjectInfoStr = GeneralProjectSettings->ProjectID.ToString();
			EventAttributes.Add(FAnalyticsEventAttribute(TEXT("CharacterId"), AnonymizeString(ProjectInfoStr / PrimaryAssetIdStr)));
		}

		void FinishRecordEvent(const FString& EventName, const TArray<FAnalyticsEventAttribute>& EventAttributes)
		{
			check(FEngineAnalytics::IsAvailable());
			const FString FullEventName = EventNamePrefix + EventName;
			FEngineAnalytics::GetProvider().RecordEvent(FullEventName, EventAttributes);
		}

		void RecordBodyTypeInformation(TArray<FAnalyticsEventAttribute>& EventAttributes, const UMetaHumanCharacter* InMetaHumanCharacter)
		{
			if (UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterEditorSubsystem = UMetaHumanCharacterEditorSubsystem::Get())
			{
				TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> BodyState = MetaHumanCharacterEditorSubsystem->GetBodyState(InMetaHumanCharacter);
				EMetaHumanBodyType BodyType = BodyState->GetMetaHumanBodyType();
				if (BodyType == EMetaHumanBodyType::BlendableBody)
				{
					EventAttributes.Add(FAnalyticsEventAttribute(TEXT("BlendableBody"), true));
				}
				else
				{
					EventAttributes.Add(FAnalyticsEventAttribute(TEXT("LegacyBodyType"), static_cast<int32>(BodyType)));
				}
			}
		}
	}

#define NO_ANALYTICS_CIRCUIT_BREAK()\
if (!FEngineAnalytics::IsAvailable()) return

#define EVENT_BEGIN_BODY(EventName)\
	NO_ANALYTICS_CIRCUIT_BREAK();\
	const FString EventNameStr = TEXT(#EventName);\
	TArray<FAnalyticsEventAttribute> EventAttributes;\
	StartRecordEvent(EventAttributes, InMetaHumanCharacter);\
	SetSessionIdForCharacter(EventAttributes, InMetaHumanCharacter)

#define EVENT_END_BODY()\
	FinishRecordEvent(EventNameStr, EventAttributes)

#define BEGIN_RECORD_EVENT(EventName,FuncName,...)\
void Record##FuncName##Event(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter, __VA_ARGS__)\
{\
	EVENT_BEGIN_BODY(EventName);

#define END_RECORD_EVENT()\
	EVENT_END_BODY();\
}

#define DEFINE_RECORD_EVENT(EventName,FuncName)\
void Record##FuncName##Event(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter)\
{\
	EVENT_BEGIN_BODY(EventName);\
	EVENT_END_BODY();\
}

	// Event implementations ==============================================================================================================================
	using namespace Private;

	DEFINE_RECORD_EVENT(New, NewCharacter);
	DEFINE_RECORD_EVENT(OpenEditor, OpenCharacterEditor);
	DEFINE_RECORD_EVENT(CloseEditor, CloseCharacterEditor);

	BEGIN_RECORD_EVENT(Build, BuildPipelineCharacter, const TSubclassOf<UMetaHumanCharacterPipeline> InMaybePipeline)
	{
		if (InMaybePipeline != nullptr)
		{
			EventAttributes.Add(FAnalyticsEventAttribute(TEXT("PipelineID"), AnonymizeString(InMaybePipeline->GetPathName())));
		}
		EventAttributes.Add(FAnalyticsEventAttribute(TEXT("HasSynthesisedTextures"), InMetaHumanCharacter->HasSynthesizedTextures()));
		EventAttributes.Add(FAnalyticsEventAttribute(TEXT("HasHighResolutionTextures"), InMetaHumanCharacter->HasHighResolutionTextures()));

		RecordBodyTypeInformation(EventAttributes, InMetaHumanCharacter);
	}
	END_RECORD_EVENT();

	BEGIN_RECORD_EVENT(Autorig, RequestAutorig, UE::MetaHuman::ERigType RigType)
	{
		EventAttributes.Add(FAnalyticsEventAttribute(TEXT("RigType"), static_cast<int32>(RigType)));
		RecordBodyTypeInformation(EventAttributes, InMetaHumanCharacter);		
	}
	END_RECORD_EVENT();

	BEGIN_RECORD_EVENT(HighResolutionTextures, RequestHighResolutionTextures, ERequestTextureResolution RequestTextureResolution)
	{
		EventAttributes.Add(FAnalyticsEventAttribute(TEXT("Resolution"), static_cast<int32>(RequestTextureResolution)));
	}
	END_RECORD_EVENT();

	DEFINE_RECORD_EVENT(SaveFaceDNA, SaveFaceDNA);
	DEFINE_RECORD_EVENT(SaveBodyDNA, SaveBodyDNA);
	DEFINE_RECORD_EVENT(SaveHighResolutionTextures, SaveHighResolutionTextures);
	DEFINE_RECORD_EVENT(ImportFaceDNA, ImportFaceDNA);
	DEFINE_RECORD_EVENT(ImportBodyDNA, ImportBodyDNA);
	DEFINE_RECORD_EVENT(CreateMeshFromDNA, CreateMeshFromDNA);
	DEFINE_RECORD_EVENT(RemoveFaceRig, RemoveFaceRig);
	
	BEGIN_RECORD_EVENT(WardrobeItemWorn, WardrobeItemWorn, const FName& SlotName, const FName& AssetName)
	{
		EventAttributes.Add(FAnalyticsEventAttribute(TEXT("AssetName"), AnonymizeName(AssetName)));
		EventAttributes.Add(FAnalyticsEventAttribute(TEXT("SlotName"), SlotName.ToString())); //< this doesn't need to be anonymized since it's something *we* have defined
	}
	END_RECORD_EVENT();

	BEGIN_RECORD_EVENT(WardrobeItemPrepared, WardrobeItemPrepared, const FName& SlotName, const FName& AssetName)
	{
		EventAttributes.Add(FAnalyticsEventAttribute(TEXT("AssetName"), AnonymizeName(AssetName)));
		EventAttributes.Add(FAnalyticsEventAttribute(TEXT("SlotName"), SlotName.ToString())); //< this doesn't need to be anonymized since it's something *we* have defined
	}
	END_RECORD_EVENT();

	
	void RecordOnToolStartEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter, const FString& ToolNameString, const FString& ActivePaletteNameString)
	{
		NO_ANALYTICS_CIRCUIT_BREAK();

		if (ToolNameString.Contains(TEXT("Conform")))
		{
			// we ignore this here because we pick the required details up in the RecordConform...events defined below
			return;
		}

		TArray<FAnalyticsEventAttribute> EventAttributes;
		StartRecordEvent(EventAttributes, InMetaHumanCharacter);
		SetSessionIdForCharacter(EventAttributes, InMetaHumanCharacter);

		if (ActivePaletteNameString.Contains(TEXT("Head")))
		{
			EventAttributes.Add(FAnalyticsEventAttribute(TEXT("Type"), TEXT("Face")));
		}
		else if (ActivePaletteNameString.Contains(TEXT("Body")))
		{
			EventAttributes.Add(FAnalyticsEventAttribute(TEXT("Type"), TEXT("Body")));
		}

		static TArray<FString, TInlineAllocator<4>> ToolNameIds =
		{
			TEXT("Blend"),
			TEXT("Sculpt"),
			TEXT("Model"),
			TEXT("Move")
		};

		FString ToolEventId = TEXT("Unknown");
		for (int32 ToolNameIdIndex = 0; ToolNameIdIndex < ToolNameIds.Num(); ToolNameIdIndex++)
		{
			if (ToolNameString.Contains(ToolNameIds[ToolNameIdIndex]))
			{
				ToolEventId = ToolNameIds[ToolNameIdIndex];
				break;
			}
		}
		FinishRecordEvent(TEXT("ToolActivate.") + ToolEventId, EventAttributes);
	}

	void RecordOnToolStartEvent(UMetaHumanCharacterEditorMode* MetaHumanCharacterEditorMode, FToolkitBuilder* ToolkitBuilder, const FString& ToolName)
	{
		if (MetaHumanCharacterEditorMode && ToolkitBuilder)
		{
			if (TObjectPtr<UMetaHumanCharacter> Character = MetaHumanCharacterEditorMode->GetCharacter())
			{
				UE::MetaHuman::Analytics::RecordOnToolStartEvent(Character, ToolName, ToolkitBuilder->GetActivePaletteName().ToString());
			}
		}
	}

	namespace Private
	{
		enum class EConformSource
		{
			DNA,
			Template,
			Identity
		};

		enum class EConformType
		{
			Face,
			Body
		};

		void RecordConformEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter, EConformType ConformType, EConformSource ConformSource)
		{
			EVENT_BEGIN_BODY(ToolActivate.Conform);
			switch (ConformType)
			{
			case EConformType::Face:
				EventAttributes.Add(FAnalyticsEventAttribute(TEXT("Type"), TEXT("Face")));
				break;
			case EConformType::Body:
				EventAttributes.Add(FAnalyticsEventAttribute(TEXT("Type"), TEXT("Body")));
				break;
			default:;
			}
			switch (ConformSource)
			{
			case EConformSource::DNA:
				EventAttributes.Add(FAnalyticsEventAttribute(TEXT("Source"), TEXT("DNA")));
				break;
			case EConformSource::Identity:
				EventAttributes.Add(FAnalyticsEventAttribute(TEXT("Source"), TEXT("Identity")));
				break;
			case EConformSource::Template:
				EventAttributes.Add(FAnalyticsEventAttribute(TEXT("Source"), TEXT("Template")));
				break;
			default:;
			}			
			EVENT_END_BODY();
		}
	}

	void RecordConformFaceFromDnaEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter)
	{
		RecordConformEvent(InMetaHumanCharacter, EConformType::Face, EConformSource::DNA);
	}

	void RecordConformFaceFromTemplateEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter)
	{
		RecordConformEvent(InMetaHumanCharacter, EConformType::Face, EConformSource::Template);
	}

	void RecordConformFaceFromIdentityEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter)
	{
		RecordConformEvent(InMetaHumanCharacter, EConformType::Face, EConformSource::Identity);
	}

	void RecordConformBodyFromDnaEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter)
	{
		RecordConformEvent(InMetaHumanCharacter, EConformType::Body, EConformSource::DNA);
	}

	void RecordConformBodyFromTemplateEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter)
	{
		RecordConformEvent(InMetaHumanCharacter, EConformType::Body, EConformSource::Template);
	}
}

