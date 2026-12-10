// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicEventCollectionEditorSubsystem.h"
#include "SubsonicEventCollectionEditorSubsystemPrivate.h"

#include "AudioEditorScriptingUtils.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicAudioHandleTypes.h"
#include "SubsonicCollectionUtilities.h"
#include "SubsonicDataStoreHandle.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicParameterStore.h"
#include "UObject/Class.h"

#define LOCTEXT_NAMESPACE "SubsonicEventCollectionEditorSubsystem"

namespace UE::Subsonic::EventCollectionEditorSubsystemAudioHandlesPrivate
{
	using namespace UE::Audio::EditorScripting;
	using namespace EventCollectionEditorSubsystemPrivate;

	// The collection that declares the audio handle Name, which Collection shows, or null for one it declares itself.
	const UObject* FindDeclaringCollection(const USubsonicEventCollection& Collection, FName Name)
	{
		const Core::CollectionUtilities::FNameInUse Use = Core::CollectionUtilities::FindParameterInUse(Collection.GetDefinition(), Name);
		return Use.Collection;
	}

	// The type of the audio handle Name that Collection declares itself, raising when it shows no such handle or inherits it,
	// as only the declaring collection edits an audio object.
	const UScriptStruct* FindLocalHandleType(const TCHAR* FunctionName, const USubsonicEventCollection& Collection, FName Name)
	{
		if (Name.IsNone())
		{
			RaiseError(FunctionName, TEXT("Name must not be None"));
			return nullptr;
		}

		const FName BagName = FInstancedPropertyBag::SanitizePropertyName(Name);
		const Core::FSubsonicEventCollectionDefinition& Definition = Collection.GetDefinition();
		const FSubsonicParameterStore* SourceStore = nullptr;
		const FPropertyBagPropertyDesc* Desc = Definition.FindEffectiveCollectionParameterDesc(BagName, SourceStore);
		const UScriptStruct* HandleType = Desc ? Core::DataStoreNames::GetAudioHandleType(*Desc) : nullptr;
		if (!HandleType)
		{
			RaiseError(FunctionName, FString::Printf(TEXT("'%s' has no audio handle '%s' (see AudioHandles in DescribeEventCollection)"), *ToDisplayPath(&Collection), *BagName.ToString()));
			return nullptr;
		}

		if (!Editor::AudioHandleTypes::IsLocalHandle(Definition, *HandleType, BagName))
		{
			const FString DeclaringPath = ToDisplayPath(FindDeclaringCollection(Collection, BagName));
			RaiseError(FunctionName, FString::Printf(TEXT("audio handle '%s' is inherited from '%s', which declares it; call %s on '%s' instead"),
				*BagName.ToString(), *DeclaringPath, FunctionName, *DeclaringPath));
			return nullptr;
		}
		return HandleType;
	}
} // namespace UE::Subsonic::EventCollectionEditorSubsystemAudioHandlesPrivate

