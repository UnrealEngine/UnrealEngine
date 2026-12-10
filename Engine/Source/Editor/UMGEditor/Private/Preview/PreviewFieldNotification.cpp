// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Preview/PreviewFieldNotification.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "EdGraphSchema_K2.h"
#include "INotifyFieldValueChanged.h"
#include "UObject/NameTypes.h"
#include "UObject/ScriptInterface.h"
#include "UObject/UnrealType.h"

namespace UE::UMG::Editor
{

void BroadcastPreviewFieldValueChanged(
	const FPropertyChangedEvent& PropertyChangedEvent,
	const FEditPropertyChain* PropertyThatChanged)
{
	const FEditPropertyChain::TDoubleLinkedListNode* ActiveMemberNode = PropertyThatChanged ? PropertyThatChanged->GetActiveMemberNode() : nullptr;
	const FProperty* Property = ActiveMemberNode ? ActiveMemberNode->GetValue() : nullptr;
	if (!Property)
	{
		return;
	}

	TArray<FString> FieldNotifyNames;
	Property->GetMetaData(FBlueprintMetadata::MD_FieldNotify).ParseIntoArray(FieldNotifyNames, TEXT("|"), true);
	FieldNotifyNames.AddUnique(Property->GetName());

	for (int32 ObjectIndex = 0; ObjectIndex < PropertyChangedEvent.GetNumObjectsBeingEdited(); ++ObjectIndex)
	{
		UObject* Object = const_cast<UObject*>(PropertyChangedEvent.GetObjectBeingEdited(ObjectIndex));
		if (!Object || !Object->GetClass()->ImplementsInterface(UNotifyFieldValueChanged::StaticClass()))
		{
			continue;
		}

		TScriptInterface<INotifyFieldValueChanged> Interface = Object;
		const UE::FieldNotification::IClassDescriptor& Descriptor = Interface->GetFieldNotificationDescriptor();
		for (const FString& FieldNotifyName : FieldNotifyNames)
		{
			const UE::FieldNotification::FFieldId FieldId = Descriptor.GetField(Object->GetClass(), FName(*FieldNotifyName));
			if (FieldId.IsValid())
			{
				Interface->BroadcastFieldValueChanged(FieldId);
			}
		}
	}
}

} // namespace UE::UMG::Editor
