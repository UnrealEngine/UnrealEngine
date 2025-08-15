// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "Text3DTemplateBase.generated.h"

/** Text3D template to swap variable by its content */
UCLASS(MinimalAPI, EditInlineNew, ClassGroup=Text3D, DisplayName="Template", AutoExpandCategories=(Template))
class UText3DTemplateBase : public UObject
{
	GENERATED_BODY()

public:
	void SetTemplateName(FName InName);
	FName GetTemplateName() const
	{
		return TemplateName;
	}

	void SetContent(const FText& InContent);
	const FText& GetContent() const
	{
		return Content;
	}

	/** Collects named templates and their content for replacement */
	virtual void CollectTemplates(FFormatNamedArguments& InNamedArguments);

protected:
	//~ Begin UObject
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent) override;
#endif
	//~ End UObject

	void OnTemplatePropertiesChanged();

	/** Template variable that will be swapped */
	UPROPERTY(EditAnywhere, Setter, Getter, Category="Template", meta=(AllowPrivateAccess="true"))
	FName TemplateName = NAME_None;

	/** Template content that replaces variable */
	UPROPERTY(EditAnywhere, Setter, Getter, Category="Template", meta=(AllowPrivateAccess="true"))
	FText Content;
};
