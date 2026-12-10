// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Series/ChaosVDSeriesPaths.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/CString.h"

namespace UE::ChaosVDToolset::Series
{
	namespace Private
	{
		void FlattenValue(const FString& Path, const TSharedPtr<FJsonValue>& Value, TArray<FPathLeaf>& OutLeaves)
		{
			const EPathValueType Type = GetValueType(Value);
			OutLeaves.Add({ Path, Type });

			if (Type == EPathValueType::Object)
			{
				FlattenPaths(Path, Value->AsObject().ToSharedRef(), OutLeaves);
			}
			else if (Type == EPathValueType::Array)
			{
				const TArray<TSharedPtr<FJsonValue>>& Elements = Value->AsArray();
				for (int32 Index = 0; Index < Elements.Num(); ++Index)
				{
					FlattenValue(FString::Printf(TEXT("%s[%d]"), *Path, Index), Elements[Index], OutLeaves);
				}
			}
		}

		/** Resolves one segment such as "Field" or "Field[2][0]". */
		TSharedPtr<FJsonValue> ResolveSegment(const TSharedPtr<FJsonValue>& Current, const FString& Segment)
		{
			int32 BracketIndex = INDEX_NONE;
			Segment.FindChar(TEXT('['), BracketIndex);
			const FString FieldName = BracketIndex == INDEX_NONE ? Segment : Segment.Left(BracketIndex);

			TSharedPtr<FJsonValue> Value = Current;
			if (!FieldName.IsEmpty())
			{
				if (GetValueType(Value) != EPathValueType::Object)
				{
					return nullptr;
				}
				Value = Value->AsObject()->TryGetField(FieldName);
				if (!Value.IsValid())
				{
					return nullptr;
				}
			}

			int32 Cursor = BracketIndex;
			while (Cursor != INDEX_NONE && Cursor < Segment.Len())
			{
				const int32 CloseIndex = Segment.Find(TEXT("]"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Cursor);
				if (CloseIndex == INDEX_NONE || GetValueType(Value) != EPathValueType::Array)
				{
					return nullptr;
				}

				const FString IndexText = Segment.Mid(Cursor + 1, CloseIndex - Cursor - 1);
				if (!IndexText.IsNumeric())
				{
					return nullptr;
				}

				const int32 ElementIndex = FCString::Atoi(*IndexText);
				const TArray<TSharedPtr<FJsonValue>>& Elements = Value->AsArray();
				if (!Elements.IsValidIndex(ElementIndex))
				{
					return nullptr;
				}

				Value = Elements[ElementIndex];
				Cursor = CloseIndex + 1 < Segment.Len() && Segment[CloseIndex + 1] == TEXT('[') ? CloseIndex + 1 : INDEX_NONE;
			}

			return Value;
		}
	}

	EPathValueType GetValueType(const TSharedPtr<FJsonValue>& Value)
	{
		if (!Value.IsValid())
		{
			return EPathValueType::Null;
		}

		switch (Value->Type)
		{
		case EJson::Number: return EPathValueType::Number;
		case EJson::Boolean: return EPathValueType::Bool;
		case EJson::String: return EPathValueType::String;
		case EJson::Object: return EPathValueType::Object;
		case EJson::Array: return EPathValueType::Array;
		default: return EPathValueType::Null;
		}
	}

	const TCHAR* GetValueTypeName(EPathValueType Type)
	{
		switch (Type)
		{
		case EPathValueType::Number: return TEXT("number");
		case EPathValueType::Bool: return TEXT("bool");
		case EPathValueType::String: return TEXT("string");
		case EPathValueType::Object: return TEXT("object");
		case EPathValueType::Array: return TEXT("array");
		default: return TEXT("null");
		}
	}

	void FlattenPaths(const FString& Prefix, const TSharedRef<FJsonObject>& Object, TArray<FPathLeaf>& OutLeaves)
	{
		for (const TPair<FJsonObject::FStringType, TSharedPtr<FJsonValue>>& Field : Object->Values)
		{
			const FString Key(*Field.Key);
			const FString Path = Prefix.IsEmpty() ? Key : Prefix + TEXT(".") + Key;
			Private::FlattenValue(Path, Field.Value, OutLeaves);
		}
	}

	TSharedPtr<FJsonValue> FindPathValue(const TSharedRef<FJsonObject>& Object, const FString& RelativePath)
	{
		TArray<FString> Segments;
		RelativePath.ParseIntoArray(Segments, TEXT("."), /* InCullEmpty = */ true);

		TSharedPtr<FJsonValue> Current = MakeShared<FJsonValueObject>(Object);
		for (const FString& Segment : Segments)
		{
			Current = Private::ResolveSegment(Current, Segment);
			if (!Current.IsValid())
			{
				return nullptr;
			}
		}
		return Segments.IsEmpty() ? nullptr : Current;
	}

	bool ValuesDiffer(const TSharedPtr<FJsonValue>& A, const TSharedPtr<FJsonValue>& B, double Tolerance)
	{
		const EPathValueType TypeA = GetValueType(A);
		const EPathValueType TypeB = GetValueType(B);
		if (A.IsValid() != B.IsValid() || TypeA != TypeB)
		{
			return true;
		}

		switch (TypeA)
		{
		case EPathValueType::Number:
			return FMath::Abs(A->AsNumber() - B->AsNumber()) > Tolerance;
		case EPathValueType::Bool:
			return A->AsBool() != B->AsBool();
		case EPathValueType::String:
			return A->AsString() != B->AsString();
		case EPathValueType::Object:
		{
			const TSharedPtr<FJsonObject> ObjectA = A->AsObject();
			const TSharedPtr<FJsonObject> ObjectB = B->AsObject();
			if (ObjectA->Values.Num() != ObjectB->Values.Num())
			{
				return true;
			}
			for (const TPair<FJsonObject::FStringType, TSharedPtr<FJsonValue>>& Field : ObjectA->Values)
			{
				if (ValuesDiffer(Field.Value, ObjectB->TryGetField(*Field.Key), Tolerance))
				{
					return true;
				}
			}
			return false;
		}
		case EPathValueType::Array:
		{
			const TArray<TSharedPtr<FJsonValue>>& ElementsA = A->AsArray();
			const TArray<TSharedPtr<FJsonValue>>& ElementsB = B->AsArray();
			if (ElementsA.Num() != ElementsB.Num())
			{
				return true;
			}
			for (int32 Index = 0; Index < ElementsA.Num(); ++Index)
			{
				if (ValuesDiffer(ElementsA[Index], ElementsB[Index], Tolerance))
				{
					return true;
				}
			}
			return false;
		}
		default:
			return false;
		}
	}
}
