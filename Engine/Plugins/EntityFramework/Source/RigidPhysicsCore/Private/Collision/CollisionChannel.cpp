// Copyright Epic Games, Inc. All Rights Reserved.
#include "RigidPhysicsCore/Collision/CollisionChannel.h"

#include "SceneGraph.collision_channel.gen.ipp"
#include "SceneGraph.collision_interaction.gen.ipp"
#include "SceneGraph.collision_profile.gen.ipp"

#include "SceneGraph.CollisionChannels.stationary.gen.ipp"
#include "SceneGraph.CollisionChannels.dynamic.gen.ipp"
#include "SceneGraph.CollisionChannels.avatar.gen.ipp"
#include "SceneGraph.CollisionChannels.visibility.gen.ipp"
#include "SceneGraph.CollisionChannels.camera.gen.ipp"
#include "SceneGraph.CollisionChannels.physics.gen.ipp"

namespace verse
{
	Ecollision_interaction FromECollisionResponse(ECollisionResponse InResponse)
	{
		return static_cast<Ecollision_interaction>(InResponse);
	}

	ECollisionResponse ToECollisionResponse(Ecollision_interaction InResponse)
	{
		return static_cast<ECollisionResponse>(InResponse);
	}
}

namespace verse::SceneGraph
{
	TNonNullPtr<verse::collision_profile> MakeCollisionProfile(verse::subtype<verse::collision_channel> ChannelType, TVerseFunction<Ecollision_interaction(TNonNullPtr<verse::collision_channel>)> ChannelToInteraction)
	{
		collision_channel* Channel = NewObject<collision_channel>(GetTransientPackage(), ChannelType.AsUEClassChecked());
		return collision_profile::Make(Channel, ChannelToInteraction);
	}
}

namespace verse
{
	COLLISION_CHANNEL_IMPL();

	collision_channel* collision_channel::MakeChannel(ECollisionChannel InChannel)
	{
		collision_channel* Channel = NewObject<collision_channel>();
		Channel->Channel = InChannel;
		return Channel;
	}

}

namespace verse
{
	COLLISION_PROFILE_IMPL();

	collision_profile* collision_profile::Make(verse::collision_channel* InChannel, TVerseFunction<Ecollision_interaction(TNonNullPtr<verse::collision_channel>)>& ChannelToInteraction)
	{
		collision_profile* Profile = NewObject<collision_profile>(GetTransientPackage());
		Profile->Channel.Init(InChannel, Profile);
		Profile->GetChannelInteraction.Init(ChannelToInteraction, Profile);
		return Profile;
	}

	collision_profile::collision_profile()
		: CollisionChannel(ECC_WorldStatic)
		, CollisionChannelResponses(ECR_Block)
	{
	}

	ECollisionResponse collision_profile::GetResponseToChannel(ECollisionChannel InChannel) const
	{
		// TODO: This is nasty
		TNonNullPtr<collision_channel> CurrentChannel = collision_channel::MakeChannel(InChannel);
		TIfNoRuntimeError<Ecollision_interaction> Interaction = GetChannelInteraction.Get()(verse::FExecutionContext::GetActiveContext(), CurrentChannel);
		if (Interaction.GetNativeCallResult() == EVerseNativeCallResult::Valid)
		{
			return ToECollisionResponse(Interaction.GetValue());
		}
		return ECR_Block;
	}

	void collision_profile::BuildResponseContainer()
	{
		CollisionChannelResponses.SetAllChannels(ECR_Block);

		for (int32 ChannelIndex = 0; ChannelIndex < ECC_MAX; ++ChannelIndex)
		{
			ECollisionChannel CurrentChannel = (ECollisionChannel)ChannelIndex;
			ECollisionResponse CurrentChannelResponse = GetResponseToChannel(CurrentChannel);
			CollisionChannelResponses.SetResponse(CurrentChannel, CurrentChannelResponse);
		}
	}

}

namespace verse
{
	STATIONARY_IMPL();
	DYNAMIC_IMPL();
	AVATAR_IMPL();
	VISIBILITY_IMPL();
	CAMERA_IMPL();
	PHYSICS_IMPL();
}
