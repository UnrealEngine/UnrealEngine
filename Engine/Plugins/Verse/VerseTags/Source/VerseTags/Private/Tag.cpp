// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
			// Deprecated, output frozen: the class name with "_Tag" dropped and "_" read as ".".
			FString Name = Tag->GetClass()->GetName();
			Name.RemoveFromEnd(TEXT("_Tag"));
			Name.ReplaceInline(TEXT("_"), TEXT("."));
			return FStringToVerseString(Name);
		}
		
		TOptional<TNonNullPtr<tag>> MakeTagFromSubClass(verse::castable_subtype<tag> SubClass)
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

