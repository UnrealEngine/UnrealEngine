// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Query/WFQueryMatchers.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Misc/StringBuilder.h"
#include "Query/WFGraph.h"
#include "Query/WFQuery.h"
#include "Query/WFQueryTermRegistry.h"
#include "UObject/NameTypes.h"
#include "WFCoreRecord.h"

namespace UE::WidgetFinder::Private::Matcher
{
	bool MatchStringField(const FQueryValue& Value, FStringView Field)
	{
		const FQueryStringValue* String = Value.Value.TryGet<FQueryStringValue>();
		if (String == nullptr)
		{
			return false; // a non-string value never matches a string field
		}
		if (String->bMatchAny)
		{
			return true;
		}
		const ESearchCase::Type SearchCase = String->bCaseSensitive ? ESearchCase::CaseSensitive : ESearchCase::IgnoreCase;
		const TArray<FString>& Segments = String->GlobSegments;

		// A single fully-anchored segment means no wildcard, so: an exact match.
		if (Segments.Num() == 1 && String->bAnchorStart && String->bAnchorEnd)
		{
			return Field.Equals(Segments[0], SearchCase);
		}

		// Left to right: the first pinned to the start and last to the end when anchored, the interior ones
		// only required to appear in order.
		int32 Cursor = 0;
		for (int32 Index = 0; Index < Segments.Num(); ++Index)
		{
			const FString& Segment = Segments[Index];
			const bool bFirst = (Index == 0);
			const bool bLast = (Index == Segments.Num() - 1);

			if (bFirst && String->bAnchorStart)
			{
				if (!Field.StartsWith(Segment, SearchCase))
				{
					return false;
				}
				Cursor = Segment.Len();
			}
			else if (bLast && String->bAnchorEnd)
			{
				if (Field.Len() - Segment.Len() < Cursor || !Field.EndsWith(Segment, SearchCase))
				{
					return false;
				}
				Cursor = Field.Len();
			}
			else
			{
				const int32 Found = Field.Find(Segment, Cursor, SearchCase);
				if (Found == INDEX_NONE)
				{
					return false;
				}
				Cursor = Found + Segment.Len();
			}
		}
		return true;
	}

	bool BoolMatches(const FQueryNode& Node, bool bRecordFlag)
	{
		if (Node.Params.IsEmpty())
		{
			return true;
		}
		const FQueryBoolValue* Bool = Node.Params[0].Value.TryGet<FQueryBoolValue>();
		if (Bool == nullptr || Bool->Want == EQueryBoolWant::Any)
		{
			return true;
		}
		return bRecordFlag == (Bool->Want == EQueryBoolWant::True);
	}

	namespace Values
	{
		/** Match a stored meta string against the node's sole value, dispatching on that value's kind. */
		static bool MetaValueMatches(const FQueryValue& Value, const FString& Stored)
		{
			if (const FQueryIntValue* Int = Value.Value.TryGet<FQueryIntValue>())
			{
				return Int->bMatchAny || FCString::Atoi(*Stored) == Int->Value;
			}
			if (const FQueryBoolValue* Bool = Value.Value.TryGet<FQueryBoolValue>())
			{
				if (Bool->Want == EQueryBoolWant::Any)
				{
					return true;
				}
				const bool bStored = Stored.Equals(TEXT("true"), ESearchCase::IgnoreCase);
				return bStored == (Bool->Want == EQueryBoolWant::True);
			}
			// String, the default: an anchored glob against the stored value.
			return MatchStringField(Value, Stored);
		}

		/**
		 * Runs Predicate on one element of Joined at a time, so isa(SImage) matches a single class in the chain, not the joined blob.
		 * Elements are views into Joined, so nothing allocates.
		 */
		template <typename PredicateType>
		static bool AnyElementMatches(FStringView Joined, FStringView Separator, PredicateType&& Predicate)
		{
			int32 Start = 0;
			for (;;)
			{
				const int32 Delim = Joined.Find(Separator, Start);
				const FStringView Element = Joined.Mid(Start, (Delim == INDEX_NONE ? Joined.Len() : Delim) - Start);
				if (Predicate(Element))
				{
					return true;
				}
				if (Delim == INDEX_NONE)
				{
					return false;
				}
				Start = Delim + Separator.Len();
			}
		}
	}

