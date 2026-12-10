// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Containers/StringFwd.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Templates/TypeHash.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include <initializer_list>

#include "EntityMetaDataRecordPath.generated.h"

#if WITH_EDITORONLY_DATA

class FArchive;
class FOutputDevice;
class FProperty;
class UObject;
class UStruct;

/**
 * One segment of a record path: a property name, and for one element of an array field, that element's name.
 *
 * Results:
 *   - Field: the property name ("Tan", "Details").
 *   - Element: None means the field itself ("Tan", or "Details" as a whole array field). A set Element means one element of that array
 *     field ("Details[D0]" gives Field Details, Element D0).
 *
 * Why:
 *   - A generated struct names the field of an array element after the whole segment ("Details[D0]"): TryMakeName gives that name.
 *   - The component's class knows only the property: Field names it.
 *
 * Valid names: neither Field nor Element may hold '.', '[', ']' or '"'. Object names (Element) cannot (INVALID_OBJECTNAME_CHARACTERS);
 * property names (Field) are C++ identifiers, or Verse names, which end in a letter, a digit, '_' or a quoted name's closing quote, mangling
 * adding only a prefix. A segment holding one anyway would print as another path ("Details[D0]" as one Field prints as the segment
 * {Details, D0}) and read back from its text as a different key: the constructors ensure, and IsValid tells.
 *
 * Construction: from one name, which is parsed (FEntityMetaDataRecordPathSegment(FName): "Details[D0]" gives {Details, D0}, a generated
 * struct's element field name reads back as its segment), or from a field and an element given apart, exact
 * (FEntityMetaDataRecordPathSegment(FName, FName)).
 *
 * Example:
 *   - A mesh component has an array of subobjects Details holding one element named D0.
 *   - The segment "Details[D0]" has Field Details and Element D0.
 *   - The segment "Details" has Field Details and Element None.
 */
struct FEntityMetaDataRecordPathSegment
{
	FName Field;
	FName Element;

	FEntityMetaDataRecordPathSegment() = default;

	/**
	 * The segment one name holds, parsed as a segment's text: "Field[Element]" (the name ends with ']' and holds a '[') gives Field and
	 * Element; any other name is the Field as it is (number suffix kept, no new name made), Element None.
	 *
	 * Explicit: a segment is spelled where one is meant; a path converts implicitly from one name through this constructor
	 * (FEntityMetaDataRecordPath(FName)).
	 *
	 * Edge cases:
	 *   - None gives Field None and Element None;
	 *   - a name that is not one segment's text (a '.', a '"', brackets in any other form: "Tan.Dirt", "Details[D0") raises an ensure and is
	 *     kept whole as the Field, Element None: an invalid segment (IsValid false), never an empty one, so a bad path stays distinct.
	 *
	 * Example: FEntityMetaDataRecordPathSegment(FName("Details[D0]")) is {Details, D0}; FEntityMetaDataRecordPathSegment(FName("Tan_2")) is
	 * {Tan_2} (the name itself).
	 */
	ENTITY_API explicit FEntityMetaDataRecordPathSegment(FName InName);

	/**
	 * The segment of the field InField and the element InElement (None for the field itself), exact: neither name is parsed. Ensures that
	 * both are valid segment names (IsValidName).
	 *
	 * Example: FEntityMetaDataRecordPathSegment(Details, D0) is "Details[D0]"; FEntityMetaDataRecordPathSegment(Tan, NAME_None) is "Tan".
	 */
	ENTITY_API explicit FEntityMetaDataRecordPathSegment(FName InField, FName InElement);

	/** Whether the segment names one element of an array field (Element is set). */
	bool IsElement() const
	{
		return !Element.IsNone();
	}

	/** Whether Field and Element are valid segment names (IsValidName). */
	ENTITY_API bool IsValid() const;

	/** Whether InName holds none of '.', '[', ']' and '"': the characters of a path's text. None is valid. */
	ENTITY_API static bool IsValidName(FName InName);

	/** Case-insensitive, as names compare (both names, numbers included). */
	bool operator==(const FEntityMetaDataRecordPathSegment& Other) const
	{
		return Field == Other.Field && Element == Other.Element;
	}

	friend uint32 GetTypeHash(const FEntityMetaDataRecordPathSegment& InSegment)
	{
		return HashCombineFast(GetTypeHash(InSegment.Field), GetTypeHash(InSegment.Element));
	}

	/** Appends the whole segment text ("Field[Element]", or "Field") to Out, without making a name. */
	ENTITY_API void AppendString(FStringBuilderBase& Out) const;

	/** The whole segment text, AppendString's ("Details[D0]", or "Tan"), as a string: never a name. */
	ENTITY_API FString ToString() const;

	/** The length of the AppendString text: Field's, plus Element's and 2 for an element (number suffixes included). */
	ENTITY_API int32 GetStringLength() const;

