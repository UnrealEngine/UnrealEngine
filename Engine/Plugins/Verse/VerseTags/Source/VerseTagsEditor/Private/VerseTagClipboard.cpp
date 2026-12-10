// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTagClipboard.h"

#include "IVerseTagHolder.h"
#include "PropertyEditorClipboard.h"
#include "ScopedTransaction.h"
#include "Tag.h"
#include "UObject/UObjectGlobals.h"
#include "VerseTagTypeInfo.h"

#define LOCTEXT_NAMESPACE "VerseTagClipboard"

DEFINE_LOG_CATEGORY_STATIC(LogVerseTagClipboard, Log, All);

namespace VerseTagClipboardLocals
{
	using namespace UE::VerseTagsEditorUIUtil;

	/** The property names a tag property exports under: ExportTagTypes, tag_type_info, and both containers. */
	static const TCHAR* const TagValueKeys[] = { TEXT("Tags"), TEXT("InternalTag"), TEXT("InternalTags") };

	/** True when Inner holds one "Key=Value" pair with balanced parentheses and closed quotes, and no further pair after a top-level comma. */
	static bool IsSingleTopLevelValue(const FString& Inner)
	{
		int32 Depth = 0;
		bool bInQuotes = false;
		for (const TCHAR Char : Inner)
		{
			if (Char == TEXT('"'))
			{
				bInQuotes = !bInQuotes;
			}
			else if (!bInQuotes)
			{
				if (Char == TEXT('('))
				{
					++Depth;
				}
				else if (Char == TEXT(')'))
				{
					if (--Depth < 0)
					{
						return false;
					}
				}
				else if (Char == TEXT(',') && Depth == 0)
				{
					return false;
				}
			}
		}
		return Depth == 0 && !bInQuotes;
	}

	/** The value text of Text when it is a single exported tag property, "(Key=Value)" with Key one of TagValueKeys. */
	static bool ExtractTagValueText(const FString& Text, FString& OutValueText)
	{
		const FString Trimmed = Text.TrimStartAndEnd();
		if (Trimmed.Len() < 2 || Trimmed[0] != TEXT('(') || Trimmed[Trimmed.Len() - 1] != TEXT(')'))
		{
			return false;
		}

		const FString Inner = Trimmed.Mid(1, Trimmed.Len() - 2);
		int32 EqualsIndex = INDEX_NONE;
		if (!Inner.FindChar(TEXT('='), EqualsIndex) || !IsSingleTopLevelValue(Inner))
		{
			return false;
		}

		const FString Key = Inner.Left(EqualsIndex).TrimStartAndEnd();
		for (const TCHAR* TagValueKey : TagValueKeys)
		{
			if (Key == TagValueKey)
			{
				OutValueText = Inner.Mid(EqualsIndex + 1);
				return true;
			}
		}
		return false;
	}

	/** The tag class an object path names, either the class itself or one of its instances. */
	static UClass* FindTagClass(const FString& Path)
	{
		if (UClass* Class = FindObject<UClass>(nullptr, *Path))
		{
			return Class->IsChildOf<UVerseTagBase>() ? Class : nullptr;
		}

		if (const UVerseTagBase* Instance = FindObject<UVerseTagBase>(nullptr, *Path))
		{
			return Instance->GetClass();
		}

		return nullptr;
	}

	/** True for the class-of-class prefix a details-panel export puts before each object path, e.g. /Script/CoreUObject.VerseClass. */
	static bool IsMetaClassPath(const FString& Path)
	{
		const UClass* Class = FindObject<UClass>(nullptr, *Path);
		return Class && Class->IsChildOf<UClass>();
	}

	/** ParseTagTypes plus what a paste needs: at least one tag type, and exactly one for a single-tag holder. */
	static bool ParseTagTypesForPaste(const FString& Text, TArray<FVerseTagTypeInfo>& OutTagTypes, TArray<FString>& OutDroppedPaths, bool bSingleTag)
	{
		if (!Clipboard::ParseTagTypes(Text, OutTagTypes, &OutDroppedPaths) || OutTagTypes.IsEmpty())
		{
			return false;
		}
		return !bSingleTag || OutTagTypes.Num() == 1;
	}

	static FString ReadClipboardText()
	{
		FString Text;
		FPropertyEditorClipboard::ClipboardPaste(Text);
		return Text;
	}