	namespace Values
	{
		/**
		 * Runs Predicate on each stored value of the node's own key: on the layer its LayerParam argument names,
		 * or on the base image and every overlay when that argument is omitted or `*`.
		 * The key is the term's name numbered by layer, so field and layer both compare as integers and nothing touches the name table.
		 */
		template <typename PredicateType>
		static bool AnyLayerValueMatches(const FRecord& Record, const FQueryNode& Node, int32 LayerParam, PredicateType&& Predicate)
		{
			const FQueryIntValue* Index = Node.Params.IsValidIndex(LayerParam) ? Node.Params[LayerParam].Value.TryGet<FQueryIntValue>() : nullptr;
			const bool bAnyLayer = Index == nullptr || Index->bMatchAny;
			const int32 WantedNumber = bAnyLayer ? 0 : Meta::LayerKeyNumber(Index->Value);

			const FNameEntryId BaseId = Node.Term->Name.GetComparisonIndex();
			for (const TPair<FName, FString>& Pair : Record.Meta)
			{
				if (Pair.Key.GetComparisonIndex() != BaseId)
				{
					continue;
				}
				if (!bAnyLayer && Pair.Key.GetNumber() != WantedNumber)
				{
					continue;
				}
				if (Predicate(Pair.Value))
				{
					return true;
				}
			}
			return false;
		}

		/** Where the element splits into key and value: its first separator that is not escaped, or INDEX_NONE. */
		static int32 FindKeyValueSplit(FStringView Element)
		{
			for (int32 Index = 0; Index < Element.Len(); ++Index)
			{
				if (Element[Index] == Meta::KeyValueEscape)
				{
					++Index;
				}
				else if (Element[Index] == Meta::KeyValueSeparator)
				{
					return Index;
				}
			}
			return INDEX_NONE;
		}

		/** A half of an element as it was before escaping: a view of Half itself, or of Scratch when something in it was escaped. */
		static FStringView UnescapedHalf(FStringView Half, FStringBuilderBase& Scratch)
		{
			int32 EscapeIndex = INDEX_NONE;
			if (!Half.FindChar(Meta::KeyValueEscape, EscapeIndex))
			{
				return Half;
			}
			Scratch.Reset();
			Meta::AppendKeyValueHalfUnescaped(Scratch, Half);
			return Scratch.ToView();
		}

		/**
		 * One Key=Value element at a time, the key and the value matched against the same element so a pair never matches across two.
		 * A null Key takes any. Views into Joined, or into a stack buffer for a half holding an escaped character, so nothing allocates.
		 */
		static bool AnyKeyedElementMatches(const FQueryValue& Value, const FQueryValue* Key, FStringView Joined)
		{
			// An escaped '|' has a backslash before it, never the separator's space, so the separator cannot match inside a half.
			TStringBuilder<128> KeyScratch;
			TStringBuilder<256> ValueScratch;
			return AnyElementMatches(Joined, FStringView(Meta::MultiValueSeparator),
				[&Value, Key, &KeyScratch, &ValueScratch](FStringView Element)
				{
					const int32 Split = FindKeyValueSplit(Element);
					const FStringView ElementKey = Split == INDEX_NONE ? FStringView() : UnescapedHalf(Element.Left(Split), KeyScratch);
					const FStringView ElementValue = UnescapedHalf(Split == INDEX_NONE ? Element : Element.RightChop(Split + 1), ValueScratch);
					return (Key == nullptr || MatchStringField(*Key, ElementKey)) && MatchStringField(Value, ElementValue);
				});
		}
	}

