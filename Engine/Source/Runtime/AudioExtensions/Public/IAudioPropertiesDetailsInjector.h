// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Features/IModularFeature.h"
#include "Templates/SharedPointer.h"

class IDetailLayoutBuilder;
class IPropertyHandle;

namespace AudioPropertiesDetailsInjector
{
	static const FLazyName BuilderModularFeatureName = TEXT("AudioPropertiesDetailsInjectorBuilder");
	
}

class AUDIOEXTENSIONS_API IAudioPropertiesDetailsInjector : public TSharedFromThis<IAudioPropertiesDetailsInjector>
{
public:
	virtual ~IAudioPropertiesDetailsInjector();

	virtual void CustomizeInjectedPropertiesDetails(IDetailLayoutBuilder& DetailBuilder, TSharedRef<IPropertyHandle> PropertySheetPropertyHandle) = 0;
	virtual void BindDetailCustomizationToPropertySheetChanges(IDetailLayoutBuilder& DetailBuilder, TSharedRef<IPropertyHandle> PropertySheetPropertyHandle) = 0;
	virtual void UnbindFromPropertySheetChanges() = 0;
};

class AUDIOEXTENSIONS_API IAudioPropertiesDetailsInjectorBuilder : public TSharedFromThis<IAudioPropertiesDetailsInjectorBuilder>, public IModularFeature
{
public:
	virtual ~IAudioPropertiesDetailsInjectorBuilder();

    virtual IAudioPropertiesDetailsInjector* CreateAudioPropertiesDetailsInjector() = 0;
};