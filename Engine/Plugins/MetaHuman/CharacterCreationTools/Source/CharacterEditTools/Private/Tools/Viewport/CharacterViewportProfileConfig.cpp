// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/Viewport/CharacterViewportProfileConfig.h"

#include "Algo/Find.h"
#include "Algo/Transform.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterViewportProfileConfig)

const FCharacterEditViewportProfile* UCharacterViewportProfileConfig::FindProfileByName(FName InName) const
{
	return Algo::FindBy(Profiles, InName, &FCharacterEditViewportProfile::ProfileName);
}

TArray<FName> UCharacterViewportProfileConfig::GetProfileNames() const
{
	TArray<FName> Names;
	Names.Reserve(Profiles.Num());
	Algo::Transform(Profiles, Names, &FCharacterEditViewportProfile::ProfileName);
	return Names;
}