	bool IndexedMeta(const FRecord& Record, const FQueryNode& Node, const FGraph&)
	{
		if (!Node.Term || Node.Params.IsEmpty())
		{
			return false;
		}
		const FQueryValue& Value = Node.Params[0];
		return Values::AnyLayerValueMatches(Record, Node, /*LayerParam*/ 1,
			[&Value](const FString& Stored) { return Values::MetaValueMatches(Value, Stored); });
	}

	bool KeyedIndexedMeta(const FRecord& Record, const FQueryNode& Node, const FGraph&)
	{
		if (!Node.Term || Node.Params.IsEmpty())
		{
			return false;
		}
		const FQueryValue& Value = Node.Params[0];

		// Optional, and any key by default, as `any` relies on when it hands this term its one value.
		const FQueryValue* Key = Node.Params.Num() >= 2 && !Node.Params[1].IsMatchAny() ? &Node.Params[1] : nullptr;
		return Values::AnyLayerValueMatches(Record, Node, /*LayerParam*/ 2,
			[&Value, Key](const FString& Stored) { return Values::AnyKeyedElementMatches(Value, Key, Stored); });
	}

	bool Meta(const FRecord& Record, const FQueryNode& Node, const FGraph&)
	{
		if (!Node.Term || Node.Params.IsEmpty())
		{
			return false;
		}
		// Array-like fields join their elements with this separator and match per element.
		// They are always string kind, hence matching strings directly rather than through MetaValueMatches.
		const FString& Separator = Node.Term->MultiValueSeparator;
		for (const TPair<FName, FString>& Pair : Record.Meta)
		{
			if (Pair.Key != Node.Term->Name)
			{
				continue;
			}
			const bool bMatches = Separator.IsEmpty()
				? Values::MetaValueMatches(Node.Params[0], Pair.Value)
				: Values::AnyElementMatches(Pair.Value, Separator,
					[&Node](FStringView Element) { return MatchStringField(Node.Params[0], Element); });
			if (bMatches)
			{
				return true;
			}
		}
		return false;
	}

	bool Aggregate(const FRecord& Record, const FQueryNode& Node, const FGraph& Graph)
	{
		// Parse precomputed the member matchers into Node.Children, each carrying its term, matcher and the
		// aggregate's value, so `any(save)` OR-runs the `type` handler against Record.Type, the `text`
		// handler against that key, and so on, with no per-candidate node copy.
		for (const FQueryNodePtr& Child : Node.Children)
		{
			if (Child.IsValid() && Child->Match != nullptr && Child->Match(Record, *Child, Graph))
			{
				return true;
			}
		}
		return false;
	}

	bool And(const FRecord& Record, const FQueryNode& Node, const FGraph& Graph)
	{
		for (const FQueryNodePtr& Child : Node.Children)
		{
			if (Child.IsValid() && !Query::Evaluate(*Child, Record, Graph))
			{
				return false;
			}
		}
		return true; // no children is the true identity
	}

	bool Or(const FRecord& Record, const FQueryNode& Node, const FGraph& Graph)
	{
		for (const FQueryNodePtr& Child : Node.Children)
		{
			if (Child.IsValid() && Query::Evaluate(*Child, Record, Graph))
			{
				return true;
			}
		}
		return false; // no children is the false identity
	}

	bool Not(const FRecord& Record, const FQueryNode& Node, const FGraph& Graph)
	{
		// Empty matches all, otherwise negate the AND of the children.
		if (Node.Children.IsEmpty())
		{
			return true;
		}
		return !And(Record, Node, Graph);
	}

	bool Structural(const FRecord& Record, const FQueryNode& Node, const FGraph& Graph)
	{
		return Graph.IsInSubqueryMembership(Node.MembershipIndex, Record.StableId);
	}

	bool BoundRef(const FRecord& Record, const FQueryNode& Node, const FGraph&)
	{
		return Node.BoundId.IsValid() && Record.StableId == Node.BoundId;
	}

	bool All(const FRecord&, const FQueryNode&, const FGraph&)
	{
		return true;
	}

	bool None(const FRecord&, const FQueryNode&, const FGraph&)
	{
		return false;
	}
}