	static void AddTagTypes(TConstArrayView<TSharedPtr<IVerseTagHolder>> TagHolders, TConstArrayView<FVerseTagTypeInfo> TagTypes)
	{
		FScopedTransaction Transaction(LOCTEXT("PasteTags_Transaction", "Paste Verse Tags"));

		for (const TSharedPtr<IVerseTagHolder>& TagHolder : TagHolders)
		{
			if (!TagHolder || !TagHolder->IsValid())
			{
				continue;
			}

			TagHolder->MarkAsTransactionalForTagChange();
			for (const FVerseTagTypeInfo& TagType : TagTypes)
			{
				if (!TagHolder->ContainsTag(TagType))
				{
					TagHolder->AddTag(TagType);
				}
			}
		}
	}
}

namespace UE::VerseTagsEditorUIUtil::Clipboard
{
	FString ExportTagTypes(TConstArrayView<FVerseTagTypeInfo> TagTypes)
	{
		TArray<FString> Paths;
		for (const FVerseTagTypeInfo& TagType : TagTypes)
		{
			if (TagType.IsValid())
			{
				Paths.Add(FString::Printf(TEXT("\"%s\""), *TagType.GetInternalType()->GetPathName()));
			}
		}
		return FString::Printf(TEXT("(Tags=(%s))"), *FString::Join(Paths, TEXT(",")));
	}

	bool ParseTagTypes(const FString& Text, TArray<FVerseTagTypeInfo>& OutTagTypes, TArray<FString>* OutDroppedPaths)
	{
		OutTagTypes.Reset();
		if (OutDroppedPaths)
		{
			OutDroppedPaths->Reset();
		}

		FString ValueText;
		if (!VerseTagClipboardLocals::ExtractTagValueText(Text, ValueText))
		{
			return false;
		}

		static const TCHAR* Delimiters[] = { TEXT("\""), TEXT("'"), TEXT("("), TEXT(")"), TEXT(","), TEXT(" "), TEXT("\t"), TEXT("\r"), TEXT("\n") };
		TArray<FString> Tokens;
		ValueText.ParseIntoArray(Tokens, Delimiters, UE_ARRAY_COUNT(Delimiters), true);

		// Only object paths can name a tag; a real export also carries nested property names, map keys and None as tokens.
		for (const FString& Token : Tokens)
		{
			if (!Token.StartsWith(TEXT("/")) || VerseTagClipboardLocals::IsMetaClassPath(Token))
			{
				continue;
			}

			const FVerseTagTypeInfo TagType(VerseTagClipboardLocals::FindTagClass(Token));
			if (TagType.IsInstantiable())
			{
				OutTagTypes.AddUnique(TagType);
			}
			else if (OutDroppedPaths)
			{
				OutDroppedPaths->Add(Token);
			}
		}

		return true;
	}

	void CopyTagTypes(TConstArrayView<TSharedPtr<IVerseTagHolder>> TagHolders)
	{
		for (const TSharedPtr<IVerseTagHolder>& TagHolder : TagHolders)
		{
			if (TagHolder && TagHolder->IsValid())
			{
				TArray<FVerseTagTypeInfo> TagTypes;
				TagHolder->GetValidTagTypeInfos(TagTypes);
				FPropertyEditorClipboard::ClipboardCopy(*ExportTagTypes(TagTypes));
				return;
			}
		}
	}

	bool CanPasteTagTypes(bool bSingleTag)
	{
		TArray<FVerseTagTypeInfo> TagTypes;
		TArray<FString> DroppedPaths;
		return VerseTagClipboardLocals::ParseTagTypesForPaste(VerseTagClipboardLocals::ReadClipboardText(), TagTypes, DroppedPaths, bSingleTag);
	}

	bool PasteTagTypes(TConstArrayView<TSharedPtr<IVerseTagHolder>> TagHolders, bool bSingleTag)
	{
		return PasteTagTypesFromText(TagHolders, VerseTagClipboardLocals::ReadClipboardText(), bSingleTag);
	}

	bool PasteTagTypesFromText(TConstArrayView<TSharedPtr<IVerseTagHolder>> TagHolders, const FString& Text, bool bSingleTag)
	{
		TArray<FVerseTagTypeInfo> TagTypes;
		TArray<FString> DroppedPaths;
		if (!VerseTagClipboardLocals::ParseTagTypesForPaste(Text, TagTypes, DroppedPaths, bSingleTag))
		{
			return false;
		}

		for (const FString& DroppedPath : DroppedPaths)
		{
			UE_LOGF(LogVerseTagClipboard, Log, "Paste skipped %ls, it does not name an instantiable tag type.", *DroppedPath);
		}

		VerseTagClipboardLocals::AddTagTypes(TagHolders, TagTypes);
		return true;
	}
}

#undef LOCTEXT_NAMESPACE
