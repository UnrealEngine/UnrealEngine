// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/Delegate.h"

#define UE_API ENTITYMETADATA_API

namespace UE::EntityMetaData
{
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnEnabledChanged, bool /*bEnabled*/);

	/**
	 * Broadcast when a test switches SceneGraph.EntityMetaData.Enabled from code; the console cannot change it (read only), and an ini or the
	 * command line sets it before the editor starts. For tests only.
	 *
	 * On, UEntityClassMetaData and the UEntityWorldMetaData of every editor world are created (and read) before the broadcast; off, they are
	 * removed after it, so a listener still reads the world metadata it is about to lose. The world's resolved entity tree comes and goes with
	 * its world metadata (UEntityWorldMetaData::OnResolvedTreeCreated before true, OnResolvedTreeRemoving after false). A turn-on during which a
	 * listener of a tree built in it (from an OnResolvedTreeCreated handler) turns the metadata off again broadcasts only that false. Game thread.
	 */
	UE_API FOnEnabledChanged& OnEnabledChanged();
}

#undef UE_API
