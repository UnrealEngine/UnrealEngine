// Copyright Epic Games, Inc. All Rights Reserved.

#include "Renderers/Text3DRendererBase.h"

#include "Text3DComponent.h"

UText3DComponent* UText3DRendererBase::GetText3DComponent() const
{
	return GetTypedOuter<UText3DComponent>();
}

void UText3DRendererBase::Create()
{
	if (bInitialized)
	{
		return;
	}

	OnCreate();
	bInitialized = true;
}

void UText3DRendererBase::Update(EText3DRendererFlags InFlags)
{
	if (!bInitialized)
	{
		return;
	}

	OnUpdate(InFlags);
	
	if (EnumHasAnyFlags(InFlags, EText3DRendererFlags::Geometry)
		|| EnumHasAnyFlags(InFlags, EText3DRendererFlags::Layout))
	{
		CachedBounds = OnCalculateBounds();
	}
}

void UText3DRendererBase::Clear()
{
	if (!bInitialized)
	{
		return;
	}

	OnClear();
	CachedBounds.Reset();
}

void UText3DRendererBase::Destroy()
{
	if (!bInitialized)
	{
		return;
	}

	OnDestroy();
	CachedBounds.Reset();
	bInitialized = false;
}

FBox UText3DRendererBase::GetBounds() const
{
	if (!CachedBounds.IsSet())
	{
		return FBox(ForceInitToZero);
	}

	return CachedBounds.GetValue();
}