	/**
	 * Whether the segment's text fits in one name (TryMakeName would succeed): always for a field alone, for an element when its text is
	 * shorter than NAME_SIZE. Makes no name.
	 */
	bool FitsInName() const
	{
		return !IsElement() || GetStringLength() < NAME_SIZE;
	}

	/**
	 * The whole segment as one name ("Field[Element]", or Field itself): the only name a record path may still become, as a generated
	 * struct names the field of an array element after its segment.
	 *
	 * Results:
	 *   - true and the name;
	 *   - false and None when the text is NAME_SIZE (1024) characters or more: no name can hold it. Capture then marks the level not
	 *     representable, a decode fails.
	 *
	 * Edge cases:
	 *   - not an element: OutName is Field, no new name is made;
	 *   - an element: the text ends with ']', so the name splits no number suffix off.
	 */
	ENTITY_API bool TryMakeName(FName& OutName) const;

	/**
	 * The existing name of the whole segment, never a new one (FNAME_Find): for a lookup of a field that exists already, which a name
	 * nobody made cannot be. None when no such name exists, or the text is too long for a name.
	 *
	 * To find the field of a struct named after the segment, use FindFieldIn.
	 */
	ENTITY_API FName FindName() const;

	/**
	 * The field of InStruct named after this whole segment (a generated struct names an array element's field "Details[D0]"); null when
	 * InStruct has none. Makes no name: a field exists only if its name was made when the struct was built (TryMakeName).
	 */
	ENTITY_API const FProperty* FindFieldIn(const UStruct& InStruct) const;

	/**
	 * Parses the text of one segment (a name is parsed by the constructor FEntityMetaDataRecordPathSegment(FName)).
	 *
	 * Results:
	 *   - "Field[Element]" (the text ends with ']' and holds a '['): Field is the text before the first '[', Element the text between it and
	 *     the final ']';
	 *   - any other text: Field is the whole text, Element is None.
	 *
	 * Edge cases:
	 *   - a text giving an invalid segment (a '.', a '"', or brackets in any other form) is refused with an ensure and gives an empty segment;
	 *   - an empty text gives Field None and Element None.
	 *
	 * Example: "Details[D0]" gives Details and D0; "Tan" gives Tan and None.
	 */
	/**
	 * Parses the string of one segment into OutSegment: "Field[Element]" when it ends with ']' and holds a '[' (split at the first '['), else
	 * "Field". False, and OutSegment empty, when a part is not a valid segment name (a '.', a '"', a second bracket pair, a bracket out of
	 * place). No ensure: for a caller that decides what an invalid string means.
	 */
	ENTITY_API static bool TryParse(FStringView InString, FEntityMetaDataRecordPathSegment& OutSegment);

	ENTITY_API static FEntityMetaDataRecordPathSegment Parse(FStringView InSegment);
};

/**
 * A record path: a subobject property path ("Tan", "Tan.Dirt", "Details[D0]") or a value property path ("Details[D0].Scale"), as the list
 * of its segments, in order from the component. The empty path (Num 0) is the component itself.
 *
 * Why a list of segments rather than one name: a name holds at most NAME_SIZE - 1 (1023) characters, and a path joins several property and
 * object names, each of which may be that long. A path is never joined into one name; only one segment may become a name, for a generated
 * struct's element field (FEntityMetaDataRecordPathSegment::TryMakeName).
 *
 * Saved as the key of FEntityMetaDataSavedComponentHeader::SubObjects:
 *   - the bytes: the segment count, then Field and Element of each segment as names (the record's name table indices in a record's bytes);
 *   - the engine's map delta identifies a key by its export text (FOverriddenPropertyNodeID::FromMapKey) and finds it again by importing
 *     that text: the export text is the dotted text (ToString), and imports back to an equal path.
 *
 * Equality and hash are over the segments' names, case-insensitive as names compare: "tan.DIRT" equals "Tan.Dirt".
 *
 * Example:
 *   - A mesh component has a material slot field Tan, and an array of subobjects Details with one element D0, whose value Scale is recorded.
 *   - The path "Details[D0].Scale" has 2 segments: {Details, D0} and {Scale, None}.
 *   - Its GetParent() is "Details[D0]"; its GetLast().Field is Scale.
 */
USTRUCT()
struct FEntityMetaDataRecordPath
{
	GENERATED_BODY()

	/** The empty path: the component itself. */
	FEntityMetaDataRecordPath() = default;

	/** A path of one segment. */
	ENTITY_API explicit FEntityMetaDataRecordPath(const FEntityMetaDataRecordPathSegment& InSegment);

