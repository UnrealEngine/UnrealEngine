// Copyright Epic Games, Inc. All Rights Reserved.

#include "SGraphPinSubsonicEventName.h"


namespace UE::Subsonic::Editor
{
	void SGraphPinSubsonicEventName::Construct(const FArguments& InArgs, UEdGraphPin* InGraphPinObj, TArray<TSharedPtr<FName>> InEventNames)
	{
		NameList = MoveTemp(InEventNames);
		SGraphPinNameList::Construct(SGraphPinNameList::FArguments(), InGraphPinObj, NameList);
	}
} // namespace UE::Subsonic::Editor
