// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaData/Record/EntityMetaDataRecordPath.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityMetaDataRecordPath)

#if WITH_EDITORONLY_DATA

#include "Misc/AssertionMacros.h"
#include "Misc/OutputDevice.h"
#include "Misc/StringBuilder.h"
#include "Serialization/Archive.h"
#include "UObject/Class.h"
#include "UObject/PropertyPortFlags.h"

namespace UE::EntityMetaData::Private
{

/** Whether InString holds none of '.', '[', ']' and '"'. */
static bool IsValidSegmentString(FStringView InString)
{
	for (const TCHAR Char : InString)
	{
		if (Char == TEXT('.') || Char == TEXT('[') || Char == TEXT(']') || Char == TEXT('"'))
		{
			return false;
		}
	}
	return true;
}

} // namespace UE::EntityMetaData::Private

FEntityMetaDataRecordPathSegment::FEntityMetaDataRecordPathSegment(FName InName)
{
	// None would read as the string "None"
	if (InName.IsNone())
	{
		return;
	}
	TStringBuilder<256> String;
	InName.AppendString(String);
	// Not an element: the name itself, number suffix kept, with no new name made
	if (!String.ToView().EndsWith(TEXT(']')))
	{
		Field = InName;
		ensureMsgf(IsValid(), TEXT("Entity metadata: '%s' is not the name of one record path segment."), String.ToString());
		return;
	}
	if (TryParse(String.ToView(), *this))
	{
		return;
	}
	// Kept whole: an invalid segment stays distinct from every valid one
	ensureMsgf(false, TEXT("Entity metadata: '%s' is not the name of one record path segment."), String.ToString());
	Field = InName;
}

FEntityMetaDataRecordPathSegment::FEntityMetaDataRecordPathSegment(FName InField, FName InElement)
	: Field(InField)
	, Element(InElement)
{
	ensureMsgf(IsValid(), TEXT("Entity metadata: the record path segment '%s' / '%s' holds a '.', '[', ']' or '\"': its text would read back as another path."), *Field.ToString(), *Element.ToString());
}

bool FEntityMetaDataRecordPathSegment::IsValidName(FName InName)
{
	if (InName.IsNone())
	{
		return true;
	}
	TStringBuilder<256> String;
	InName.AppendString(String);
	return UE::EntityMetaData::Private::IsValidSegmentString(String.ToView());
}

bool FEntityMetaDataRecordPathSegment::IsValid() const
{
	return IsValidName(Field) && IsValidName(Element);
}

void FEntityMetaDataRecordPathSegment::AppendString(FStringBuilderBase& Out) const
{
	Field.AppendString(Out);
	if (IsElement())
	{
		Out << TEXT('[');
		Element.AppendString(Out);
		Out << TEXT(']');
	}
}

FString FEntityMetaDataRecordPathSegment::ToString() const
{
	TStringBuilder<256> String;
	AppendString(String);
	return FString(String.ToView());
}

int32 FEntityMetaDataRecordPathSegment::GetStringLength() const
{
	return int32(Field.GetStringLength()) + (IsElement() ? int32(Element.GetStringLength()) + 2 : 0);
}

bool FEntityMetaDataRecordPathSegment::TryMakeName(FName& OutName) const
{
	if (!IsElement())
	{
		OutName = Field;
		return true;
	}
	if (!FitsInName())
	{
		OutName = NAME_None;
		return false;
	}
	TStringBuilder<256> String;
	AppendString(String);
	OutName = FName(String.ToView());
	return true;
}

FName FEntityMetaDataRecordPathSegment::FindName() const
{
	if (!IsElement())
	{
		return Field;
	}
	if (GetStringLength() >= NAME_SIZE)
	{
		return NAME_None;
	}
	TStringBuilder<256> String;
	AppendString(String);
	return FName(String.ToView(), FNAME_Find);
}

const FProperty* FEntityMetaDataRecordPathSegment::FindFieldIn(const UStruct& InStruct) const
{
	const FName Name = FindName();
	return Name.IsNone() ? nullptr : InStruct.FindPropertyByName(Name);
}

bool FEntityMetaDataRecordPathSegment::TryParse(FStringView InString, FEntityMetaDataRecordPathSegment& OutSegment)
{
	OutSegment = FEntityMetaDataRecordPathSegment();
	int32 Open = INDEX_NONE;
	if (InString.EndsWith(TEXT(']')) && InString.FindChar(TEXT('['), Open))
	{
		const FStringView Field = InString.Left(Open);
		const FStringView Element = InString.Mid(Open + 1, InString.Len() - Open - 2);
		if (!UE::EntityMetaData::Private::IsValidSegmentString(Field) || !UE::EntityMetaData::Private::IsValidSegmentString(Element))
		{
			return false;
		}
		OutSegment.Field = FName(Field);
		OutSegment.Element = FName(Element);
		return true;
	}
	if (!UE::EntityMetaData::Private::IsValidSegmentString(InString))
	{
		return false;
	}
	OutSegment.Field = FName(InString);
	return true;
}

