// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Misc/StringBuilder.h"
#include "Serialization/Archive.h"
#include "Templates/TypeHash.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "EntityMetaDataRecordPathProbeTypes.generated.h"

/*
 * Types of SceneGraph.EditorWorkflows.EntityMetaData.Probes.RecordPathMapKey (EntityMetaDataEngineBehaviorProbesTest.cpp): three headers shaped like
 * FEntityMetaDataSavedComponentHeader, whose SubObjects map is keyed by a path of segments written natively, by the same path written as
 * tagged properties, and by the path's text. The probe checks that each key kind round-trips through the engine's map delta
 * (ExperimentalOverridableLogic) with Add, Remove and Modified entries.
 */

/** One segment of a probe path: a field, and for one element of an array field, the element's name. */
struct FEntityMetaDataProbePathSegment
{
	FName Field;
	FName Element;

	bool operator==(const FEntityMetaDataProbePathSegment& Other) const
	{
		return Field == Other.Field && Element == Other.Element;
	}
};

/** A path written natively: the segment count, then two names per segment through the archive; dotted export text. */
USTRUCT()
struct FEntityMetaDataProbeNativePath
{
	GENERATED_BODY()

	TArray<FEntityMetaDataProbePathSegment, TInlineAllocator<4>> Segments;

	bool operator==(const FEntityMetaDataProbeNativePath& Other) const
	{
		return Segments == Other.Segments;
	}

	friend uint32 GetTypeHash(const FEntityMetaDataProbeNativePath& InPath)
	{
		uint32 Hash = 0;
		for (const FEntityMetaDataProbePathSegment& Segment : InPath.Segments)
		{
			Hash = HashCombineFast(Hash, HashCombineFast(GetTypeHash(Segment.Field), GetTypeHash(Segment.Element)));
		}
		return Hash;
	}

	void AppendString(FStringBuilderBase& Out) const
	{
		for (int32 Index = 0; Index < Segments.Num(); ++Index)
		{
			if (Index > 0)
			{
				Out << TEXT('.');
			}
			Segments[Index].Field.AppendString(Out);
			if (!Segments[Index].Element.IsNone())
			{
				Out << TEXT('[');
				Segments[Index].Element.AppendString(Out);
				Out << TEXT(']');
			}
		}
	}

	bool Serialize(FArchive& Ar)
	{
		int32 Num = Segments.Num();
		Ar << Num;
		if (Ar.IsLoading())
		{
			// 8 bytes per segment at least (two name indices in the record's bytes)
			const int64 TotalSize = Ar.TotalSize();
			if (Ar.IsError() || Num < 0 || (TotalSize >= 0 && int64(Num) * 8 > TotalSize - Ar.Tell()))
			{
				Ar.SetError();
				Segments.Reset();
				return true;
			}
			Segments.SetNum(Num);
		}
		for (FEntityMetaDataProbePathSegment& Segment : Segments)
		{
			Ar << Segment.Field << Segment.Element;
		}
		return true;
	}

