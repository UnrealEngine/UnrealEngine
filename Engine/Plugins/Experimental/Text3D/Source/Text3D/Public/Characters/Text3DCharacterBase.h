// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/Optional.h"
#include "Text3DTypes.h"
#include "Text3DCharacterBase.generated.h"

/** Holds data for a single character in Text3D */
UCLASS(AutoExpandCategories=(Character))
class UText3DCharacterBase : public UObject
{
	GENERATED_BODY()

public:
	TEXT3D_API FTransform& GetTransform(bool bInReset);

#if WITH_EDITORONLY_DATA
	void SetCharacter(const FString& InCharacter)
	{
		Character = InCharacter;
	}
#endif
	
	void SetCharacterMetadata(const FText3DCharacterMetadata& InMetadata);
	const FText3DCharacterMetadata& GetCharacterMetadata() const
	{
		return Metadata;
	}
	FText3DCharacterMetadata& GetCharacterMetadata()
	{
		return Metadata;
	}

	void SetRelativeLocation(const FVector& InLocation);
	const FVector& GetRelativeLocation() const
	{
		return RelativeLocation;
	}

	void SetRelativeRotation(const FRotator& InRotation);
	const FRotator& GetRelativeRotation() const
	{
		return RelativeRotation;
	}

	void SetRelativeScale(const FVector& InScale);
	const FVector& GetRelativeScale() const
	{
		return RelativeScale;
	}
	
	/** Get character custom kerning if supported */
	virtual TOptional<float> GetCharacterKerning() const
	{
		return TOptional<float>();
	}

protected:
	//~ Begin UObject
#if WITH_EDITOR
	virtual void PostEditUndo() override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& InEvent) override;
#endif
	//~ End UObject

	void OnCharacterDataChanged() const;

#if WITH_EDITORONLY_DATA
	/** Used for TitleProperty of the array to display this instead of the index */
	UPROPERTY(VisibleInstanceOnly, Category="Character", Transient, meta=(EditCondition="false", EditConditionHides, AllowPrivateAccess="true"))
	FString Character;
#endif

	UPROPERTY(EditInstanceOnly, Getter, Setter, Category="Character", meta=(AllowPrivateAccess = "true"))
	FVector RelativeLocation = FVector::ZeroVector;
	
	UPROPERTY(EditInstanceOnly, Getter, Setter, Category="Character", meta=(AllowPrivateAccess = "true"))
	FRotator RelativeRotation = FRotator::ZeroRotator;
	
	UPROPERTY(EditInstanceOnly, Getter, Setter, Category="Character", meta=(Delta="0.05", MotionDesignVectorWidget, AllowPreserveRatio="XYZ", ClampMin="0", AllowPrivateAccess = "true"))
	FVector RelativeScale = FVector::OneVector;

	/** Final transform after all extensions are applied */
	FTransform Transform = FTransform::Identity;

	/** Character metadata */
	FText3DCharacterMetadata Metadata;
};
