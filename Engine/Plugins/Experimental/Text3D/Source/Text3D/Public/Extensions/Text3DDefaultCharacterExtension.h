// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Text3DCharacterExtensionBase.h"
#include "Subsystems/Text3DEngineSubsystem.h"
#include "Text3DDefaultCharacterExtension.generated.h"

class UText3DDefaultCharacter;

UCLASS(MinimalAPI)
class UText3DDefaultCharacterExtension : public UText3DCharacterExtensionBase
{
	GENERATED_BODY()
	
protected:
	//~ Begin UText3DGeometryExtensionBase
	virtual uint16 GetCharacterCount() const override;
	virtual UText3DCharacterBase* GetCharacter(uint16 InCharacter) const override;
	virtual TConstArrayView<UText3DCharacterBase*> GetCharacters() const override;
	//~ End UText3DGeometryExtensionBase

	//~ Begin UText3DExtensionBase
	virtual EText3DExtensionResult PreRendererUpdate(EText3DRendererFlags InFlag) override;
	virtual EText3DExtensionResult PostRendererUpdate(EText3DRendererFlags InFlag) override;
	//~ End UText3DExtensionBase

	/** Allocate character data by using pool or creating new object */
	void AllocateTextCharacters(uint16 InCharacterCount);

	/** Characters composing the active text */
	UPROPERTY(VisibleAnywhere, EditFixedSize, Instanced, Category = "Character", meta = (TitleProperty="Character", EditFixedOrder, AllowPrivateAccess = "true"))
	TArray<TObjectPtr<UText3DCharacterBase>> TextCharacters;

	/** Pool of characters to reuse when text changes to avoid creating new objects */
	UPROPERTY(Transient, DuplicateTransient, TextExportTransient)
	TArray<TObjectPtr<UText3DCharacterBase>> TextCharactersPool;
};