FEntityMetaDataRecordPathSegment FEntityMetaDataRecordPathSegment::Parse(FStringView InSegment)
{
	FEntityMetaDataRecordPathSegment Segment;
	ensureMsgf(TryParse(InSegment, Segment), TEXT("Entity metadata: '%.*s' is not the string of one record path segment."), InSegment.Len(), InSegment.GetData());
	return Segment;
}

FEntityMetaDataRecordPath::FEntityMetaDataRecordPath(const FEntityMetaDataRecordPathSegment& InSegment)
{
	Segments.Add(InSegment);
}

FEntityMetaDataRecordPath::FEntityMetaDataRecordPath(FName InName)
	: FEntityMetaDataRecordPath(FEntityMetaDataRecordPathSegment(InName))
{
}

FEntityMetaDataRecordPath::FEntityMetaDataRecordPath(std::initializer_list<FEntityMetaDataRecordPathSegment> InSegments)
{
	Segments.Append(InSegments.begin(), int32(InSegments.size()));
}

FEntityMetaDataRecordPath FEntityMetaDataRecordPath::Parse(FStringView InText)
{
	FEntityMetaDataRecordPath Path;
	if (!Path.AddSegments(InText))
	{
		return FEntityMetaDataRecordPath();
	}
	return Path;
}

bool FEntityMetaDataRecordPath::AddSegments(FStringView InPath)
{
	while (!InPath.IsEmpty())
	{
		int32 Dot = INDEX_NONE;
		const bool bHasDot = InPath.FindChar(TEXT('.'), Dot);
		const FStringView SegmentString = bHasDot ? InPath.Left(Dot) : InPath;
		InPath.RightChopInline(bHasDot ? Dot + 1 : InPath.Len());
		if (SegmentString.IsEmpty())
		{
			continue;
		}
		FEntityMetaDataRecordPathSegment Segment;
		if (!FEntityMetaDataRecordPathSegment::TryParse(SegmentString, Segment))
		{
			return false;
		}
		Segments.Add(Segment);
	}
	return true;
}

FEntityMetaDataRecordPath FEntityMetaDataRecordPath::GetParent() const
{
	return Left(Segments.Num() - 1);
}

FEntityMetaDataRecordPath FEntityMetaDataRecordPath::Left(int32 InCount) const
{
	FEntityMetaDataRecordPath Result;
	const int32 Count = FMath::Clamp(InCount, 0, Segments.Num());
	Result.Segments.Append(Segments.GetData(), Count);
	return Result;
}

FEntityMetaDataRecordPath FEntityMetaDataRecordPath::Join(const FEntityMetaDataRecordPathSegment& InSegment) const
{
	ensureMsgf(InSegment.IsValid(), TEXT("Entity metadata: the record path segment '%s' / '%s' holds a '.', '[', ']' or '\"': its text would read back as another path."), *InSegment.Field.ToString(), *InSegment.Element.ToString());
	FEntityMetaDataRecordPath Result;
	Result.Segments.Reserve(Segments.Num() + 1);
	Result.Segments.Append(Segments);
	Result.Segments.Add(InSegment);
	return Result;
}

FEntityMetaDataRecordPath FEntityMetaDataRecordPath::Join(FName InName) const
{
	return Join(FEntityMetaDataRecordPathSegment(InName));
}

FEntityMetaDataRecordPath FEntityMetaDataRecordPath::Join(FName InField, FName InElement) const
{
	return Join(FEntityMetaDataRecordPathSegment(InField, InElement));
}

FEntityMetaDataRecordPath FEntityMetaDataRecordPath::Join(const FEntityMetaDataRecordPath& InRelative) const
{
	FEntityMetaDataRecordPath Result = *this;
	Result.Segments.Append(InRelative.Segments);
	return Result;
}

FEntityMetaDataRecordPath FEntityMetaDataRecordPath::RightChop(int32 InCount) const
{
	FEntityMetaDataRecordPath Result;
	const int32 Count = FMath::Clamp(InCount, 0, Segments.Num());
	Result.Segments.Append(Segments.GetData() + Count, Segments.Num() - Count);
	return Result;
}

bool FEntityMetaDataRecordPath::IsUnder(const FEntityMetaDataRecordPath& InOwner) const
{
	if (Segments.Num() <= InOwner.Segments.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < InOwner.Segments.Num(); ++Index)
	{
		if (!(Segments[Index] == InOwner.Segments[Index]))
		{
			return false;
		}
	}
	return true;
}

