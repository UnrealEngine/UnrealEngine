// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

#include "Containers/ContainersFwd.h"

class IPropertyHandle;
class UMediaPlayer;
class UMediaStream;
struct FMediaStreamSource;

#if WITH_EDITOR
class IDetailGroup;
class IPropertyTypeCustomizationUtils;
#endif

/**
 * Implement this interface to add a new scheme handler.
 * If the derived class has a static TCHAR Scheme[] then it can be added without specifying it.
 */
class IMediaStreamSchemeHandler : public TSharedFromThis<IMediaStreamSchemeHandler>
{
public:
	virtual ~IMediaStreamSchemeHandler() = default;

	/**
	 * Passes a path to produce a stream source.
	 * @param InOuter The container of the source.
	 * @param InPath The path representing the source.
	 * @return A valid stream source object or none if it was not a valid path.
	 */
	virtual FMediaStreamSource CreateSource(UObject* InOuter, const FString& InPath) = 0;

	/**
	 * Creates a media player for the given Media Stream based on its source.
	 * @param InMediaStream The Media Stream to create a player for.
	 * @param InCurrentPlayer The current player to update or null.
	 * @return A media player or nullptr on failure.
	 */
	virtual UMediaPlayer* CreateOrUpdateMediaPlayer(UMediaStream* InMediaStream, UMediaPlayer* InCurrentPlayer) = 0;

#if WITH_EDITOR
	virtual void CreatePropertyCustomization(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailGroup& InDetailsGroup, IPropertyTypeCustomizationUtils& InCustomizationUtils) = 0;
#endif
};

#if WITH_EDITOR
class FMediaStreamSchemeHandlerLibrary
{
public:
	MEDIASTREAM_API static FMediaStreamSource* GetStreamSourcePtr(TWeakPtr<IPropertyHandle> InPropertyHandleWeak);

	MEDIASTREAM_API static FName GetScheme(TWeakPtr<IPropertyHandle> InPropertyHandleWeak);

	MEDIASTREAM_API static FString GetPath(TWeakPtr<IPropertyHandle> InPropertyHandleWeak);

	MEDIASTREAM_API static void SetSource(TSharedRef<IPropertyHandle> InPropertyHandle, const FName& InScheme, const FString& InPath);
};
#endif
