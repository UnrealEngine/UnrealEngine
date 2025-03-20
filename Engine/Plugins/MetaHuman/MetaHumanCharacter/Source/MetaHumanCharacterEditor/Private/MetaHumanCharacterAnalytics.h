// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/SubclassOf.h"
#include "Misc/NotNull.h"

class UMetaHumanCharacter;
class UMetaHumanCharacterPipeline;
enum class ERequestTextureResolution;

namespace UE::MetaHuman
{
	enum class ERigType;
}

namespace UE::MetaHuman::Analytics
{
	void RecordNewCharacterEvent(TNotNull<UMetaHumanCharacter*> InMetaHumanCharacter);
	void RecordOpenCharacterEditorEvent(TNotNull<UMetaHumanCharacter*> InMetaHumanCharacter);
	void RecordBuildPipelineCharacterEvent(TNotNull<UMetaHumanCharacter*> InMetaHumanCharacter, const TSubclassOf<UMetaHumanCharacterPipeline> InMaybePipeline);
	void RecordRequestAutorigEvent(TNotNull<UMetaHumanCharacter*> InMetaHumanCharacter, ERigType RigType);
	void RecordRequestHighResolutionTexturesEvent(TNotNull<UMetaHumanCharacter*> InMetaHumanCharacter, ERequestTextureResolution RequestTextureResolution);
	void RecordCreateMeshFromDnaEvent(TNotNull<UMetaHumanCharacter*> InMetaHumanCharacter);
	void RecordSaveFaceDNAEvent(TNotNull<UMetaHumanCharacter*> InMetaHumanCharacter);
	void RecordSaveBodyDNAEvent(TNotNull<UMetaHumanCharacter*> InMetaHumanCharacter);
	void RecordSaveHighResolutionTexturesEvent(TNotNull<UMetaHumanCharacter*> InMetaHumanCharacter);
}
