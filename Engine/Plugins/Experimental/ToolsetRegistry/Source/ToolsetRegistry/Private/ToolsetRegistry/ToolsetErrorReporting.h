// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/ValueOrError.h"

class FProperty;
class UObject;
class UStruct;
class FJsonValue;

namespace UE::ToolsetRegistry::Internal
{
	/**
	 * Renders candidate options for an error message, bounding length. Lists every item (via
	 * RenderItem) when there are at most Threshold; above that, sorts via SortItems and shows the
	 * first Show rendered items plus "(+N more; <HowToList>)". Templated on the raw item type so
	 * SortItems can order by structure rather than rendered text. Show should be < Threshold.
	 */
	template <typename T>
	class TOptionSummarizer
	{
	public:
		virtual ~TOptionSummarizer() = default;

		FString Summarize(TArray<T> Items, const FString& HowToList, int32 Threshold = 30, int32 Show = 10) const
		{
			if (Items.Num() == 0)
			{
				return TEXT("(none)");
			}
			SortItems(Items);
			if (Items.Num() <= Threshold)
			{
				return JoinRendered(Items, Items.Num());
			}
			// Show is expected to be < Threshold; clamp defensively so the remainder is never negative.
			const int32 ShowCount = FMath::Clamp(Show, 0, Items.Num());
			const FString Shown = JoinRendered(Items, ShowCount);
			return FString::Printf(TEXT("%s (+%d more; %s)"), *Shown, Items.Num() - ShowCount, *HowToList);
		}

	protected:
		virtual FString RenderItem(const T& Item) const = 0;
		/** Default: no-op — items remain in insertion order. Override to sort closest-first. */
		virtual void SortItems(TArray<T>& /*Items*/) const {}

	private:
		// Renders and comma-joins the first Count items (clamped to the array size).
		FString JoinRendered(const TArray<T>& Items, int32 Count) const
		{
			TArray<FString> Parts;
			for (int32 i = 0; i < Count && i < Items.Num(); ++i)
			{
				Parts.Add(RenderItem(Items[i]));
			}
			return FString::Join(Parts, TEXT(", "));
		}
	};

	/** Renders FString items verbatim; orders ascending by edit distance to a target (closest-first). */
	class FStringSimilaritySummarizer : public TOptionSummarizer<FString>
	{
	public:
		explicit FStringSimilaritySummarizer(FString InTarget) : Target(MoveTemp(InTarget)) {}

	protected:
		virtual FString RenderItem(const FString& Item) const override { return Item; }
		TOOLSETREGISTRY_API virtual void SortItems(TArray<FString>& Items) const override;

	private:
		FString Target;
	};

	/**
	 * Builds a concrete, editable example JSON value for Property's expected shape, by
	 * default-constructing a temporary of the property's type and serializing it via
	 * ToolsetJson::PropertyToJsonData. Array/Set properties yield a one-element array so the
	 * caller can show a single element's shape. Returns an invalid ptr if a safe temporary
	 * cannot be constructed — callers must null-check.
	 */
	TOOLSETREGISTRY_API TSharedPtr<FJsonValue> BuildExemplarJson(const FProperty* Property);

	/** Builds an example JSON object for every property of Struct (one level). */
	TOOLSETREGISTRY_API TSharedPtr<FJsonValue> BuildStructExemplarJson(const UStruct* Struct);

	/**
	 * Decides whether Object's Property may be set from script, honoring property flags, the
	 * object's CanEditChange override (engine overload), and the property's top-level EditCondition
	 * metadata (editor-only). Returns a value on success; on denial the error is a verb-leading
	 * reason fragment meant to be composed as "'<PropertyName>' <reason>", e.g. "is read-only" →
	 * "'MyProp' is read-only" (keep new reasons in that verb-leading shape). EditCondition
	 * evaluation fails open on unparseable/function-call conditions. A null Object is treated as
	 * editable (no CanEditChange/EditCondition enforcement), matching the engine overload's null
	 * handling.
	 */
	TOOLSETREGISTRY_API TValueOrError<void, FString> CheckCanSetProperty(const UObject* Object, const FProperty* Property);
}
