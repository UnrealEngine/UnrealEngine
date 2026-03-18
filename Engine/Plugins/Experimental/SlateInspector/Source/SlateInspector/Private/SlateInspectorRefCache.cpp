// Copyright Epic Games, Inc. All Rights Reserved.

#include "SlateInspectorRefCache.h"

FSlateInspectorRefCache& FSlateInspectorRefCache::Get()
{
	static FSlateInspectorRefCache Instance;
	return Instance;
}

FString FSlateInspectorRefCache::GetOrAssignRef(TSharedRef<SWidget> Widget, const FString& RolePrefix)
{
	TWeakPtr<SWidget> WeakWidget = Widget;

	if (const FString* ExistingRef = WidgetToRef.Find(WeakWidget))
	{
		return *ExistingRef;
	}

	int32& Counter = RolePrefixCounters.FindOrAdd(RolePrefix, 0);
	++Counter;

	FString Ref = FString::Printf(TEXT("%s%d"), *RolePrefix, Counter);

	WidgetToRef.Add(WeakWidget, Ref);
	RefToWidget.Add(Ref, WeakWidget);

	return Ref;
}

TSharedPtr<SWidget> FSlateInspectorRefCache::ResolveRef(const FString& Ref) const
{
	if (const TWeakPtr<SWidget>* WeakWidget = RefToWidget.Find(Ref))
	{
		return WeakWidget->Pin();
	}
	return nullptr;
}

void FSlateInspectorRefCache::Reset()
{
	WidgetToRef.Empty();
	RefToWidget.Empty();
	RolePrefixCounters.Empty();
}
