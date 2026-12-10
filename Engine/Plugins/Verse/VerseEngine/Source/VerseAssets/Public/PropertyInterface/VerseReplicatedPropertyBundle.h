// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Assets.replicated_property_bundle.gen.h"
#include "Containers/Array.h"
#include "Misc/NotNull.h"
#include "Replication/VerseRootReplicatedObject.h"
#include "UObject/WeakObjectPtr.h"

class FProperty;
class FObjectProperty;

#define UE_API VERSEASSETS_API

namespace verse
{

class FReplicatedPropertyBundleObserver;

// Material parameter prefix a bundle field's members are addressed by: "(Field:/Package/_Verse.Class)".
UE_API FString GetBundleFieldPrefix(const FObjectProperty& Field);

class replicated_property_bundle : public UVerseRootReplicatedObject
{
	REPLICATED_PROPERTY_BUNDLE_BODY()

public:
	UE_API void OnPropertyChangedFromVerse(verse::string const& PropertyName);

	void AddObserver(UObject& Owner, FReplicatedPropertyBundleObserver& Observer, const FString& Prefix);
	void RemoveObserver(FReplicatedPropertyBundleObserver& Observer, const FString& Prefix);
	int32 GetObserverCount() const { return Observers.Num(); }

private:
	struct FObserverRef
	{
		TWeakObjectPtr<UObject> WeakOwner;
		FReplicatedPropertyBundleObserver* Observer = nullptr;
		FString Prefix;
	};
	TArray<FObserverRef> Observers;
};

class FReplicatedPropertyBundleObserver
{
public:
	FReplicatedPropertyBundleObserver() = default;
	virtual ~FReplicatedPropertyBundleObserver();

	UE_NONCOPYABLE(FReplicatedPropertyBundleObserver)

	void LinkPropertyBundles(UObject* Owner);
	void UnlinkPropertyBundles(UObject* Owner);
	void RelinkPropertyBundle(UObject* Owner, const FObjectProperty& Field);

	void OnOwnerReplicationStarted();
	void OnOwnerReplicationStopped();

	virtual void OnBundlePropertyChanged(TNotNull<const replicated_property_bundle*> Source, const FProperty& Property, const FString& MemberName, const FString& Prefix) = 0;

private:
	void LinkField(UObject& Owner, const FObjectProperty& Field);
	void PullCurrentValues(TNotNull<const replicated_property_bundle*> Source, const FString& Prefix);

	struct FPropertyBundleLink
	{
		const FObjectProperty* Field = nullptr;
		TWeakObjectPtr<replicated_property_bundle> WeakBundle;
		FString Prefix;
	};
	TArray<FPropertyBundleLink> Links;
	TWeakObjectPtr<UObject> WeakOwner;
	bool bInitialLinkDone = false;
	bool bOwnerReplicating = false;
};

} // namespace verse

#undef UE_API
