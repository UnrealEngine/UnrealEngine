// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PropertyInterface/VerseReplicatedPropertyBundle.h"
#include "Net/Core/PushModel/PushModel.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseClass.h"

#include "Assets.verse_root_replicated_object.gen.ipp"
#include "Assets.replicated_property_bundle.gen.ipp"

FString verse::GetBundleFieldPrefix(const FObjectProperty& Field)
{
	// The declared type, not the assigned instance's: reflection baked the parameter name from the declaration.
	const FTopLevelAssetPath BundleAssetPath(Field.PropertyClass);

	FNameBuilder PrefixBuilder;
	PrefixBuilder.AppendChar('(');
	PrefixBuilder.Append(*Verse::Names::UEPropToVerseName(Field.GetFName()));
	PrefixBuilder.AppendChar(':');
	BundleAssetPath.GetPackageName().AppendString(PrefixBuilder);
	PrefixBuilder.AppendChar('.');
	BundleAssetPath.GetAssetName().AppendString(PrefixBuilder);
	PrefixBuilder.AppendChar(')');

	return PrefixBuilder.ToString();
}

void verse::replicated_property_bundle::OnPropertyChangedFromVerse(verse::string const& InPropertyName)
{
	const FString MemberName(InPropertyName);
	const FName UEPropertyName = Verse::Names::VersePropToUEFName(MemberName);
	const FProperty* ChangedProperty = GetClass()->FindPropertyByName(UEPropertyName);
	if (!ChangedProperty || !(ChangedProperty->GetPropertyFlags() & CPF_Net))
	{
		return;
	}

	MARK_PROPERTY_DIRTY(this, ChangedProperty);

	for (const FObserverRef& Ref : Observers)
	{
		if (Ref.WeakOwner.IsValid() && Ref.Observer)
		{
			Ref.Observer->OnBundlePropertyChanged(this, *ChangedProperty, MemberName, Ref.Prefix);
		}
	}
}

void verse::replicated_property_bundle::AddObserver(UObject& InOwner, FReplicatedPropertyBundleObserver& InObserver, const FString& InPrefix)
{
	for (const FObserverRef& Ref : Observers)
	{
		if (Ref.Observer == &InObserver && Ref.Prefix == InPrefix)
		{
			return;
		}
	}

	Observers.Add(FObserverRef{ &InOwner, &InObserver, InPrefix });
}

void verse::replicated_property_bundle::RemoveObserver(FReplicatedPropertyBundleObserver& InObserver, const FString& InPrefix)
{
	for (int32 Index = 0; Index < Observers.Num(); ++Index)
	{
		if (Observers[Index].Observer == &InObserver && Observers[Index].Prefix == InPrefix)
		{
			Observers.RemoveAtSwap(Index);
			return;
		}
	}
}

verse::FReplicatedPropertyBundleObserver::~FReplicatedPropertyBundleObserver()
{
	UnlinkPropertyBundles(WeakOwner.Get());
}

void verse::FReplicatedPropertyBundleObserver::LinkPropertyBundles(UObject* InOwner)
{
	if (!InOwner || bInitialLinkDone)
	{
		return;
	}

	WeakOwner = InOwner;
	for (TFieldIterator<FObjectProperty> FieldIt(InOwner->GetClass()); FieldIt; ++FieldIt)
	{
		LinkField(*InOwner, **FieldIt);
	}
	bInitialLinkDone = true;
}

void verse::FReplicatedPropertyBundleObserver::UnlinkPropertyBundles(UObject* Owner)
{
	for (FPropertyBundleLink& Link : Links)
	{
		if (replicated_property_bundle* Bundle = Link.WeakBundle.Get())
		{
			if (bOwnerReplicating && Owner)
			{
				Bundle->RemoveReplicationLink(Owner);
			}
			Bundle->RemoveObserver(*this, Link.Prefix);
		}
	}
	Links.Reset();
	WeakOwner = nullptr;
	bInitialLinkDone = false;
}

void verse::FReplicatedPropertyBundleObserver::OnOwnerReplicationStarted()
{
	bOwnerReplicating = true;

	UObject* Owner = WeakOwner.Get();
	if (!Owner)
	{
		return;
	}

	for (FPropertyBundleLink& Link : Links)
	{
		if (replicated_property_bundle* Bundle = Link.WeakBundle.Get())
		{
			Bundle->CreateReplicationLink(Owner);
		}
	}
}

void verse::FReplicatedPropertyBundleObserver::OnOwnerReplicationStopped()
{
	UObject* Owner = WeakOwner.Get();
	for (FPropertyBundleLink& Link : Links)
	{
		if (replicated_property_bundle* Bundle = Link.WeakBundle.Get())
		{
			if (Owner)
			{
				Bundle->RemoveReplicationLink(Owner);
			}
		}
	}

	bOwnerReplicating = false;
}

void verse::FReplicatedPropertyBundleObserver::RelinkPropertyBundle(UObject* InOwner, const FObjectProperty& Field)
{
	if (!InOwner)
	{
		return;
	}

	WeakOwner = InOwner;

	for (int32 Index = Links.Num() - 1; Index >= 0; --Index)
	{
		if (Links[Index].Field == &Field)
		{
			replicated_property_bundle* OldBundle = Links[Index].WeakBundle.Get();
			const FString OldPrefix = Links[Index].Prefix;
			Links.RemoveAtSwap(Index);
			if (OldBundle)
			{
				if (bOwnerReplicating)
				{
					OldBundle->RemoveReplicationLink(InOwner);
				}
				OldBundle->RemoveObserver(*this, OldPrefix);
			}
			break;
		}
	}

	LinkField(*InOwner, Field);
}

void verse::FReplicatedPropertyBundleObserver::LinkField(UObject& InOwner, const FObjectProperty& Field)
{
	if (!Field.PropertyClass || !Field.PropertyClass->IsChildOf(replicated_property_bundle::StaticClass()))
	{
		return;
	}

	for (const FPropertyBundleLink& Existing : Links)
	{
		if (Existing.Field == &Field)
		{
			return;
		}
	}

	replicated_property_bundle* Bundle = Cast<replicated_property_bundle>(Field.GetObjectPropertyValue_InContainer(&InOwner));
	if (!Bundle)
	{
		return;
	}

	const FString Prefix = GetBundleFieldPrefix(Field);

	FPropertyBundleLink Link;
	Link.Field = &Field;
	Link.WeakBundle = Bundle;
	Link.Prefix = Prefix;
	Links.Add(MoveTemp(Link));

	Bundle->AddObserver(InOwner, *this, Prefix);
	if (bOwnerReplicating)
	{
		Bundle->CreateReplicationLink(&InOwner);
	}
	PullCurrentValues(Bundle, Prefix);
}

void verse::FReplicatedPropertyBundleObserver::PullCurrentValues(TNotNull<const replicated_property_bundle*> Source, const FString& Prefix)
{
	for (TFieldIterator<FProperty> PropIt(Source->GetClass()); PropIt; ++PropIt)
	{
		if (!(PropIt->GetPropertyFlags() & CPF_Net))
		{
			continue;
		}

		const FString MemberName = Verse::Names::UEPropToVerseFName(PropIt->GetFName()).ToString();
		OnBundlePropertyChanged(Source, **PropIt, MemberName, Prefix);
	}
}
