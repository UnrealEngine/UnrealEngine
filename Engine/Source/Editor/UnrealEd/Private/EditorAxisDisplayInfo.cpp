// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorAxisDisplayInfo.h"

#include "HAL/IConsoleManager.h"
#include "Internationalization/Internationalization.h"
#include "Settings/EditorStyleSettings.h"

#define LOCTEXT_NAMESPACE "EditorAxisDisplayInfo"

namespace UE::Editor::Private
{
	static TAutoConsoleVariable<bool> EditorUseForwardRightUpDisplayNames(
		TEXT("Editor.UseForwardRightUpDisplayNames"),
		false,
		TEXT("When true, the editor uses (Forward, Right, Up) nomenclature for coordinate axes"),
		ECVF_ReadOnly
	);
}

FEditorAxisDisplayInfo::FEditorAxisDisplayInfo()
{
	if (FProperty* XAxisColorProperty = UEditorStyleSettings::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UEditorStyleSettings, XAxisColor)))
	{
		XAxisColorProperty->SetMetaData(TEXT("DisplayName"), *FText::Format(LOCTEXT("XAxisColorDisplayName", "{0} Axis Color"), GetAxisDisplayName(EAxisList::X)).ToString());
	}
	if (FProperty* YAxisColorProperty = UEditorStyleSettings::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UEditorStyleSettings, YAxisColor)))
	{
		YAxisColorProperty->SetMetaData(TEXT("DisplayName"), *FText::Format(LOCTEXT("YAxisColorDisplayName", "{0} Axis Color"), GetAxisDisplayName(EAxisList::Y)).ToString());
	}
	if (FProperty* ZAxisColorProperty = UEditorStyleSettings::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UEditorStyleSettings, ZAxisColor)))
	{
		ZAxisColorProperty->SetMetaData(TEXT("DisplayName"), *FText::Format(LOCTEXT("ZAxisColorDisplayName", "{0} Axis Color"), GetAxisDisplayName(EAxisList::Z)).ToString());
	}
}

FText FEditorAxisDisplayInfo::GetAxisDisplayName(EAxisList::Type Axis)
{
	if (Axis == EAxisList::X)
	{
		if (UseForwardRightUpDisplayNames())
		{
			return LOCTEXT("ForwardDisplayName", "Forward (was X)");
		}
		else
		{
			return LOCTEXT("XDisplayName", "X");
		}
	}
	else if (Axis == EAxisList::Y)
	{
		if (UseForwardRightUpDisplayNames())
		{
			return LOCTEXT("RightDisplayName", "Right (was Y)");
		}
		else
		{
			return LOCTEXT("YDisplayName", "Y");
		}
	}
	else if (Axis == EAxisList::Z)
	{
		if (UseForwardRightUpDisplayNames())
		{
			return LOCTEXT("UpDisplayName", "Up (was Z)");
		}
		else
		{
			return LOCTEXT("ZDisplayName", "Z");
		}
	}

	ensureMsgf(false, TEXT("Unsupported Axis: %d"), Axis);

	return LOCTEXT("UnsupportedDisplayName", "Unsupported");
}

FText FEditorAxisDisplayInfo::GetAxisDisplayNameShort(EAxisList::Type Axis)
{
	if (Axis == EAxisList::X)
	{
		if (UseForwardRightUpDisplayNames())
		{
			return LOCTEXT("ForwardDisplayNameShort", "F");
		}
		else
		{
			return LOCTEXT("XDisplayNameShort", "X");
		}
	}
	else if (Axis == EAxisList::Y)
	{
		if (UseForwardRightUpDisplayNames())
		{
			return LOCTEXT("RightDisplayNameShort", "R");
		}
		else
		{
			return LOCTEXT("YDisplayNameShort", "Y");
		}
	}
	else if (Axis == EAxisList::Z)
	{
		if (UseForwardRightUpDisplayNames())
		{
			return LOCTEXT("UpDisplayNameShort", "U");
		}
		else
		{
			return LOCTEXT("ZDisplayNameShort", "Z");
		}
	}

	ensureMsgf(false, TEXT("Unsupported Axis: %d"), Axis);

	return LOCTEXT("UnsupportedDisplayNameShort", "?");
}

FLinearColor FEditorAxisDisplayInfo::GetAxisColor(EAxisList::Type Axis)
{
	if (Axis == EAxisList::X)
	{
		return GetDefault<UEditorStyleSettings>()->XAxisColor;
	}
	else if (Axis == EAxisList::Y)
	{
		return GetDefault<UEditorStyleSettings>()->YAxisColor;
	}
	else if (Axis == EAxisList::Z)
	{
		return GetDefault<UEditorStyleSettings>()->ZAxisColor;
	}

	ensureMsgf(false, TEXT("Unsupported Axis: %d"), Axis);

	return FLinearColor::Black;
}

bool FEditorAxisDisplayInfo::UseForwardRightUpDisplayNames()
{
	if (!bUseForwardRightUpDisplayNames.IsSet())
	{
		bUseForwardRightUpDisplayNames = UE::Editor::Private::EditorUseForwardRightUpDisplayNames.GetValueOnAnyThread();
	}

	return bUseForwardRightUpDisplayNames.Get(false/*DefaultValue*/);
}

#undef LOCTEXT_NAMESPACE
