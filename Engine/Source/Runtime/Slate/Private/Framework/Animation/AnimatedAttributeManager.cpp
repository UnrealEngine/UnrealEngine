// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Framework/Animation/AnimatedAttributeManager.h"

////////////////////////////////////////////////////////////////////////////////
// TAnimatedAttributeBase
////////////////////////////////////////////////////////////////////////////////

TAnimatedAttributeBase::TAnimatedAttributeBase()
	: bIsRegistered(false)
{
}

TAnimatedAttributeBase::~TAnimatedAttributeBase()
{
}

void TAnimatedAttributeBase::Register()
{
	if(!bIsRegistered)
	{
		FAnimatedAttributeManager::Get().RegisterAttribute(AsShared());
		bIsRegistered = true;
	}
}

void TAnimatedAttributeBase::Unregister()
{
	if(bIsRegistered)
	{
		FAnimatedAttributeManager::Get().UnregisterAttribute(AsShared());
		bIsRegistered = false;
	}
}

////////////////////////////////////////////////////////////////////////////////
// FAnimatedAttributeManager
////////////////////////////////////////////////////////////////////////////////

FAnimatedAttributeManager::FAnimatedAttributeManager()
{
}

FAnimatedAttributeManager::~FAnimatedAttributeManager()
{
}

void FAnimatedAttributeManager::Tick(float InDeltaTime)
{
	// remove state attributes
	Attributes.RemoveAll([](const TWeakPtr<TAnimatedAttributeBase>& Attribute) {
		return !Attribute.IsValid();
	});

	// Iterate over a copy: ticking an attribute can run user code (getter delegates, interpolation events)
	// that registers / unregisters attributes or destroys the owners of other attributes.
	// The inline allocator keeps the copy off the heap for the usual handful of registered attributes.
	const TArray<TWeakPtr<TAnimatedAttributeBase>, TInlineAllocator<16>> AttributesToTick(Attributes);
	for(const TWeakPtr<TAnimatedAttributeBase>& Attribute : AttributesToTick)
	{
		// Also skip attributes that an earlier tick unregistered: the copy still holds them.
		const TSharedPtr<TAnimatedAttributeBase> PinnedAttribute = Attribute.Pin();
		if(PinnedAttribute.IsValid() && PinnedAttribute->bIsRegistered)
		{
			PinnedAttribute->Tick(InDeltaTime);
		}
	}
}

void FAnimatedAttributeManager::SetupTick()
{
	if(FSlateApplication::IsInitialized() && !TickHandle.IsValid())
	{
		const FSlateApplication::FSlateTickEvent::FDelegate TickDelegate =
			FSlateApplication::FSlateTickEvent::FDelegate::CreateRaw(this, &FAnimatedAttributeManager::Tick);
		TickHandle = FSlateApplication::Get().OnPreTick().Add(TickDelegate);
	}
}

void FAnimatedAttributeManager::TeardownTick()
{
	if(TickHandle.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().OnPreTick().Remove(TickHandle);
	}
	TickHandle.Reset();
}

void FAnimatedAttributeManager::RegisterAttribute(const TSharedRef<TAnimatedAttributeBase>& InAttribute)
{
	Attributes.Add(InAttribute.ToWeakPtr());
	SetupTick();
}

void FAnimatedAttributeManager::UnregisterAttribute(const TSharedRef<TAnimatedAttributeBase>& InAttribute)
{
	Attributes.Remove(InAttribute.ToWeakPtr());
}

FAnimatedAttributeManager& FAnimatedAttributeManager::Get()
{
	static FAnimatedAttributeManager Manager;
	return Manager;
}
