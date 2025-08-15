// Copyright Epic Games, Inc. All Rights Reserved.

#include "Templates/Text3DTemplateBase.h"

#include "Text3DComponent.h"

#if WITH_EDITOR
void UText3DTemplateBase::PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	const FName MemberName = InPropertyChangedEvent.GetMemberPropertyName();

	if (MemberName == GET_MEMBER_NAME_CHECKED(UText3DTemplateBase, TemplateName)
		|| MemberName == GET_MEMBER_NAME_CHECKED(UText3DTemplateBase, Content))
	{
		OnTemplatePropertiesChanged();
	}
}
#endif

void UText3DTemplateBase::SetTemplateName(FName InName)
{
	if (InName == TemplateName)
	{
		return;
	}

	TemplateName = InName;
	OnTemplatePropertiesChanged();
}

void UText3DTemplateBase::SetContent(const FText& InContent)
{
	if (InContent.EqualTo(Content))
	{
		return;
	}

	Content = InContent;
	OnTemplatePropertiesChanged();
}

void UText3DTemplateBase::OnTemplatePropertiesChanged()
{
	if (!TemplateName.IsNone())
	{
		if (UText3DComponent* Text3DComponent = GetTypedOuter<UText3DComponent>())
		{
			Text3DComponent->RequestUpdate(EText3DRendererFlags::All, /** Immediate */false);
		}
	}
}

void UText3DTemplateBase::CollectTemplates(FFormatNamedArguments& InNamedArguments)
{
	if (!TemplateName.IsNone())
	{
		const FString TemplatePattern = TemplateName.ToString();
		const FString EscapeTemplatePattern = FString::Printf(TEXT("\\%s\\"), *TemplatePattern);
		const FString EscapeTemplateMarker = FString::Printf(TEXT("{%s}"), *TemplatePattern);

		// Replaces {\template\} by {template} and {template} by its content
		InNamedArguments.Add(*EscapeTemplatePattern, FText::FromString(EscapeTemplateMarker));
		InNamedArguments.Add(*TemplatePattern, Content);
	}
}