bool FEntityMetaDataRecordPath::IsAtOrUnder(const FEntityMetaDataRecordPath& InOwner) const
{
	return *this == InOwner || IsUnder(InOwner);
}

void FEntityMetaDataRecordPath::AppendString(FStringBuilderBase& Out) const
{
	for (int32 Index = 0; Index < Segments.Num(); ++Index)
	{
		if (Index > 0)
		{
			Out << TEXT('.');
		}
		Segments[Index].AppendString(Out);
	}
}

FString FEntityMetaDataRecordPath::ToString() const
{
	TStringBuilder<256> String;
	AppendString(String);
	return FString(String.ToView());
}

int32 FEntityMetaDataRecordPath::GetStringLength() const
{
	int32 Length = FMath::Max(Segments.Num() - 1, 0);
	for (const FEntityMetaDataRecordPathSegment& Segment : Segments)
	{
		Length += Segment.GetStringLength();
	}
	return Length;
}

bool FEntityMetaDataRecordPath::LessByText(const FEntityMetaDataRecordPath& A, const FEntityMetaDataRecordPath& B)
{
	TStringBuilder<256> StringA;
	TStringBuilder<256> StringB;
	A.AppendString(StringA);
	B.AppendString(StringB);
	return StringA.ToView().Compare(StringB.ToView(), ESearchCase::IgnoreCase) < 0;
}

bool FEntityMetaDataRecordPath::LessByTextLengthThenText(const FEntityMetaDataRecordPath& A, const FEntityMetaDataRecordPath& B)
{
	const int32 LengthA = A.GetStringLength();
	const int32 LengthB = B.GetStringLength();
	return LengthA != LengthB ? LengthA < LengthB : LessByText(A, B);
}

bool FEntityMetaDataRecordPath::LessByDepthThenText(const FEntityMetaDataRecordPath& A, const FEntityMetaDataRecordPath& B)
{
	return A.Num() != B.Num() ? A.Num() < B.Num() : LessByText(A, B);
}

bool FEntityMetaDataRecordPath::Serialize(FArchive& Ar)
{
	int32 Count = Segments.Num();
	Ar << Count;
	if (Ar.IsLoading())
	{
		// Two names per segment, each at least one byte in any archive's form of a name
		const int64 TotalSize = Ar.TotalSize();
		const int64 Position = Ar.Tell();
		if (Ar.IsError() || Count < 0 || (TotalSize >= 0 && Position >= 0 && int64(Count) * 2 > TotalSize - Position))
		{
			Ar.SetError();
			Segments.Reset();
			return true;
		}
		Segments.SetNum(Count);
	}
	for (FEntityMetaDataRecordPathSegment& Segment : Segments)
	{
		Ar << Segment.Field;
		Ar << Segment.Element;
	}
	if (Ar.IsLoading())
	{
		for (const FEntityMetaDataRecordPathSegment& Segment : Segments)
		{
			if (Ar.IsError() || !Segment.IsValid())
			{
				Ar.SetError();
				Segments.Reset();
				break;
			}
		}
	}
	return true;
}

bool FEntityMetaDataRecordPath::ExportTextItem(FString& ValueStr, const FEntityMetaDataRecordPath& DefaultValue, UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const
{
	TStringBuilder<256> String;
	AppendString(String);
	if (PortFlags & PPF_Delimited)
	{
		ValueStr += TEXT('"');
		ValueStr += String.ToView();
		ValueStr += TEXT('"');
	}
	else
	{
		ValueStr += String.ToView();
	}
	return true;
}

bool FEntityMetaDataRecordPath::ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText)
{
	const bool bQuoted = *Buffer == TEXT('"');
	const TCHAR* Start = bQuoted ? Buffer + 1 : Buffer;
	const TCHAR* End = Start;
	while (*End != TEXT('\0') && (bQuoted ? *End != TEXT('"') : ((PortFlags & PPF_Delimited) == 0 || (*End != TEXT(',') && *End != TEXT(')')))))
	{
		++End;
	}
	if (bQuoted && *End != TEXT('"'))
	{
		return false;
	}
	const FStringView Text(Start, UE_PTRDIFF_TO_INT32(End - Start));
	FEntityMetaDataRecordPath Parsed = Parse(Text);
	bool bHasPart = false;
	for (const TCHAR Char : Text)
	{
		bHasPart |= Char != TEXT('.');
	}
	if (Parsed.IsEmpty() && bHasPart)
	{
		if (ErrorText != nullptr)
		{
			ErrorText->Logf(TEXT("Entity metadata: '%.*s' is not a record path."), Text.Len(), Text.GetData());
		}
		return false;
	}
	Segments = MoveTemp(Parsed.Segments);
	Buffer = bQuoted ? End + 1 : End;
	return true;
}

#endif // WITH_EDITORONLY_DATA
