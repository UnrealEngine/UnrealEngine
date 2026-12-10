// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Assets/AssetTypes.h"
#include "PropertyInterface/VerseReplicatedPropertyBundle.h"

#include "Assets.material_with_property_bundle.gen.h"

#define UE_API VERSEASSETS_API

namespace verse
{

class material_with_property_bundle : public material, public FReplicatedPropertyBundleObserver
{
	MATERIAL_WITH_PROPERTY_BUNDLE_BODY()

public:
	UE_API void LinkSharedPropertyBundles();

	UE_API virtual void PostLoad() override;
	UE_API virtual void PostDuplicate(bool bDuplicateForPIE) override;
	UE_API virtual void BeginDestroy() override;

	UE_API virtual void OnPropertyChangedFromVerse(verse::string const& PropertyName) override;

protected:
	UE_API virtual void OnFirstReplicationLinkCreated() override;
	UE_API virtual void OnLastReplicationLinkRemoved() override;
	UE_API virtual void OnBundlePropertyChanged(TNotNull<const replicated_property_bundle*> Source, const FProperty& Property, const FString& MemberName, const FString& Prefix) override;

private:
	void ApplyBundleProperty(verse::string const& ParameterName, const FProperty& Property, TNotNull<const replicated_property_bundle*> Source);
};

#undef UE_API

} // namespace verse
