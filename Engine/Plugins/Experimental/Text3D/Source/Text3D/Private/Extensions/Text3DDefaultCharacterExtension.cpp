// Copyright Epic Games, Inc. All Rights Reserved.

#include "Extensions/Text3DDefaultCharacterExtension.h"

#include "Characters/Text3DDefaultCharacter.h"
#include "Logs/Text3DLogs.h"
#include "Misc/EnumerateRange.h"
#include "Text3DComponent.h"
#include "Utilities/Text3DUtilities.h"

uint16 UText3DDefaultCharacterExtension::GetCharacterCount() const
{
	return TextCharacters.Num();
}

UText3DCharacterBase* UText3DDefaultCharacterExtension::GetCharacter(uint16 InIndex) const
{
	if (TextCharacters.IsValidIndex(InIndex))
	{
		return TextCharacters[InIndex];
	}

	return nullptr;
}

TConstArrayView<UText3DCharacterBase*> UText3DDefaultCharacterExtension::GetCharacters() const
{
	return TextCharacters;
}

EText3DExtensionResult UText3DDefaultCharacterExtension::PreRendererUpdate(EText3DRendererFlags InFlag)
{
	if (InFlag != EText3DRendererFlags::Geometry)
	{
		return EText3DExtensionResult::Active;
	}

	const UText3DComponent* Text3DComponent = GetText3DComponent();
	const FTypefaceEntry* TypeFaceEntry = Text3DComponent->GetTypeFaceEntry();

	if (!TypeFaceEntry)
	{
		UE_LOG(LogText3D, Warning, TEXT("Invalid typeface entry cannot proceed"))
		return EText3DExtensionResult::Failed;
	}

	const FString FormattedTextStr = Text3DComponent->GetFormattedText().ToString();

	const TArray<FText3DCharacterMetadata> TextCharacterMetadata = UE::Text3D::Utilities::GetCharacterMetadata(*TypeFaceEntry, FormattedTextStr);

	AllocateTextCharacters(TextCharacterMetadata.Num());

	for (TConstEnumerateRef<TObjectPtr<UText3DCharacterBase>> Character : EnumerateRange(TextCharacters))
	{
		const FText3DCharacterMetadata& Metadata = TextCharacterMetadata[Character.GetIndex()];
#if WITH_EDITORONLY_DATA
		(*Character)->SetCharacter(FString::Printf(TEXT("%c"), FormattedTextStr[Metadata.TextIndex]));
#endif
		(*Character)->SetCharacterMetadata(Metadata);
	}

	return EText3DExtensionResult::Finished;
}

EText3DExtensionResult UText3DDefaultCharacterExtension::PostRendererUpdate(EText3DRendererFlags InFlag)
{
	return EText3DExtensionResult::Active;
}

void UText3DDefaultCharacterExtension::AllocateTextCharacters(uint16 InCharacterCount)
{
	TextCharacters.Reserve(InCharacterCount);

	const int32 RemainingCharacterCount = TextCharacters.Num() - InCharacterCount;

	if (RemainingCharacterCount > 0)
	{
		for (int32 CharacterIndex = InCharacterCount; CharacterIndex < TextCharacters.Num(); CharacterIndex++)
		{
			if (UText3DCharacterBase* Character = TextCharacters[CharacterIndex])
			{
				Character->ResetCharacterState();
				TextCharactersPool.Add(Character);
			}
		}
	}
	else if (RemainingCharacterCount < 0)
	{
		for (int32 CharacterIndex = 0; CharacterIndex < FMath::Abs(RemainingCharacterCount); ++CharacterIndex)
		{
			if (!TextCharactersPool.IsEmpty())
			{
				TextCharacters.Add(TextCharactersPool.Pop());
			}
			else
			{
				const FName ObjectName = MakeUniqueObjectName(this, UText3DDefaultCharacter::StaticClass(), FName(TEXT("Char")));
				TextCharacters.Add(NewObject<UText3DCharacterBase>(this, UText3DDefaultCharacter::StaticClass(), ObjectName, RF_NoFlags));
			}
		}
	}

	TextCharacters.SetNum(InCharacterCount);
}
