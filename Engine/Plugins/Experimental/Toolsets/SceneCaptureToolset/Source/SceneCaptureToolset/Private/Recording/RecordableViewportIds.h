// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Templates/SharedPointer.h"

namespace UE::SceneCaptureToolset::Recording
{
	/**
	 * Session ids for viewport widgets: "vp-<n>" from a counter, so an id never names a different widget later and
	 * never leaks a pointer address. Holds widgets weakly; ids of destroyed widgets are pruned on every call.
	 * A template only so tests can use it without Slate.
	 */
	template <typename WidgetType>
	class TRecordableViewportIds
	{
	public:
		/** The widget's existing id, or a new one. */
		FString FindOrAdd(const TSharedRef<WidgetType>& Widget)
		{
			Prune();
			for (const TPair<FString, TWeakPtr<WidgetType>>& Entry : Entries)
			{
				if (Entry.Value.Pin().Get() == &Widget.Get())
				{
					return Entry.Key;
				}
			}
			FString Id = FString::Printf(TEXT("vp-%d"), NextId++);
			Entries.Add(Id, Widget);
			return Id;
		}

		/** The live widget with Id; null when the id was never assigned or its widget is gone. */
		TSharedPtr<WidgetType> Find(const FString& Id)
		{
			Prune();
			const TWeakPtr<WidgetType>* Found = Entries.Find(Id);
			return Found ? Found->Pin() : nullptr;
		}

		/** Ids currently held, live or not yet pruned. */
		int32 Num() const
		{
			return Entries.Num();
		}

	private:
		void Prune()
		{
			for (auto It = Entries.CreateIterator(); It; ++It)
			{
				if (!It->Value.IsValid())
				{
					It.RemoveCurrent();
				}
			}
		}

		TMap<FString, TWeakPtr<WidgetType>> Entries;
		int32 NextId = 1;
	};
}