	/**
	 * A path of one segment, the one InName holds: forwards to FEntityMetaDataRecordPath(FEntityMetaDataRecordPathSegment(InName)), so the
	 * name is parsed as one segment ("Details[D0]" gives the element segment {Details, D0}). Implicit: a caller holding one property name, or
	 * a generated struct's field name, passes the name where a path is expected. It is needed beside the segment constructor: a name would
	 * otherwise reach a path through two user-defined conversions (name to segment, segment to path), which C++ never does implicitly.
	 *
	 * Edge cases:
	 *   - a name that is not one segment's text ("Details[D0].Scale" as one name) raises the segment constructor's ensure and stays one
	 *     invalid segment, never several (FEntityMetaDataRecordPath::Parse reads a path's text);
	 *   - None gives a path of one segment whose Field is None, not the empty path;
	 *   - brace-init with one name, FEntityMetaDataRecordPath{ Name }, also gives this one-segment path: the initializer-list constructor
	 *     takes segments, and a name does not convert to a segment implicitly.
	 *
	 * Example: a mesh component with a material slot field Tan: the path of the slot is FEntityMetaDataRecordPath(Tan), the same path as
	 * FEntityMetaDataRecordPath(FEntityMetaDataRecordPathSegment(Tan, NAME_None)).
	 */
	ENTITY_API FEntityMetaDataRecordPath(FName InName);

	/** A path of the given segments, in order. */
	ENTITY_API FEntityMetaDataRecordPath(std::initializer_list<FEntityMetaDataRecordPathSegment> InSegments);

	/**
	 * Parses a path's text ("Tan.Dirt", "Details[D0].Scale"): dev commands, tests, viewer input.
	 *
	 * Edge cases:
	 *   - empty parts are skipped ("Tan..Dirt" gives Tan and Dirt), as FString::ParseIntoArray does;
	 *   - a part that is not a valid segment (a '"', or brackets in any form but "Field[Element]") gives an empty path;
	 *   - never makes a name longer than one part.
	 */
	ENTITY_API static FEntityMetaDataRecordPath Parse(FStringView InText);

	int32 Num() const
	{
		return Segments.Num();
	}

	bool IsEmpty() const
	{
		return Segments.IsEmpty();
	}

	const FEntityMetaDataRecordPathSegment& operator[](int32 InIndex) const
	{
		return Segments[InIndex];
	}

	/** The last segment: the subobject or value the path names. The path must not be empty (checked). */
	const FEntityMetaDataRecordPathSegment& GetLast() const
	{
		return Segments.Last();
	}

	const FEntityMetaDataRecordPathSegment* begin() const
	{
		return Segments.GetData();
	}

	const FEntityMetaDataRecordPathSegment* end() const
	{
		return Segments.GetData() + Segments.Num();
	}

	/**
	 * The path of the subobject holding what this path names: every segment but the last.
	 *
	 * Edge cases: a path of one segment ("Tan"), or an empty path, gives the empty path (the component holds it).
	 *
	 * Example: "Details[D0].Scale" gives "Details[D0]"; "Tan.Dirt" gives "Tan".
	 */
	ENTITY_API FEntityMetaDataRecordPath GetParent() const;

	/** The first InCount segments (all of them when InCount is Num or more; the empty path when it is 0 or less). */
	ENTITY_API FEntityMetaDataRecordPath Left(int32 InCount) const;

	/**
	 * A new path: this path followed by one segment (InSegment; the segment InName holds, parsed as FEntityMetaDataRecordPathSegment(FName)
	 * does; or InField with InElement, exact), or by every segment of InRelative. This path is left as it is.
	 *
	 * Overloads: one name picks Join(FName) (an exact match), never a conversion to a path of one segment; two names the exact
	 * (FName, FName) form; a path the path form; a segment the segment form.
	 *
	 * Edge case: an invalid segment (FEntityMetaDataRecordPathSegment::IsValid) is refused with an ensure, and added anyway: a caller that
	 * can meet one checks IsValid first.
	 *
	 * Examples, with names Tan, Dirt, Shine, Details and D0:
	 *   - "Tan".Join(Dirt) gives "Tan.Dirt";
	 *   - the empty path's Join(Details, D0) gives "Details[D0]", as its Join(FName("Details[D0]")) does (the name parsed);
	 *   - "Tan".Join(FEntityMetaDataRecordPath::Parse(TEXT("Dirt.Shine"))) gives "Tan.Dirt.Shine" (every segment of the path, in order).
	 */
	ENTITY_API FEntityMetaDataRecordPath Join(const FEntityMetaDataRecordPathSegment& InSegment) const;
	ENTITY_API FEntityMetaDataRecordPath Join(FName InName) const;
	ENTITY_API FEntityMetaDataRecordPath Join(FName InField, FName InElement) const;
	ENTITY_API FEntityMetaDataRecordPath Join(const FEntityMetaDataRecordPath& InRelative) const;