	bool ExportTextItem(FString& ValueStr, const FEntityMetaDataProbeNativePath& DefaultValue, UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const
	{
		TStringBuilder<256> Text;
		AppendString(Text);
		if (PortFlags & PPF_Delimited)
		{
			ValueStr += TEXT("\"");
			ValueStr += Text.ToView();
			ValueStr += TEXT("\"");
		}
		else
		{
			ValueStr += Text.ToView();
		}
		return true;
	}

	bool ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText)
	{
		const bool bQuoted = *Buffer == TEXT('"');
		const TCHAR* Start = bQuoted ? Buffer + 1 : Buffer;
		const TCHAR* End = Start;
		while (*End != TEXT('\0') && (bQuoted ? *End != TEXT('"') : ((PortFlags & PPF_Delimited) == 0 || (*End != TEXT(',') && *End != TEXT(')')))))
		{
			++End;
		}
		Segments.Reset();
		FStringView Rest(Start, UE_PTRDIFF_TO_INT32(End - Start));
		while (!Rest.IsEmpty())
		{
			int32 Dot = INDEX_NONE;
			const bool bDot = Rest.FindChar(TEXT('.'), Dot);
			const FStringView Part = bDot ? Rest.Left(Dot) : Rest;
			Rest.RightChopInline(bDot ? Dot + 1 : Rest.Len());
			int32 Open = INDEX_NONE;
			FEntityMetaDataProbePathSegment& Segment = Segments.AddDefaulted_GetRef();
			if (Part.EndsWith(TEXT(']')) && Part.FindChar(TEXT('['), Open))
			{
				Segment.Field = FName(Part.Left(Open));
				Segment.Element = FName(Part.Mid(Open + 1, Part.Len() - Open - 2));
			}
			else
			{
				Segment.Field = FName(Part);
			}
		}
		Buffer = bQuoted && *End == TEXT('"') ? End + 1 : End;
		return true;
	}
};

template<>
struct TStructOpsTypeTraits<FEntityMetaDataProbeNativePath> : public TStructOpsTypeTraitsBase2<FEntityMetaDataProbeNativePath>
{
	enum
	{
		WithSerializer = true,
		WithIdenticalViaEquality = true,
		WithExportTextItem = true,
		WithImportTextItem = true,
	};
};

/** The segment of the tagged path: two name properties. */
USTRUCT()
struct FEntityMetaDataProbeTaggedSegment
{
	GENERATED_BODY()

	UPROPERTY()
	FName Field;

	UPROPERTY()
	FName Element;

	bool operator==(const FEntityMetaDataProbeTaggedSegment& Other) const
	{
		return Field == Other.Field && Element == Other.Element;
	}
};

/** The same path as UPROPERTYs: default export and tagged serialization. */
USTRUCT()
struct FEntityMetaDataProbeTaggedPath
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FEntityMetaDataProbeTaggedSegment> Segments;

	bool operator==(const FEntityMetaDataProbeTaggedPath& Other) const
	{
		return Segments == Other.Segments;
	}

	friend uint32 GetTypeHash(const FEntityMetaDataProbeTaggedPath& InPath)
	{
		uint32 Hash = 0;
		for (const FEntityMetaDataProbeTaggedSegment& Segment : InPath.Segments)
		{
			Hash = HashCombineFast(Hash, HashCombineFast(GetTypeHash(Segment.Field), GetTypeHash(Segment.Element)));
		}
		return Hash;
	}
};

template<>
struct TStructOpsTypeTraits<FEntityMetaDataProbeTaggedPath> : public TStructOpsTypeTraitsBase2<FEntityMetaDataProbeTaggedPath>
{
	enum
	{
		WithIdenticalViaEquality = true,
	};
};

/** The value of a probe header entry, shaped like FEntityMetaDataSavedComponentSubObjectEntry. */
USTRUCT()
struct FEntityMetaDataProbeEntry
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FName> SubObjectNameChain;

	UPROPERTY()
	bool bValuesOnly = false;
};

USTRUCT()
struct FEntityMetaDataProbeNativeKeyHeader
{
	GENERATED_BODY()

	UPROPERTY(ExperimentalOverridableLogic)
	TMap<FEntityMetaDataProbeNativePath, FEntityMetaDataProbeEntry> SubObjects;
};

USTRUCT()
struct FEntityMetaDataProbeTaggedKeyHeader
{
	GENERATED_BODY()

	UPROPERTY(ExperimentalOverridableLogic)
	TMap<FEntityMetaDataProbeTaggedPath, FEntityMetaDataProbeEntry> SubObjects;
};

USTRUCT()
struct FEntityMetaDataProbeStringKeyHeader
{
	GENERATED_BODY()

	UPROPERTY(ExperimentalOverridableLogic)
	TMap<FString, FEntityMetaDataProbeEntry> SubObjects;
};
