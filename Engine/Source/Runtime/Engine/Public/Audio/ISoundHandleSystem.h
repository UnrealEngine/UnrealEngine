// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Features/IModularFeatures.h"

class ISoundHandleOwner;
class USoundBase;

namespace Audio
{
	using FSoundHandleID UE_DEPRECATED(6.0, "Audio::FSoundHandleID was only used by the SoundHandle feature, which was never completed. See ISoundHandleSystem.") = uint32;

	enum class UE_DEPRECATED(6.0, "Audio::EResult was only used by the SoundHandle feature, which was never completed. See ISoundHandleSystem.") EResult : uint8
	{
		Success = 0,
		Failure = 1,
		NotImplemented = 2
	};
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS

class UE_DEPRECATED(6.0, "ISoundHandleSystem was never completed. Use UAudioComponent to play sounds.") ISoundHandleSystem : public IModularFeature
{
public:
	/**	
	 * Get the name of all Sound Handle implementations in the Modular Features registry.
	 * @return "SoundHandles"
	 */
	static FName GetModularFeatureName()
	{
		static FName FeatureName = FName("SoundHandles");
		return FeatureName;
	}

	virtual ~ISoundHandleSystem() = default;

	/**
	 * @brief This should create a sound and we should map it to an identifier.
	 * Then return the identifier to the owner to keep track of
	 * 
	 * @param Sound
	 * @param Owner 
	 * @return 
	 */
	virtual Audio::FSoundHandleID CreateSoundHandle(USoundBase* Sound, ISoundHandleOwner* Owner) { return INDEX_NONE; }

	/**
	 * @brief Set the transform on the sound that is represented by the sound handle with the following ID
	 * 
	 * @param ID 
	 * @param Transform 
	 */
	virtual void SetTransform(Audio::FSoundHandleID ID, const FTransform& Transform) {}

	/**
	 * @brief Play the sound that is represented by the sound handle with the following ID
	 *
	 * @param ID 
	 */
	virtual Audio::EResult Play(Audio::FSoundHandleID ID) { return Audio::EResult::NotImplemented; }

	/**
	 * @brief Stop the sound that is represented by the sound handle with the following ID
	 *
	 * @param ID 
	 */
	virtual void Stop(Audio::FSoundHandleID ID) {}

	static TArray<ISoundHandleSystem*> GetRegisteredInterfaces()
	{
		// Get all IAudioHandleInterface implementations
		IModularFeatures::Get().LockModularFeatureList();
		TArray<ISoundHandleSystem*> RegisteredInterfaces = IModularFeatures::Get().GetModularFeatureImplementations<ISoundHandleSystem>(GetModularFeatureName());
		IModularFeatures::Get().UnlockModularFeatureList();
		return RegisteredInterfaces;
	}
};

PRAGMA_ENABLE_DEPRECATION_WARNINGS

