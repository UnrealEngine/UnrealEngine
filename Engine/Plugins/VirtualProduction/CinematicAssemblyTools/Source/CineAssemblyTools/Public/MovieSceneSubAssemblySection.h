// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Sections/MovieSceneSubSection.h"

#include "MovieSceneSubAssemblySection.generated.h"

#define UE_API CINEASSEMBLYTOOLS_API

/** Indicates how a SubAssemblySection will be used */
UENUM()
enum class ESubAssemblySectionType : uint8
{
	Reference, /** Section contains a reference to an existing sequence */
	Template   /** Section contains a template object used to create a new sequence */
};

/**
 * Implements a section in SubAssembly Tracks
 */
UCLASS(BlueprintType, MinimalAPI)
class UMovieSceneSubAssemblySection : public UMovieSceneSubSection
{
	GENERATED_BODY()

public:
	UMovieSceneSubAssemblySection(const FObjectInitializer& ObjectInitializer);

#if WITH_EDITOR
	//~ Begin UObject interface
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	//~ End UObject interface
#endif //WITH_EDITOR

	/** Returns true if this section is used as a reference to an existing sequence */
	UE_API bool IsReferenceSection() { return SectionType == ESubAssemblySectionType::Reference; }

	/** Returns true if this section is used as a template to create a new sequence */
	UE_API bool IsTemplateSection() { return SectionType == ESubAssemblySectionType::Template; }

	/** Returns the Assembly Template object */
	UE_API UObject* GetAssemblyTemplate() { return AssemblyTemplate; }

#if WITH_EDITOR
	/** Sets the Assembly Template and updates the SequenceName to match the new template */
	UE_API void SetAssemblyTemplate(UObject* TemplateObject);
#endif //WITH_EDITOR

public:
	/** Indicates whether this section will be used as a reference to an existing sequence or as a template to create a new sequence */
	UPROPERTY(EditAnywhere, Category = "Sequence")
	ESubAssemblySectionType SectionType = ESubAssemblySectionType::Reference;

	/** The name that will be used when creating a new sequence for this section. Only applicable to Template sections */
	UPROPERTY()
	FText NewSequenceName;

	/** Name of the protected AssemblyTemplate property */
	static UE_API const FName AssemblyTemplatePropertyName;

protected:
	/** The object that will be used as a template to create a new sequence in this section. Can be a Level Sequence, Cine Assembly, or Schema */
	UPROPERTY(EditAnywhere, Category = "Sequence")
	TObjectPtr<UObject> AssemblyTemplate;

private:
	static const FColor ReferenceSectionColorTint;
	static const FColor TemplateSectionColorTint;
};

#undef UE_API
