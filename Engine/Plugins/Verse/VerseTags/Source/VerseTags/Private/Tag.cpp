// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tag.h"

#include "TagContainer.h"
#include "VerseContentScope.h"
#include "VerseTagTypeInfoContainer.h"
#include "Engine/World.h"

#include "Simulation.Tags.tag_type_info_container.gen.h"

#include "Simulation.Tags.tag.gen.ipp"
#include "Simulation.Tags.tag_base.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(Tag)

namespace verse
{
	namespace Tags
	{
		TOptional<EVerseTrue> Equals(TNonNullPtr<tag> Left, TNonNullPtr<tag> Right)
		{
			return UVerseTagBase::Equals(*Left.Get(), *Right.Get()) ? TOptional<EVerseTrue>{EVerseTrue::Value} : NullOpt;
		}

		string ToString(TNonNullPtr<tag> Tag)
		{
			// return 'prettified' full name e.g. A.B.C
			return FStringToVerseString(Tag->GetSanitizedFullName().ToString());
		}
		
		TOptional<TNonNullPtr<tag>> MakeTagFromSubClass(verse::subtype<tag> SubClass)
		{
			VERSE_TAG_RETURN_IF_NULL_TYPE(SubClass, nullptr, NullOpt);

			if (tag* Tag = Cast<tag>(SubClass.AsUEClassChecked()->GetDefaultObject()))
			{
				return {Tag};
			}
			return NullOpt;
		}

		TOptional<TNonNullPtr<tag>> MakeTag(tag_type_info const& Selector)
		{
			if (TSubclassOf<tag> ResolvedTagClass = TSubclassOf<tag>(Selector.GetInternalType()))
			{
				if (tag* Tag = ResolvedTagClass.GetDefaultObject())
				{
					return {Tag};
				}
			}
			return NullOpt;
		}
	}
}

namespace VerseTagUtils
{
	bool ContainsNullTagType(const Verse::FNativeType& TagType)
	{
		return TagType.IsNullUnsafeDoNotUse();
	}

	bool ContainsNullTagType(TArrayView<const verse::castable_subtype<verse::tag>> TagTypes)
	{
		for (const verse::castable_subtype<verse::tag>& TagType : TagTypes)
		{
			if (ContainsNullTagType(TagType))
			{
				return true;
			}
		}

		return false;
	}
}

bool UVerseTagBase::Equals(const UVerseTagBase& Left, const UVerseTagBase& Right)
{
	return Left.GetClass() == Right.GetClass();
}

FVerseTagTypeInfo UVerseTagBase::GetTagTypeInfo() const
{
	TSubclassOf<UVerseTagBase> Subclass = GetClass();
	return FVerseTagTypeInfo(Subclass);
}

bool UVerseTagBase::IsValid() const
{
	return GetTagTypeInfo().IsValid();
}

FName UVerseTagBase::GetSanitizedFullName() const
{
	if (UClass* Class = GetClass())
	{
		FString ClassName = Class->GetName();
		
		// Strip out _Tag and replace all _ with . to produce a string in familiar tag format. "A.B.C"
		ClassName.RemoveFromEnd(TEXT("_Tag"));
		ClassName.ReplaceInline(TEXT("_"), TEXT("."));
		return FName(ClassName);

	}
	return NAME_None;
}

FName UVerseTagBase::GetSanitizedLeafNodeName() const
{
	FString MyName = GetSanitizedFullName().ToString();
	
	int32 FinalSectionStartIndex = 0;

	if (MyName.FindLastChar(TEXT('.'), FinalSectionStartIndex))
	{
		return FName(MyName.RightChop(FinalSectionStartIndex + 1));
	}

	return FName(MyName);
}