	/**
	 * The path without its first InCount segments: the counterpart of Left.
	 *
	 * Edge cases, as Left clamps its count: InCount Num or more gives the empty path; InCount 0 or less gives the whole path.
	 *
	 * Example: "Tan.Dirt".RightChop(1) gives "Dirt"; a path under an owner path ("Details[D0].Scale" under "Details[D0]", IsUnder) chopped by
	 * the owner's Num() gives the part under the owner ("Scale").
	 */
	ENTITY_API FEntityMetaDataRecordPath RightChop(int32 InCount) const;

	/**
	 * Whether InOwner's segments are a strict prefix of this path's, compared as names compare (ignoring case).
	 *
	 * Examples: "Tan.Dirt" and "Tan.Dirt.Noise" are under "Tan"; "Tan" itself and "Tanker" are not; "Details[D0].Scale" is under
	 * "Details[D0]", not under "Details". Every non-empty path is under the empty path (the component).
	 */
	ENTITY_API bool IsUnder(const FEntityMetaDataRecordPath& InOwner) const;

	/** Whether this path is InOwner itself or a path under it (IsUnder). */
	ENTITY_API bool IsAtOrUnder(const FEntityMetaDataRecordPath& InOwner) const;

	/** Appends the path's text, each segment's AppendString with '.' between them, to Out: logs, display, hash inputs. */
	ENTITY_API void AppendString(FStringBuilderBase& Out) const;

	/** The path's text ("Details[D0].Scale"); empty for the empty path. */
	ENTITY_API FString ToString() const;

	/** The length of the ToString text, without building it. */
	ENTITY_API int32 GetStringLength() const;

	/**
	 * The order of the ToString texts, ignoring case: one deterministic order, whatever the names' table order or the map's iteration order.
	 *
	 * Edge case: a trailing number in a name is ordered as text, not as a number ("X_10" before "X_2"), unlike FName::LexicalLess.
	 */
	ENTITY_API static bool LessByText(const FEntityMetaDataRecordPath& A, const FEntityMetaDataRecordPath& B);

	/** Shorter ToString text first, then LessByText. */
	ENTITY_API static bool LessByTextLengthThenText(const FEntityMetaDataRecordPath& A, const FEntityMetaDataRecordPath& B);

	/** Fewer segments first (owners before the subobjects under them), then LessByText: a fixed order among paths of one depth. */
	ENTITY_API static bool LessByDepthThenText(const FEntityMetaDataRecordPath& A, const FEntityMetaDataRecordPath& B);

	/** Segment by segment, ignoring case as names compare. */
	bool operator==(const FEntityMetaDataRecordPath& Other) const
	{
		return Segments == Other.Segments;
	}

	friend uint32 GetTypeHash(const FEntityMetaDataRecordPath& InPath)
	{
		uint32 Hash = 0;
		for (const FEntityMetaDataRecordPathSegment& Segment : InPath.Segments)
		{
			Hash = HashCombineFast(Hash, GetTypeHash(Segment));
		}
		return Hash;
	}

	/**
	 * Writes or reads the path: the segment count (int32), then Field and Element of each segment.
	 *
	 * Reading: a negative count, a count the bytes left cannot hold (two names per segment, at least 2 bytes, checked only when the archive
	 * knows its size), or a segment whose names are not valid segment names sets the archive in error and leaves the path empty.
	 *
	 * An archive that neither loads nor saves (a reference collector) sees the names and changes nothing.
	 */
	ENTITY_API bool Serialize(FArchive& Ar);

	/** The path's text (ToString), in double quotes under PPF_Delimited. */
	ENTITY_API bool ExportTextItem(FString& ValueStr, const FEntityMetaDataRecordPath& DefaultValue, UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const;

	/**
	 * Reads a path's text, as ExportTextItem writes it: a quoted text, or under PPF_Delimited the text up to a ',' or ')', or else the whole
	 * buffer. False when the text is not a valid path (Parse gives an empty path for a non-empty text).
	 */
	ENTITY_API bool ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText);

private:
	/** Adds the segments of InPath, skipping empty parts; false (and nothing added from that part on) at a part that is not a valid segment. */
	bool AddSegments(FStringView InPath);

	/** Two segments inline: the deepest path a record rule records today is a material slot then a parameter. */
	TArray<FEntityMetaDataRecordPathSegment, TInlineAllocator<2>> Segments;
};

template<>
struct TStructOpsTypeTraits<FEntityMetaDataRecordPath> : public TStructOpsTypeTraitsBase2<FEntityMetaDataRecordPath>
{
	enum
	{
		WithSerializer = true,
		WithIdenticalViaEquality = true,
		WithExportTextItem = true,
		WithImportTextItem = true,
	};
};

#endif // WITH_EDITORONLY_DATA
