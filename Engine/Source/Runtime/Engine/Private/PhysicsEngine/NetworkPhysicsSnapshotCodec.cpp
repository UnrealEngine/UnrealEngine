// Copyright Epic Games, Inc. All Rights Reserved.

#include "Physics/NetworkPhysicsSnapshotCodec.h"

namespace UE::NetworkPhysics
{
	FSnapshotCodecContext& GetSnapshotCodecContext()
	{
		thread_local FSnapshotCodecContext Context;
		return Context;
	}
}
