// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Component.h"
#include "Engine/EngineTypes.h"

#include "SceneGraph.collision_channel.gen.h"
#include "SceneGraph.collision_interaction.gen.h"
#include "SceneGraph.collision_profile.gen.h"

#include "SceneGraph.CollisionChannels.stationary.gen.h"
#include "SceneGraph.CollisionChannels.dynamic.gen.h"
#include "SceneGraph.CollisionChannels.avatar.gen.h"
#include "SceneGraph.CollisionChannels.visibility.gen.h"
#include "SceneGraph.CollisionChannels.camera.gen.h"
#include "SceneGraph.CollisionChannels.physics.gen.h"


namespace verse
{
	COMPONENT_API ECollisionChannel ToECollisionChannel(collision_channel InChannel);
	COMPONENT_API ECollisionResponse ToECollisionResponse(Ecollision_interaction InResponse);
}

namespace verse
{
	class collision_channel : public UObject
	{
		COLLISION_CHANNEL_DEF();

	public:
		static collision_channel* MakeChannel(ECollisionChannel InChannel);

		collision_channel() : Channel(ECC_MAX) {}

		//
		// Native API
		// 

		// ECC_MAX is used to mean "unset". An unset channel means "all channels" in the collision profile
		// and is used to set the default interaction.
		bool IsValid() const
		{
			return ((int)Channel >= 0) && ((int)Channel < ECC_MAX);
		}

		// Extract the UE channel from the verse channel.
		// Do not call if IsValid() is false.
		ECollisionChannel GetECollisionChannel() const
		{
			if (ensure(IsValid()))
			{
				return Channel;
			}
			return ECC_WorldStatic;
		}

	protected:
		collision_channel(ECollisionChannel InChannel) : Channel(InChannel) {}

	private:
		ECollisionChannel Channel;
	};


	class collision_profile : public UObject
	{
		COLLISION_PROFILE_DEF();

	public:
		COMPONENT_API static collision_profile* Make(verse::collision_channel* InChannel, TVerseFunction<Ecollision_interaction(TNonNullPtr<verse::collision_channel>)>& ChannelToInteraction);

		COMPONENT_API collision_profile();

		// Native API
		ECollisionChannel GetECollisionChannel() const
		{
			return CollisionChannel;
		}

		FCollisionResponseContainer GetFCollisionResponseContainer() const
		{ 
			return CollisionChannelResponses;
		}

	protected:
		// Verse API
		TVal<TNonNullPtr<verse::collision_channel>> Channel{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TVal<TVerseFunction<Ecollision_interaction(TNonNullPtr<verse::collision_channel>)>> GetChannelInteraction{ EDefaultConstructVerseFunction::UnsafeDoNotUse };

		ECollisionResponse GetResponseToChannel(ECollisionChannel InChannel) const;
		void BuildResponseContainer();

		ECollisionChannel CollisionChannel;
		FCollisionResponseContainer CollisionChannelResponses;
	};

}

namespace verse
{
	class stationary : public collision_channel
	{
		STATIONARY_DEF();

	public:
		stationary() : collision_channel(ECC_WorldStatic) {}
	};

	class dynamic : public collision_channel
	{
		DYNAMIC_DEF();

	public:
		dynamic() : collision_channel(ECC_WorldDynamic) {}
	};

	class avatar : public collision_channel
	{
		AVATAR_DEF();

	public:
		avatar() : collision_channel(ECC_Pawn) {}
	};

	class visibility : public collision_channel
	{
		VISIBILITY_DEF();

	public:
		visibility() : collision_channel(ECC_Visibility) {}
	};

	class camera : public collision_channel
	{
		CAMERA_DEF();

	public:
		camera() : collision_channel(ECC_Camera) {}
	};

	class physics : public collision_channel
	{
		PHYSICS_DEF();

	public:
		physics() : collision_channel(ECC_PhysicsBody) {}
	};
}

namespace verse::SceneGraph
{
	COMPONENT_API TNonNullPtr<verse::collision_profile> MakeCollisionProfile(verse::subtype<verse::collision_channel> ChannelType, TVerseFunction<Ecollision_interaction(TNonNullPtr<verse::collision_channel>)> ChannelToInteraction);
}
