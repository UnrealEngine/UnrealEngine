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

class FToolkitBuilder;
class UMetaHumanCharacterEditorMode;

namespace UE::MetaHuman::Analytics
{
	void RecordNewCharacterEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter);
	void RecordOpenCharacterEditorEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter);
	void RecordCloseCharacterEditorEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter);
	void RecordBuildPipelineCharacterEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter, const TSubclassOf<UMetaHumanCharacterPipeline> InMaybePipeline);
	void RecordRequestAutorigEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter, ERigType RigType);
	void RecordRemoveFaceRigEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter);
	void RecordRequestHighResolutionTexturesEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter, ERequestTextureResolution RequestTextureResolution);
	void RecordSaveFaceDNAEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter);
	void RecordSaveBodyDNAEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter);
	void RecordSaveHighResolutionTexturesEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter);
	void RecordCreateMeshFromDNAEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter);
	void RecordWardrobeItemPreparedEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter, const FName& ItemSlotName, const FName& ItemAssetName);
	void RecordWardrobeItemWornEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter, const FName& ItemSlotName, const FName& ItemAssetName);
	void RecordImportFaceDNAEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter);
	void RecordImportBodyDNAEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter);
	void RecordOnToolStartEvent(UMetaHumanCharacterEditorMode* MetaHumanCharacterEditorMode, FToolkitBuilder* ToolkitBuilder, const FString& ToolName);
	void RecordConformFaceFromIdentityEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter);
	void RecordConformFaceFromDnaEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter);
	void RecordConformFaceFromTemplateEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter);
	void RecordConformBodyFromDnaEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter);
	void RecordConformBodyFromTemplateEvent(TNotNull<const UMetaHumanCharacter*> InMetaHumanCharacter);
}
