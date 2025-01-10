// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"

#include "Containers/Array.h"
#include "UObject/WeakObjectPtr.h"

class IDetailCategoryBuilder;
class IDetailLayoutBuilder;
class IPropertyHandle;
class SWidget;
class ULevelSequence;
class UMediaPlayer;
class UMediaStream;
enum class EMediaStreamPlaybackDirection : uint8;
enum class EMediaStreamPlaybackSeek : uint8;
enum class EMediaStreamPlaybackState : uint8;

/**
 * Implements a details view customization for the UMediaStreamComponent class.
 */
class FMediaStreamCustomization : public IDetailCustomization
{
public:
	/**
	 * Creates an instance of this class.
	 *
	 * @return The new instance.
	 */
	static TSharedRef<IDetailCustomization> MakeInstance()
	{
		return MakeShared<FMediaStreamCustomization>();
	}

	FMediaStreamCustomization();
	virtual ~FMediaStreamCustomization() override = default;

	//~ Begin IDetailCustomization
	virtual void CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder) override;
	//~ End IDetailCustomization

private:
	/** List of the media streams we are editing. */
	TArray<TWeakObjectPtr<UMediaStream>> MediaStreamsList;

	/**
	 * Adds the control... controls.
	 */
	void AddControlControls(IDetailCategoryBuilder& InMediaStreamCategory);

	/**
	* Changes the state of selected media streams.
	*/
	void OnChangePlaybackState(EMediaStreamPlaybackState InState);

	/**
	* Changes the state of selected media streams.
	*/
	void OnChangePlaybackDirection(EMediaStreamPlaybackDirection InDirection);

	/**
	* Changes the state of selected media streams.
	*/
	void OnPlaybackSeek(EMediaStreamPlaybackSeek InPosition);

	UMediaStream* GetMediaStream() const;

	UMediaPlayer* GetMediaPlayer() const;

	TArray<TWeakObjectPtr<UMediaPlayer>> GetMediaPlayers() const;

	bool IsRateSupported(float InRate) const;
};
