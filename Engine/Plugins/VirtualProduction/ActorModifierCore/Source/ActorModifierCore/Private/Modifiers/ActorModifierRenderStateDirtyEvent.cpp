// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modifiers/ActorModifierRenderStateDirtyEvent.h"

namespace UE::ActorModifierCore
{
namespace Private
{
	// Defaults to unknown as most MarkRenderStateDirty calls will not have a reason scope to it
	static ERenderStateDirtyReason RenderStateDirtyReason = ERenderStateDirtyReason::Unknown;

} // UE::ActorModifierCore::Private

ERenderStateDirtyReason GetRenderStateDirtyReason()
{
	return Private::RenderStateDirtyReason;
}

bool IsRenderStateDirtyReasonPresent(ERenderStateDirtyReason InReason)
{
	return Private::RenderStateDirtyReason == ERenderStateDirtyReason::Unknown
		|| EnumHasAnyFlags(Private::RenderStateDirtyReason, InReason); 
}

FRenderStateDirtyReasonScope::FRenderStateDirtyReasonScope(ERenderStateDirtyReason InReason)
	: PreviousReason(Private::RenderStateDirtyReason)
{
	Private::RenderStateDirtyReason |= InReason;
}

FRenderStateDirtyReasonScope::~FRenderStateDirtyReasonScope()
{
	Private::RenderStateDirtyReason = PreviousReason;
}

} //  UE::ActorModifierCore
