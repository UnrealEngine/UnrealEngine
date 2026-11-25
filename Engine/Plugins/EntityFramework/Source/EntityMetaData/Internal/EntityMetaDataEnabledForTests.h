// Copyright Epic Games, Inc. All Rights Reserved.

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
	 * removed after it, so a listener still reads the world metadata it is about to lose. A subsystem made on top of the world metadata
	 * creates or removes itself from it. Game thread.
	 */
	UE_API FOnEnabledChanged& OnEnabledChanged();

	/**
	 * While at least one of these scopes is alive, an editor map load also loads the world's external entities with entity metadata enabled:
	 * UEntityWorldMetaData::OnPreLoadWorldPackage adds no UE::EntityPackage::GetDontLoadExternalEntitiesTag() to the load. A test that
	 * compares the metadata with what loading creates opens one. Game thread. For tests only.
	 */
	struct FScopedLoadExternalEntitiesForTests
	{
		UE_API FScopedLoadExternalEntitiesForTests();
		UE_API ~FScopedLoadExternalEntitiesForTests();

		UE_NONCOPYABLE(FScopedLoadExternalEntitiesForTests);
	};

	/** Whether a FScopedLoadExternalEntitiesForTests is alive. */
	UE_API bool ShouldLoadExternalEntitiesForTests();
}

#undef UE_API
