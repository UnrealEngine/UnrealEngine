// Copyright Epic Games, Inc. All Rights Reserved.

#include "Extensions/Text3DDefaultTemplateExtension.h"

#include "Internationalization/TextFormatter.h"
#include "Text3DComponent.h"
#include "Templates/Text3DTemplateBase.h"

#if WITH_EDITOR
void UText3DDefaultTemplateExtension::PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	const FName MemberPropertyName = InPropertyChangedEvent.GetMemberPropertyName();

	if (MemberPropertyName == GET_MEMBER_NAME_CHECKED(UText3DDefaultTemplateExtension, Templates))
	{
		if (InPropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayClear
			|| InPropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayRemove
			|| InPropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayMove)
		{
			if (UText3DComponent* Text3DComponent = GetText3DComponent())
			{
				Text3DComponent->RequestUpdate(EText3DRendererFlags::All, /** Immediate */false);
			}
		}
	}
}
#endif

const FText& UText3DDefaultTemplateExtension::GetFormattedText() const
{
	return FormattedText;
}

EText3DExtensionResult UText3DDefaultTemplateExtension::PreRendererUpdate(const UE::Text3D::Renderer::FUpdateParameters& InParameters)
{
	const UText3DComponent* Text3DComponent = GetText3DComponent();
	FormattedText = Text3DComponent->GetText();

	FFormatNamedArguments NamedArguments;
	NamedArguments.Reserve(Templates.Num() * 2);
	for (UText3DTemplateBase* Template : Templates)
	{
		if (Template)
		{
			Template->CollectTemplates(NamedArguments);
		}
	}

	constexpr bool bRebuildText = false;
	constexpr bool bRebuildAsSource = false;
	FormattedText = FTextFormatter::Format(MoveTemp(FormattedText), MoveTemp(NamedArguments), bRebuildText, bRebuildAsSource);

	// For backward compatibility
	Text3DComponent->FormatText(FormattedText);

	return EText3DExtensionResult::Finished;
}

EText3DExtensionResult UText3DDefaultTemplateExtension::PostRendererUpdate(const UE::Text3D::Renderer::FUpdateParameters& InParameters)
{
	return EText3DExtensionResult::Active;
}
