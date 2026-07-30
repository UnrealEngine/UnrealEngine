// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/PoseAttribute/IUAFPoseAttributeProvider.h"

#include "UAF/PoseAttribute/UAFPoseAttributeRequestComponent.h"

namespace UE::UAF
{
	const FUAFPoseAttributeRequestsView* IUAFPoseAttributeProvider::GetPoseAttributeRequestsView(FUAFPoseAttributeRequestComponent* InComponent, const FUAFAnimNode& InSourceNode)
	{
		// Null only when the node was constructed without a backing module instance.
		if (InComponent == nullptr)
		{
			return PoseAttributeRequestCachedView;
		}

		// Re-resolve only when registrations changed; the common path is a single int compare.
		if (PoseAttributeRequestCachedRevision != InComponent->GetRegistrationRevision())
		{
			PoseAttributeRequestCachedRevision = InComponent->GetRegistrationRevision();
			PoseAttributeRequestCachedView = InComponent->ResolveView(InSourceNode);
		}

		return PoseAttributeRequestCachedView;
	}
}