namespace UE::Subsonic::EventCollectionEditorSubsystemPrivate
{
	void DescribeAudioHandles(const USubsonicEventCollection& Collection, TArray<FSubsonicAudioHandleDescription>& OutHandles)
	{
		const Core::FSubsonicEventCollectionDefinition& Definition = Collection.GetDefinition();
		Definition.ForEachEffectiveParameter([&Definition, &OutHandles](const FPropertyBagPropertyDesc& Desc, ESubsonicMemberAccess, bool bIsInherited, const Core::FEventCollectionAncestorMetadata& Source)
		{
			const UScriptStruct* HandleType = Core::DataStoreNames::GetAudioHandleType(Desc);
			if (!HandleType)
			{
				return;
			}

			FSubsonicAudioHandleDescription& Handle = OutHandles.AddDefaulted_GetRef();
			Handle.Name = Desc.Name;
			Handle.HandleType = const_cast<UScriptStruct*>(HandleType);
			Handle.bIsLocal = !bIsInherited;
			Handle.Description = Editor::AudioHandleTypes::GetHandleDescription(Definition, Desc.Name);
			if (bIsInherited)
			{
				const UObject* DeclaringCollection = Core::CollectionUtilities::FindReferencedCollectionObject(Definition, Source.CollectionId);
				Handle.DeclaredBy = ToDisplayPath(DeclaringCollection);
			}

			// The tags of the entry that declares it.
			const FSubsonicParameterStore* SourceStore = nullptr;
			const FPropertyBagPropertyDesc* SourceDesc = Definition.FindEffectiveCollectionParameterDesc(Desc.Name, SourceStore);
			const Core::FDataStoreHandle* Value = SourceDesc && SourceStore ? Core::DataStoreNames::FindAudioHandle(*SourceStore, *SourceDesc) : nullptr;
			if (Value)
			{
				Handle.Tags = Value->Tags;
			}
		});

		OutHandles.Sort([](const FSubsonicAudioHandleDescription& A, const FSubsonicAudioHandleDescription& B)
		{
			return A.Name.LexicalLess(B.Name);
		});
	}
} // namespace UE::Subsonic::EventCollectionEditorSubsystemPrivate

namespace UE::Subsonic
{
	void USubsonicEventCollectionEditorSubsystem::SetAudioHandleTags(USubsonicEventCollection* Collection, FName Name, const TArray<FName>& Tags)
	{
		using namespace EventCollectionEditorSubsystemAudioHandlesPrivate;

		if (!ValidateCollection(TEXT("SetAudioHandleTags"), Collection, EAssetAccess::Write) || !FindLocalHandleType(TEXT("SetAudioHandleTags"), *Collection, Name))
		{
			return;
		}

		// Each tag parsed as typed text.
		TArray<FName> ParsedTags;
		for (const FName Tag : Tags)
		{
			const FString TagText = Tag.ToString();
			const FName ParsedTag = Tag.IsNone() ? NAME_None : Editor::AudioHandleTypes::ParseTag(TagText);
			// A blank tag, or one that trims to "None", is refused.
			if (!Tag.IsNone() && ParsedTag.IsNone())
			{
				const FText TagError = Editor::AudioHandleTypes::GetNameError(TagText);
				const FString Reason = TagError.IsEmpty() ? FString(TEXT("a tag must not be blank; leave it out instead")) : TagError.ToString();
				RaiseError(TEXT("SetAudioHandleTags"), FString::Printf(TEXT("can't tag with '%s': %s"), *TagText, *Reason));
				return;
			}
			ParsedTags.Add(ParsedTag);
		}

		const FName BagName = FInstancedPropertyBag::SanitizePropertyName(Name);
		if (!Editor::AudioHandleTypes::WouldChangeHandleTags(Collection->GetDefinition(), BagName, ParsedTags))
		{
			return;
		}

		TransactCollection(*Collection, LOCTEXT("SetAudioHandleTags", "Set Subsonic Audio Handle Tags"), [BagName, &ParsedTags](Core::FSubsonicEventCollectionDefinition& Definition)
		{
			Editor::AudioHandleTypes::SetHandleTags(Definition, BagName, ParsedTags);
		});
	}

	void USubsonicEventCollectionEditorSubsystem::SetAudioHandleDescription(USubsonicEventCollection* Collection, FName Name, const FText& Description)
	{
		using namespace EventCollectionEditorSubsystemAudioHandlesPrivate;

		if (!ValidateCollection(TEXT("SetAudioHandleDescription"), Collection, EAssetAccess::Write) || !FindLocalHandleType(TEXT("SetAudioHandleDescription"), *Collection, Name))
		{
			return;
		}

		const FName BagName = FInstancedPropertyBag::SanitizePropertyName(Name);
		if (!Editor::AudioHandleTypes::WouldChangeHandleDescription(Collection->GetDefinition(), BagName, Description))
		{
			return;
		}

		TransactCollection(*Collection, LOCTEXT("SetAudioHandleDescription", "Set Subsonic Audio Handle Description"), [BagName, &Description](Core::FSubsonicEventCollectionDefinition& Definition)
		{
			Editor::AudioHandleTypes::SetHandleDescription(Definition, BagName, Description);
		});
	}

