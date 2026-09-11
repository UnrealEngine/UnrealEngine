// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompositeActor.h"

namespace UE::Composite::Private
{
	/** Build frame-owned render work from the actor's authored stack. Shared by actor submission and module-local tests. */
	UE::CompositeCore::FRenderWork GatherFrameRenderWork(
		const ACompositeActor& InCompositeActor,
		const TMap<TWeakObjectPtr<const UCompositePassBase>, FSceneCaptureComponentArray>& InSceneCapturesPerPass);
}
