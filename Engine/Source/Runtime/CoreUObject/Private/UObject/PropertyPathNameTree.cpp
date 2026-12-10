// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UObject/PropertyPathNameTree.h"

#include "Hash/Blake3.h"
#include "Misc/StringBuilder.h"
#include "Templates/TypeHash.h"
#include "UObject/UObjectThreadContext.h"

namespace UE
{

void FPropertyPathNameTree::Empty()
{
	Nodes.Empty();
}

FPropertyPathNameTree::FNode FPropertyPathNameTree::Add(const FPropertyPathName& Path, int32 StartIndex)
{
	if (const int32 SegmentCount = Path.GetSegmentCount(); StartIndex < SegmentCount)
	{
		FPropertyPathNameSegment Segment = Path.GetSegment(StartIndex);
		FValue& Child = Nodes.FindOrAdd({Segment.Name, Segment.Type});
		if (++StartIndex < SegmentCount)
		{
			if (!Child.SubTree)
			{
				Child.SubTree = MakeUnique<FPropertyPathNameTree>();
			}
			return Child.SubTree->Add(Path, StartIndex);
		}
		return {&Child};
	}
	return {};
}

bool FPropertyPathNameTree::Remove(const FPropertyPathName& Path, int32 StartIndex)
{
	if (const int32 SegmentCount = Path.GetSegmentCount(); StartIndex < SegmentCount)
	{
		FPropertyPathNameSegment Segment = Path.GetSegment(StartIndex);
		if (FValue* Child = Nodes.Find({ Segment.Name, Segment.Type }))
		{
			if (++StartIndex >= SegmentCount)
			{
				Nodes.Remove({ Segment.Name, Segment.Type });
				return true;
			}
			else if (Child->SubTree && Child->SubTree->Remove(Path, StartIndex))
			{
				// if the node is tagless and childless after the operation, remove it too
				if (Child->Tag.Name.IsNone() && Child->SubTree->Nodes.IsEmpty())
				{
					Nodes.Remove({ Segment.Name, Segment.Type });
				}
				return true;
			}
		}
	}
	return false;
}

FPropertyPathNameTree::FNode FPropertyPathNameTree::Find(const FPropertyPathName& Path, int32 StartIndex)
{
	if (const int32 SegmentCount = Path.GetSegmentCount(); StartIndex < SegmentCount)
	{
		FPropertyPathNameSegment Segment = Path.GetSegment(StartIndex);
		if (FValue* Child = Nodes.Find({Segment.Name, Segment.Type}))
		{
			if (++StartIndex >= SegmentCount)
			{
				return {Child};
			}
			if (Child->SubTree)
			{
				return Child->SubTree->Find(Path, StartIndex);
			}
		}
	}
	return {};
}

#if UE_INTERNAL_UNIVERSAL_PLACEHOLDERS
static constexpr int32 MaxRecordedArrayIndex = 1024;
#endif // UE_INTERNAL_UNIVERSAL_PLACEHOLDERS

void FPropertyPathNameTree::FNode::SetTag(const FPropertyTag& Tag)
{
	if (FValue* LocalValue = const_cast<FValue*>(Value))
	{
		if (LocalValue->Tag.Name.IsNone())
		{
			// Copy the tag and reset values that may vary between tags with the same path.
			LocalValue->Tag = Tag;
			LocalValue->Tag.Size = 0;
			LocalValue->Tag.ArrayIndex = INDEX_NONE;
			LocalValue->Tag.SizeOffset = INDEX_NONE;
			LocalValue->Tag.BoolVal = 0;
			LocalValue->Tag.SerializeType = EPropertyTagSerializeType::Unknown;
			LocalValue->Tag.SavedTagFlags = 0;
			LocalValue->Tag.SavedSerializeType = EPropertyTagSerializeType::Unknown;
#if UE_INTERNAL_UNIVERSAL_PLACEHOLDERS
			// The instance data object type built from this tree needs the static array size of
			// the property and whether its values were written by a native serializer. The index
			// is bounded because a speculative probe of a binary payload can read a garbage tag.
			LocalValue->Tag.ArrayIndex = Tag.ArrayIndex < MaxRecordedArrayIndex ? Tag.ArrayIndex : 0;
			LocalValue->Tag.SerializeType = Tag.SerializeType;
#endif // UE_INTERNAL_UNIVERSAL_PLACEHOLDERS
		}
		else
		{
#if UE_INTERNAL_UNIVERSAL_PLACEHOLDERS
			if (Tag.ArrayIndex > LocalValue->Tag.ArrayIndex && Tag.ArrayIndex < MaxRecordedArrayIndex)
			{
				LocalValue->Tag.ArrayIndex = Tag.ArrayIndex;
			}
			if (Tag.SerializeType == EPropertyTagSerializeType::BinaryOrNative)
			{
				LocalValue->Tag.SerializeType = Tag.SerializeType;
			}
			// Speculative probes of binary payloads (see FStructProperty::LoadTypeName)
			// parse bytes that were never tagged data, so two probes can record the
			// same garbage path with different types. The probe's failure is detected
			// and recovered from later, by FPropertyTag::SerializeTaggedProperty -
			// a mismatch here is expected noise in that mode, not data loss.
			const FUObjectSerializeContext* SerializeContext = FUObjectThreadContext::Get().GetSerializeContext();
			if (SerializeContext && SerializeContext->bIsLoadingToUnknownPropertyTree)
			{
				UE_CLOGF(LocalValue->Tag.GetType() != Tag.GetType(),
					LogCore, Verbose, "Tag mismatch in property path name tree during speculative load for property %ls of type %ls.",
					*WriteToString<32>(Tag.Name), *WriteToString<64>(Tag.GetType()));
			}
			else
#endif // UE_INTERNAL_UNIVERSAL_PLACEHOLDERS
			{
				ensureMsgf(LocalValue->Tag.GetType() == Tag.GetType(),
					TEXT("Tag mismatch in property path name tree for property %s of type %s."),
					*WriteToString<32>(Tag.Name), *WriteToString<64>(Tag.GetType()));
			}
		}
	}
}

void AppendHash(FBlake3& Builder, const FPropertyPathNameTree& Tree)
{
	TArray<FPropertyPathNameTree::FKey, TInlineAllocator<16>> Keys;
	Tree.Nodes.GetKeys(Keys);
	Keys.Sort();

	for (const FPropertyPathNameTree::FKey& Key : Keys)
	{
		AppendHash(Builder, Key.Name);
		AppendHash(Builder, Key.Type);

		const FPropertyPathNameTree::FValue& Value = Tree.Nodes.FindChecked(Key);

		// Most of the tag is represented in the key and does not need to be hashed twice.
		// SerializeType is excluded because it records how a value was serialized rather than anything about the schema
		// (except below, where it shapes the instance data object type).
		Builder.Update(&Value.Tag.PropertyGuid, sizeof(Value.Tag.PropertyGuid));
#if UE_INTERNAL_UNIVERSAL_PLACEHOLDERS
		// All three shape the instance data object type built from this tree: the static array
		// size, the flag the tag was loaded under and whether its payload was tagged data.
		const uint8 bNativeSerialized = Value.Tag.SerializeType == EPropertyTagSerializeType::BinaryOrNative;
		const uint8 SavedSerializeType = static_cast<uint8>(Value.Tag.SavedSerializeType);
		Builder.Update(&Value.Tag.ArrayIndex, sizeof(Value.Tag.ArrayIndex));
		Builder.Update(&bNativeSerialized, sizeof(bNativeSerialized));
		Builder.Update(&SavedSerializeType, sizeof(SavedSerializeType));
#endif // UE_INTERNAL_UNIVERSAL_PLACEHOLDERS

		if (Value.SubTree)
		{
			AppendHash(Builder, *Value.SubTree);
		}
	}
}

} // UE
