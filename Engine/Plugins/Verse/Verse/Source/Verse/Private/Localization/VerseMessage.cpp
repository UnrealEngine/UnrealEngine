// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Localization/VerseMessage.h"

#include "Serialization/PropertyLocalizationDataGathering.h"
#include "VerseVM/VVMNames.h"

namespace Private
{
#if WITH_EDITORONLY_DATA
	void GatherForLocalization(const FString& SourceLocation, const verse::message* const MessageObj, FPropertyLocalizationDataGatherer& PropertyLocalizationDataGatherer, const EPropertyLocalizationGathererTextFlags GatherTextFlags)
	{
		auto FindOrAddTextData = [MessageObj, &PropertyLocalizationDataGatherer](const FString& InText) -> FGatherableTextData&
			{
				check(!InText.IsEmpty());

				FTextSourceData SourceData;
				SourceData.SourceString = InText;

				auto& GatherableTextDataArray = PropertyLocalizationDataGatherer.GetGatherableTextDataArray();
				FGatherableTextData* GatherableTextData = GatherableTextDataArray.FindByPredicate([&](const FGatherableTextData& Candidate)
					{
						return Candidate.SourceData.SourceString.Equals(SourceData.SourceString, ESearchCase::CaseSensitive) &&
							Candidate.SourceData.SourceStringMetaData == SourceData.SourceStringMetaData;
					});
				if (!GatherableTextData)
				{
					GatherableTextData = &GatherableTextDataArray[GatherableTextDataArray.AddDefaulted()];
					GatherableTextData->SourceData = SourceData;
				}

				return *GatherableTextData;
			};

		FString KeyString = VerseStringToFString(MessageObj->Key);
		FString DefaultTextString = VerseStringToFString(MessageObj->DefaultText);
		
		if (!DefaultTextString.IsEmpty() && !KeyString.IsEmpty())
		{
			FGatherableTextData& GatherableTextData = FindOrAddTextData(DefaultTextString);

			FTextSourceSiteContext& SourceSiteContext = GatherableTextData.SourceSiteContexts[GatherableTextData.SourceSiteContexts.AddDefaulted()];
			SourceSiteContext.KeyName = KeyString;
			SourceSiteContext.SiteDescription = SourceLocation;
			SourceSiteContext.IsEditorOnly = false;
			SourceSiteContext.IsOptional = false;
		}
	}

	void GatherVerseMessageForLocalization(const UObject* const Object, FPropertyLocalizationDataGatherer& PropertyLocalizationDataGatherer, const EPropertyLocalizationGathererTextFlags GatherTextFlags)
	{
		const verse::message * const MessageObj = CastChecked<verse::message>(Object);
		const FString SourceLocation = Object->GetPathName();
		GatherForLocalization(SourceLocation, MessageObj, PropertyLocalizationDataGatherer, GatherTextFlags);
	}

#endif
}

namespace verse
{
 	message::message()
 	{
 #if WITH_EDITORONLY_DATA
		static const FAutoRegisterLocalizationDataGatheringCallback AutomaticRegistrationOfLocalizationGatherer(message::StaticClass(), &Private::GatherVerseMessageForLocalization);
 #endif
 	}
}
