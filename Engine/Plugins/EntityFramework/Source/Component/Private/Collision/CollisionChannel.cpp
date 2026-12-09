// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Collision/CollisionChannel.h"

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
		UClass* Class = ChannelType.AsUEClassChecked();
		UObject* Outer = GetInstantiationOuter();
		EObjectFlags SetFlags = GetInstantiationFlags();

		FName Name = NAME_None;
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
		if (EnumHasAnyFlags(SetFlags, RF_DefaultSubObject) || Verse::FInstantiationScope::Get().bModuleTopLevel)
		{
			Name = Verse::MakeUniqueObjectNameForDefaultSubObject(Outer, Class);
		}
#endif

		collision_channel* Channel = NewObject<collision_channel>(Outer, Class, Name, SetFlags);
		return collision_profile::Make(Channel, ChannelToInteraction);
	}
}

namespace verse
{
	COLLISION_CHANNEL_IMPL();

	collision_channel* collision_channel::MakeChannel(ECollisionChannel InChannel)
	{
		UClass* Class = collision_channel::StaticClass();
		UObject* Outer = GetInstantiationOuter();
		EObjectFlags SetFlags = GetInstantiationFlags();

		FName Name = NAME_None;
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
		if (EnumHasAnyFlags(SetFlags, RF_DefaultSubObject) || Verse::FInstantiationScope::Get().bModuleTopLevel)
		{
			Name = Verse::MakeUniqueObjectNameForDefaultSubObject(Outer, Class);
		}
#endif

		collision_channel* Channel = NewObject<collision_channel>(Outer, Class, Name, SetFlags);
		Channel->Channel = InChannel;
		return Channel;
	}

}

namespace verse
{
	COLLISION_PROFILE_IMPL();

	collision_profile* collision_profile::Make(verse::collision_channel* InChannel, TVerseFunction<Ecollision_interaction(TNonNullPtr<verse::collision_channel>)>& ChannelToInteraction)
	{
		UClass* Class = collision_profile::StaticClass();
		UObject* Outer = GetInstantiationOuter();
		EObjectFlags SetFlags = GetInstantiationFlags();

		FName Name = NAME_None;
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
		if (EnumHasAnyFlags(SetFlags, RF_DefaultSubObject) || Verse::FInstantiationScope::Get().bModuleTopLevel)
		{
			Name = Verse::MakeUniqueObjectNameForDefaultSubObject(Outer, Class);
		}
#endif

		collision_profile* Profile = NewObject<collision_profile>(Outer, Class, Name, SetFlags);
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