	TArray<FName> USubsonicEventCollectionEditorSubsystem::GetAudioHandleTagsInUse(USubsonicEventCollection* Collection)
	{
		using namespace EventCollectionEditorSubsystemPrivate;

		if (!ValidateCollection(TEXT("GetAudioHandleTagsInUse"), Collection, EAssetAccess::Read))
		{
			return TArray<FName>();
		}
		return Editor::AudioHandleTypes::CollectTagsInUse(*Collection);
	}

	void USubsonicEventCollectionEditorSubsystem::RenameAudioHandle(USubsonicEventCollection* Collection, UScriptStruct* HandleType, FName OldName, const FString& NewName)
	{
		using namespace EventCollectionEditorSubsystemAudioHandlesPrivate;

		if (!ValidateCollection(TEXT("RenameAudioHandle"), Collection, EAssetAccess::Write))
		{
			return;
		}

		if (!IsAudioHandleType(HandleType))
		{
			RaiseError(TEXT("RenameAudioHandle"), FString::Printf(TEXT("'%s' is not an audio handle type (see AudioHandles in DescribeEventCollection)"), *GetNameSafe(HandleType)));
			return;
		}

		const UScriptStruct* LocalType = FindLocalHandleType(TEXT("RenameAudioHandle"), *Collection, OldName);
		if (!LocalType)
		{
			return;
		}

		// The name as stored, so a case-only rename compares against its spelling, not the caller's.
		const FSubsonicParameterStore* OldStore = nullptr;
		const FPropertyBagPropertyDesc* OldDesc = Collection->GetDefinition().FindEffectiveCollectionParameterDesc(FInstancedPropertyBag::SanitizePropertyName(OldName), OldStore);
		check(OldDesc);
		const FName OldBagName = OldDesc->Name;
		if (LocalType != HandleType)
		{
			RaiseError(TEXT("RenameAudioHandle"), FString::Printf(TEXT("audio handle '%s' is a %s, not a %s; pass its HandleType from AudioHandles in DescribeEventCollection"),
				*OldBagName.ToString(), *Editor::AudioHandleTypes::GetDisplayName(LocalType).ToString(), *Editor::AudioHandleTypes::GetDisplayName(HandleType).ToString()));
			return;
		}

		// Blank names nothing, and a name anything else holds is refused.
		const FText RenameError = Editor::AudioHandleTypes::GetRenameError(Collection->GetDefinition(), NewName, OldBagName);
		const FName NewBagName = Editor::AudioHandleTypes::ParseName(NewName);
		if (!RenameError.IsEmpty() || NewBagName.IsNone())
		{
			const FString Reason = RenameError.IsEmpty() ? FString(TEXT("the new name must not be blank")) : RenameError.ToString();
			RaiseError(TEXT("RenameAudioHandle"), FString::Printf(TEXT("can't rename '%s' to '%s': %s"), *OldBagName.ToString(), *NewName, *Reason));
			return;
		}

		if (OldBagName.IsEqual(NewBagName, ENameCase::CaseSensitive))
		{
			return;
		}

		TransactCollection(*Collection, LOCTEXT("RenameAudioHandle", "Rename Subsonic Audio Handle"), [HandleType, OldBagName, NewBagName](Core::FSubsonicEventCollectionDefinition& Definition)
		{
			Editor::AudioHandleTypes::RenameHandle(Definition, *HandleType, OldBagName, NewBagName);
			Definition.BindAllParameters();
		});
		Editor::AudioHandleTypes::NoteNameUsed(*HandleType, NewBagName);
	}
} // namespace UE::Subsonic

#undef LOCTEXT_NAMESPACE
