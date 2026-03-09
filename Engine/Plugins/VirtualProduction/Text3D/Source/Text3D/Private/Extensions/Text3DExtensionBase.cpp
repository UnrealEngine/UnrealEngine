// Copyright Epic Games, Inc. All Rights Reserved.

#include "Extensions/Text3DExtensionBase.h"

#include "Text3DComponent.h"

void UText3DExtensionBase::RequestUpdate(EText3DRendererFlags InFlags, TOptional<bool> bInBlockingBuild) const
{
	if (UText3DComponent* Text3DComponent = GetText3DComponent())
	{
		Text3DComponent->RequestUpdate(InFlags, bInBlockingBuild);
	}
}

UText3DComponent* UText3DExtensionBase::GetText3DComponent() const
{
	return GetTypedOuter<UText3DComponent>();
}
