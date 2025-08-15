// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Set.h"
#include "Text3DTemplateExtensionBase.h"
#include "Text3DDefaultTemplateExtension.generated.h"

class UText3DTemplateBase;

UCLASS(MinimalAPI)
class UText3DDefaultTemplateExtension : public UText3DTemplateExtensionBase
{
	GENERATED_BODY()

protected:
	//~ Begin UObject
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent) override;
#endif
	//~ End UObject

	//~ Begin UText3DTemplateExtensionBase
	virtual const FText& GetFormattedText() const override;
	//~ End UText3DTemplateExtensionBase

	//~ Begin UText3DExtensionBase
	virtual EText3DExtensionResult PreRendererUpdate(const UE::Text3D::Renderer::FUpdateParameters& InParameters) override;
	virtual EText3DExtensionResult PostRendererUpdate(const UE::Text3D::Renderer::FUpdateParameters& InParameters) override;
	//~ End UText3DExtensionBase

	/**
	 * Define your templates and use them in text like this {MyTemplate},
	 * {MyTemplate} will be swapped by the content of the template called MyTemplate
	 */
	UPROPERTY(EditInstanceOnly, Instanced, Category="Template", NoClear, meta=(AllowPrivateAccess="true"))
	TSet<TObjectPtr<UText3DTemplateBase>> Templates;

	UPROPERTY(Transient)
	FText FormattedText;
};
